const canvas = document.querySelector('#canvas');
const launch = document.querySelector('#launch');
const start = document.querySelector('#start');
const status = document.querySelector('#status');
let runtime;

export function gameState() {
  return runtime ? JSON.parse(runtime.UTF8ToString(runtime._th18_host_state())) : null;
}

async function load(path) {
  const response = await fetch(path);
  if (!response.ok) throw new Error(`${path}（HTTP ${response.status}）`);
  return response;
}

async function prepareGame(fs) {
  const files = await (await load('/game-files.json')).json();
  fs.mkdir('/game');
  fs.mkdir('/game/fonts');
  fs.mkdir('/user');
  for (const name of files) {
    const response = await load(`/game/${name}`);
    const data = new Uint8Array(await response.arrayBuffer());
    // MEMFS takes ownership of the download buffer, including the music archive.
    fs.createDataFile(null, `/game/${name}`, data, true, false, true);
  }
}

function showFailure(error) {
  console.error(error);
  canvas.hidden = true;
  launch.hidden = false;
  status.textContent = `游戏启动失败。${error.message ?? error}`;
}

start.addEventListener('click', async () => {
  start.hidden = true;
  status.textContent = '正在加载游戏…';
  try {
    const {default: createTH18} = await import('/runtime/th18.mjs');
    const game = await createTH18({
      canvas,
      noInitialRun: true,
      locateFile: name => `/runtime/${name}`,
      onAbort: showFailure,
    });
    status.textContent = '正在读取本地游戏资源…';
    await prepareGame(game.FS);
    canvas.hidden = false;
    launch.hidden = true;
    canvas.focus();
    game.callMain(['--game-dir', '/game', '--user-dir', '/user']);
    runtime = game;
  } catch (error) {
    showFailure(error);
  }
}, {once: true});
