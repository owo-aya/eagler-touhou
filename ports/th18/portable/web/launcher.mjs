import {download, gameState, saveRoot, syncSaves} from './game.mjs';
import {createBrowserKeyboard} from './directory-keyboard.mjs';
import {createDirectInputBridge} from './direct-input-bridge.mjs';

const protocol = 'eagler-touhou/1';
const game = 'th18';
const userFile = /^(?:scoreth18(?:bak)?\.dat|th18\.cfg|replay\/th18_(?:\d{2}|ud[^./\\]{0,4})\.rpy)$/iu;

function savePath(name) {
  if (typeof name !== 'string') throw new Error('Missing save path');
  const relative = name.startsWith(saveRoot + '/') ? name.slice(saveRoot.length + 1) : name;
  if (!userFile.test(relative)) throw new Error('Invalid TH18 save path: ' + name);
  // Keep case in user replay names on the case-sensitive Wasm filesystem.
  return saveRoot + '/' + relative;
}

function targetPath(path) {
  if (path === '/msgothic.ttc') return '/game/fonts/msgothic.ttc';
  if (/^\/(?:game\/)?fonts\/(?:msgothic\.ttc|msmincho\.ttc|meiryo\.ttc|gdi-settings\.dat)$/.test(path)) {
    return '/game/fonts/' + path.split('/').pop();
  }
  if (/^\/bgm-ogg\/(?:th18_\d{2}|th128_08)\.ogg$/.test(path)) return path;
  throw new Error('Unknown TH18 resource: ' + path);
}

export async function attachLauncher({query, canvas, initialize, run, showFailure}) {
  const epoch = Number(query.get('runtimeEpoch'));
  if (!Number.isSafeInteger(epoch) || epoch <= 0 || query.get('managedData') !== '1') {
    throw new Error('Invalid TH18 Launcher session');
  }
  const identity = {protocol, game, epoch};
  const send = fields => parent.postMessage({...identity, ...fields}, location.origin);
  const emit = (event, fields) => send({event, ...fields});
  const fail = error => {
    showFailure(error);
    emit('error', {message: String(error.message ?? error)});
  };
  let runtime, live = false, music = null, launchSerial, options = {};
  let firstFrame = true, frames = 0, maxGap = 0, lastFrame = 0, periodStart = 0;
  let heldTouch = 0, tap = 0, lastBomb = 0, lastEscape = 0;

  function presented() {
    if (!live) return;
    const now = performance.now();
    if (firstFrame) {
      firstFrame = false;
      periodStart = now;
      emit('first-frame', {launchSerial});
    } else {
      maxGap = Math.max(maxGap, now - lastFrame);
      frames++;
    }
    lastFrame = now;
    const elapsed = now - periodStart;
    if (elapsed >= 1000) {
      emit('frame-health', {fps: frames * 1000 / elapsed, maxGapMs: maxGap});
      const queuedMs = runtime._th18_audio_queued_ms();
      emit('audio-health', {backend: 'SDL3', ...(queuedMs >= 0 ? {queuedMs} : {})});
      periodStart = now;
      frames = maxGap = 0;
    }
  }

  function stopped(code) {
    live = false;
    clearInput();
    syncSaves().then(() => emit('exit', {code, status: code ? 'failure' : 'success'}), fail);
  }

  const injectedEvents = new WeakSet();
  const keyboard = createBrowserKeyboard({
    hostContext: {...identity, origin: location.origin, ready: () => live && !document.hidden},
    send(code, down) {
      const event = new KeyboardEvent(down ? 'keydown' : 'keyup', {code, bubbles: true, cancelable: true});
      injectedEvents.add(event);
      canvas.dispatchEvent(event);
    },
  });
  for (const type of ['keydown', 'keyup']) {
    window.addEventListener(type, event => {
      if (injectedEvents.has(event) || !live || document.hidden) return;
      if (keyboard.mapNative(event, type === 'keydown')) {
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, {capture: true});
  }
  function clearInput() {
    keyboard.clear();
    heldTouch = tap = 0;
  }
  function liveCommand(m) {
    switch (m.command) {
      case 'keyboard':
        keyboard.event(m, m.down, 'hosted');
        return true;
      case 'keyboard-clear':
        keyboard.clear();
        return true;
      case 'touch-controls': {
        if (options.touchEnabled) {
          heldTouch = (m.fireEnabled ? 1 : 0) | (m.focusEnabled ? 8 : 0)
            | (m.joystickX < 0 ? 64 : m.joystickX > 0 ? 128 : 0)
            | (m.joystickY < 0 ? 16 : m.joystickY > 0 ? 32 : 0);
          if (m.bombSerial !== lastBomb) tap |= 2;
          if (m.escapeSerial !== lastEscape) tap |= 256;
        }
        lastBomb = m.bombSerial;
        lastEscape = m.escapeSerial;
        return true;
      }
      case 'touch-cancel':
        heldTouch = tap = 0;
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
      emit('transfer', {mode: path.startsWith('/bgm-ogg/') ? 'ogg' : 'runtime',
        path: resource.path, loaded: bytes.length, total: bytes.length});
    }
  }

  async function command(m) {
    const fs = runtime.FS;
    switch (m.command) {
      case 'configure':
        if (live) throw new Error('TH18 already started');
        if (!['ogg', 'none'].includes(m.music)) throw new Error('Unsupported TH18 music mode: ' + m.music);
        if (m.runtimePack) throw new Error('TH18 translation packs are unavailable');
        await install(m.sharedResources);
        await install(m.runtimeResources);
        await install(m.resources);
        options = m.options ?? {};
        runtime.eaglerOptions = options;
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
        emit('runtime-info', {renderer: 'SDL3 / WebGL2', architecture: 'wasm32', version: '1.00a'});
        run(['--music', music]);
        return;
      case 'list': {
        const files = [];
        for (const prefix of ['', 'replay/']) {
          for (const name of fs.readdir(saveRoot + '/' + prefix)) {
            const path = prefix + name;
            if (!userFile.test(path)) continue;
            const stat = fs.stat(saveRoot + '/' + path);
            if (fs.isFile(stat.mode)) files.push({path, size: stat.size});
          }
        }
        return {files};
      }
      case 'read':
        return {bytes: Array.from(fs.readFile(savePath(m.path)))};
      case 'write':
        if (!Array.isArray(m.bytes) || !m.bytes.every(b => Number.isInteger(b) && b >= 0 && b <= 255)) {
          throw new Error('Invalid save bytes');
        }
        fs.writeFile(savePath(m.path), Uint8Array.from(m.bytes), {canOwn: true});
        await syncSaves();
        return;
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
      th18TouchBits: () => {
        const bits = heldTouch | tap;
        tap = 0;
        return bits;
      },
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
    document.addEventListener('visibilitychange', () => {
      clearInput();
      if (document.hidden) void syncSaves().catch(fail);
      lastFrame = periodStart = performance.now();
      maxGap = frames = 0;
    });
    emit('ready', {saveRoot});
  } catch (error) {
    fail(error);
  }
}
