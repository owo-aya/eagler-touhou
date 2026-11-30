import {createPracticePanel} from './practice.mjs';

const canvas = document.querySelector('#canvas');
const launchPanel = document.querySelector('#launch');
const start = document.querySelector('#start');
const status = document.querySelector('#status');
const query = new URLSearchParams(location.search);
const hosted = window.parent !== window && query.has('runtimeEpoch');
export const saveRoot = '/savesth18';
let runtime, started = false;
let pendingSync = Promise.resolve();
let resetPracticeInput = () => runtime._th18_touch_cancel();
const practice = createPracticePanel({canvas, state: gameState, clearInput: () => resetPracticeInput()});

export function gameState() {
  return started ? JSON.parse(runtime.UTF8ToString(runtime._th18_host_state())) : null;
}

export async function download(path) {
  const response = await fetch(path);
  if (!response.ok) throw new Error(`${path}（HTTP ${response.status}）`);
  return new Uint8Array(await response.arrayBuffer());
}

export function syncSaves(populate = false) {
  const flush = () => new Promise((resolve, reject) => {
    runtime.FS.syncfs(populate, error => error ? reject(error) : resolve());
  });
  const operation = pendingSync.then(flush);
  pendingSync = operation.catch(() => {});
  return operation;
}

async function initialize(callbacks = {}) {
  const {default: createTH18} = await import('./runtime/th18.mjs');
  runtime = await createTH18({
    canvas,
    noInitialRun: true,
    locateFile: name => new URL(`./runtime/${name}`, import.meta.url).href,
    onAbort: showFailure,
    ...callbacks,
    th18Presented() {
      practice.presented();
      callbacks.th18Presented?.();
    },
    th18Stopped(code) {
      started = false;
      practice.stopped();
      callbacks.th18Stopped?.(code);
    },
  });
  const fs = runtime.FS;
  fs.mkdirTree('/game/fonts');
  fs.mkdir(saveRoot);
  fs.mount(runtime.IDBFS, {autoPersist: true}, saveRoot);
  await syncSaves(true);
  fs.mkdirTree(saveRoot + '/replay');
  fs.mkdirTree(saveRoot + '/snapshot');
  return runtime;
}

function run(args = []) {
  canvas.hidden = false;
  launchPanel.hidden = true;
  canvas.focus({preventScroll: true});
  started = true;
  runtime.callMain(['--game-dir', '/game', '--user-dir', saveRoot, ...args]);
}

function showFailure(error) {
  started = false;
  console.error(error);
  canvas.hidden = true;
  launchPanel.hidden = false;
  status.textContent = `游戏启动失败。${error.message ?? error}`;
}

if (hosted) {
  document.documentElement.classList.add('hosted');
  start.hidden = true;
  import('./launcher.mjs').then(({attachLauncher}) =>
    attachLauncher({query, canvas, initialize, run, showFailure, practice,
      onClearInput: handler => { resetPracticeInput = handler; }})).catch(showFailure);
} else {
  for (const type of ['keydown', 'keyup']) {
    window.addEventListener(type, event => {
      if (practice.handleKey(event.code, type === 'keydown', event.repeat)) {
        event.preventDefault();
        event.stopImmediatePropagation();
      }
    }, {capture: true});
  }
  start.addEventListener('click', async () => {
    start.hidden = true;
    status.textContent = '正在加载游戏…';
    try {
      const game = await initialize();
      const match = /^(zh|ja)\b/i.exec(navigator.language);
      await practice.configure(game, {thpracEnabled: query.get('thprac') === '1',
        thpracLocale: query.get('thpracLocale') || (match?.[1] === 'zh' ? 'zh-CN' : match?.[1] === 'ja' ? 'ja-JP' : 'en-US')});
      status.textContent = '正在读取本地游戏资源…';
      const music = query.get('music');
      const selectedMusic = music === 'ogg' || music === 'none';
      const list = await fetch('./game-files.json' + (selectedMusic ? '?music=' + music : ''));
      if (!list.ok) throw new Error(`game-files.json（HTTP ${list.status}）`);
      if (music === 'ogg') game.FS.mkdir('/bgm-ogg');
      const args = selectedMusic ? ['--music', music] : [];
      for (const name of await list.json()) {
        if (name === 'thbgm.dat') {
          args.push('--bgm-archive-url', new URL('./game/thbgm.dat', location.href).href);
          continue;
        }
        const data = await download(`./game/${name}`);
        const path = name.startsWith('bgm-ogg/') ? '/' + name : '/game/' + name;
        game.FS.createDataFile(null, path, data, true, false, true);
      }
      run(args);
    } catch (error) {
      showFailure(error);
    }
  }, {once: true});
}
