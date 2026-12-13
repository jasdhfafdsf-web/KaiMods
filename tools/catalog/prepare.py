"""Turns crawl.py's result into jobs for catalog.c (KaiMods' converter, run on the PC).

Usage: python -I prepare.py <crawl.json> <cache folder> <jobs folder> [picks.json [game version]]

Writes <jobs>/index.tsv, one line per downloadable file:
  mod id, file id, archive (a downloaded copy, or "-"), paths file, file name,
  file description, the mod's text (plain, short), parts, skip, the mod's own
  version, and 1 if its files name two or more game versions (then a version
  in a file's description is the game's, not the mod's)
and <jobs>/paths/<file id>.txt with the paths inside its archive. picks.json
gives the parts and left-out paths of KaiMods' picks, as in the app (left-out
paths only on the versions a pick names).
"""
import html
import json
import os
import re
import sys

VERSION = re.compile(r"(?<![0-9.])v?\.?\s?(1)\.([0-9])\.([0-9])(?![0-9.])|(?:(?<![a-z0-9])v|ver_?|_v|_|-)(1)([0-4])([0-9])(?![0-9])", re.I)


def versions_in(text):
    found = set()
    for m in VERSION.finditer(text or ""):
        g = [x for x in m.groups() if x is not None]
        found.add("".join(g))
    return found


def load_picks(path, version):
    """KaiMods' picks by file. A pick's "also" files (the same mod for other game
    versions) get its parts too; its skip and why apply only on its "versions"
    (on every version when it names none)."""
    picks = {}
    with open(path, encoding="utf-8") as f:
        for p in json.load(f):
            if version and p.get("versions") and version not in p["versions"]:
                p = {k: v for k, v in p.items() if k not in ("skip", "why")}
            for file_id in [p["file"]] + p.get("also", []):
                picks[file_id] = p
    return picks


def plain(text, limit=1500):
    text = re.sub(r"<br\s*/?>|</p>|</li>|</h\d>", "\n", text or "", flags=re.I)
    text = re.sub(r"<[^>]+>", " ", text)
    text = html.unescape(text)
    text = re.sub(r"\s+", " ", text).strip()
    return text[:limit]


def clean(text):
    return (text or "").replace("\t", " ").replace("\r", " ").replace("\n", " ").strip()


def main():
    crawl, cache, jobs = sys.argv[1], sys.argv[2], sys.argv[3]
    picks = load_picks(sys.argv[4], sys.argv[5] if len(sys.argv) > 5 else "") if len(sys.argv) > 4 else {}
    with open(crawl, encoding="utf-8") as f:
        data = json.load(f)
    os.makedirs(os.path.join(jobs, "paths"), exist_ok=True)
    lines = 0
    with open(os.path.join(jobs, "index.tsv"), "w", encoding="utf-8", newline="\n") as index:
        for mod in data["mods"]:
            text = clean(plain(mod.get("description", "") + ". " + mod.get("text", "")))
            named = set()
            for f in mod["files"]:
                named |= versions_in(f.get("description", "")) | versions_in(f["name"])
            game_versions = "1" if len(named) >= 2 else "0"
            for f in mod["files"]:
                archive = "-"
                for ext in (".zip", ".7z", ".rar", ".bin"):
                    candidate = os.path.join(cache, "archives", f"{f['id']}{ext}")
                    if os.path.exists(candidate):
                        archive = f"archives/{f['id']}{ext}"
                ext = os.path.splitext(f["name"])[1]
                if archive == "-" and f.get("archive"):
                    archive = f"archives/{f['id']}{ext or '.bin'}"
                with open(os.path.join(jobs, "paths", f"{f['id']}.txt"), "w", encoding="utf-8", newline="\n") as p:
                    for path in f["paths"]:
                        p.write(path.replace("\\", "/") + "\n")
                pick = picks.get(f["id"], {})
                fields = [str(mod["id"]), str(f["id"]), archive, f"paths/{f['id']}.txt", clean(f["name"]),
                          clean(f.get("description", "")), text, clean(pick.get("parts", "")) or "-",
                          clean(pick.get("skip", "")) or "-", clean(mod.get("version", "")) or "-", game_versions]
                index.write("\t".join(fields) + "\n")
                lines += 1
    print(f"{lines} files to check")


if __name__ == "__main__":
    main()
