import {spawn} from 'node:child_process';
import {copyFile, mkdir, mkdtemp, readFile} from 'node:fs/promises';
import {dirname, join, resolve} from 'node:path';
import {createInterface} from 'node:readline';
import {parseArgs} from 'node:util';
import {commonTool, createAdapter, defaultCommon, replayFrame, traceName} from './adapter.mjs';

const names = ['compare', 'original', 'candidate', 'replay', 'input', 'work', 'output', 'profile', 'common', 'limit', 'case', 'expected', 'game-dir'];
const {values: args} = parseArgs({options: Object.fromEntries(names.map(key => [key, {type: 'string'}]))});
for (const key of ['compare', 'candidate', 'replay', 'input', 'work', 'output'])
  if (!args[key]) throw Error('Missing --' + key);
if (!!args.original === !!args.expected) throw Error('Select --expected for a fixed reference, or --original to capture both games');
if (args.expected && !args['game-dir']) throw Error('Candidate capture needs --game-dir');
const common = args.common ?? defaultCommon;
const [{openFileCapture}, {readTraceFile}, {compareTraces}, {formatResult, exitCodeForResult}] = await Promise.all([
  commonTool(common, 'capture-file.mjs'), commonTool(common, 'golden-files.mjs'),
  commonTool(common, 'compare.mjs'), commonTool(common, 'report.mjs'),
]);
const gameDirectory = args['game-dir'] ?? dirname(args.original);
const identity = {game: 'th18', profile: 'jp-1.00a/60hz/frame-end',
  stateSchema: 'th18/compare-fields/v1', traceCodec: 'jsonl/v1', digestAlgorithm: 'sha256-truncated-128/canonical-json-v1'};
const adapter = await createAdapter(common);
const replay = adapter.inspectReplay(await readFile(args.replay));
const corpus = JSON.parse(await readFile(new URL('./corpus.json', import.meta.url)));
const fixture = corpus.cases.find(entry => entry.id === args.case);
const outputDirectory = resolve(args.output);
await mkdir(args.work, {recursive: true});
const work = await mkdtemp(join(resolve(args.work), 'run-'));
const sides = {};
for (const side of args.expected ? ['candidate'] : ['original', 'candidate']) {
  const user = join(work, side);
  await mkdir(join(user, 'replay'), {recursive: true});
  if (args.profile) {
    for (const file of ['th18.cfg', 'scoreth18.dat', 'scoreth18bak.dat']) {
      try { await copyFile(join(args.profile, file), join(user, file)); }
      catch (error) { if (error.code !== 'ENOENT') throw error; }
    }
  }
  await copyFile(args.replay, join(user, 'replay', 'th18_01.rpy'));
  const outputPath = join(outputDirectory, traceName(side, args.case));
  if (args.expected && resolve(args.expected) === outputPath) throw Error('Output would replace the reference');
  const capture = await openFileCapture(outputPath, {
    identity, provider: side === 'original' ? 'retail-win32/th18-compare18' : 'candidate/th18-compare18',
    categories: ['rng', 'player', 'economy', 'cards', 'playerShots'],
    replayFile: args.replay, resourceFile: join(gameDirectory, 'th18.dat'), retailExecutable: args.original,
    referenceTrace: args.expected, candidateExecutable: side === 'candidate' ? args.candidate : undefined,
    provenance: {replayVersion: replay.version},
  });
  sides[side] = {user, capture, sawMenu: false, ended: false, stage: 0, lastStage: 0, lastFrame: 0, stages: [], gap: null};
}
const providerArgs = args.expected ? ['--candidate-trace-only', '--game-dir', resolve(gameDirectory)] :
  ['--original', resolve(args.original), '--original-user-dir', sides.original.user, '--export-replay-frames'];
const child = spawn(resolve(args.compare), [...providerArgs, '--candidate', resolve(args.candidate), '--candidate-user-dir', sides.candidate.user,
  '--compare-load', resolve(args.input), '--batch', '--fast', '--offscreen', '--display-60hz', '--observe',
  ...(args.limit ? ['--limit', args.limit] : [])],
{stdio: ['ignore', 'pipe', 'inherit'], windowsHide: true});
const done = new Promise((accept, reject) => {
  child.once('error', reject); child.once('close', accept);
});
done.catch(() => {}); // Spawn failures can arrive before the stdout iterator completes.
let fieldNames;
for await (const line of createInterface({input: child.stdout, crlfDelay: Infinity})) {
  if (line.startsWith('TRACE18-FIELDS ')) { fieldNames = line.slice(15).split(' '); continue; }
  if (line.startsWith('TRACE18-STAGE ')) {
    const [, side, stage] = line.split(' ');
    sides[side].stage = Number(stage);
    continue;
  }
  if (!line.startsWith('TRACE18 ')) {
    if (/^(START|ALIGNED|FIRST|LIMIT|FAST|BORDER_TOTALS|BORDER_CHOICES)/.test(line)) console.log(line);
    continue;
  }
  const words = line.split(' ');
  const state = sides[words[1]], tick = Number(words[2]), end = Number(words[3]);
  const f = Object.fromEntries(fieldNames.map((name, i) => [name, Number(words[4 + i])]));
  if (f['title.state'] === 12) state.sawMenu = true;
  if (!state.sawMenu || !state.stage || f['app.state'] !== 7 || state.ended) continue;
  const stage = state.stage, frame = f['replay.frame'];
  if (frame > 0 && frame !== 0xffffffff && (stage !== state.lastStage || frame !== state.lastFrame)) {
    const expected = stage === state.lastStage ? state.lastFrame + 1 : 1;
    if (frame !== expected && !state.gap) state.gap = {stage, expected, frame};
    if (stage !== state.lastStage) state.stages.push(stage);
    const index = 4 + fieldNames.length;
    state.capture.tick(replayFrame(stage, f, tick, Number(words[index]), words[index + 1], words[index + 2]));
    state.lastStage = stage;
    state.lastFrame = frame;
    if (frame === 1) console.log(words[1], 'stage=' + stage, 'replay-frame=' + frame);
  }
  if (end) state.ended = true;
}
const code = await done;
for (const state of Object.values(sides)) {
  const routeMatches = !fixture?.stages || String(state.stages) === String(fixture.stages);
  const complete = state.ended && !state.gap && routeMatches;
  state.capture.finish({complete, reason: complete ? 'replay-end-menu' : state.gap ? 'replay-frame-gap'
    : !routeMatches ? 'incomplete-route' : 'capture-ended-before-replay',
    evidence: {stages: state.stages, stage: state.lastStage, replayFrame: state.lastFrame, ...(state.gap ? {gap: state.gap} : {})}});
}
const spec = {outputDirectory, caseId: args.case};
const expected = args.expected ? readTraceFile(resolve(args.expected)) : (await adapter.openOriginal(spec)).records;
const candidate = await adapter.openCandidate(spec);
const result = await compareTraces(expected, candidate.records);
console.log(formatResult(result));
if (code === 1 && result.status === 'PASS')
  console.error('The paired controller reported a difference outside the exported replay states. See FIRST_DIFF above.');
process.exitCode = code ?? 2;
if (process.exitCode === 0) process.exitCode = exitCodeForResult(result);
