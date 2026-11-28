import {resolve} from 'node:path';
import {fileURLToPath, pathToFileURL} from 'node:url';

export const defaultCommon = process.env.EAGLER_COMMON_ROOT ?? fileURLToPath(new URL('../../../../common/', import.meta.url));
export function commonTool(root, name) {
  return import(pathToFileURL(resolve(root, 'testkit/replay-verifier', name)));
}

export function inspectReplay(bytes) {
  // ReplayFileHeader in src/replay/replay.h. The retail program owns decoding
  // the selected file and stage when the paired provider enters Replay.
  const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  return {game: 'th18', version: view.getUint16(4, true), compressedBytes: view.getUint32(28, true),
    decodedBytes: view.getUint32(32, true)};
}

export async function createAdapter(common = defaultCommon) {
  const {readTraceJsonLines} = await commonTool(common, 'trace-jsonl.mjs');
  const open = async (side, {outputDirectory, caseId}, {signal} = {}) => {
    signal?.throwIfAborted();
    const records = readTraceJsonLines(resolve(outputDirectory, traceName(side, caseId)));
    const close = () => records.return();
    return {records, cancel: close, close};
  };
  return {
    describe: () => ({game: 'th18', adapterApiVersion: 1, adapterVersion: 'th18-frame-end/v1',
      features: {original: true, candidate: true}}),
    inspectReplay, openOriginal: (...args) => open('original', ...args), openCandidate: (...args) => open('candidate', ...args),
  };
}

export function traceName(side, caseId) {
  if (caseId !== undefined && !/^[a-z0-9][a-z0-9-]*$/.test(caseId)) throw Error('Invalid replay case name');
  return (caseId ? caseId + '.' : '') + side + '.jsonl';
}

export function replayFrame(stage, fields, simulationTick, shotCount, cards, shots) {
  const f = fields, frame = f['replay.frame'];
  return {
    stage, replaySampleIndex: frame - 1,
    clocks: {simulationTick, replayFrame: frame},
    appliedInput: {held: f['battle.held'], pressed: f['battle.pressed']},
    scalars: {...fields, 'player_shots.count': shotCount},
    categories: {
      rng: [f['rng.state'], f['rng.counter'], f['visual_rng.state'], f['visual_rng.counter']],
      player: [f['player.present'], f['player.state'], f['player.x_bits'], f['player.y_bits']],
      economy: [f['status.score_div10'], f['status.money'], f['status.power'], f['status.lives'],
        f['status.life_pieces'], f['status.bombs'], f['status.bomb_pieces'], f['status.graze'], f['status.graze_total']],
      cards, playerShots: shots,
    },
  };
}
