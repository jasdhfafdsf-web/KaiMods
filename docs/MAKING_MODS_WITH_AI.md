# Making mods with any AI (kaiHEN + KaiMods)

This guide lets **any AI assistant** (ChatGPT, Gemini, Copilot, Claude or another)
help you make mods for your Switch 2 that **kaiHEN** loads and **KaiMods** installs.
It covers Switch 1 games running on Switch 2 and Switch 2 games.

**How to use it**

1. Dump your game with KaiMods (section 3).
2. Start a new chat with your AI. Paste the prompt from `AI_MOD_PROMPT.md`
   (also in section 14), then upload or paste **this whole file** and your game's
   `AI-README.md`.
3. Say what you want the mod to do. Give the AI the files it asks for.
4. Install what it gives you with KaiMods, and test it (sections 11 and 12).

**Where the rules come from.** Everything about layouts, file names and what
gets left out was read from KaiMods' own source code (`source/convert.c`,
`compat.c`, `mods.c`, `dumpkit.c`, `dump_switch.c`, `select.c`: KaiMods
1.0.3). The code patch example
(section 9) is a mod that was tested on a real console, and the `.pchtxt` example
was run through KaiMods' own converter code and gives the exact same bytes.
Anything this guide could not check is marked **Not verified**.

**For the AI reading this:** follow this guide over anything you remember about
Atmosphère, Yuzu, Ryujinx or PC modding. kaiHEN is not Atmosphère: the folders
are different. Never guess an address, a build ID, a file path or a file format:
take them from the files the user gives you, or ask. You can't test on the
console; the user can. Say plainly what you could not check.

**Read the game's `AI-README.md` first.** KaiMods writes it into every dump: it
has this game's facts (program ID, kaiHEN folder, build ID, Switch 1 or Switch 2
code, what the dump holds, notes for some games). This guide doesn't repeat
those facts. It explains them (section 3.2) and adds the full rules.

## Contents

1. Words you'll see
2. What kaiHEN can load, and what it can't
3. Getting the game's files: KaiMods' dumper and its mod kit
4. What to give the AI
5. Packaging: the layouts KaiMods accepts
6. Code patches (Switch 1 games)
7. Data mods: file formats and PC tools
8. The workflow, step by step
9. Worked example 1: 60 fps for Crash Bandicoot (code patch, tested)
10. Worked example 2: changing a text in Tears of the Kingdom (data mod)
11. Testing checklist
12. Troubleshooting
13. What this guide could not verify
14. The starter prompt
15. Appendix A: `ips32.py` (makes code patches)
16. Appendix B: `check_mod.py` (checks a mod before you install it)

---

## 1. Words you'll see

| Word | What it means |
| --- | --- |
| **kaiHEN** | The loader on your Switch 2. When a game starts, it lays your mods over the game. It never changes the game itself. |
| **KaiMods** | The mod manager (an app you open from hbmenu). It downloads mods, converts them for kaiHEN, turns them on and off, and dumps games for modding. |
| **Program ID / title ID** | 16 hex digits that name a game, like `0100F2C0115B6000` (Tears of the Kingdom). Switch 1 games start with `01`, Switch 2 games with `04`. A Switch 1 game with its **Switch 2 Edition** installed runs as its `04...` ID. |
| **kaiHEN folder** | The folder kaiHEN reads a game's mods from: the program ID in lower case with the last three digits set to `000`, like `0100f2c0115b6000`. The dump's `AI-README.md` shows it. |
| **romfs** | The game's data: models, textures, texts, levels, sounds, settings. |
| **exefs, NSO** | The game's code files: `main`, `sdk`, `subsdk0` to `subsdk9`, `rtld`. Each one is an NSO file. |
| **Build ID** | A fingerprint of one code file of one game version. Code patches are named after it, and a patch only works on that exact build. |
| **IPS / IPS32** | Small patch files that say "at this offset, write these bytes". |
| **.pchtxt** | A code patch written as text (the IPSwitch format). KaiMods turns it into IPS32 by itself. |
| **Dump** | What KaiMods copies from your own game for modding, in `sdmc:/kaihen-dump/<PROGRAM ID>/`. |
| **ZBIC** | How Switch 2 games store their code (compressed). It can't be read or patched on the console. |
| **hbmenu** | The homebrew menu. Starting a game **while holding R** opens hbmenu inside the game. |

---

## 2. What kaiHEN can load, and what it can't

For each game, kaiHEN loads these. The paths are on the SD card. You normally
never copy files there yourself: KaiMods does it when you turn a mod on.

| Kind | Where kaiHEN reads it | What it does |
| --- | --- | --- |
| **Data files** | `sdmc:/kaihen/contents/<kaiHEN folder>/romfs/<path>` | Replaces the game's file at `<path>` (the same path as in `romfs_list.txt`, without its first `/`). A path the game doesn't have adds a new file. |
| **A whole data image** | `sdmc:/kaihen/contents/<kaiHEN folder>/romfs.bin` | A complete romfs image. Rarely used. |
| **Whole code files** | `sdmc:/kaihen/contents/<kaiHEN folder>/exefs/main` (also `sdk`, `subsdk0`-`9`, `rtld`) | Replaces a whole code file. Needs kaiHEN 20261128.1 or later. `main.npdm` is never used: kaiHEN always uses the game's own. |
| **A whole code package** | `sdmc:/kaihen/contents/<kaiHEN folder>/exefs.nsp` | Rarely used. |
| **Code patches** | `sdmc:/kaihen/exefs_patches/<patch name>/<BUILD ID>.ips` | Changes bytes of the code file with that build ID while it loads. Each patch gets its own folder. |
| **Patches for .nro modules** | `sdmc:/kaihen/nro_patches/<patch name>/<BUILD ID>.ips` | The same for `.nro` plugins that a few games load. Rare. **Not verified:** the offset rules for these. |

**kaiHEN can't load** (KaiMods leaves these out, or refuses the mod):

- **PC mods**: `.exe`, `.dll`, `.asi` files, ReShade, script extenders, BepInEx,
  MelonLoader, SMAPI.
- **Packages that need a PC mod manager**, like TotK Mod Manager's `.tkcl`.
  (If a manager can export a plain romfs folder, that folder can work.)
- **Cheats** (`cheats/` folders): kaiHEN has no cheat engine.
- **Save files** and save editors.
- **Code patches for Switch 2 code** (ZBIC).
- **Files for another version of the game**: data paths the game doesn't have,
  or code patches for another build ID.

### Switch 1 game or Switch 2 game?

| | Switch 1 game (runs on Switch 2) | Switch 2 game |
| --- | --- | --- |
| Data mods (romfs) | Yes | Yes |
| Code patches (IPS, `.pchtxt`) | Yes, when the dump's `info.txt` says `kaihen_ips_patches=yes` | No: the code is ZBIC |
| Reading the code to find what to change | Yes: `code/main.bin` and `code/main.txt` in the dump | No |

KaiMods' game page says Switch 1 or Switch 2. The sure test for code patches is
the dump's `info.txt` (section 3.4): the line for `main` must say
`kaihen_ips_patches=yes`. A Switch 2 Edition of a Switch 1 game can still hold
Switch 1 code, so check `info.txt` rather than the ID.

---

## 3. Getting the game's files: KaiMods' dumper and its mod kit

KaiMods dumps games for modding: **Games** tab, **ZR** (**Dump for modding**).
Every dump comes with a mod kit for that one game: `AI-README.md`, plus the
game's code unpacked for reading (Switch 1 code). This section explains the kit
and what to do with it.

### 3.1 Dump the game

1. Start the game **while holding R**. hbmenu opens inside the game.
2. Open KaiMods. In **Games**, the game says **Running**. Press **ZR** on it: the
   dump menu opens.
   - **Quick dump**: the list of data files, a few key files, the code, and
     `AI-README.md`.
   - **Every game file**: the same, plus a copy of every data file on the SD card
     (a stopped copy carries on where it left off).
   - **Pick files** (KaiMods 1.0.3 and later): the same as Quick dump, plus only
     the game files you tick in a list of its folders and files (3.3).
3. When it's done for the version you have, the game gets a green **Ready to mod**
   mark. **Dump again** (amber) means the game was updated since: dump again
   before making mods.

The list of data files can only be read from inside the game (step 1). Pressing
ZR without starting the game first still gets the code (Quick dump). **Code of
several games**, in the same menu (KaiMods 1.0.3 and later), dumps the code of
the games you tick, one after another, skipping Switch 2 games.

Everything goes to `sdmc:/kaihen-dump/<PROGRAM ID>/`.

### 3.2 The mod kit: `AI-README.md` (start here)

KaiMods writes `AI-README.md` into every dump, for that game and version. It holds
the facts this guide can't know, so it's the first file to give any AI. This
guide doesn't repeat those facts: it explains them and adds the full rules.

| Section of `AI-README.md` | What it tells you | What this guide adds |
| --- | --- | --- |
| **The game** | Name, version, program ID, kaiHEN folder, whether the code is Switch 1 or Switch 2 ("Made for"), and the build ID of `main` | Words (1), build IDs of the other code files (3.4) |
| **What's in this folder** | Every file and folder of this dump, with how many files and how big | Which ones to give the AI (3.3, 4) |
| **How kaiHEN loads mods** | Where data files go; for Switch 1 code, the patch path, the offset rule (+0x100), the IPS32 format, that `info.txt` lists every code file's build ID and `.ips` name, and the two `.pchtxt` traps; for Switch 2 code, that it can't be patched | The full list of what kaiHEN loads (2), code patches in depth (6) |
| **Making a mod for KaiMods** | The Install as mod layout (route A) and how to install it; the ready mod folder (route B) with a sample `mod.ini` | Every packaging rule, what Install as mod leaves out, parts and versions in names (5) |
| **The game's data at a glance** | The kinds of files the game has (endings, counts, sizes) and its top folders | PC tools for those kinds of files (7.2) |
| **Getting more data files** | `want.txt`, **Pick files** and **Every game file** (the dump menu) | (3.3) |
| **Notes for Tears of the Kingdom / Elden Ring** | Only for those games (TotK also with its Switch 2 Edition): compression, formats, the size table's name for your version, a known build ID; Elden Ring's `regulation.bin` rules | PC commands, and what KaiMods does with those files when installing (7.3, 7.4) |
| **Asking an AI** | A short request to start from, pointing to this guide and `AI_MOD_PROMPT.md` | A fuller prompt (14) |

When the AI reads it next to this guide:

- **For facts about the game** (IDs, build ID, Switch 1 or 2, file names), trust
  `AI-README.md`, `info.txt` and `romfs_list.txt` over anything else, this guide
  included.
- **For how to package a mod**, the kit and this guide agree: "Making a mod for
  KaiMods" shows route A (5.1) and the ready mod folder, route B (5.2). This guide
  adds the full rules (what gets left out, parts, versions in names,
  `nro_patches`, undo files) and a checker (appendix B).
- An `AI-README.md` from an older dump may differ: it may call the dumper by an
  older name, show a `mod.ini` for Install as mod (Install as mod never reads
  one), or lack the newest notes. Dumping again writes a new one.

### 3.3 The rest of the dump folder

`AI-README.md`'s "What's in this folder" says what your dump holds. What each
file is for:

| File | What it is | Give it to the AI? |
| --- | --- | --- |
| `info.txt` | The game, its program ID and version, and one `nso=` line per code file with its build ID, the patch file name (`ips_name=`) and `kaihen_ips_patches=yes` or `no` | For code mods (useful for all) |
| `romfs_list.txt` | Every data file: its size, a tab, then its path | For data mods (it can be big: give the lines that matter if the AI can't take it all) |
| `romfs/` | Copies of data files, at their own paths | The files you want changed |
| `code/<name>.bin` | Switch 1 code only: one code file (`main`, `sdk`, `subsdk0`...) unpacked, as it sits in memory (its first byte is address 0) | For code mods |
| `code/<name>.txt` | Its map: build ID, the address ranges of `text` (code), `rodata` (constants), `data` and `bss`, the offset rule, and the names the file carries (exported functions, and imports with the address the loader fills in) | For code mods (small: always worth giving) |
| `exefs/` | The code files as stored | Rarely |
| `kaimods-dump.ini` | What was dumped, for which version, and the build ID (older dumps: `dumptruck.ini`; KaiMods still reads it) | Optional |
| `kaimods-dump-log.txt` | What happened during the dump | Only if something went wrong |
| `save/` | A read-only backup of your saves | Never needed for mods |

**Getting more data files.** The easy way (KaiMods 1.0.3 and later) is **Pick
files** in the dump menu (ZR on the game while it runs). It lists the game's
folders and files: A opens a folder or ticks a file, X ticks a whole folder, and
Y types names, parts of names or paths, separated by commas: a word alone
matches every path that has it in (`zonai`); with `*` or `?` it matches anywhere
(`*.bfres`); with a `/` it's a path from the top of the game's data, and a final
`/` takes a whole folder (`Pack/Actor/`). The bottom line counts the files picked
and their size; + adds them to `want.txt` and dumps them.

Or by hand (`AI-README.md`'s "Getting more data files" has both ways): put paths from
`romfs_list.txt` into `want.txt` in the dump folder, one per line, and dump again
(A). A line ending in `/` takes a whole folder; `*` matches anything and `?` one
character. (Windows may hide the `.txt` ending: KaiMods also reads a file named
`want.txt.txt`.)

### 3.4 Build IDs

`AI-README.md` gives the build ID of `main`. For every code file, look in
`info.txt`. The line for `main` looks like this:

```
nso=main build_id=29E1A37D84227147A50A18D055FBB03200000000000000000000000000000000 ips_name=29E1A37D84227147A50A18D055FBB032.ips flags=0x3F compression=LZ4 kaihen_ips_patches=yes
```

`ips_name` is the exact file name for a patch to that code file. The rule behind
it: the build ID in upper-case hex, with the zero bytes (`00` pairs) at the end
left out. Each code file (`main`, `subsdk0`, ...) has its own build ID: a patch is
named after the file it changes.

### 3.5 Getting the dump onto your PC

With KaiMods open, plug the Switch into your PC with a USB cable. It shows up as
**Nintendo Switch 2** (Windows: File Explorer, This PC); open **SD card**, then
`kaihen-dump`. Or use FTP: the address is at the top left of KaiMods (port 5000,
any user name, no password; `/sd` is the SD card).

**Keep dumps private.** They are your copy of the game's files. Don't share them
or post them anywhere public. Play modded games offline.

---

## 4. What to give the AI

**Always:**

- This guide and the game's `AI-README.md`.
- The game's name, version, and whether it's a Switch 1 or Switch 2 game.
- What you want, in plain words, with numbers where they matter ("enemies take
  2x damage", "remove the intro video", "60 fps").
- Whether your AI can **run code** (Python) and whether it can **give you files to
  download** (a zip, a binary file). If not, see section 5.4.

**For a data mod:** `romfs_list.txt` (or the lines that matter) and the original
file(s) to change, from `romfs/` in the dump.

**For a code mod (Switch 1 games only):** `info.txt`, `code/main.txt` and
`code/main.bin`. `main.bin` is often tens of MB. An AI that can run code can
search it; a chat-only AI can't read it. Then use Ghidra on your PC (section 6.6)
and give the AI the disassembly of the function that matters.

**Be honest with yourself about difficulty:**

| Kind of mod | How hard with an AI |
| --- | --- |
| Replace a file with one you already have (a texture, a sound) | Easy: it's mostly packaging (section 5) |
| Change numbers or text inside a data file | Medium: needs the right PC tool for the format (section 7) |
| Code patch (fps, resolution, skip a video, change a rule) | Hard: real reverse engineering. Works best with an AI that can run code on `main.bin`, or with you running Ghidra |

---

## 5. Packaging: the layouts KaiMods accepts

There are three ways to put a mod on the console. Use **route A** unless you
have a reason not to.

### 5.1 Route A: Install as mod (an archive or a folder)

```
Infinite Stamina.zip                        <- KaiMods names the mod after this file
`-- Infinite Stamina/
    `-- 0100F2C0115B6000/                   <- the game's program ID (title ID)
        |-- romfs/                          <- data files, at the game's exact paths
        |   `-- Pack/Actor/Foo.pack.zs
        `-- exefs/                          <- code patches (Switch 1 code only)
            |-- 082CE09B06E33A123CB1E2770F5F9147709033DB.ips   <- named by build ID
            `-- stamina.pchtxt                                  <- or a .pchtxt
```

A mod needs only the parts it uses: a data mod has no `exefs/`, a code mod no
`romfs/`.

**To install:** copy the archive (or folder) anywhere on the SD card: over the
USB cable, over FTP, or from your phone (KaiMods, Files, Your phone). Then in
KaiMods: **Files**, select it, press **X**, choose **Install as mod**, then the
game. KaiMods checks it, converts it, puts it in its library and asks **Turn
on**. An archive that arrives over the cable, FTP or the phone page also gets an
**Install now?** question.

**The rules** (from KaiMods' converter, `source/convert.c`):

1. **Data files:** everything below a folder named `romfs` (any letter case) is a
   data file. The path after `romfs/` must be the game's path from
   `romfs_list.txt`. Use the same letter case as the list. (KaiMods compares
   paths ignoring case; whether kaiHEN does is **not verified**, so match exactly.)
2. **Code patches:** `.ips` or `.ips32` files named `<BUILD ID>.ips`, inside
   `exefs/`, inside `exefs_patches/<any name>/`, or anywhere if the name is a
   build ID. They must start with `PATCH` or `IPS32`. A patch whose build ID
   isn't the game's is left out as "for another version". A patch whose name
   isn't a build ID is left out too, or does nothing.
3. **`.pchtxt` files** (normally in `exefs/`): KaiMods turns each one into an
   IPS32 file named by your game's build ID, and leaves out the parts for other
   build IDs.
4. **Whole code files:** `main`, `sdk`, `subsdk0`-`9`, `rtld` directly inside
   `exefs/`. `main.npdm` is always left out.
5. **`romfs.bin` and `exefs.nsp`**, anywhere.
6. **Left out:** `.exe`, `.dll`, `.asi`, `.tkcl`, anything in a `cheats` folder,
   readmes, pictures, and every other file that isn't in one of the places
   above. **That includes `mod.ini`: Install as mod doesn't read it.**
7. **The mod's name** is the archive's file name without its ending (`_` becomes a
   space), or the folder's name.
8. **Versions in names:** a name with a version like `1.2.1` or `v121` in it is
   read as the **game** version the mod is for (it shows as "For 1.2.1" and is
   used to choose parts). So don't put the mod's own version as three numbers
   starting with 1 (like `v1.0.2`) in the archive or folder names. Use `v1.0`,
   `r2`, or no version. Putting the right game version in is fine:
   `Infinite Stamina (1.0.0).zip`.
9. **One mod, one top folder.** Several top folders (or several folders that each
   hold a `romfs/` or `exefs/`) become **parts**, and KaiMods shows a list to pick
   from. That's handy for variants (`2x Damage/`, `5x Damage/`). Two parts that
   replace the same file can't both be picked.
10. **The program ID folder** lets KaiMods pick the game for you. For Switch 2
    games, a mod without it gets the question "It doesn't name <game> in its
    folders, so it may be a PC mod... Install it anyway?". The `01...` and the
    `04...` ID of a game both work.
11. **Always use a `romfs/` folder.** KaiMods guesses bare data folders (like
    `Pack/` with no `romfs/` above it) only for Tears of the Kingdom and Elden Ring.
12. **`nro_patches` aren't recognised** by Install as mod. Use route B for those.
13. **Elden Ring:** Install as mod always leaves out `regulation.bin` (it takes it
    for a PC file). See section 7.4 and route B.
14. **Tears of the Kingdom:** data files with a version in their names
    (`...Product.121...`) are renamed to your version (`...Product.100...`) when
    installed, and KaiMods says so.
15. **Archive types:** `.zip`, `.7z`, `.rar`, `.tar`, `.tar.gz`/`.tgz`,
    `.tar.xz`, `.tar.bz2`. Up to 60,000 files and 16 GB unpacked.
16. **When the game was dumped for your version**, KaiMods checks every data path
    against `romfs_list.txt` and asks before installing a mod whose files are in
    folders the game doesn't have.

### 5.2 Route B: a ready-made library mod (with `mod.ini`)

KaiMods keeps its mods in `sdmc:/kaihen/mods/<kaiHEN folder>/<mod folder>/`. Any
folder there with a `mod.ini` and some files shows on the game's page, ready to
turn on. Use this route when you want your own name, summary and notes, for
`nro_patches`, or for undo files. The Crash mods in section 9 were shipped this way.

```
kaihen/
`-- mods/
    `-- 0100d1b006744000/               <- kaiHEN folder (lower case, ends in 000)
        `-- crash-60fps/                <- the mod's folder: short, no spaces
            |-- mod.ini
            |-- exefs_patches/29E1A37D84227147A50A18D055FBB032.ips
            |-- romfs/...               (data files, if any)
            `-- ...
```

Where each part goes when the mod is turned on:

| In the mod folder | Goes to |
| --- | --- |
| `romfs/<path>` | `sdmc:/kaihen/contents/<kaiHEN folder>/romfs/<path>` |
| `exefs/<file>` | `sdmc:/kaihen/contents/<kaiHEN folder>/exefs/<file>` |
| `romfs.bin`, `exefs.nsp` | `sdmc:/kaihen/contents/<kaiHEN folder>/` |
| `exefs_patches/<BUILD ID>.ips` | `sdmc:/kaihen/exefs_patches/<mod folder>/<BUILD ID>.ips` |
| `nro_patches/<BUILD ID>.ips` | `sdmc:/kaihen/nro_patches/<mod folder>/<BUILD ID>.ips` |
| `undo/romfs/<path>` | Installed when the mod is turned **off** (see below) |
| `mod.ini`, anything else | Not installed |

Rules for route B:

- Patch files go **directly** in `exefs_patches/` or `nro_patches/`, with no folder
  in between (KaiMods adds the mod's folder name itself).
- `.pchtxt` files are **not** converted here (only Install as mod does that).
  Ship IPS files.
- No checks or conversions happen: the files must already be exactly right.
  Run `check_mod.py` (appendix B) first.
- `undo/` is for games that keep a copy of modded data in the save (Elden Ring's
  `regulation.bin`). Turning the mod off installs the `undo/` files instead;
  after you've run the game once, **Finish** in KaiMods removes them.

`mod.ini` is one `key=value` per line:

```
name=60 fps
author=you
version=1.0
game_version=1.0.0
summary=The game runs at up to 60 fps instead of 30.
notes=A code patch for version 1.0.0 (build 29E1A37D84227147...). Tested on the console.
source=files:made-with-ai
```

| Key | What it's for |
| --- | --- |
| `name` | The name on the game's page (the folder name if missing) |
| `author`, `version` | Shown on the mod's details |
| `game_version` | The game version it was made for ("1.0.0", or "all") |
| `summary` | One or two sentences on what it does |
| `notes` | Warnings, what was tested |
| `source` | Where it came from. `files:<anything>` shows it as **Your file** |
| `undo_note` | Shown when it's turned off (mods with `undo/`) |
| `after_undo` | Shown when it's turned on again after its undo ran |

**To install:** copy the `kaihen` folder onto the top of the SD card, merging it
with the one there. Open KaiMods, open the game's page, press A on the mod.

### 5.3 Route C: by hand, without KaiMods

Copy the files straight to where kaiHEN reads them (section 2):

```
sdmc:/kaihen/contents/<kaiHEN folder>/romfs/<path>
sdmc:/kaihen/exefs_patches/<patch name>/<BUILD ID>.ips
```

To undo it, delete what you copied. KaiMods later shows such files as added by
hand and can take them over. With KaiMods installed, routes A and B are better:
they catch two mods that change the same file or the same code.

### 5.4 If your AI can only write text

Many chat AIs can't hand you a zip or a binary file. That's fine:

- **Code mods:** ask for a `.pchtxt` (section 6.5). It's plain text. Save it with
  Notepad as `something.pchtxt` (choose "All files" so it doesn't end in `.txt`),
  put it in `<Mod Name>/<PROGRAM ID>/exefs/`, zip, and install with route A.
  KaiMods makes the IPS32 file itself.
- **Data mods:** ask for the exact PC steps, or a Python script you run on your
  PC, that unpack the original file, change it and pack it again. Then put the
  result at its path under `<Mod Name>/<PROGRAM ID>/romfs/`.
- **Zipping on Windows:** right-click the `<Mod Name>` folder, **Send to**,
  **Compressed (zipped) folder**. Or use 7-Zip.

---

## 6. Code patches (Switch 1 games)

### 6.1 Is it possible for this game?

Only if the dump's `info.txt` says `kaihen_ips_patches=yes` on the line of the
code file you want to change, and the dump has `code/<file>.bin`. Switch 2 code
(ZBIC) can't be patched: for those games, everything is done through data.

### 6.2 The offset rule (the most common mistake)

**Patch offset = address in `code/main.bin` + 0x100.**

`code/main.bin` is the code as it sits in memory: its first byte is address 0.
kaiHEN counts patch offsets from the start of the NSO file, which has a 0x100-byte
header in front. So to change the instruction at address `0x109224`, the patch
writes at offset `0x109324`. `AI-README.md` and `code/main.txt` give the same
rule for your game.

If you use a disassembler that loads the NSO with a base address (Ghidra and IDA
Switch loaders often use `0x7100000000`), first take the base off:
address = shown address - base. Then add 0x100.

### 6.3 The file name

The patch file is named after the build ID of the code file it changes: the
`ips_name=` from `info.txt` (section 3.4), for example
`29E1A37D84227147A50A18D055FBB032.ips`. kaiHEN applies a patch only to the code
file with exactly that build ID, so a patch for another game version simply does
nothing. One patch file can hold many changes.

### 6.4 The IPS32 format

Use **IPS32** always (plain IPS can't reach past 16 MB):

```
"IPS32"                             5 bytes: 49 50 53 33 32
then one record per change:
  offset                            4 bytes, big-endian
  size                              2 bytes, big-endian (1 to 65535)
  the new bytes                     "size" bytes
"EEOF"                              4 bytes: 45 45 4F 46
```

- Offsets and sizes are **big-endian**; the code itself is AArch64 (ARMv8,
  **little-endian**), so the bytes of one instruction look reversed compared to
  its number (`mov w8, #1` is 0x320003E8, written `E8 03 00 32`).
- Don't use RLE records (size 0). **Not verified** whether kaiHEN supports them.
- A file named `.ips` that holds IPS32 data works (the tested Crash patches are
  like that). The format is told by the first 5 bytes.
- `ips32.py` in appendix A writes this format and adds the 0x100 for you.

### 6.5 The `.pchtxt` format, as KaiMods reads it

```
@nsobid-29E1A37D84227147A50A18D055FBB032

@flag print_values
@flag offset_shift 0x100

@enabled
// Crash Bandicoot N. Sane Trilogy 1.0.0: 60 fps
// main 0x109224: mov w8, #2 -> mov w8, #1 (present interval 2 -> 1)
00109224 E8030032
@stop
```

- `@nsobid-<BUILD ID>` says which code file the lines below are for. Required.
  Up to 8 build IDs in one file.
- `@flag offset_shift 0x100` adds 0x100 to every offset below it, so you can write
  addresses from `code/main.bin` as they are. **It must come after the
  `@nsobid` line**: KaiMods resets the shift at each `@nsobid` line. (Tested: with
  the shift above `@nsobid`, the patch silently lands 0x100 too early.) Without
  the flag, write the offsets with the 0x100 already added.
- A change is `<offset in hex> <bytes in hex>`. **Write the bytes with no spaces**
  (`E8030032`). (Tested: with spaces, `E8 03 00 32`, only the first byte is
  written and nothing warns you.) Text works too: `00123456 "Hello"`.
- `@disabled` turns the lines below it off until `@enabled`. `@stop` ends the file.
  `//` and lines starting with `#` are comments. Other `@` lines are ignored.
- This example gives exactly the same 19 bytes as the console-tested
  `29E1A37D84227147A50A18D055FBB032.ips` (checked by running KaiMods' own
  converter code).

### 6.6 Finding what to change

This is the hard part, and where AIs make things up. The rules:

1. **Start from what the game tells you.** `code/main.txt` lists the address
   ranges of `text` (code), `rodata` (constants, including strings) and `data`,
   and the names the file carries: exported functions and imports. Many games
   keep useful names (the Crash game did: `CRender::initializeEarly`,
   `CPreRenderUpdatePass::updateMotionBlur`). Many strip them.
2. **Look at the code with a disassembler.** On a PC, Ghidra (free) can load
   `code/main.bin` as a raw binary: language AArch64 little-endian (v8A), base
   address 0. Then Ghidra's addresses are `main.bin` addresses. (The
   Ghidra-Switch-Loader extension can load the NSO from `exefs/main` instead,
   with names, at a base address: see 6.2.)
3. **Typical way in:** find a string in `rodata` (a file name, an option name, a
   debug message), find the code that uses it, then the value or branch to change.
   For frame rate, look for the swap/present interval set before the game's
   graphics start; for a video, the call that plays it.
4. **Check before you change.** Before writing a patch, read the original bytes at
   that address in `main.bin` and say what instruction they are. Write them in a
   comment in the `.pchtxt` or mod notes. If the bytes don't match what you
   expected, stop: the address is wrong.
5. **Smallest change wins.** Change one constant or one branch, not whole
   functions. Fewer bytes, fewer crashes.
6. **Never guess an address.** A wrong address usually crashes the game at start,
   or worse, breaks something quietly.

### 6.7 AArch64 quick reference

Bytes as written in a patch (little-endian):

| Instruction | Bytes |
| --- | --- |
| `nop` (do nothing) | `1F2003D5` |
| `ret` (return from function) | `C0035FD6` |
| `mov w0, #0` (return 0 / false, when followed by `ret`) | `00008052` |
| `mov w0, #1` (return 1 / true, when followed by `ret`) | `20008052` |

For anything else (branches, other registers, floating-point constants) use an
assembler instead of writing bytes by hand: the Keystone engine (Python package
`keystone-engine`), or an online ARM64 converter. Branch instructions depend on
their own address, so always assemble them at the right address. Check every
encoding by disassembling it again.

### 6.8 More than one patch

- One mod can change many places (one IPS file, many records).
- Two mods that change the same bytes clash: KaiMods won't turn both on, and asks
  which one you want.
- Variants of one idea (900p, 1080p, 1440p) are best as separate mods that the
  user turns on one at a time.

---

## 7. Data mods: file formats and PC tools

### 7.1 The steps

1. Find the file in `romfs_list.txt`. Its path there (without the first `/`) is
   the path it must have under `romfs/` in the mod.
2. Get the original from the dump's `romfs/` (use `want.txt`, Pick files or Every game
   file if it isn't there, section 3.3).
3. Unpack it with the right tool (7.2), change what you want, pack it again **in
   the same format**, with the same compression.
4. Put it at `<Mod Name>/<PROGRAM ID>/romfs/<path>`, check it (appendix B), zip it,
   and install it (route A).

A mod should hold only the files it changes. Never copy the whole game.

### 7.2 Common formats and tools

**Not verified by KaiMods:** these are community tools for your PC. They change
over time, and not every tool supports every game or version. Ask the AI to say
which version of a tool it means, and check that it supports your game.

| Ending | What it is | PC tools |
| --- | --- | --- |
| `.zs` | zstd-compressed file (Nintendo's newer games; TotK needs dictionaries, 7.3) | `zstd` command-line tool; Python `zstandard` package |
| `.sarc`, `.pack`, `.bars` and others | SARC archive (a folder of files in one file) | Python `oead` (`pip install oead`), Switch Toolbox, NX Editor |
| `.szs`, `.yaz0` | Yaz0-compressed (often a SARC inside) | Python `oead`, Switch Toolbox |
| `.byml`, `.bgyml` | BYML: game data as a tree of values | NX Editor (TotK); Python `oead` (older BYML versions: **not verified** for TotK's) |
| `.aamp`, `.bgparamlist` | AAMP parameter files (Breath of the Wild era) | Python `oead` |
| `.msbt` | Message texts | MSBT Editor Reloaded, Kuriimu2, NX Editor |
| `.bfres` | Models (and often textures) | Switch Toolbox |
| `.bntx` | Textures | Switch Toolbox |
| `.rsizetable`, `.rstbl` | TotK resource size table (7.3) | NX Editor, a TotK RESTBL tool |
| `.dcx`, `.bnd`, `.bdt` | FromSoftware containers (Elden Ring) | WitchyBND |
| `.assets`, `.bundle`, `data.unity3d` | Unity games | UABEA (edit), AssetStudio (view) |
| `.pak`, `.utoc`, `.ucas` | Unreal Engine games | FModel (view), repak or UnrealPak (pack). **Not verified** that Switch Unreal games accept repacked or loose files |
| `.cpk`, `.acb`, `.awb`, `.usm` | CRIWARE archives, audio, video | CriPakTools and similar. **Not verified** |
| anything | Any file | A hex editor (HxD on Windows) to look inside |

If a format isn't listed, the AI should first look at the file's first bytes
(its "magic", like `SARC`, `Yaz0`, `BY`/`YB`, `MsgStdBn`, `FRES`) and say what it
thinks it is and how sure it is.

### 7.3 Tears of the Kingdom

Program ID `0100F2C0115B6000`, or `0400F2C0115B6000` with the Switch 2 Edition
(use the one in your dump). `AI-README.md` has KaiMods' notes for this game:
which zstd dictionary each kind of file needs, the formats, the resource size
table (with its name for your version) and the build ID code patches are known
to work on. Read them first. (Dumps from before KaiMods 1.0.3 have no notes for
the Switch 2 Edition: dump again.) What this guide adds:

- **The dictionaries with the `zstd` tool.** They're inside `Pack/ZsDic.pack.zs`
  (`pack.zsdic`, `bcett.byml.zsdic`, `zs.zsdic`; the notes say which file uses
  which):

  ```
  zstd -d ZsDic.pack.zs -o ZsDic.pack            (no dictionary needed)
  (open ZsDic.pack as a SARC and take out the three .zsdic files)
  zstd -d -D zs.zsdic  SomeFile.sarc.zs -o SomeFile.sarc
  zstd -19 -D zs.zsdic SomeFile.sarc    -o SomeFile.sarc.zs
  ```

  Compress with the same dictionary the original used. **Not verified:** that the
  game accepts files compressed by the `zstd` tool this way (it's how community
  TotK tools work, and it's the same format).
- **The size table.** A mod that changes it ships the whole table file, at the
  path the notes give. Use a TotK RESTBL tool; the size rules differ per file
  type. **Not verified** by KaiMods.
- **Files with a version number in their name** belong to that version. KaiMods
  renames them to yours when installing (rule 14 in 5.1).
- **Code patches** apply only when `info.txt` says `kaihen_ips_patches=yes` for
  your version.

### 7.4 Elden Ring (Switch 2)

Program ID `0400F5802371E000`. `AI-README.md` has KaiMods' notes for this game:
what `regulation.bin` holds and which PC tools open it, how the game keeps a copy
of it in the save and uses the higher version, the `.dcx` compression, and where
the texts and NPC scripts are. Read them there. What this guide adds (**not
verified** on the console):

- The code can't be read or patched (ZBIC): everything is done through data.
- Install as mod (route A) always leaves `regulation.bin` out (it takes it for a
  PC file). To ship a changed one, use route B (5.2): the changed file in
  `romfs/<its path>`, the put-back file (the original data with an even higher
  version, as the notes explain) in `undo/romfs/<its path>`, and an `undo_note` in
  `mod.ini` that says to start the game once, then choose **Finish**. Take the path
  from `romfs_list.txt`.

### 7.5 Other games

The same steps work for any game: find the file in `romfs_list.txt`, use a tool
that knows the format, keep the path. Look for the game's existing mods on
GameBanana: their folder layout shows which files matter, and KaiMods reads
their layouts too.

---

## 8. The workflow, step by step

**You (on the console):**

1. Dump the game for the version you have (section 3). Wait for **Ready to mod**.
2. Copy the dump folder to your PC.

**You and the AI:**

3. Give the AI the starter prompt (section 14), this guide, and `AI-README.md`.
4. Say what you want. The AI says what kind of mod it is (data, code, both),
   whether it's possible for this game, and which files it needs.
5. Give it those files. Get more with `want.txt` if needed.
6. The AI finds what to change and **shows you the evidence**: the path in
   `romfs_list.txt`, or the address with its original bytes and what they mean.
7. The AI makes the mod (or gives you the `.pchtxt`, script or steps to make it),
   in the route A layout (5.1), with a short summary, what to test, and how to undo.
8. Run `check_mod.py` (appendix B) on the mod folder with the dump folder. Fix
   every PROBLEM line.
9. Zip the mod folder. Name the zip after the mod.

**You (on the console):**

10. Copy the zip to the SD card, then KaiMods, Files, X, **Install as mod**.
    Read the notes it shows. Turn it on.
11. Close the game if it's running, then start it and test (section 11).
12. Tell the AI exactly what happened. Change one thing at a time.

---

## 9. Worked example 1: 60 fps for Crash Bandicoot (code patch, tested)

This is a real mod, tested on a Switch 2 with kaiHEN.

**The game:** Crash Bandicoot N. Sane Trilogy, version 1.0.0, a Switch 1 game.
Program ID `0100D1B006744000`, kaiHEN folder `0100d1b006744000`.
`main`'s build ID: `29E1A37D84227147A50A18D055FBB032` (from `info.txt`), and
`kaihen_ips_patches=yes`.

**The goal:** run at up to 60 fps instead of 30. (The game times movement by the
clock, not by frames, so game speed stays right. Check this for any game before
unlocking its frame rate.)

**What was found** (`code/main.txt` names functions, so this one was easy):

- In `CRender::initializeEarly`, at address `0x109224`, the game sets the screen's
  present interval to 2 (60 Hz / 2 = 30 fps).
- The original bytes there: `E8 03 1F 32` = `mov w8, #2`.
- The change: `E8 03 00 32` = `mov w8, #1` (60 Hz / 1 = 60 fps).

**The patch:** offset `0x109224 + 0x100 = 0x109324`.

```
python ips32.py 29E1A37D84227147A50A18D055FBB032.ips 0x109224=E8030032
```

The file it makes is 19 bytes:

```
49 50 53 33 32          IPS32
00 10 93 24             offset 0x109324
00 04                   4 bytes
E8 03 00 32             mov w8, #1
45 45 4F 46             EEOF
```

The same patch as a `.pchtxt` is the example in section 6.5.

**Packaged for route A** (`Crash 60 fps.zip`):

```
Crash 60 fps/
`-- 0100D1B006744000/
    `-- exefs/
        `-- 29E1A37D84227147A50A18D055FBB032.ips
```

**Packaged for route B** (how it was actually shipped):

```
kaihen/mods/0100d1b006744000/crash-60fps/mod.ini
kaihen/mods/0100d1b006744000/crash-60fps/exefs_patches/29E1A37D84227147A50A18D055FBB032.ips
```

with this `mod.ini`:

```
name=60 fps
author=KaiMods
version=1.0
game_version=1.0.0
summary=The game runs at up to 60 fps instead of 30. Game speed stays normal: the game times movement, physics and timers by the clock, not by frames.
notes=A code patch for version 1.0.0 (build 29E1A37D84227147...). On any other version it simply doesn't apply. Tested on the console.
source=kaimods
```

**By hand (route C):** `sdmc:/kaihen/exefs_patches/crash-60fps/29E1A37D84227147A50A18D055FBB032.ips`.

**Undo:** turn it off in KaiMods (or delete that folder).

Other mods made the same way for this game, each a few bytes in `main`: 1080p
(the screen buffer and window size defaults), no motion blur (blur amount 0.35 to
0), a wider field of view, skipping the logo video (a conditional branch made
unconditional: `88 04 00 35` `cbnz w8` to `24 00 00 14` `b`).

---

## 10. Worked example 2: changing a text in Tears of the Kingdom (data mod)

This shows the steps for a data mod. **Not verified on the console** by this
guide: the file names are from KaiMods' notes for TotK, and the tools are the
community's. Check every name against your own `romfs_list.txt`.

**The game:** Tears of the Kingdom 1.0.0, program ID `0100F2C0115B6000`.

**The goal:** change one line of English (US) text.

1. **Find the file.** In `romfs_list.txt`, the texts are in `Mals/`, one archive
   per language. US English is `Mals/USen.Product.100.sarc.zs` (check your list).
2. **Get it.** Add these lines to `want.txt` in the dump folder, then dump again:

   ```
   /Mals/USen.Product.100.sarc.zs
   /Pack/ZsDic.pack.zs
   ```

   Or use **Pick files** in the dump menu: press Y there and type
   `Mals/USen.Product.100.sarc.zs, Pack/ZsDic.pack.zs`.

3. **Unpack it** (on the PC, in a folder with copies of both files):

   ```
   zstd -d ZsDic.pack.zs -o ZsDic.pack
   ```

   Open `ZsDic.pack` (a SARC) with Switch Toolbox or `oead` and take out
   `zs.zsdic`. Then:

   ```
   zstd -d -D zs.zsdic USen.Product.100.sarc.zs -o USen.Product.100.sarc
   ```

   Open `USen.Product.100.sarc` (a SARC) and take out the `.msbt` that holds the
   text (the AI can search all of them for the line you want).
4. **Change it** with an MSBT editor. Keep the control codes around the text as
   they are.
5. **Pack it again:** put the changed `.msbt` back into the SARC (same name, same
   place), then:

   ```
   zstd -19 -D zs.zsdic USen.Product.100.sarc -o USen.Product.100.sarc.zs
   ```

6. **Size table:** if the unpacked archive got bigger, the resource size table may
   need a bigger entry for it (section 7.3). If the game crashes when the text
   loads, this is the first thing to check.
7. **Package it** (`New Text.zip`):

   ```
   New Text/
   `-- 0100F2C0115B6000/
       `-- romfs/
           `-- Mals/
               `-- USen.Product.100.sarc.zs
   ```

8. **Check, install, test:** `check_mod.py "New Text" <dump folder>` must say it
   **replaces** `Mals/USen.Product.100.sarc.zs`. Install as mod, turn on, start the
   game, find the text.

---

## 11. Testing checklist

Before installing:

- [ ] `check_mod.py` shows no PROBLEM lines.
- [ ] Data paths are the game's own paths (the checker says **replaces**, or
      **adds** a file on purpose).
- [ ] Code patches are named by the build ID in `info.txt` for **this** version.
- [ ] The game was dumped for the version you have (**Ready to mod**).
- [ ] You know how to undo it (turn it off in KaiMods).

On the console:

- [ ] Install it and read the notes KaiMods shows ("left out", "adapted",
      "for another version"). Anything left out that you meant to include means
      the layout is wrong.
- [ ] The mod's page shows **Code patch** and/or **Data**, as expected.
- [ ] **Settings, Mods for every game** is on.
- [ ] Close the game fully, then start it. (Changes made while the game runs apply
      the next time it starts.)
- [ ] Go to where the change shows, and test it long enough (a level, a save and
      load, a menu).
- [ ] Turn the mod off and start the game again: everything is back to normal.
- [ ] Only one new mod at a time. Play modded games offline.

What to tell the AI if it fails: exactly what you saw (black screen at start,
error at a loading screen, the change didn't show, a picture of an error), and
the notes KaiMods showed when installing.

---

## 12. Troubleshooting

**What KaiMods says** (the messages are from its source):

| KaiMods says | Why | Fix |
| --- | --- | --- |
| "This mod won't work" with "Won't work: nothing the Switch can load." | No file is in a place KaiMods reads (5.1) | Put data under `romfs/`, patches under `exefs/` |
| "...a PC mod." / "...needs a PC tool (TotK Mod Manager)" | PC files or `.tkcl` | Not usable; make a romfs mod instead |
| "Made for another version" | The version in a folder name, or the patches' build IDs, aren't your game's | Remake it for your version; take names out of folders |
| "Made for this game? It doesn't name <game> in its folders..." | No program ID folder (Switch 2 games) | Add the `<PROGRAM ID>/` folder |
| "This doesn't fit your game" / "Some files don't fit: N of its M files don't match your game..." | Data paths the game doesn't have | Fix the paths to match `romfs_list.txt` |
| "Couldn't install it: Its code patches are for another version of the game (build ...): none fits yours" | Patch named with the wrong build ID | Use `ips_name=` from `info.txt` |
| "Couldn't install it: Nothing in it can be installed" | Everything was left out | Check the layout |
| "<name> isn't an IPS patch and was left out." | File doesn't start with `PATCH` or `IPS32` | Remake it (appendix A) |
| "<name>.pchtxt was left out (no @nsobid line...)" | Missing `@nsobid-` line | Add it |
| "...was left out (line N: ... isn't hex bytes)" / "isn't an offset" | Typo in the `.pchtxt` | Fix that line |
| "Couldn't unpack it" | Damaged or half-copied archive | Copy it again; try `.zip` |
| "Elden Ring's code is stored compressed (ZBIC), which kaiHEN can't patch." | Code patch for a Switch 2 game | Not possible; use data |
| Asks which mod to keep when turning one on | Another mod that's on changes the same file or bytes | Choose; the other is turned off |
| **Needs repair** | Some of the mod's files went missing | A puts them back |

**What the game does:**

| What happens | Likely cause | What to check |
| --- | --- | --- |
| Crashes or black screen at start (code mod) | Wrong offset (0x100 forgotten, or added twice), wrong bytes, a broken branch | Offsets, original bytes at the address, assemble again |
| The mod does nothing | Patch for another build ID; data path or letter case wrong; mods turned off in Settings; game not restarted; wrong kaiHEN folder (`01...` vs `04...` with a Switch 2 Edition) | `check_mod.py` with the dump; the mod's page; Settings |
| Crashes when a level or menu loads (data mod) | File packed wrong (format, compression, dictionary); TotK size table | Unpack your file again to check it; the RESTBL |
| Something looks wrong but the game runs | The right file, a wrong value | Change one value at a time |
| The game behaves wrong after the mod is off (Elden Ring) | Data kept in the save | 7.4: the undo file and **Finish** |

---

## 13. What this guide could not verify

- kaiHEN's own source wasn't read. What it loads is taken from KaiMods' source,
  which follows kaiHEN's LayeredFS README, and from console-tested mods.
- `nro_patches`: how offsets are counted for `.nro` modules.
- Whether kaiHEN supports RLE records in IPS files (avoid them).
- Whether kaiHEN matches data paths ignoring letter case (match exactly).
- Replacing whole code files needs kaiHEN 20261128.1 or later (from a comment in
  KaiMods' source; not tested here).
- TotK: that files compressed with the `zstd` tool and the game's dictionaries
  load (expected, not tested here); the size table rules; worked example 2 as a whole.
- Elden Ring: the regulation and undo steps (from KaiMods' notes, not tested here).
- The PC tools in 7.2: names and support change over time.
- `.ips32` as a file ending: KaiMods writes it itself for converted `.pchtxt` files,
  but the console-tested patches in this guide end in `.ips`.

---

## 14. The starter prompt

Paste this into a new chat (fill in the brackets), then give the AI this guide
and `AI-README.md`. The same text is in `AI_MOD_PROMPT.md`.

```text
I want to make a mod for a game on my Nintendo Switch 2. My console runs the
kaiHEN mod loader, and I install mods with the KaiMods app. I'm not an expert,
so explain each step plainly.

I'm giving you:
1. MAKING_MODS_WITH_AI.md: the rules for kaiHEN and KaiMods mods. Read all of
   it before you answer, and follow it over anything you remember about
   Atmosphere, Yuzu, Ryujinx or PC modding.
2. AI-README.md from my game's dump: KaiMods wrote it on my console for this
   game (in sdmc:/kaihen-dump/<PROGRAM ID>/). Read it first: it has the game's
   facts (IDs, build ID, Switch 1 or Switch 2 code, what the dump holds, notes
   for the game). When you ask, I can also give you the other dump files:
   info.txt, romfs_list.txt, data files, and (Switch 1 code) code/main.bin and
   code/main.txt.

The game: [NAME], version [X.Y.Z], a [Switch 1 / Switch 2] game,
program ID [16 HEX DIGITS].
What I want the mod to do: [DESCRIBE IT, WITH NUMBERS IF THEY MATTER].
What you can do here: you [CAN / CAN'T] run Python, and you [CAN / CAN'T]
give me files to download.

How I want you to work:
1. First tell me what kind of mod this needs (data files, a code patch, or
   both), whether that's possible for this game (code patches need info.txt to
   say kaihen_ips_patches=yes), and exactly which files from my dump you need.
   Then wait for them.
2. Never guess an address, a build ID, a file path or a file format. Take them
   from my files. If something isn't in them, ask me or say you don't know.
3. Show me the evidence before you change anything: the file's path as it is in
   romfs_list.txt, or for code, the address in code/main.bin, the original
   bytes there and what instruction they are.
4. Code patches: name the file after ips_name in info.txt, and remember:
   patch offset = address in code/main.bin + 0x100. In a .pchtxt, put
   "@flag offset_shift 0x100" after the @nsobid line, and write the bytes with
   no spaces.
5. Change one thing at a time, so I can test each change.
6. Give me the mod in the "Install as mod" layout (section 5.1 of the guide):
     <Mod Name>/<PROGRAM ID>/romfs/<exact game path>
     <Mod Name>/<PROGRAM ID>/exefs/<BUILD ID>.ips   (or a .pchtxt)
   If you can't make files, give me the .pchtxt text, or a script or exact PC
   steps, and the folder tree I should build.
7. With the mod, give me: the folder tree, a one-line summary, what to test on
   the console, how to undo it, and a list of anything you couldn't check.
```

---

## 15. Appendix A: `ips32.py` (makes code patches)

Save as `ips32.py` and run it with Python 3 (from python.org; on Windows type
`python`, or `py` if `python` isn't found). It adds the 0x100 for you. It makes
exactly the console-tested Crash patch from section 9.

```python
#!/usr/bin/env python3
"""Make a kaiHEN code patch (IPS32 format) for a Switch 1 game's code.

Usage:
  python ips32.py OUT.ips ADDRESS=BYTES [ADDRESS=BYTES ...]

ADDRESS  Where the change starts in code/main.bin (or code/<file>.bin), in hex,
         exactly as code/main.txt or a disassembler (Ghidra, IDA) shows it,
         for example 0x109224. Do NOT add 0x100 yourself: this script does.
BYTES    The new bytes in file order (hex), for example E8030032.

Example (Crash Bandicoot N. Sane Trilogy 1.0.0, 30 -> 60 fps):
  python ips32.py 29E1A37D84227147A50A18D055FBB032.ips 0x109224=E8030032
"""
import sys

NSO_HEADER = 0x100  # kaiHEN patch offsets count from the start of the NSO file.


def build(changes):
    out = bytearray(b"IPS32")
    for address, data in changes:
        offset = address + NSO_HEADER
        while data:
            part = data[:0xFFFF]
            head = offset.to_bytes(4, "big")
            if head == b"EEOF":
                raise ValueError("offset 0x45454F46 can't be written in IPS32")
            out += head + len(part).to_bytes(2, "big") + part
            offset += len(part)
            data = data[len(part):]
    return bytes(out + b"EEOF")


def main(argv):
    if len(argv) < 3:
        sys.exit(__doc__)
    changes = []
    for item in argv[2:]:
        address_text, sep, bytes_text = item.partition("=")
        if not sep:
            sys.exit(f"'{item}' should look like 0x109224=E8030032")
        address = int(address_text, 16)
        data = bytes.fromhex(bytes_text)
        if not data:
            sys.exit(f"'{item}' has no bytes")
        changes.append((address, data))
    patch = build(changes)
    with open(argv[1], "wb") as f:
        f.write(patch)
    for address, data in changes:
        print(f"address 0x{address:X} -> patch offset 0x{address + NSO_HEADER:X}: {data.hex().upper()}")
    print(f"wrote {argv[1]} ({len(patch)} bytes)")


if __name__ == "__main__":
    main(sys.argv)
```

---

## 16. Appendix B: `check_mod.py` (checks a mod before you install it)

Save as `check_mod.py`. Run it on the mod folder, with the dump folder (copied
to your PC) as the second argument:

```
python check_mod.py "Infinite Stamina" "D:\dumps\0100F2C0115B6000"
```

It follows KaiMods' rules (simplified) and only reads files. It catches wrong
paths, a forgotten 0x100, patches named wrong or for another build, `.pchtxt`
mistakes, PC files and cheats. It can't tell whether the game will like the
mod: only the console can.

```python
#!/usr/bin/env python3
"""Check a mod folder before you zip it and install it with KaiMods.

Usage:
  python check_mod.py MOD_FOLDER [DUMP_FOLDER]

MOD_FOLDER   The folder you are about to zip (or an unzipped mod).
DUMP_FOLDER  Optional: the game's dump, copied from sdmc:/kaihen-dump/<PROGRAM ID>/
             (needs romfs_list.txt; info.txt for code patches).

It follows the same rules as KaiMods' "Install as mod" (source/convert.c),
simplified. It only reads files. It can't tell whether the game will like
the mod: only the console can.
"""
import os
import re
import sys

PC_EXT = (".exe", ".dll", ".asi")
CODE_NAMES = re.compile(r"^(main|rtld|sdk|subsdk\d.*|.*\.stub)$")
HEX16 = re.compile(r"^[0-9A-Fa-f]{16}$")
BUILD_ID_NAME = re.compile(r"^([0-9A-Fa-f]{16,64})\.(ips|ips32)$", re.I)
JUNK = {".ds_store", "thumbs.db", "desktop.ini"}

problems, warnings = [], []


def trim_id(text):
    text = re.match(r"[0-9A-Fa-f]*", text).group(0).upper()
    while len(text) >= 2 and text.endswith("00"):
        text = text[:-2]
    return text


def same_build(a, b):
    a, b = trim_id(a), trim_id(b)
    n = min(len(a), len(b))
    return n >= 16 and a[:n] == b[:n]


def read_dump(folder):
    dump = {"files": {}, "dirs": set(), "nso": {}, "program_id": ""}
    if not folder:
        return None
    list_path = os.path.join(folder, "romfs_list.txt")
    if os.path.exists(list_path):
        with open(list_path, encoding="utf-8", errors="replace") as f:
            for line in f:
                if line.startswith("#") or "\t" not in line:
                    continue
                size, path = line.rstrip("\r\n").split("\t", 1)
                path = path.lstrip("/").lower()
                dump["files"][path] = int(size or 0)
                parts = path.split("/")
                for i in range(1, len(parts)):
                    dump["dirs"].add("/".join(parts[:i]))
    else:
        warnings.append(f"no romfs_list.txt in {folder}: data paths can't be checked")
    info_path = os.path.join(folder, "info.txt")
    if os.path.exists(info_path):
        with open(info_path, encoding="utf-8", errors="replace") as f:
            for line in f:
                fields = dict(x.split("=", 1) for x in line.split() if "=" in x)
                if "nso" in fields:
                    dump["nso"][fields["nso"]] = fields
                if line.startswith("program_id="):
                    dump["program_id"] = line.split("=", 1)[1].strip()
    return dump


def check_ips(path, name, dump):
    with open(path, "rb") as f:
        data = f.read()
    if data.startswith(b"IPS32"):
        width, end = 4, b"EEOF"
    elif data.startswith(b"PATCH"):
        width, end = 3, b"EOF"
    else:
        problems.append(f"{name}: not an IPS patch (must start with PATCH or IPS32)")
        return
    at, records = 5, 0
    while True:
        if data[at:at + len(end)] == end:
            break
        if at + width + 2 > len(data):
            problems.append(f"{name}: cut short or missing its {end.decode()} end marker")
            return
        offset = int.from_bytes(data[at:at + width], "big")
        size = int.from_bytes(data[at + width:at + width + 2], "big")
        at += width + 2
        if size == 0:  # RLE record
            warnings.append(f"{name}: has an RLE record; plain records are safer")
            at += 3
        else:
            at += size
        if offset < 0x100:
            problems.append(f"{name}: offset 0x{offset:X} is inside the NSO header: did you forget +0x100?")
        records += 1
    match = BUILD_ID_NAME.match(name)
    if not match:
        problems.append(f"{name}: a patch must be named after the build ID (hex), like 082CE09B06E33A12....ips")
        return
    print(f"  code patch {name}: {records} change(s)")
    if dump and dump["nso"]:
        hits = [n for n, fields in dump["nso"].items() if same_build(match.group(1), fields.get("build_id", ""))]
        if not hits:
            problems.append(f"{name}: no code file of your dump has this build ID: made for another version?")
        for n in hits:
            if dump["nso"][n].get("kaihen_ips_patches") == "no":
                problems.append(f"{name}: '{n}' is Switch 2 code (ZBIC): kaiHEN can't patch it")
            else:
                print(f"    matches {n} of your dump")


def check_pchtxt(path, name):
    with open(path, encoding="utf-8", errors="replace") as f:
        lines = f.read().splitlines()
    seen_id = False
    for no, raw in enumerate(lines, 1):
        line = raw.split("//")[0].strip()
        if not line or line.startswith("#"):
            continue
        if line.lower().startswith("@nsobid-"):
            seen_id = True
        elif line.lower().startswith("@flag offset_shift") and not seen_id:
            warnings.append(f"{name} line {no}: offset_shift before @nsobid: KaiMods resets it at each @nsobid line")
        elif line.lower() == "@stop":
            break
        elif not line.startswith("@"):
            tokens = line.split()
            if len(tokens) > 2 and not tokens[1].startswith('"'):
                problems.append(f"{name} line {no}: write the bytes without spaces (only '{tokens[1]}' would be used)")
    if not seen_id:
        problems.append(f"{name}: no @nsobid-<BUILD ID> line")


def main(argv):
    if len(argv) < 2:
        sys.exit(__doc__)
    root = argv[1]
    dump = read_dump(argv[2] if len(argv) > 2 else None)
    parts_seen, title_ids, data = set(), set(), []
    for folder, _, files in os.walk(root):
        for file in files:
            full = os.path.join(folder, file)
            rel = os.path.relpath(full, root).replace(os.sep, "/")
            comps = rel.split("/")
            name, lower = comps[-1], comps[-1].lower()
            if "__MACOSX" in comps or lower in JUNK:
                continue
            title_ids.update(c.upper() for c in comps[:-1] if HEX16.match(c))
            if lower.endswith(PC_EXT) or lower.endswith(".tkcl"):
                problems.append(f"{rel}: PC file: KaiMods leaves it out")
                continue
            low = [c.lower() for c in comps[:-1]]
            if "romfs" in low:
                i = low.index("romfs")
                parts_seen.add("/".join(comps[:i]))
                data.append((rel, "/".join(comps[i + 1:]), os.path.getsize(full)))
            elif "exefs" in low:
                i = low.index("exefs")
                parts_seen.add("/".join(comps[:i]))
                if lower.endswith(".pchtxt"):
                    check_pchtxt(full, rel)
                elif lower.endswith((".ips", ".ips32")):
                    check_ips(full, name, dump)
                elif name == "main.npdm":
                    warnings.append(f"{rel}: left out (kaiHEN always uses the game's own main.npdm)")
                elif i == len(comps) - 2 and CODE_NAMES.match(name):
                    warnings.append(f"{rel}: replaces the game's whole code file (needs a recent kaiHEN)")
                else:
                    warnings.append(f"{rel}: ignored (not a code file, patch or .pchtxt)")
            elif "cheats" in low:
                problems.append(f"{rel}: cheats are not supported by kaiHEN")
            elif lower.endswith(".pchtxt"):
                check_pchtxt(full, rel)
            elif lower.endswith((".ips", ".ips32")):
                check_ips(full, name, dump)
            elif lower in ("romfs.bin", "exefs.nsp"):
                print(f"  whole image: {rel}")
            elif lower != "mod.ini" and not lower.endswith((".txt", ".md", ".png", ".jpg", ".webp")):
                warnings.append(f"{rel}: not under a romfs/ folder: KaiMods guesses bare data folders only "
                                "for Tears of the Kingdom and Elden Ring. Put it under <TITLE ID>/romfs/")
    if len(parts_seen) > 1:
        warnings.append(f"{len(parts_seen)} separate parts ({', '.join(sorted(p or '(top)' for p in parts_seen))}): "
                        "KaiMods will ask which to install")
    if not title_ids:
        warnings.append("no title ID folder (like 0100F2C0115B6000/) in the paths: Install as mod can't "
                        "preselect the game (and asks 'Made for this game?' for Switch 2 games)")
    elif dump and dump["program_id"]:
        # 01... (Switch 1) and 04... (its Switch 2 Edition) name the same game.
        same = 0x00FFFFFFFFFFF000
        want = int(dump["program_id"], 16) & same
        if not any((int(t, 16) & same) == want for t in title_ids):
            problems.append(f"title ID folder {', '.join(sorted(title_ids))} isn't this game ({dump['program_id']})")
    if data:
        print(f"  data files: {len(data)}")
    if dump and dump["files"]:
        for rel, inner, size in data:
            path = inner.lower()
            if path in dump["files"]:
                print(f"    replaces {inner}" + ("" if dump["files"][path] == size else
                                                  f"  (size {dump['files'][path]} -> {size})"))
            elif "/" not in path or path.rsplit("/", 1)[0] in dump["dirs"]:
                print(f"    adds     {inner}  (new file in a folder the game has)")
            else:
                problems.append(f"{rel}: the game has no folder '{inner.rsplit('/', 1)[0]}': wrong path?")
    for w in warnings:
        print("WARNING:", w)
    for p in problems:
        print("PROBLEM:", p)
    print("Result:", "fix the problems above" if problems else "looks right for KaiMods (now test it on the console)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
```
