"""Collects a game's GameBanana mods for KaiMods' catalog.

Usage: python -I crawl.py <gamebanana game id> <max mods> <cache folder> <out.json>

For the most downloaded mods of the game (up to <max mods>), it saves each
mod's page and, for every file that can be downloaded, the list of files
inside its archive (GameBanana's File/<id> answer). Archives that hold code
patches (.pchtxt, .ips) and are small are downloaded too, because which game
build a patch is for is only written inside it. Everything is cached, so a
second run only asks for what's new.

Mods with content ratings (adult content) are left out. The result is one
JSON file that catalog.c (in tests/) checks with KaiMods' own converter.
"""
import json
import os
import sys
import time
import urllib.request

API = "https://gamebanana.com/apiv11"
AGENT = "KaiMods/1.0.0 (kaiHEN mod manager; catalog builder)"
PAUSE = 0.35                 # Between requests, to go easy on GameBanana.
CODE_DOWNLOAD_MAX = 40 << 20  # Archives with code patches are downloaded up to this size.

_last = [0.0]


def fetch(url, path, binary=False):
    """GETs url into path (cached). Returns the bytes, or None on failure."""
    if os.path.exists(path):
        with open(path, "rb") as f:
            return f.read()
    wait = PAUSE - (time.time() - _last[0])
    if wait > 0:
        time.sleep(wait)
    for attempt in range(3):
        try:
            req = urllib.request.Request(url, headers={"User-Agent": AGENT, "Accept": "*/*" if binary else "application/json"})
            with urllib.request.urlopen(req, timeout=120) as r:
                data = r.read()
            _last[0] = time.time()
            os.makedirs(os.path.dirname(path), exist_ok=True)
            with open(path + ".part", "wb") as f:
                f.write(data)
            os.replace(path + ".part", path)
            return data
        except Exception as e:  # noqa: BLE001 - logged and retried
            print(f"  retry {attempt + 1} {url}: {e}", flush=True)
            time.sleep(2 + attempt * 3)
    return None


def fetch_json(url, path):
    data = fetch(url, path)
    if data is None:
        return None
    try:
        return json.loads(data.decode("utf-8"))
    except ValueError:
        os.remove(path)
        return None


def tree_paths(tree, prefix=""):
    """Flattens GameBanana's _aArchiveFileTree into file paths."""
    out = []
    if isinstance(tree, dict):
        for name, sub in tree.items():
            out += tree_paths(sub, prefix + name + "/")
    elif isinstance(tree, list):
        for item in tree:
            if isinstance(item, str):
                out.append(prefix + item)
            else:
                out += tree_paths(item, prefix)
    elif isinstance(tree, str):
        out.append(prefix + tree)
    return out


def main():
    game, limit, cache, out_path = int(sys.argv[1]), int(sys.argv[2]), sys.argv[3], sys.argv[4]
    os.makedirs(cache, exist_ok=True)
    # The list, most downloaded first.
    records = []
    page = 1
    while len(records) < limit:
        url = (f"{API}/Mod/Index?_nPage={page}&_nPerpage=50&_aFilters%5BGeneric_Game%5D={game}"
               f"&_sSort=Generic_MostDownloaded")
        data = fetch_json(url, os.path.join(cache, f"list_{game}_{page}.json"))
        if not data or not data.get("_aRecords"):
            break
        records += data["_aRecords"]
        total = data.get("_aMetadata", {}).get("_nRecordCount", 0)
        if page * 50 >= total:
            break
        page += 1
    records = records[:limit]
    print(f"{len(records)} mods listed", flush=True)

    mods = []
    for n, rec in enumerate(records):
        mod_id = rec["_idRow"]
        if rec.get("_bHasContentRatings"):
            print(f"[{n + 1}] {mod_id} skipped: content ratings", flush=True)
            continue
        prof = fetch_json(f"{API}/Mod/{mod_id}/ProfilePage", os.path.join(cache, "mods", f"{mod_id}.json"))
        if not prof:
            print(f"[{n + 1}] {mod_id}: no page", flush=True)
            continue
        if prof.get("_bIsTrashed") or prof.get("_bIsWithheld") or prof.get("_bIsPrivate"):
            continue
        entry = {
            "id": mod_id,
            "name": prof.get("_sName", ""),
            "author": (prof.get("_aSubmitter") or {}).get("_sName", ""),
            "description": prof.get("_sDescription", ""),
            "text": prof.get("_sText", ""),
            "version": prof.get("_sVersion", ""),
            "likes": prof.get("_nLikeCount", 0),
            "views": prof.get("_nViewCount", 0),
            "downloads": prof.get("_nDownloadCount", 0),
            "updated": prof.get("_tsDateUpdated") or prof.get("_tsDateModified") or prof.get("_tsDateAdded", 0),
            "obsolete": bool(prof.get("_bIsObsolete")),
            "category": ((prof.get("_aCategory") or {}).get("_sName", "")),
            "images": [],
            "files": [],
        }
        for img in ((prof.get("_aPreviewMedia") or {}).get("_aImages") or [])[:4]:
            base = img.get("_sBaseUrl", "")
            if base and img.get("_sFile"):
                entry["images"].append({"full": f"{base}/{img['_sFile']}",
                                        "small": f"{base}/{img.get('_sFile220') or img['_sFile']}"})
        for f in prof.get("_aFiles") or []:
            if f.get("_bIsArchived") or f.get("_sAvResult") not in ("clean", "unknown"):
                continue
            info = fetch_json(f"{API}/File/{f['_idRow']}", os.path.join(cache, "files", f"{f['_idRow']}.json"))
            paths = tree_paths((info or {}).get("_aArchiveFileTree"))
            item = {
                "id": f["_idRow"],
                "name": f.get("_sFile", ""),
                "size": f.get("_nFilesize", 0),
                "description": f.get("_sDescription", ""),
                "downloads": f.get("_nDownloadCount", 0),
                "md5": f.get("_sMd5Checksum", ""),
                "paths": paths,
                "archive": None,
            }
            code = any(p.lower().endswith((".pchtxt", ".ips", ".ips32")) for p in paths)
            if code and 0 < item["size"] <= CODE_DOWNLOAD_MAX:
                ext = os.path.splitext(item["name"])[1] or ".bin"
                path = os.path.join(cache, "archives", f"{f['_idRow']}{ext}")
                if fetch(f"https://gamebanana.com/dl/{f['_idRow']}", path, binary=True) is not None:
                    item["archive"] = os.path.abspath(path)
            entry["files"].append(item)
        mods.append(entry)
        print(f"[{n + 1}/{len(records)}] {mod_id} {entry['name'][:50]}: {len(entry['files'])} files", flush=True)

    with open(out_path, "w", encoding="utf-8") as f:
        json.dump({"game": game, "mods": mods}, f, ensure_ascii=False, indent=1)
    print(f"wrote {out_path}: {len(mods)} mods", flush=True)


if __name__ == "__main__":
    main()
