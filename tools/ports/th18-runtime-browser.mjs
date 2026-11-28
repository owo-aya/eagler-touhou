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

export async function enterStage(frame, key) {
  for (const id of [1, 5, 6]) {
    await menu(frame, id);
    await key('KeyZ', 'z', 90);
  }
  await frame.waitForFunction(() => {
    const current = window.__th18Runtime.status();
    return current.stage === 1 && current.playerState === 1 && current.world > 100;
  });
  const before = await state(frame);
  await key('ArrowRight', 'ArrowRight', 39, 200);
  await key('KeyZ', 'z', 90, 350);
  const after = await state(frame);
  assert.ok(after.world > before.world && after.x > before.x && after.shots > 0,
    'TH18 native movement, shots and stage clock must respond in Stage 1');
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
