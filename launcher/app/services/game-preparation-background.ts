import {descriptorGameVersion} from "../../package/game-version.mjs";
import type {GameId} from '../../src/contracts/product-catalog.mts';
import type {CurrentPackageGeneration, InstalledPackageGeneration} from '../../src/contracts/package-read-models.mts';
import type {GamePreparationInput, PreparedGamePlan} from './game-preparation';
import {preparationErrorText, type PackageAcquisition} from './package-acquisition';
import type {RuntimeService} from './runtime';
import {oggMusic, originalMusicProgress,installHostedOgg} from './game-resources';
import {runtimeOggFileIds} from './game-music-selection';
import {originalResourcesRequireImport} from '../../src/contracts/resource-mode.mts';
import {reuseVerifiedPackageObjects} from '../../package/package-store.mjs';

// One document-lived acquisition owner gets one progressive worker per game.
// A replaced Runtime waits for its predecessor's current object transaction,
// then resumes its own epoch; no second Runtime stream or private store exists.
const workers = new WeakMap<PackageAcquisition, Map<GameId, Promise<void>>>();
const th18Music = new WeakMap<RuntimeService, (tracks: string[], stageSelection: boolean) => Promise<void>>();
export async function prepareTh18ReplayMusic(runtime: RuntimeService, stage: number) {
  // TH18 443103 registers the stage and boss slots from thbgm.fmt.
  // Tracks 15/16 are endings; Extra uses 17/18.
  const song = stage === 7 ? 17 : stage * 2 + 1;
  await th18Music.get(runtime)?.([song, song+1].map(n => '/bgm-ogg/th18_' + String(n).padStart(2,'0') + '.ogg'), true);
}
export async function prepareTh18RequestedTrack(runtime: RuntimeService, path: string) {
  await th18Music.get(runtime)?.([path], false);
}
function sameBase(a: InstalledPackageGeneration, b: InstalledPackageGeneration) {
  return a.game === b.game && JSON.stringify(a.descriptor) === JSON.stringify(b.descriptor) &&
    a.descriptor.base.files.every(id => JSON.stringify(a.files[id]) === JSON.stringify(b.files[id]));
}
export async function startPreparedGameBackground({input, prepared, epoch, deferredUpdate}: {
  input: GamePreparationInput & {runtime: RuntimeService}; prepared: PreparedGamePlan; epoch: number;
  deferredUpdate: CurrentPackageGeneration | null;
}): Promise<void> {
  const {acquisition, runtime, translate: t} = input, game = prepared.plan.game;
  const loaded = prepared.plan.generation, resources = prepared.plan.resourceGeneration ?? loaded;
  const current = () => {const snapshot = runtime.getSnapshot(); return snapshot.epoch === epoch && snapshot.launched && snapshot.game === game;};
  const currentOgg = () => current() && runtime.getSnapshot().music === 'ogg';
  const originalTask = acquisition.getOriginalMusicTask?.(game);
  const importedGeneration = originalTask?.getSnapshot().generation;
  const original = loaded && importedGeneration && sameBase(loaded, importedGeneration) ? originalTask : undefined;
  const backgroundUpdate = deferredUpdate && !original ? acquisition.startBackgroundUpdate(deferredUpdate, {
    productId: input.productId, gameVersion: input.settings.gameVersion, music: prepared.music, language: input.settings.language,
    onUpdateReady: () => input.onUpdateReady?.(epoch),
  }).catch(error => {input.onBackgroundError?.(error, `${game}: background Package update failed${deferredUpdate.installation?.source === 'local' ? ' for local install' : ''}`);}) : Promise.resolve();
  if (!loaded || !resources || !oggMusic(prepared.music) || !currentOgg() || ((['th01','th02','th03','th04'].includes(game)) && prepared.music !== 'ogg-akyu')) {await backgroundUpdate; return;}
  const initial = new Set(prepared.plan.localOgg?.fileIds ?? []);
  const ids = runtimeOggFileIds(resources.descriptor, input.productId);
  const remaining = ids.filter(id => !initial.has(id));
  const installed = remaining.filter(id => !!resources.files[id]?.objectId);
  const mounted = new Set(game === 'th18' ? [...initial].map(id => resources.descriptor.files[id].target) : []);
  const declaredTracks = new Set(game === 'th18' ? ids.map(id => resources.descriptor.files[id].target) : []);
  let stageTracks: string[] = [], finished = false;
  const waiting = new Set<() => void>();
  const notify = () => {for (const check of waiting) check();};
  const finishMusic = () => {finished = true; notify();};
  if (game === 'th18') th18Music.set(runtime, async (requestedTracks, stageSelection) => {
    const tracks = requestedTracks.filter(track => declaredTracks.has(track));
    if (!currentOgg() || !tracks.length) return;
    if (stageSelection) stageTracks = tracks;
    const unsubscribe = runtime.subscribe(notify);
    try {
      await new Promise<void>((resolve, reject) => {
        const check = () => {
          const missing = tracks.filter(track => !mounted.has(track));
          if (!currentOgg() || !missing.length) resolve();
          else if (finished) reject(new Error(t('music.backgroundInterrupted', {reason: missing.join(', ')})));
          else return;
          waiting.delete(check);
        };
        waiting.add(check); check();
      });
    } finally {unsubscribe();if (stageTracks === tracks) stageTracks = [];}
  });
  function takeNext(pending: string[]) {
    if (game === 'th18') {
      const nativeTrack = runtime.getSnapshot().runtimeInfo?.th18OggRequest;
      const priority = typeof nativeTrack === 'string' ? [...stageTracks, nativeTrack] : stageTracks;
      for (const target of priority) {
        const index = pending.findIndex(id => resources!.descriptor.files[id].target === target);
        if (index > 0) return pending.splice(index, 1)[0]!;
        if (index === 0) break;
      }
    }
    return pending.shift()!;
  }
  function attached(id: string) {
    if (game === 'th18') {mounted.add(resources!.descriptor.files[id].target);notify();}
  }
  const local = (async () => {
    if (!installed.length) return;
    try {
      if (game === 'th18') {
        while (installed.length && currentOgg()) {
          const id = takeNext(installed);
          await runtime.extendOggResources(epoch, resources, [id]); attached(id);
        }
      } else await runtime.extendOggResources(epoch, resources, installed);
    } catch (error) {
      if (currentOgg()) {
        if (input.onLocalMusicFailure) input.onLocalMusicFailure(error);
        else input.onWarning?.(t('transfer.localOggPartialFailed', {reason: preparationErrorText(error)}));
      }
    }
  })();
  if (original) {
    const progress = () => {
      if (!currentOgg()) return;
      const state = original.getSnapshot();
      if (state.done && state.error) return;
      input.onProgress?.(originalMusicProgress(state, t));
    };
    const unsubscribe = original.subscribe(progress); progress();
    try {
      await local;
      progress();
      for (const id of remaining.filter(id => !resources.files[id]?.objectId)) {
        const generation = await original.waitFor([id]);
        if (!currentOgg()) break;
        if (!sameBase(loaded, generation)) throw Error(t('runtime.offlineReplaced'));
        await runtime.extendOggResources(epoch, generation, [id], {localProgress: false});
        attached(id);
      }
      await original.done;
    } catch (error) {
      input.onBackgroundError?.(error, `${game}: original music import interrupted`);
      if (currentOgg()) {
        if (original.getSnapshot().error) input.onTransferHide?.();
        else input.onLocalMusicFailure?.(error);
      }
    } finally {unsubscribe(); finishMusic();}
    return;
  }
  if (originalResourcesRequireImport(acquisition.getMetadata().siteManifest)) {await local.finally(finishMusic); return;}
  let slots = workers.get(acquisition); if (!slots) {slots = new Map(); workers.set(acquisition, slots);}
  const ownerSlots = slots;
  const progressive = (async () => {
    const predecessor = ownerSlots.get(game);
    if (predecessor) {try {await predecessor;} catch {} if (!currentOgg()) return;}
    const gameVersion = descriptorGameVersion(loaded.descriptor);
    let publication: Awaited<ReturnType<typeof acquisition.getPublication>>;
    try {publication = await acquisition.getPublication(gameVersion);} catch {return;}
    const {catalog, catalogUrl} = publication;
    if (!currentOgg()) return;
    let generation = resources;
    let installedFiles = false;
    const verifier = reuseVerifiedPackageObjects(resources);
    const task = (async () => {
      // A previous worker may have completed an object after its Runtime closed.
      const latest = await acquisition.readCurrent(game, {gameVersion});
      if (!currentOgg()) return;
      if (!latest.generation || !sameBase(loaded, latest.generation)) return;
      const hosted=catalog?.games[game]?.revision!==loaded.descriptor.revision&&latest.installation?.source==='local';
      if(catalog?.games[game]?.revision!==loaded.descriptor.revision&&!hosted)return;
      generation = latest.generation;
      const pending = remaining.filter(id => !resources.files[id]?.objectId);
      while (pending.length) {
        if (!currentOgg()) return;
        const id = takeNext(pending);
        try {
          if (!generation.files[id]?.objectId) {
            const result = hosted?await installHostedOgg(generation,[id],acquisition,t,{verifyObject:verifier.verify}):await acquisition.installPublished(game, {catalog, catalogUrl, gameVersion,
              addFileIds: [id], preserveLocalSource: true, expectedGenerationId: generation.id,
              fetchImpl: acquisition.getPackageFetch(game), verifyObject: verifier.verify});
            generation = result.generation;
            verifier.remember(generation);
            // The transaction intentionally finishes when close happens mid-fetch.
            installedFiles = true;
          }
          if (!generation.files[id]?.objectId) throw new Error(t('package.objectNotPersisted'));
          if (!currentOgg()) return;
          if (!sameBase(loaded, generation)) throw new Error(t('runtime.offlineReplaced'));
          // Main 5858 attaches newly downloaded files without claiming the
          // local-at-launch OGG progress surface; network activity owns these.
          await runtime.extendOggResources(epoch, generation, [id], {localProgress: false});
          attached(id);
        } catch (error) {
          input.onBackgroundError?.(error, `${game}: OGG progressive install failed ${id}`);
          if (currentOgg()) input.onWarning?.(t('music.backgroundInterrupted', {reason: preparationErrorText(error)}));
          return;
        }
      }
    })().finally(async () => {
      try {
        // Publish the completed installation once, including partial work on
        // exit/failure, instead of rerendering the Launcher after every track.
        if (installedFiles) await acquisition.refreshInstalled(game);
      } finally {if (ownerSlots.get(game) === task) ownerSlots.delete(game);}
    });
    ownerSlots.set(game, task); await task;
  })();
  // These are observable completion handles, never part of the launch barrier.
  const music = Promise.all([local, progressive]).finally(finishMusic);
  await Promise.all([backgroundUpdate, music]);
}
