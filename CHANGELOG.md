# Changelog

Newest first. Each release has its version and date, then what was added,
changed and fixed. The version is `APP_VERSION` in the `Makefile`.

## 1.0.3 (2026-12-12)

### Added

- **A mod's QR code**: Y on a mod's page (GameBanana or Nexus Mods). One
  scan opens KaiMods' phone page with the mod on it: tap Open to download
  it from the site, then Send. The file installs on the Switch by itself,
  for that game, while the box shows it arriving. X shows a code for the
  mod's own page instead. The mod's page says so in its How to install box
  (Or with your phone: press Y...; a tap there shows the code too), and the
  tour's and Your phone's pages explain it first.
- **The phone stays linked**: the phone page starts with KaiMods and keeps
  its address after a restart, so a saved bookmark (or home-screen icon)
  keeps working. Files, Your phone, Y (New code) makes a new one. The page is
  cleaner, has light and dark modes, and shows the first pictures with the
  rest under More.
- **Verified for every Tears of the Kingdom version**: the Verified tab
  lists the mods checked on a PC for the version you have (1.0.0 to 1.4.3),
  with only the files for it. Before, it was there on 1.0.0 only.
- **Build stamp**: About and the log say when this copy of KaiMods was
  built, to tell two builds of one version apart.
- **What's new**: after an update, KaiMods shows what changed once, in a
  few pages (the phone's QR code, the dump menu, themes and the rest).
  Settings, Tour shows it again, or the welcome tour, whose pages now say
  how the QR code and the dump menu work.
- **The version by the name** at the top left (KaiMods v1.0.3), instead of
  the bottom line.
- **Download speed**: a download shows its speed and the time left.
- **Your phone on a PC**: open the short address (for example
  `192.168.1.20:8090`) and type the 6-digit code shown on the Switch,
  instead of a long address. After 10 wrong codes, the page stops taking
  codes until Y, New code. The phone page now links GameBanana mods too.
- **Category filter** in Get mods, with the sites' own categories for the
  game (GameBanana's, and Nexus Mods' with how many mods each has; Verified
  uses its mods' categories). The site sends only that category's mods.
- **Transfer box**: while files move over the USB cable, a box at the
  bottom right shows the file moving now, how far it is, and the last things
  the PC did (received, sent, deleted, moved, renamed, new folder, failed).
  It goes a second after nothing moves.
- **One dump button**: ZR on a game opens the dump menu: Quick dump, Every
  game file, Pick files and Code of several games. Each says what it needs
  (a game's files need it started holding R).
- **Pick files** (dump menu, while the game runs): the game's files folder
  by folder, from its dump's list (made first if there isn't one). Tick
  files and whole folders (A, X), or type names (Y: `zonai`, `*.bfres`,
  `Pack/Actor/`); the bottom line counts the files picked and their size.
  They're added to `want.txt` and dumped.
- **Code of several games** (dump menu): tick the games (X ticks every game
  not dumped for its version) and their code is dumped one after another.
  Switch 2 games are skipped. Its text is shorter: only code is dumped
  there; a game's other files need it running.
- **Remove all mods** (Settings, last row, asks first): every mod of every
  game is turned off and deleted, with the folders they used. Files added by
  hand stay. A mod still putting a save back (Elden Ring) stays until it's
  finished.
- **Themes**: Settings, Themes (was Mode and motion) adds Mario, Zelda and
  Pokémon colours beside the plain grays, each dark or light.
- **Touch**: tap L or R at the top to change tabs from any page. A tap
  outside the filter box closes it. A tap on the K closes KaiMods (back to
  the homebrew menu).

### Changed

- **The right stick scrolls** instead of ZL and ZR: a mod's page, text
  files and the log line by line; lists (games, mods, Get mods, folders and
  the lists in questions) a page at a time. ZL and ZR keep Filter, Order and
  Dump.
- **Faster on the console's CPU**: building a mod, reading the mod list and
  USB transfers run on the console's other CPU cores, so the screen's own
  core is left to drawing and the buttons. Pictures load three at a time
  instead of one. The log says which cores KaiMods got (**cores:**).
- **Switch mods only**: GameBanana and Nexus Mods list only mods whose
  files were found to load on Switch (Filter, Show: Everything lists the
  rest). A mod's page hides its files that aren't for Switch and says how
  many. Mods still being checked show once they're found to work.
- Wii U (Cemu) mods are told apart from Switch ones (`content/` and `aoc/`
  folders, Wii U title IDs, descriptions about Cemu only) and marked
  "made for Wii U (Cemu), not Switch". `.bnp` files are read like the
  other archives.
- The filter no longer has a Version line: mods for every version are
  listed, and each is still marked when it was made for another one.
- Tears of the Kingdom's code patches are checked for every version from
  1.0.0 to 1.4.3 without a dump of the game (KaiMods knows their builds).
- Settings, **Mode and motion**: the background picture and dimming are gone
  (and Files' Use as wallpaper). A picture set before is removed from the SD
  card.
- Dumps are KaiMods' own by name: the record is `kaimods-dump.ini` and the
  log `kaimods-dump-log.txt`. A dump's older `dumptruck.ini` is still read.
- Every file received over the cable is offered to install (when it's a
  mod), even when several come in quick succession.

### Fixed

- The phone page (and FTP) could stop answering after the console slept or
  its Wi-Fi dropped, until KaiMods was restarted. They now listen again when
  the network comes back, with the same address and code. The log says when
  a phone first opens the page. While the Wi-Fi is down, the address at the
  top no longer shows `1.0.0.127`.
- Installing a mod no longer freezes the screen: the progress keeps moving
  while a big mod is read and built.
- A Wii U mod sent from the phone (like a `.bnp` for Cemu) was marked as
  working and then failed to install; it's now marked as made for Wii U.
- A file the PC announced but never sent (a cancelled copy, a pulled cable)
  no longer leaves an empty file behind.
- Pulling the cable mid-copy no longer leaves the top bar saying a file is
  still moving.
- The mod kit's `AI-README.md`:
  - Tears of the Kingdom's notes are written for the Switch 2 Edition too.
  - From 1.4.0 it names the size table as the game does (`Nin_NX_NVN`).
  - It says Install as mod names the mod after its folder and doesn't read a
    `mod.ini`, and shows the ready-folder way that does.
  - It puts a code patch under the game's ID folder.
  - It explains `.pchtxt`'s two silent traps.
  - It mentions Pick files and Every game file (the dump menu) and the
    longer AI guide in `docs/`.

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
