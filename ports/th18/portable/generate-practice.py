"""Regenerate TH18's practice sections from a touhouworldcup/thprac checkout."""
import json
import re
import subprocess
import sys
from pathlib import Path


def generate(checkout):
    port = Path(__file__).resolve().parents[1]
    src = checkout / "thprac/src"
    code = (src / "thprac_th18.cpp").read_text(encoding="utf-8-sig")
    games = json.loads((src / "thprac_games_def.json").read_text(encoding="utf-8-sig"))
    revision = subprocess.check_output(["git", "-C", str(checkout), "rev-parse", "--short", "HEAD"],
                                       text=True).strip()
    attribution = f"// From touhouworldcup/thprac {revision} (MIT). See portable/licenses/thprac.txt.\n"
    data = port / "src/practice"
    sections = games["th18"]["sections"]
    glossary = {key: value for game in games.values() for key, value in game.get("glossary", {}).items()}
    groups = {key: value for game in games.values() for key, value in game.get("groups", {}).items()}
    dialogue = code.split("bool SectionHasDlg(", 1)[1].split("void SectionWidget()", 1)[0]
    phases = dict(re.findall(r"section == (TH18_\w+)\) \{\s*return (TH_SPELL_PHASE\d+);", code))
    layout = code.split("int mChapterSetup[7][2]", 1)[1].split("};", 1)[0]
    chapters = [int(a) + int(b) for a, b in re.findall(r"\{\s*(\d+),\s*(\d+)\s*\}", layout)]
    catalog = {"chapters": chapters, "sections": []}
    constants = []
    metadata = []
    for index, (key, entry) in enumerate(sections.items(), start=1):
        stage, group, order = entry["appearance"]
        names = []
        for rank in "ENHLX":
            name = next((v for k, v in entry.items() if k.startswith("!") and rank in k), None)
            names.append(glossary[name] if isinstance(name, str) else name)
        dlg = f"case {key}:" in dialogue
        phase = len(groups[phases[key]]) - 1 if key in phases else 0
        catalog["sections"].append(dict(id=index, stage=stage, group=group, order=order,
                                        spell=bool(entry["spell"]), dialogue=dlg, maxPhase=phase, names=names))
        mask = sum(1 << rank for rank, name in enumerate(names) if name)
        constants.append(f"    {key} = {index},")
        metadata.append(f"    {{{stage}, {mask}, {phase}, {str(dlg).lower()}, {entry['bgm']}}}, // {key}")
    header = attribution + "enum Section {\n" + "\n".join(constants) + "\n};\n"
    header += "constexpr int chapters[] = {" + ", ".join(map(str, chapters)) + "};\n"
    header += "constexpr SectionInfo sections[] = {\n" + "\n".join(metadata) + "\n};\n"
    (data / "sections.inc").write_text(header, encoding="utf-8", newline="\n")
    # These two functions only edit the loaded stage ECL files. Native hooks and process memory are not used.
    patches = code[code.index("    void ECLStdExec("):code.index("    __declspec(noinline) void THPatchSP(")]
    patches = patches.replace("__declspec(noinline) ", "").replace("TH18::", "").replace("th_sections_t", "int")
    (data / "section-patches.inc").write_text(attribution + patches, encoding="utf-8", newline="\n")
    (port / "portable/web/practice-catalog.json").write_text(
        json.dumps(catalog, ensure_ascii=False, indent=2) + "\n", encoding="utf-8", newline="\n")
    (port / "portable/licenses/thprac.txt").write_bytes((checkout / "LICENCE").read_bytes())


if __name__ == "__main__":
    generate(Path(sys.argv[1]).resolve())
