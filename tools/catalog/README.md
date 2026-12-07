# KaiMods' catalog

The app's Get mods list for a game comes from `romfs/catalog/<game folder>.json`
when there's one for the game's version: only mods checked on the PC to work
with kaiHEN on that version are in it. This folder builds it.

## How a mod gets in

1. `crawl.py` takes the game's most downloaded mods on GameBanana (mods with
   content ratings are left out). For every file it saves the list of what's
   inside the archive, which GameBanana gives without downloading. Small
   archives with code patches (`.pchtxt`, `.ips`) are downloaded, because the
   game build a patch is for is only written inside it.
2. `prepare.py` turns that into one job per file.
3. `tests/catalog.c` runs each file through KaiMods' own converter, exactly
   as the app would install it on the user's game, and decides:
   - kaiHEN must be able to load something from it (romfs files, or code
     patches for the game's build ID), and the converter must build a mod;
   - no replacement game code (exefs NSOs, subsdk): kaiHEN ignores
     `main.npdm`, so those can't be relied on;
   - code patches must include one for the game's build;
   - data files must be shown to be for this version: the file, one of its
     folders or the mod's description names the version (or a range or "all
     versions" that includes it), or it ships the version's own size table.
     Files that would have to be renamed from another version don't count.
4. `assemble.py` writes the catalog (only the files that passed) and a report
   of every mod checked, with the reason for the ones left out.

KaiMods' picks (`picks.json`) come first in the app, with the parts to
install and their own summaries.

## Running it

On the PC, with Python and the kaimods-host Docker image (`tests/Dockerfile`):

```
python -I crawl.py 7617 600 <cache> crawl_totk.json
python -I prepare.py crawl_totk.json <cache> <jobs> picks.json
docker run --rm -v "<kaimods>:/w" -v "<cache>:/cache:ro" -v "<jobs>:/jobs" -w /w/tests kaimods-host \
    sh -c "make build/catalog && ./build/catalog /jobs /cache /jobs/verdicts.tsv 0100f2c0115b6000 1.0.0 \
           082CE09B06E33A123CB1E2770F5F9147709033DB"
python -I assemble.py crawl_totk.json <jobs>/verdicts.tsv picks.json 0100f2c0115b6000 1.0.0 \
    ../../romfs/catalog/0100f2c0115b6000.json report-0100f2c0115b6000.md
```

Then rebuild the app. `make live` in `tests/` checks later that every file in
the catalog is still on GameBanana.

Elden Ring's catalog (`0400f5802371e000.json`, any version) holds no mods and
says why: everything on GameBanana and Nexus for it is made for PC.
