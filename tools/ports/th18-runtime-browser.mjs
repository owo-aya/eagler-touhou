import assert from 'node:assert/strict';

const state = frame => frame.evaluate(() => window.__th18Runtime.status());
const menu = (frame, id) => frame.waitForFunction(id => {
  const current = window.__th18Runtime.status();
  return current?.menu === id && current.sub === 2;
}, id);

async function waitMenuAnimation(frame, frames) {
  const start = (await state(frame)).frame;
  await frame.waitForFunction(deadline => window.__th18Runtime.status()?.frame >= deadline, start + frames);
}

async function startStage(frame, key) {
  for (const id of [1, 5, 6]) {
    await menu(frame, id);
    await key('KeyZ', 'z', 90);
  }
  await frame.waitForFunction(() => {
    const current = window.__th18Runtime.status();
    return current.stage === 1 && current.playerState === 1 && current.world > 100;
  });
}

export async function enterStage(frame, key) {
  await startStage(frame, key);
  const before = await state(frame);
  await key('ArrowRight', 'ArrowRight', 39, 200);
  await key('KeyZ', 'z', 90, 350);
  const after = await state(frame);
  assert.ok(after.world > before.world && after.x > before.x && after.shots > 0,
    'TH18 native movement, shots and stage clock must respond in Stage 1');
}

async function saveStageReplay(page, frame, key, slot, extension) {
  const path = 'replay/th18_' + String(slot).padStart(2, '0') + extension;
  await key('Escape', 'Escape', 27);
  await frame.waitForFunction(() => window.__th18Runtime.status()?.paused);
  await waitMenuAnimation(frame, 15);
  await key('ArrowDown', 'ArrowDown', 40);
  await key('ArrowDown', 'ArrowDown', 40);
  await key('KeyZ', 'z', 90);
  await waitMenuAnimation(frame, 31);
  await key('ArrowUp', 'ArrowUp', 38);
  await key('KeyZ', 'z', 90);
  await waitMenuAnimation(frame, 42);
  for (let i = 1; i < slot; i++) await key('ArrowDown', 'ArrowDown', 40);
  await key('KeyZ', 'z', 90);
  await waitMenuAnimation(frame, 11);
  // Entering eight name characters moves the native cursor to End. Later
  // saves start on End as soon as a previous name exists.
  let saved = false;
  for (let i = 0; i <= 8 && !saved; i++) {
    await key('KeyZ', 'z', 90);
    const {files} = await page.evaluate(() => rpc('list'));
    saved = files.some(file => file.path === path);
  }
  assert.ok(saved, 'TH18 did not export the selected Replay slot as ' + path);
  await key('Escape', 'Escape', 27);
  await menu(frame, 1);
  return path;
}

export async function touchReplay(page, frame, key) {
  await startStage(frame, key);
  await key('ArrowLeft', 'ArrowLeft', 37);
  const retail = await saveStageReplay(page, frame, key, 1, '.rpy');
  await startStage(frame, key);
  const before = await state(frame);
  // A diagonal 39.5 / -18.75 game-pixel drag falls between TH18's
  // keyboard directions. Host coordinates are fractions of the iframe.
  const points = await frame.evaluate(() => {
    const rect = document.querySelector('canvas').getBoundingClientRect();
    return [[0, 0], [39.5, -18.75]].map(([dx, dy]) => ({
      x: (rect.left + rect.width * (.5 + dx / 640)) / innerWidth,
      y: (rect.top + rect.height * (.5 + dy / 480)) / innerHeight,
    }));
  });
  const pointer = (type, point) => page.evaluate(event => rpc('direct-touch', event), {type, id: 4, ...point});
  await pointer('down', points[0]);
  await pointer('move', points[1]);
  await waitMenuAnimation(frame, 30);
  const recorded = await state(frame);
  assert.ok(Math.abs(recorded.x - before.x - 39.5) <= 1 / 128);
  assert.ok(Math.abs(recorded.y - before.y + 18.75) <= 1 / 128);
  await pointer('up', points[1]);
  const fire = fireEnabled => page.evaluate(fireEnabled => rpc('touch-controls', {
    fireEnabled, focusEnabled: false, bombSerial: 0, escapeSerial: 0,
    joystickX: 0, joystickY: 0, touchSensitivity: 100,
  }), fireEnabled);
  await fire(true);
  await key('KeyZ', 'z', 90);
  assert.equal((await state(frame)).held & 1, 1, 'Touch fire must remain held after releasing the keyboard');
  await fire(false);
  await frame.waitForFunction(() => !(window.__th18Runtime.status().held & 1));
  await waitMenuAnimation(frame, 60);
  const extended = await saveStageReplay(page, frame, key, 2, '.rpyx');
  const {bytes} = await page.evaluate(path => rpc('read', {path}), extended);
  await page.evaluate(path => rpc('remove', {path}), extended);
  await page.evaluate(fields => rpc('write', fields), {path: extended, bytes});
  // Replay is four entries from the top. Escape first selects Quit, so five
  // Up edges land on Replay regardless of whether Extra has been unlocked.
  await key('Escape', 'Escape', 27);
  for (let i = 0; i < 5; i++) await key('ArrowUp', 'ArrowUp', 38);
  await key('KeyZ', 'z', 90);
  await frame.waitForFunction(() => window.__th18Runtime.status()?.menu === 12);
  await waitMenuAnimation(frame, 12);
  await key('ArrowDown', 'ArrowDown', 40);
  await key('KeyZ', 'z', 90);
  await key('KeyZ', 'z', 90);
  await frame.waitForFunction(recorded => {
    const current = window.__th18Runtime.status();
    return current?.stage === 1 && current.world >= recorded.world &&
      current.x === recorded.x && current.y === recorded.y;
  }, recorded);
  return {retail, extended, before, recorded, played: await state(frame)};
}

export async function workbenchPlayback(page, frame, {retail, extended, recorded}) {
  const playback = (action, fields = {}) => page.evaluate(fields => rpc('playback', fields), {action, ...fields});
  const descriptions = {};
  for (const path of [retail, extended]) {
    const {description} = await playback('inspect', {path});
    assert.equal(description.stages[0].id, 1);
    assert.ok(description.stages[0].frames > 100);
    descriptions[path] = description;
    await playback('open', {path, stage: 1});
    await frame.waitForFunction(() => window.__th18Runtime.status()?.world >= 45);
  }
  await playback('pause');
  await playback('seek', {value: recorded.world});
  await frame.waitForFunction(recorded => {
    const s = window.__th18Runtime.status();
    return s.world === recorded.world && s.x === recorded.x && s.y === recorded.y;
  }, recorded);
  await playback('seek', {value: 20});
  await frame.waitForFunction(() => window.__th18Runtime.status()?.world === 20);
  await playback('rate', {value: 2});
  await playback('play');
  await frame.waitForFunction(() => window.__th18Runtime.status()?.world > 25);
  return {descriptions, replayed: await state(frame)};
}

export async function confirmRestart(frame, key, paused) {
  assert.ok(paused.state?.paused && paused.state.stage === 1, 'TH18 must enter the pause menu');
  // R opens the native confirmation with No selected. Up chooses Yes.
  await key('ArrowUp', 'ArrowUp', 38);
  await key('KeyZ', 'z', 90);
  await frame.waitForFunction(previous => {
    const current = window.__th18Runtime.status();
    return current?.stage === 1 && current.playerState === 1 && !current.paused
      && current.x === 0 && current.world < previous;
  }, paused.state.world);
  return state(frame);
}

export async function leaveGame(page, frame, key) {
  await frame.waitForFunction(() => window.__th18Runtime.status()?.world >= 60);
  await key('Escape', 'Escape', 27);
  await frame.waitForFunction(() => window.__th18Runtime.status()?.paused);
  await waitMenuAnimation(frame, 15);
  await key('ArrowDown', 'ArrowDown', 40);
  await key('KeyZ', 'z', 90);
  await waitMenuAnimation(frame, 31);
  await key('ArrowUp', 'ArrowUp', 38);
  await key('KeyZ', 'z', 90);
  await menu(frame, 1);
  await key('Escape', 'Escape', 27);
  await key('Escape', 'Escape', 27);
  await page.waitForFunction(() => events.some(event => event.event === 'exit'));
  const exit = await page.evaluate(() => events.find(event => event.event === 'exit'));
  assert.equal(exit.code, 0);
  return exit;
}
