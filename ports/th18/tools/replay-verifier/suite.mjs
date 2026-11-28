import {spawnSync} from 'node:child_process';
import {readFile} from 'node:fs/promises';
import {resolve} from 'node:path';
import {fileURLToPath} from 'node:url';
import {parseArgs} from 'node:util';
import {commonTool, defaultCommon} from './adapter.mjs';

const names = ['common', 'golden', 'output', 'work', 'compare', 'candidate', 'original', 'game-dir', 'profile', 'input', 'demos', 'daily'];
const {values: args, positionals: [mode]} = parseArgs({allowPositionals: true,
  options: Object.fromEntries(names.map(k => [k, {type: 'string'}]))});
const common = args.common ?? defaultCommon;
const corpus = JSON.parse(await readFile(new URL('./corpus.json', import.meta.url)));
const {acceptFileSuite} = await commonTool(common, 'file-suite.mjs');
const {verifyGoldenFiles, assetPath} = await commonTool(common, 'golden-files.mjs');
if (!args.output) throw Error('Choose an external capture folder with --output');
if (mode === 'accept-original') {
  if (!args.golden) throw Error('Choose a new immutable reference directory with --golden');
  await acceptFileSuite({corpus, captureRoot: resolve(args.output), goldenRoot: resolve(args.golden)});
} else {
  const paired = mode === 'capture-original';
  if (!paired && !Object.hasOwn(corpus.suites, mode)) throw Error('Select quick, daily, capture-original or accept-original');
  const required = ['compare','candidate','work', ...(paired ? ['original','demos','daily'] : ['golden','game-dir', mode === 'quick' ? 'demos' : 'daily'])];
  for (const key of required) if (!args[key]) throw Error('Missing --' + key);
  const golden = paired ? null : await verifyGoldenFiles(resolve(args.golden), {game: corpus.game, suites: corpus.suites});
  const ids = paired ? [...corpus.suites.quick, ...corpus.suites.daily] : corpus.suites[mode];
  const input = args.input ?? fileURLToPath(new URL('../../portable/compare18-reimul.input', import.meta.url));
  for (const id of ids) {
    const fixture = corpus.cases.find(c => c.id === id);
    const replay = resolve(fixture.kind === 'demo' ? args.demos : args.daily, fixture.source);
    const flags = ['--case', id, '--common', common, '--compare', args.compare, '--candidate', args.candidate,
      '--input', input, '--work', args.work, '--output', args.output, '--replay', replay,
      '--limit', fixture.kind === 'demo' ? '18000' : '130000'];
    if (args.profile) flags.push('--profile', args.profile);
    if (paired) flags.push('--original', args.original);
    else flags.push('--game-dir', args['game-dir'], '--expected', assetPath(args.golden, golden.assets[id]));
    const run = spawnSync(process.execPath, [fileURLToPath(new URL('./capture.mjs', import.meta.url)), ...flags],
      {stdio: 'inherit', windowsHide: true});
    if (run.error) throw run.error;
    if (run.status !== 0) { process.exitCode = run.status ?? 2; break; }
  }
}
