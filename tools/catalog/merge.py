"""Joins assemble.py's catalogs for several versions of one game into the one the app reads.

Usage: python -I merge.py <out.json> <catalog for one version>...

The result lists the versions it was checked for ("versions"), and every file
says which of them it works on ("for"): the app shows each player only the
files checked for the version they have. A file that installs the same way on
several versions is listed once; if what to install differs (parts, left-out
paths), once per way.
"""
import json
import sys


def way(f):
    return (f["id"], f.get("parts", ""), f.get("skip", ""), f.get("why", ""))


def main():
    out_path, paths = sys.argv[1], sys.argv[2:]
    folder, versions, checked = "", [], ""
    mods, first_seen = {}, {}
    for n, path in enumerate(paths):
        with open(path, encoding="utf-8") as f:
            cat = json.load(f)
        if folder and cat["folder"] != folder:
            sys.exit(f"{path} is for {cat['folder']}, not {folder}")
        folder, version = cat["folder"], cat["version"]
        versions.append(version)
        checked = max(checked, cat.get("checked", ""))
        for i, m in enumerate(cat["mods"]):
            entry = mods.get(m["id"])
            if entry is None:
                entry = dict(m, files=[])
                mods[m["id"]] = entry
                first_seen[m["id"]] = (n, i)
            for f in m["files"]:
                same = next((x for x in entry["files"] if way(x) == way(f)), None)
                if same:
                    same["for"].append(version)
                else:
                    entry["files"].append(dict(f, **{"for": [version]}))
    # KaiMods' picks first (in their order), then the most downloaded.
    order = sorted(mods.values(), key=lambda e: (not e.get("pick"), first_seen[e["id"]] if e.get("pick") else (0, 0),
                                                 -e.get("downloads", 0)))
    out = {"folder": folder, "versions": versions, "checked": checked, "note": "", "mods": order}
    with open(out_path, "w", encoding="utf-8", newline="\n") as f:
        json.dump(out, f, ensure_ascii=False, separators=(",", ":"))
    for v in versions:
        count = sum(1 for e in order if any(v in x["for"] for x in e["files"]))
        print(f"{v}: {count} mods")
    print(f"wrote {out_path}: {len(order)} mods in all")


if __name__ == "__main__":
    main()
