"""Writes KaiMods' catalog from the crawl and catalog.c's verdicts.

Usage: python -I assemble.py <crawl.json> <verdicts.tsv> <picks.json> <folder> <version> <out.json> <report.md>

A mod is in the catalog if at least one of its files was found to work
(verdict "yes"). Its files in the catalog are only those, most downloaded
first. KaiMods' picks come first in the app and keep the parts and summaries
from picks.json. The report lists every mod checked, with the reason for the
ones left out.
"""
import datetime
import html
import json
import re
import sys

FILES_MAX = 4
# Files for emulators or PC (when they don't also say Switch), and mods for
# screens a Switch doesn't have.
NOT_SWITCH = re.compile(r"(^|[^a-z])(emulators?|emu|yuzu|ryujinx|suyu|sudachi|citron|pc)([^a-z]|$)", re.I)
SWITCH = re.compile(r"(^|[^a-z])(switch|console)([^a-z]|$)", re.I)
WIDE = re.compile(r"ultra ?wide|21:9|32:9|21x9|32x9", re.I)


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


def plain(text):
    text = re.sub(r"<br\s*/?>|</p>|</li>|</h\d>", "\n", text or "", flags=re.I)
    text = re.sub(r"<[^>]+>", " ", text)
    text = html.unescape(text)
    return re.sub(r"\s+", " ", text).strip()


def short(text, limit):
    text = plain(text)
    if len(text) <= limit:
        return text
    cut = text[:limit]
    end = max(cut.rfind(". "), cut.rfind("! "), cut.rfind("? "))
    if end > limit // 3:
        return cut[:end + 1]
    return cut[:cut.rfind(" ")].rstrip(",;:") + "..."


def bigger_image(url):
    """GameBanana's 530 px picture for a 220 px one (or the original)."""
    m = re.match(r"(.*/)(?:220-90_)?([^/]+)$", url or "")
    return f"{m.group(1)}530-90_{m.group(2)}" if m else url


def main():
    crawl_path, verdicts_path, picks_path, folder, version, out_path, report_path = sys.argv[1:8]
    with open(crawl_path, encoding="utf-8") as f:
        crawl = json.load(f)
    picks = load_picks(picks_path, version)
    with open(picks_path, encoding="utf-8") as f:
        pick_mods = {p["mod"]: i for i, p in enumerate(json.load(f))}
    verdicts = {}
    with open(verdicts_path, encoding="utf-8", errors="replace") as f:  # notes may be cut mid-character
        for line in f:
            parts = line.rstrip("\n").split("\t")
            if len(parts) >= 10:
                verdicts[int(parts[0])] = {"ok": parts[1] == "yes", "reason": parts[2], "romfs": int(parts[3]),
                                           "ips": int(parts[4]), "parts": parts[5], "options": int(parts[6]),
                                           "made_for": parts[7], "checked": parts[8], "notes": parts[9]}
    mods, report_in, report_out = [], [], []
    for m in crawl["mods"]:
        files = []
        reasons = []
        for f in m["files"]:
            v = verdicts.get(f["id"])
            if not v:
                continue
            said = f"{f['name']} {f.get('description') or ''}"
            if v["ok"] and NOT_SWITCH.search(said) and not SWITCH.search(said):
                v = dict(v, ok=False, reason="made for emulators or PC")
            if v["ok"] and WIDE.search(m["name"]):
                v = dict(v, ok=False, reason="for ultrawide screens")
            if v["ok"] and not m.get("obsolete"):
                files.append((f, v))
            else:
                reasons.append(f"{f['name']}: {v['reason'] if not m.get('obsolete') else 'marked obsolete'}")
        if not files:
            report_out.append((m, reasons))
            continue
        files.sort(key=lambda fv: (fv[0]["id"] not in picks, -(fv[0].get("downloads") or 0)))
        files = files[:FILES_MAX]
        pick = next((picks[f["id"]] for f, _ in files if f["id"] in picks), None)
        thumb = m["images"][0]["small"] if m["images"] else ""
        entry = {
            "id": m["id"],
            "name": m["name"].strip(),
            "author": m["author"],
            "category": m.get("category", ""),
            "summary": pick["summary"] if pick and pick.get("summary") else
                       short(m["description"], 200) if len(plain(m["description"])) >= 15 else short(m["text"], 200),
            "thumb": thumb,
            "image": bigger_image(m["images"][0]["full"]) if m["images"] else "",
            "likes": m["likes"],
            "downloads": m["downloads"],
            "updated": m["updated"],
            "pick": m["id"] in pick_mods,
            "files": [],
        }
        for f, v in files:
            p = picks.get(f["id"], {})
            entry["files"].append({
                "id": f["id"],
                "name": f["name"],
                "label": short(f.get("description") or "", 190),
                "size": f["size"],
                "parts": p.get("parts", ""),
                "skip": p.get("skip", ""),
                "why": p.get("why", ""),
            })
        mods.append(entry)
        report_in.append((m, [f"{f['name']}: {v['reason']} ({v['romfs']} data files, {v['ips']} code patches)"
                              for f, v in files]))
    mods.sort(key=lambda e: (not e["pick"], pick_mods.get(e["id"], 0), -e["downloads"]))
    today = datetime.date.today().isoformat()
    out = {"folder": folder, "version": version, "checked": today, "note": "", "mods": mods}
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(out, f, ensure_ascii=False, separators=(",", ":"))
    with open(report_path, "w", encoding="utf-8", newline="\n") as f:
        f.write(f"# KaiMods catalog: {folder} version {version}\n\n")
        f.write(f"Checked {today}: the {len(crawl['mods'])} most downloaded mods on GameBanana (those with "
                f"content ratings left out). {len(mods)} have a file that works on {version} with kaiHEN.\n\n")
        f.write(f"## In the catalog ({len(report_in)})\n\n")
        for m, lines in sorted(report_in, key=lambda x: -x[0]["downloads"]):
            f.write(f"- **{m['name'].strip()}** by {m['author']} ({m['downloads']:,} downloads): "
                    f"{'; '.join(lines)}\n")
        f.write(f"\n## Left out ({len(report_out)})\n\n")
        for m, lines in sorted(report_out, key=lambda x: -x[0]["downloads"]):
            why = "; ".join(lines) if lines else "no file to download"
            f.write(f"- {m['name'].strip()} ({m['downloads']:,} downloads): {why}\n")
    print(f"{len(mods)} mods in the catalog, {len(report_out)} left out")


if __name__ == "__main__":
    main()
