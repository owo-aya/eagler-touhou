import type {
  InstalledPackageGeneration,
  PackageDescriptor,
} from "../src/contracts/package-read-models.mjs";
import type {GameId} from "../src/contracts/product-catalog.mjs";
import type {SiteManifest} from "../src/contracts/site-manifest.mjs";

export function developmentPackageDescriptor(game: GameId, host: SiteManifest): PackageDescriptor | null;

export function componentFileIds(
  descriptor: PackageDescriptor,
  componentId: string,
  entryIds?: readonly string[] | null,
): string[];

export function attachGenerationFile(
  generation: InstalledPackageGeneration,
  fileId: string,
  objectId: string,
  options?: { storageMode?: "arraybuffer" | null },
): InstalledPackageGeneration;
