import {download, gameState, saveRoot, syncSaves} from './game.mjs';
import {createBrowserKeyboard} from './directory-keyboard.mjs';
import {createDirectInputBridge} from './direct-input-bridge.mjs';
import {createNativeLocalReplay} from './local-replay.mjs';

const protocol = 'eagler-touhou/1';
const game = 'th18';
const userFile = /^(?:scoreth18(?:bak)?\.dat|th18\.cfg|replay\/th18_(?:\d{2}|ud[^./\\]{0,4})\.rpy|snapshot\/th18_\d{3,4}\.bmp)$/iu;

function savePath(name) {
  if (typeof name !== 'string') throw new Error('Missing save path');
  const relative = (name.startsWith(saveRoot + '/') ? name.slice(saveRoot.length + 1) : name).replace(/\.rpyx$/i, '.rpy');
  if (!userFile.test(relative)) throw new Error('Invalid TH18 save path: ' + name);
  // Keep case in user replay names on the case-sensitive Wasm filesystem.
  return saveRoot + '/' + relative;
}

function targetPath(path) {
  if (path === '/unifont.otf') return path;
  if (path === '/msgothic.ttc') return '/game/fonts/msgothic.ttc';
  if (/^\/(?:game\/)?fonts\/(?:msgothic\.ttc|msmincho\.ttc|meiryo\.ttc|gdi-settings\.dat|th18-gdi\.bin)$/.test(path)) {
    return '/game/fonts/' + path.split('/').pop();
  }
  if (/^\/bgm-ogg\/(?:th18_\d{2}|th128_08)\.ogg$/.test(path)) return path;
  throw new Error('Unknown TH18 resource: ' + path);
}

export async function attachLauncher({query, canvas, initialize, run, showFailure, practice, onClearInput}) {
  const epoch = Number(query.get('runtimeEpoch'));
  if (!Number.isSafeInteger(epoch) || epoch <= 0 || query.get('managedData') !== '1') {
    throw new Error('Invalid TH18 Launcher session');
  }
  const identity = {protocol, game, epoch};
  const send = fields => parent.postMessage({...fields, protocol, game, epoch}, location.origin);
  const emit = (event, fields) => send({event, ...fields});
  const fail = error => {
    showFailure(error);
    emit('error', {message: String(error.message ?? error)});
  };
  let runtime, live = false, music = null, launchSerial, options = {};
  const workbench = createNativeLocalReplay({
    core: () => runtime, module: () => runtime,
    physical(path) {
      const physical = savePath(path);
      if (!physical.startsWith(saveRoot + '/replay/')) throw new Error('Expected a TH18 replay');
      return physical;
    },
    stopLoop() { clearInput(); runtime._th18_take_replay_clock(); },
    pauseAudio: paused => runtime._th18_pause_replay_audio(Number(paused)),
    onState: playback => emit('runtime-info', {playback}),
    onError: fail,
  });
  let firstFrame = true, frames = 0, maxGap = 0, lastFrame = 0, periodStart = 0;
  let scriptOutput, scheduledUntil, minQueuedMs = Infinity;

  function presented() {
    if (!live) return;
    const now = performance.now();
    if (firstFrame) {
      firstFrame = false;
      periodStart = now;
      const gl = canvas.getContext('webgl2');
      const info = gl.getExtension('WEBGL_debug_renderer_info');
      emit('runtime-info', {
        renderer: gl.getParameter(info ? info.UNMASKED_RENDERER_WEBGL : gl.RENDERER),
        architecture: 'wasm32', version: '1.00a',
      });
      scriptOutput = runtime.SDL3?.audio_playback?.scriptProcessorNode;
      scriptOutput?.addEventListener('audioprocess', event => {
        scheduledUntil = event.playbackTime + event.outputBuffer.duration;
      });
      emit('first-frame', {launchSerial});
    } else {
      maxGap = Math.max(maxGap, now - lastFrame);
      frames++;
    }
    lastFrame = now;
    const queuedMs = scheduledUntil !== undefined && scriptOutput.context.state === 'running'
      ? Math.max(0, (scheduledUntil - scriptOutput.context.currentTime) * 1000) : undefined;
    if (queuedMs !== undefined) minQueuedMs = Math.min(minQueuedMs, queuedMs);
    const elapsed = now - periodStart;
    if (elapsed >= 1000) {
      emit('frame-health', {fps: frames * 1000 / elapsed, maxGapMs: maxGap});
      emit('audio-health', {
        ...(scriptOutput ? {backend: 'script'} : {}),
        ...(queuedMs !== undefined ? {queuedMs, minQueuedMs} : {}),
      });
      minQueuedMs = Infinity;
      periodStart = now;
      frames = maxGap = 0;
    }
  }

  function stopped(code) {
    live = false;
    workbench.close();
    clearInput();
    syncSaves().then(() => emit('exit', {code, status: code ? 'failure' : 'success'}), fail);
  }

  const injectedEvents = new WeakSet();
  const keyboard = createBrowserKeyboard({
    hostContext: {
      ...identity, origin: location.origin, ready: () => live && !document.hidden,
      capture: (event, down) => practice.handleKey(event.code, down, event.repeat) || practice.open,
    },
    send(code, down) {
      const event = new KeyboardEvent(down ? 'keydown' : 'keyup', {code, bubbles: true, cancelable: true});
      injectedEvents.add(event);
      canvas.dispatchEvent(event);
    },
  });
  for (const type of ['keydown', 'keyup']) {
    window.addEventListener(type, event => {
      if (injectedEvents.has(event) || !live || document.hidden) return;
      if (practice.handleKey(event.code, type === 'keydown', event.repeat)) {
        event.preventDefault();
        event.stopImmediatePropagation();
        return;
      }
      if (practice.open) return;
      if (keyboard.mapNative(event, type === 'keydown')) {
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, {capture: true});
  }
  function clearInput() {
    keyboard.clear();
    runtime?._th18_touch_cancel();
  }
  onClearInput(clearInput);
  const pointerTypes = {down: 0, move: 1, up: 2};
  function pointer(type, id, x, y) {
    const rect = canvas.getBoundingClientRect();
    runtime._th18_touch_pointer(type, id, (x - rect.left) / rect.width, (y - rect.top) / rect.height);
  }
  function liveCommand(m) {
    switch (m.command) {
      case 'keyboard':
        if (practice.handleKey(m.code, m.down) || practice.open) return true;
        keyboard.event(m, m.down, 'hosted');
        return true;
      case 'touch-controls': {
        practice.touchControls(m);
        const sensitivity = m.touchSensitivity;
        if (sensitivity != null) {
          if (!(Number.isFinite(sensitivity) && sensitivity >= 100 && sensitivity <= 300))
            throw new Error('TH18 touch sensitivity must be between 100 and 300');
          options.touchSensitivity = sensitivity;
        }
        runtime._th18_touch_controls(m.fireEnabled, m.focusEnabled, m.bombSerial, m.escapeSerial,
          m.joystickX, m.joystickY, options.touchSensitivity);
        return true;
      }
      case 'direct-touch':
        if (practice.open) return true;
        if (!Object.hasOwn(pointerTypes, m.type) || !Number.isSafeInteger(m.id)
          || !Number.isFinite(m.x) || !Number.isFinite(m.y)) throw new Error('Invalid TH18 touch coordinates');
        pointer(pointerTypes[m.type], m.id, m.x * innerWidth, m.y * innerHeight);
        return true;
      default:
        return false;
    }
  }

  async function install(resources = []) {
    for (const resource of resources) {
      const path = targetPath(resource.path);
      const url = new URL(resource.url, location.href);
      if (url.origin !== location.origin) throw new Error('Cross-origin TH18 resource: ' + path);
      const bytes = await download(url);
      runtime.FS.writeFile(path, bytes, {canOwn: true});
      if (path.startsWith('/bgm-ogg/')) runtime._th18_music_mounted();
      emit('transfer', {mode: path.startsWith('/bgm-ogg/') ? 'ogg' : 'runtime',
        path: resource.path, loaded: bytes.length, total: bytes.length});
    }
  }

  async function command(m) {
    const fs = runtime.FS;
    switch (m.command) {
      case 'keyboard-clear':
        keyboard.clear();
        return;
      case 'touch-cancel':
        runtime._th18_touch_cancel();
        return;
      case 'configure':
        if (live) throw new Error('TH18 already started');
        if (!['ogg', 'none'].includes(m.music)) throw new Error('Unsupported TH18 music mode: ' + m.music);
        if (m.runtimePack) throw new Error('TH18 translation packs are unavailable');
        await install(m.sharedResources);
        await install(m.runtimeResources);
        await install(m.resources);
        options = {...m.options, touchSensitivity: Math.max(100, Math.min(300, Number(m.options?.touchSensitivity) || 100))};
        runtime.eaglerOptions = options;
        await practice.configure(runtime, {...options, thpracEnabled: options.thpracEnabled && !options.replayViewer});
        runtime._th18_touch_config(!!options.touchEnabled,
          Math.max(0, ['touch', 'touch-unlimited', 'joystick', 'joystick-free'].indexOf(options.touchMovementMode)),
          options.touchSensitivity, options.touchFocusMode === 'two-finger',
          !!options.doubleTapBombEnabled, !!options.alwaysHitbox);
        canvas.style.touchAction = options.touchEnabled ? 'none' : '';
        music = m.music;
        return;
      case 'resources':
        await install(m.resources);
        return;
      case 'launch':
        if (music === null) throw new Error('Configure TH18 before launch');
        if (live) throw new Error('TH18 already started');
        launchSerial = m.launchSerial;
        live = true;
        run(['--music', music]);
        return;
      case 'playback':
        if (!live || !options.replayViewer) throw new Error('Open the TH18 replay workspace first');
        return workbench.command(m);
      case 'list': {
        const files = [];
        for (const prefix of ['', 'replay/', 'snapshot/']) {
          for (const name of fs.readdir(saveRoot + '/' + prefix)) {
            const path = prefix + name;
            if (!userFile.test(path)) continue;
            const stat = fs.stat(saveRoot + '/' + path);
            if (fs.isFile(stat.mode)) {
              const exported = prefix === 'replay/' ? motionReplayName(path, fs.readFile(saveRoot + '/' + path)) : path;
              files.push({path: exported, size: stat.size});
            }
          }
        }
        return {files};
      }
      case 'read':
        return {bytes: Array.from(fs.readFile(savePath(m.path)))};
      case 'write': {
        if (!Array.isArray(m.bytes) || !m.bytes.every(b => Number.isInteger(b) && b >= 0 && b <= 255)) {
          throw new Error('Invalid save bytes');
        }
        const path = savePath(m.path);
        const bytes = Uint8Array.from(m.bytes);
        if (path.endsWith('.rpy') && motionReplayName(path, bytes) === path && /\.rpyx$/i.test(m.path))
          throw new Error('TH18 touch replay has no motion track');
        fs.writeFile(path, bytes, {canOwn: true});
        await syncSaves();
        return;
      }
      case 'remove':
        fs.unlink(savePath(m.path));
        await syncSaves();
        return;
      case 'sync':
        await syncSaves();
        return;
      default:
        if (live && !document.hidden && liveCommand(m)) return;
        throw new Error('Unavailable TH18 command: ' + m.command);
    }
  }

  async function dispatch(m) {
    try {
      const result = await command(m);
      if (typeof m.request === 'string') send({request: m.request, ok: true, ...result});
    } catch (error) {
      if (typeof m.request === 'string') send({request: m.request, ok: false, error: String(error), errno: error.errno});
      else emit('error', {message: String(error)});
    }
  }
  try {
    runtime = await initialize({
      onAbort: fail, th18Presented: presented, th18Stopped: stopped,
      th18RequestMusic: name => emit('runtime-info', {th18OggRequest: '/bgm-ogg/' + name.replace(/\.wav$/, '.ogg')}),
    });
    const data = await window.parent.__eaglerPrepareManagedRuntimeDataV1({
      game, generation: query.get('gameGeneration'), epoch,
    });
    runtime.FS.createDataFile(null, '/game/th18.dat', new Uint8Array(data.buffer), true, false, true);
    // The hosted renderer uses RGB ClearType with 1200 contrast until configured.
    runtime.FS.writeFile('/game/fonts/gdi-settings.dat', new Uint8Array(new Uint32Array([1, 2, 1200, 1]).buffer));
    runtime.FS.mkdir('/bgm-ogg');
    window.__th18Runtime = {Module: runtime, status: gameState};
    window.__eaglerDirectInputBridge = createDirectInputBridge({
      ...identity, origin: location.origin, ready: () => live && !document.hidden, dispatch: liveCommand,
    });
    let queue = Promise.resolve();
    window.addEventListener('message', event => {
      const m = event.data;
      if (event.source !== parent || event.origin !== location.origin || m?.protocol !== protocol
        || m.game !== game || m.epoch !== epoch || typeof m.command !== 'string') return;
      if (m.command === 'keyboard' || m.command === 'keyboard-clear'
        || m.command === 'touch-controls' || m.command === 'touch-cancel') void dispatch(m);
      else queue = queue.then(() => dispatch(m));
    });
    window.addEventListener('blur', clearInput);
    for (const type of ['down', 'move', 'up', 'cancel']) {
      document.addEventListener('pointer' + type, event => {
        if (event.pointerType !== 'touch' || !live || !options.touchEnabled
          || practice.open || event.target.closest('[data-practice-ui]')) return;
        event.preventDefault();
        if (type === 'cancel') runtime._th18_touch_cancel();
        else {
          if (type === 'down') event.target.setPointerCapture(event.pointerId);
          pointer(pointerTypes[type], event.pointerId, event.clientX, event.clientY);
        }
      }, {capture: true, passive: false});
    }
    document.addEventListener('visibilitychange', () => {
      clearInput();
      if (document.hidden) void syncSaves().catch(fail);
      lastFrame = periodStart = performance.now();
      maxGap = frames = 0;
      scheduledUntil = undefined;
      minQueuedMs = Infinity;
    });
    emit('ready', {saveRoot});
  } catch (error) {
    fail(error);
  }
}

function motionReplayName(path, bytes) {
  const footer = bytes.length - 24;
  if (footer < 0 || new TextDecoder().decode(bytes.subarray(footer, footer + 8)) !== 'THMOTION') return path;
  const view = new DataView(bytes.buffer, bytes.byteOffset);
  const word = offset => view.getUint32(offset, true);
  const length = word(footer + 16);
  if (word(footer + 8) !== 18 || word(footer + 12) !== 2 || length < 80 || length > footer) {
    throw new Error('Invalid TH18 motion trailer');
  }
  const start = footer - length;
  let entries = 0;
  for (let stage = 0; stage < 20; stage++) entries += word(start + 4 * stage);
  if (length !== 80 + 12 * entries) throw new Error('Invalid TH18 motion table length');
  // THMOTION v2 carries this payload checksum inside the replay itself.
  let sum = 2166136261;
  for (const byte of bytes.subarray(start, footer)) sum = Math.imul(sum ^ byte, 16777619);
  if ((sum >>> 0) !== word(footer + 20)) throw new Error('Damaged TH18 motion track');
  return path + 'x';
}
