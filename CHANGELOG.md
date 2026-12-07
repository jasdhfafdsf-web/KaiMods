# Changelog

Newest first. Each release has its version and date, then what was added,
changed and fixed. The version is `APP_VERSION` in the `Makefile`.

## 1.0.2 (2026-12-07)

### Changed

- KaiMods draws at 60 frames a second (it asked for 120 before).

### Fixed

- Pressing **+** goes back to the homebrew menu from every tab. 1.0.1 still
  crashed on the way back, most often from Files or Settings. KaiMods now
  waits for the GPU to finish drawing before it closes the screen, and leaves
  the rest of the screen's shutdown to the system in its usual order.

## 1.0.1 (2026-12-07)

### Fixed

- Pressing **+** now goes back to the homebrew menu. Before, the console
  could close KaiMods with an error instead. KaiMods now closes the screen
  itself before it quits.
- The log records each step of quitting (lines starting **exit:**).

## 1.0.0 (2026-12-06)

The first public release.

### Mods

- **Get mods** for every game: GameBanana and Nexus Mods side by side (L/R),
  plus a **Verified** tab for Tears of the Kingdom 1.0.0.
- Every mod is sorted into **Works with kaiHEN**, **Not sure** and **Won't
  work**, with the reason, by looking at what's inside it before you
  download.
- Mods are checked against your own game's files when the game is dumped, so
  mods made for another version are marked **Other version**.
- Filters for mods (version, works or not, DLC) and an order list (most
  downloaded, newest and more).
- A mod's pictures, full screen, with swipes.
- Install, turn on and off, and delete (−) mods. Conflicting mods and code
  patches that change the same bytes are caught before they're turned on.
- Reads Atmosphère, emulator, kaiHEN and bare romfs layouts; turns `.pchtxt`
  patches into IPS32 files for your game's build.
- Nexus Mods account: add your API key to look inside Nexus mods (and
  download them with Premium).

### Games

- Your games, with filters (system, DLC, dumped, version, mods) and orders.
- **Dump for modding** (ZR): the game's file list, a few key files and a
  guide; **Every file** copies the game's data files to build mods from. A
  green **Ready to mod** mark when it's done for your version.
- **Mods for every game**: turn kaiHEN's mod loading off and on without
  uninstalling anything.

### Files

- SD card and USB drives (FAT32, exFAT, NTFS and ext4; writes to FAT32 and
  exFAT): copy, move, rename, delete, new folder, view pictures and text,
  and **Install as mod** on archives and folders.
- **Your PC over the cable (MTP)**: the Switch shows up like a phone, with
  SD card, kaiHEN mods and External Storage.
- **FTP** on your network, and a **phone page** (scan a code) to send mods
  from your phone and save screenshots to it.
- When a mod arrives by any of these, KaiMods offers to install it.

### Safety

- Copies are written under a temporary name, checked byte for byte, then
  renamed; a move deletes the original only after that check.
- Free space is checked before writing.
- `Nintendo/`, kaiHEN's own files, `hbmenu.nro` and KaiMods itself can't be
  deleted or overwritten from Files.
- Each step of turning a mod on is written to a journal first, so if the
  console turns off partway, the next start puts everything back.
- Files replaced by a mod are kept and put back when it's turned off.

### Looks and controls

- Dark and light mode, a picture as the background with dimming, and full or
  reduced motion.
- Touch everywhere: tap, drag to scroll with flicks, swipe between tabs and
  pictures, drag a page right to go back.
- Up to 120 frames a second, drawn on the GPU.
- A short tour the first time it opens (Settings, Tour shows it again).
