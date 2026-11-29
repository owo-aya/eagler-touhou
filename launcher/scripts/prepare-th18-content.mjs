import { execFileSync } from "node:child_process";
import { existsSync } from "node:fs";
import { copyFile, mkdir } from "node:fs/promises";
import { isAbsolute, resolve } from "node:path";
import { parseArgs } from "node:util";
import { PRODUCT_CONTENT } from "../lib/content-definition.mjs";
import { workspacePath } from "../lib/workspace-layout.mjs";

const { values } = parseArgs({options: {
  original: {type: "string"}, output: {type: "string"}, python: {type: "string"}, thdat: {type: "string"},
}});
if (!values.original || !values.output) throw new Error("Usage: prepare-th18-content.mjs --original=DIR --output=DIR");
const original = resolve(values.original);
const output = resolve(values.output);
const [preparer] = PRODUCT_CONTENT.th18.hostPreparation.preparedContent.buildSources;
const bundled = resolve(import.meta.dirname, "..", preparer.target);
const script = existsSync(bundled) ? bundled : workspacePath(preparer.repository, preparer.source);
const args = [script, original, "--output", resolve(output, "bgm-ogg")];
const thdat = values.thdat ?? process.env.EAGLER_CONTENT_THDAT;
if (thdat && isAbsolute(thdat)) args.push("--thdat", thdat);
await mkdir(output, {recursive: true});
execFileSync(values.python || process.env.EAGLER_CONTENT_PYTHON || (process.platform === "win32" ? "python" : "python3"),
  args, {stdio: "inherit", windowsHide: true});
await copyFile(resolve(original, "th18.dat"), resolve(output, "th18.data"));
