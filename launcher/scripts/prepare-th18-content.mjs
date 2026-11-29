import { execFileSync } from "node:child_process";
import { copyFile, mkdir } from "node:fs/promises";
import { isAbsolute, resolve } from "node:path";
import { parseArgs } from "node:util";

const { values } = parseArgs({options: {
  original: {type: "string"}, output: {type: "string"}, python: {type: "string"}, thdat: {type: "string"},
}});
if (!values.original || !values.output) throw new Error("Usage: prepare-th18-content.mjs --original=DIR --output=DIR");
const original = resolve(values.original);
const output = resolve(values.output);
const script = resolve(import.meta.dirname, "../../ports/th18/portable/prepare-music.py");
const args = [script, original, "--output", resolve(output, "bgm-ogg")];
const thdat = values.thdat ?? process.env.EAGLER_CONTENT_THDAT;
if (thdat && isAbsolute(thdat)) args.push("--thdat", thdat);
await mkdir(output, {recursive: true});
execFileSync(values.python || process.env.EAGLER_CONTENT_PYTHON || (process.platform === "win32" ? "python" : "python3"),
  args, {stdio: "inherit", windowsHide: true});
await copyFile(resolve(original, "th18.dat"), resolve(output, "th18.data"));
