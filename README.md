# KaiMods

The mod manager for Switch 2 with kaiHEN, all on the console: browse
GameBanana and Nexus Mods, see at a glance which mods work with kaiHEN,
download and install them, turn them on and off, and play. It never changes a
game's own files: kaiHEN lays the mods over the game when it starts, and
turning a mod off takes it away again.

Dumping for modding is built in: **ZR** on a game in Your games. KaiMods then
checks mods against your own copy's files, so what it offers fits the version
you have. Dumping first helps but isn't needed (see **Dump for modding**
below).

<table>
  <tr>
    <td width="50%"><img src="screenshots/01-games.png" alt="Your games"><br><b>Your games</b>: what's dumped, DLC and mods at a glance</td>
    <td width="50%"><img src="screenshots/12b-gamebanana.png" alt="Get mods"><br><b>Get mods</b>: GameBanana and Nexus Mods, sorted by what works with kaiHEN</td>
  </tr>
  <tr>
    <td width="50%"><img src="screenshots/02-game-page.png" alt="A game's page"><br><b>A game's page</b>: turn mods on and off with one press</td>
    <td width="50%"><img src="screenshots/07-mod-page.png" alt="A mod's page"><br><b>A mod's page</b>: every file checked, with clear install steps</td>
  </tr>
  <tr>
    <td width="50%"><img src="screenshots/16-files.png" alt="Files"><br><b>Files</b>: SD card, USB drives, your PC and your phone</td>
    <td width="50%"><img src="screenshots/18d-games-light.png" alt="Light mode"><br><b>Dark or light</b>, a picture as the background, and touch everywhere</td>
  </tr>
</table>

## What it does to your console

KaiMods is open source (GPLv2 or later), and every `KaiMods.nro` on the
Releases page is built from this source with the commands under **Building**.
Each release lists the SHA-256 of its `.nro`, so you can check that your
download is the same file.

- **Your games and saves are only read.** Games are opened read-only for
  dumping; saves are opened read-only. KaiMods never changes a game's own
  files, system files or the console's memory.
- **It writes only to the SD card**, and to a USB drive when you copy to one
  in Files: mods into `sdmc:/kaihen/`, dumps into `sdmc:/kaihen-dump/`.
  In Files, `Nintendo/`, kaiHEN's own files and `hbmenu.nro` can't be
  deleted, renamed or written into.
- **On the internet it talks only to GameBanana and Nexus Mods** (their
  sites, pictures and downloads). No accounts, no tracking, no analytics. Your
  Nexus API key, if you add one, stays on the SD card and goes only to
  Nexus Mods.
- **On your own network**, while KaiMods is open: an FTP server on port 5000
  (any user name, no password) and the phone page on port 8090 (its address
  has a random key). Over the USB cable, the PC sees the SD card as it does a
  phone (MTP). Nothing of these goes through the internet.

## Install

You need a Switch 2 with kaiHEN and hbmenu.

1. Download the newest release's zip (for example `KaiMods-1.0.3.zip`) from
   the Releases page.
2. Copy the `switch` folder from it onto the top level of the SD card,
   merging it with the one there. The app ends up at
   `sdmc:/switch/kaimods/KaiMods.nro`.
3. Open **KaiMods** from hbmenu.

**Updating it over the cable:** with KaiMods open and the Switch plugged into
the PC, copy the new `KaiMods.nro` into **SD card**, `switch`, `kaimods` and
choose **Replace**. KaiMods keeps running; close it and open it again to get
the new one. This works because KaiMods copies its own few built-in files to
`sdmc:/kaihen/mods/.cache/app` when it starts and doesn't keep its `.nro`
open.

### The tour

![The tour's first page](screenshots/00-tour-first-start.png)

The very first time KaiMods opens, a short tour comes up: four pages on
what KaiMods does, getting mods, dumping a game (step by step), and getting
mods with your phone through a mod's QR code, or from a PC (step by step). A (or a swipe, or a tap on its
dots) goes through it, B goes back a page, and + skips it. It's kept as seen as soon as it shows, so it never comes back by
itself, even if KaiMods is closed halfway. After an update, a shorter tour
shows what's new in that version, once. **Settings, Tour** shows either again
whenever you like.

## How it's laid out

Three tabs, switched with L and R:

| Tab | What it does |
| --- | --- |
| **Games** | Your games. A opens a game's page, Y goes straight to its Get mods, ZR dumps it for modding, X dumps every game's code, ZL filters the list. |
| **Files** | The SD card, External Storage (a USB drive) and Your phone. Copy, move, rename, delete, make folders, view pictures and text, and install an archive or folder as a mod. |
| **Settings** | Mods for every game on/off, your Nexus Mods account, kaiHEN's mod loader, dark or light mode and how pages move, the log, the tour, about. |

The top bar shows the FTP address at the left, next to KaiMods, and whether a
PC is connected at the right (see **Your PC and FTP** below). Tap **L** or
**R** there to go to the tab before or after from any page, and tap the **K**
to close KaiMods and go back to the homebrew menu (as + does).

**A game's page** has everything for that game: its mods with on/off
switches (A), details (X), **Get mods** (Y), and a card that says whether the
game was dumped for the version you have.

A mod's switch always shows what's really on the SD card:

- **Needs repair**: some of its files went missing (deleted by hand, or a
  copy that failed). A puts them back; you can also turn it off.
- **Leaves when the game closes**: you turned it off while the game was
  running (hbmenu opened by starting a game with R held). The SD card won't
  let go of files the game has open, so they wait in a list; KaiMods removes
  them the next time it starts outside the game. The mod is off and never
  comes back on by itself.
- When the game is running, its page says so: changes apply the next time you
  start it.

Nothing waits for the internet: lists and mod pages open at once and fill in
as the sites answer, with a spinner where something is coming. B always
works.

### Filtering your games

![Your games, filtered](screenshots/01a2-games-filter-set.png)

**ZL** on Your games opens the filter. A (or a tap) on a line opens a
drop-down list of its choices: pick one with A (or a tap), B closes the list
without changing it. A on **Name has** types a name, X puts every line back,
B closes the filter.

| Line | Choices |
| --- | --- |
| Name has | any part of the game's name |
| System | Every game, Switch 1 games, Switch 2 games (Switch 1 games with a Switch 2 Edition count as both) |
| DLC | With or without, With DLC, Without DLC |
| Dumped | Any, Ready to mod, Dump again, Not dumped |
| Version | Any, Updated, Base version only |
| Mods | Any, Has mods, Mods turned on |
| Order | Running first then A to Z, A to Z, Most mods |

The filter pill says how many games are shown (**Filter · 2 of 4**), and
KaiMods remembers it. A game's page says its version, Switch 1 or Switch 2,
and how many DLC you have; games with DLC have a **DLC** mark on their box.

## Get mods

![Nexus Mods](screenshots/12d-nexus.png)

Get mods has a tab for each place mods come from. **L** and **R** switch
between them:

| Tab | What's in it |
| --- | --- |
| **Verified** | Mods checked on a PC for your exact version, with only the files for it (Tears of the Kingdom, every version from 1.0.0 to 1.4.3). Only shown when there are some. |
| **GameBanana** | Every mod GameBanana has for the game. |
| **Nexus Mods** | Every mod Nexus Mods has for the game (adult mods are left out). |

On GameBanana and Nexus Mods, the list is sorted into three areas:

- **Works with kaiHEN** (green): KaiMods looked at what's inside and found
  files kaiHEN loads for your version. **Should work** (blue) means the mod
  says so but its files couldn't be seen yet.
- **Checking** / **Not sure**: still being looked at, or the site couldn't
  show what's inside (an archive inside an archive, for example). KaiMods
  checks it properly once it's downloaded.
- **Won't work with kaiHEN** (red): with the reason on each mod.

Each mod is checked against kaiHEN's own rules (its LayeredFS README):

| kaiHEN can load | kaiHEN can't load |
| --- | --- |
| `romfs/` files that replace or add game data, and `romfs.bin` | PC mods: `.exe` and `.dll` files, ReShade, script extenders, BepInEx, SMAPI, `.asi` |
| `exefs/` code files and `exefs.nsp` | Mod manager packages that need a PC tool (TotK Mod Manager, TKCL) |
| Code patches (`.ips`, `.ips32`, `.pchtxt`) for your game's build | Save files and save editors |
| Atmosphère, emulator and kaiHEN folder layouts (KaiMods converts them) | Cheats (kaiHEN has no cheat engine) |
| | Files made for another version of the game (shown as **Other game version**) |

GameBanana lists what's inside each archive, so KaiMods runs those paths
through the same converter that installs mods: what it says is what you get.
Nexus Mods only shows that to members: without an account, KaiMods sorts
Nexus mods by what each one says about itself and its files. With your Nexus
API key (below), it looks inside them too.

What KaiMods found is kept on the SD card
(`kaihen/mods/.cache/compat/`), so lists open already sorted next time.
While few mods that work have turned up, KaiMods loads more pages by itself.

**Mods for the version you dumped.** When a game is **Ready to mod** (dumped
for the version you have), every mod's files are checked against your game's
own file list, not just its name. A mod whose files don't match is marked
**Other version** with how many files are off ("made for another version:
229 of 296 files don't match your game"); one that matches says **fits your
dumped game**, and the page title says **checked against your dump**. A dump
for an older version isn't used: the game says **Dump again**.

### Filtering mods

![Get mods' filter](screenshots/12b3-mods-filter-all.png)

**ZL** in Get mods opens its filter:

| Line | Choices |
| --- | --- |
| Show | **Works and not sure** (the usual), Works only, Everything (with Won't work) |
| DLC | Any, Hide DLC mods, Only DLC mods (going by each mod's name and description) |
| Category | **Every category**, or one of the site's own for the game (GameBanana: Gameplay, Models, UI, Sounds...; Nexus Mods: Gameplay, Visuals and Graphics, Armour...), most mods first, with how many each has |

Mods for every version of the game are listed (each is still marked **Other
version** when it was made for another one). A category asks the site for
that category's mods only; Verified uses its own mods' categories. A tap
outside the filter's box closes it (keeping what you picked).

The line under the title says how many mods the filter hides, and the pill is
lit while the filter isn't the usual one. X puts it back.

**Freedom:** nothing is out of reach. Set the filter to **Everything**, open any mod in **Won't work** and press A: KaiMods says
what it found and asks; **Try anyway** downloads it and installs whatever
kaiHEN can load from it. The same goes for a file made for another version or
a PC-looking mod installed from Files: KaiMods tells you, then lets you
choose.

| Button | In Get mods |
| --- | --- |
| L / R | Site |
| Up / Down, Left / Right | Move (Left/Right jump 4) |
| A | Open the mod's page; on it, A installs the chosen file |
| Y / X | Search / clear the search (on a mod's page, Y shows its QR code) |
| ZL | Filter |
| ZR | Order: a list to pick from (most downloaded or endorsed, recently updated, newest...) |
| − | The game's name on that site, when the site calls it something else |
| B | Back |

A mod's page lists every file with its own verdict, the best one chosen.
After installing, KaiMods asks whether to turn it on and shows it on the
game's page.

**A mod's QR code.** Y on a mod's page shows a QR code that opens the mod's
own page on Nexus Mods or GameBanana in your phone's browser: download the
file there. Under the code are the phone page's short address and code (see
**Your phone**): open it on the phone to send the file back, and KaiMods
asks to install it. For a PC, it shows the mod's short address.

**A mod's pictures.** A mod's page shows its first picture, with how many
it has. Tap it (or X) to see them all, the whole screen each, as large as
the site has them. Left and right, L and R, or a swipe go from one to the
next, sliding like a phone's photos; B goes back to the mod.

![A mod's pictures, the whole screen each](screenshots/07b-mod-pictures.png)

### Nexus Mods account

![Settings](screenshots/18-settings.png)

Browsing Nexus Mods needs nothing. To let KaiMods look inside Nexus mods (and
download them, with Premium):

1. On nexusmods.com, open your account settings, **API Keys**, and copy your
   **Personal API Key**.
2. Save it in a text file named `nexus_apikey.txt` in `sdmc:/kaihen/mods/`
   (on the PC, or over FTP to `/sd/kaihen/mods/`).
3. In KaiMods, **Settings**, **Nexus Mods account**, A. KaiMods checks the
   key with Nexus and shows your name and whether you're Premium.

Nexus gives download links to apps only for **Premium** members (their rule,
not KaiMods', and KaiMods doesn't get around it). Without Premium, or without
an account, KaiMods still lists, sorts and checks Nexus mods; to install one:

1. Open the mod's page on nexusmods.com on your phone or PC and download the
   file there (Nexus' free downloads need a free account). Easiest: with
   **Your phone**'s page open on your phone (see **Your phone** below), open
   the mod in KaiMods and the phone page shows **Open on Nexus Mods**, a link
   straight to it.
2. Send the file to the Switch: from the phone page (**Choose files**), over
   the USB cable (the Switch shows up on the PC), or over FTP to
   `ftp://<address>:5000/sd`.
3. KaiMods asks whether to install it as soon as it arrives (**Install
   now**). Or later: in **Files**, open the file and choose **Install as
   mod**.

## Your own mod files

Copy mod archives (.zip .7z .rar) or folders anywhere on the SD card or
External Storage: over the USB cable, over FTP, or with Copy in Files. In
**Files**, open the file (or press X on it) and choose **Install as mod**, then
the game: KaiMods converts and installs it. kaiHEN doesn't need any special
folder for this. Mods for a Switch 2 game normally name that game's title ID in their
folders; when one doesn't, it may be a PC mod, and KaiMods asks before
installing it. When the game was dumped for modding, KaiMods checks the
mod's paths against your game's files and asks before installing one whose
files are in folders the game doesn't have.

KaiMods reads any layout: Atmosphère (`atmosphere/contents/<id>/romfs`),
emulator (`<mod>/romfs`, `<mod>/exefs/*.pchtxt`), kaiHEN and bare romfs
folders. It turns `.pchtxt` patches into IPS32 files named by your game's
build ID and leaves out patches for other versions. A download with several
parts shows a list, with the right ones chosen; **Choose parts** lets you pick
others. For your own files made for another TotK version, it renames TotK's
versioned data files to your version and says so.

Two mods that replace the same file can't be on at the same time, and neither
can two code patches that change the same bytes of the game's code: KaiMods
asks which one you want, and turns the other off first. Files or old patch
folders you copied by hand show up on the game's page, and KaiMods can manage
them.

## Dump for modding

ZR on a game (in Your games, or on its page) opens the dump menu: **Quick
dump**, **Every game file**, **Pick files** and **Code of several games**. A
dump holds what making mods needs, in `sdmc:/kaihen-dump/<program ID>/`:

- the program code of a Switch 1 game, unpacked for reading, to make code
  patches (Switch 2 games' code can't be read on this console);
- a list of the game's data files, their names and sizes: Get mods checks
  mods against it;
- a few small files mods are built on (archive headers, size tables);
- `AI-README.md`, a guide to making mods from the dump, for you or an AI.

**Pick files** (while the game is running) shows the game's files folder by
folder, from the list its dump made (KaiMods makes the list first if there
isn't one yet). A opens a folder or ticks a file, X ticks a whole folder, Y
types names, parts of names or paths (`zonai`, `*.bfres`, `Pack/Actor/`), and
the bottom line says how many files are picked and their size; + dumps them,
on top of the list and the key files. The picks are added to `want.txt` next
to the dump, which you can also edit by hand. **Code of several games** lists
every game to tick (X ticks the ones not dumped for their version yet) and
dumps their code one after another: Switch 2 games (whose code can't be read)
are skipped, and B stops it. The record of each dump is `kaimods-dump.ini` (older dumps'
`dumptruck.ini` is still read).

**Every game file** (in the dump menu) also copies the game's data files to the
SD card, to build mods from (it checks the free space first, and a stopped copy
carries on where it left off). Either way, **a dump isn't a copy of the
game**: it can't be played or installed. Dumping only reads: the game is
never changed. Dumps are for modding your own games: don't share them.

The data file list can only be read from inside the game: start it while
holding R (hbmenu opens inside it), open KaiMods, and press ZR on the game
(it says **Running**). A game dumped cleanly for the version you have gets a
green **Ready to mod** mark; **Dump again** (amber) means it was updated since.

## Deleting a mod

**−** on a mod on the game's page (or X, then **Delete**): it's turned off and
deleted in one step. If the game is running, files it has open are removed
the next time KaiMods starts outside the game (see **Leaves when the game
closes** above).

## Mods for every game

Settings, **Mods for every game** turns kaiHEN's mod loading off and on
without uninstalling anything (it's `[layeredfs] enabled` in
`sdmc:/kaihen/kaihen.ini`). kaiHEN reads it when it starts, so restart the
console after changing it; Settings says so.

## Files

- **SD card** and **External Storage**: press A to open a folder, view a picture or a
  text file, or install an archive. X shows what you can do: Install as mod,
  Copy, Move, Rename, Delete and New folder.
  After Copy or Move, open the folder it goes to and press Y (- cancels).
- Copies are written under a temporary name, checked byte for byte, then
  renamed. A move deletes the original only after its copy checked out. Free
  space is checked first. `Nintendo/`, kaiHEN's own files, `hbmenu.nro` and
  KaiMods itself can't be deleted, renamed or written into. (From a PC,
  KaiMods' own `.nro` can be replaced with a new copy: see Install.)
- External Storage: connect a drive to your Switch 2 (FAT32, exFAT, NTFS,
  ext4). KaiMods writes to FAT32 and exFAT drives up to 2 TB; NTFS and ext4
  are read only. L and R switch between the SD card and External Storage.

## Your PC and FTP

Both are on whenever KaiMods is open: nothing to turn on or off.

- **USB cable (MTP)**: plug the Switch into a PC and it shows up like a phone,
  as **Nintendo Switch 2**, with **SD card**, **kaiHEN mods**
  (`kaihen/contents`) and **External Storage** (when a drive is connected).
  Windows: File Explorer, under This PC. Mac: an MTP app such as OpenMTP. The
  top right of KaiMods says **PC connected**, or how far a copy has got. When
  a file arrives, KaiMods says so and refreshes the folder or the game's mods.
  While files move over the cable, a box at the bottom right shows the file
  moving now and how far it is, and the last things the PC did (Received,
  Sent, Deleted, Moved, Renamed, New folder, Failed). It goes by itself a
  second after nothing moves. A file the PC announced but never sent (a
  cancelled copy, a pulled cable) doesn't leave an empty file behind.
- **FTP**: the address is at the top left, next to KaiMods (for example
  **FTP 192.168.1.20:5000**). Any user name, no password. `/sd` is the SD
  card, `/usb` External Storage (when a drive is connected), `/album` and
  `/album-sd` the screenshots and videos in console memory and on the SD card
  (read only). **FTP: no network** means the console isn't on a
  network; it picks the address up by itself once it is.

**A mod arrives: Install now?** When a mod archive (.zip, .7z or .rar)
comes in over the cable, FTP or the phone page, KaiMods asks **Install now**
or **Later**, once nothing else is going on (not during a download, a copy,
or while the file is still coming in). Install now goes straight to
installing it, as **Install as mod** in Files does; Later leaves it where it
is. Other files just get a note.

![A mod arrived](screenshots/52-mod-arrived.png)

## Your phone

![Your phone](screenshots/53-phone.png)

**Files, Your phone** shows a QR code. On a phone on the same Wi-Fi, point
the camera at it and open the link. On a PC (or to type it), open the short
address under it (for example **192.168.1.20:8090**) and enter the 6-digit
code shown with it. After 10 wrong codes, the page stops taking codes until
**Y, New code**. The page that opens, in the phone's own browser (nothing to
install):

- **Send a mod to your Switch**: choose files on the phone. They go to
  `sdmc:/Downloads`, and KaiMods asks whether to install each mod. A name
  that's taken gets `(2)`, `(3)` and so on; nothing is overwritten.
- **Album**: the Switch's screenshots and videos, newest first. Tap one to
  open it, or **Save** to keep it on the phone.
- **Open on GameBanana** / **Open on Nexus Mods**: while a mod's page is
  open in KaiMods, the phone page links to it, so you can download it there
  (on Nexus, with a free account) and send it straight back (see **Nexus
  Mods account** above).

The page works only on your own network, while KaiMods is open (from the
first time you open Your phone until KaiMods closes); nothing goes through
the internet. Its address has a random key in it, made new each time it
starts and with **Y, New code**: an old address, or one without the key or
the right code, gets nothing. Once the phone has the page open, Your phone says
**Connected** and shows what it's sending. The page uses port 8090.

## Themes: colours, dark or light, and motion

![Themes](screenshots/18b-look.png)

KaiMods is black, white and gray, or in a game series' colours. **Settings,
Themes**:

- **Theme**: **Plain** (the grays below), **Mario** (red, blue, coin yellow,
  pipe green), **Zelda** (Hylian gold, forest green, Sheikah blue) or
  **Pokémon** (the logo's yellow and blue, the Poké Ball's red). Each has a
  dark and a light set, kept soft and easy to read.

- **Mode**: **Dark** (charcoal and dark gray with soft white text: no pure
  black or glaring white, easy on the eyes in a dark room, still easy to
  read) or **Light** (white and light gray, black text). Left and right, A,
  or tap the one you want. Every screen changes at once.
- Switches and marks are in the same grays. A switch that's on is bright
  (white in Dark, black in Light) with its knob to the right; off, it's gray
  with its knob to the left. Marks such as **Ready to mod**, **Dump again**
  and **Won't work** are told apart by their words.

![Light mode](screenshots/18c-light.png)

![The Games screen in Light mode](screenshots/18d-games-light.png)

- **Motion**: **Full**, pages slide like a phone's and follow your finger
  (see **Touch** below); **Reduced**, pages fade in place and nothing moves
  with your finger (a long or quick drag to the right still goes back).

The theme, the mode and the motion are kept for next time.

## Touch

The touchscreen works like a phone's:

- **Tap** something to press it, once: a game opens, a tab opens, a mod's
  row opens its details and its switch turns it on or off, a menu line is
  chosen.
- Everything you can see can be tapped: the button signs in the bottom bar
  (**A Open**, **B Back**, **ZL Filter** and the rest), the L and R pills,
  the answers in a question (such as **Delete** and **Cancel**), the tabs at
  the top, the site tabs in Get mods, the **<** and **>** arrows in the
  filters, the Dark and Light switch, and the K at the top left (it closes
  KaiMods). While your finger
  is on something, it's shaded, so you can see what a lift will press.
- **Drag** a list (games, mods, Get mods, files, pictures, text, the log,
  a mod's files) to scroll it; it follows your finger. A drag never presses
  anything. Let go with a flick and it keeps going for a moment, slowing
  down; touch it to stop it.
- **Pages slide like a phone's.** A page you open comes in from the right
  over the one before; going back, it slides away again.
- **Swipe sideways on the tabs**: the next tab comes in beside the one
  you're on and follows your finger. Let go past a third of the way (or
  flick) and it turns; not far enough, and it slides back.
- **Drag a page to the right to go back**, as B does: the page under it
  shows as you pull. Let go far enough (or flick) and it goes; else it
  slides back. In Get mods, start at the left edge (elsewhere there, a
  swipe changes the site).
- In the picture viewer, a mod's pictures and the tour, a swipe goes to the
  next or the one before.
- During a download or a copy, tapping **Cancel** (B) stops it.

![A finger on a game: it's shaded until the finger lifts](screenshots/41-touch-pressed.png)

![A game's page pulled to the right: Your games shows under it](screenshots/50b-slide-drag-back.png)

Prefer no sliding? **Settings, Themes, Motion: Reduced**.

## Smooth

KaiMods draws with the console's GPU at 60 frames a second. It keeps doing
so while it's open and in front, even when nothing moves, for 5 minutes after
the last change: a resting screen took a tenth of a second to wake up, so a
page slid a little, stopped, then jumped. The log says how many frames a
second it got (for example `frames: 60 a second`). Where the GPU can't start,
it draws on the CPU instead, looking the same, and only while something
moves.

## If the console turns off during an install

Each step of turning a mod on is written to a small journal first: a file
moved aside, and a file being copied in. If the console turns off partway
through, KaiMods undoes the unfinished steps at the next start, so files that
were moved aside come back and nothing half-copied is left behind.

## Where things are

| Path | What |
| --- | --- |
| `sdmc:/kaihen/mods/<game folder>/<mod>/` | your mods (downloads and ones installed from Files) |
| `sdmc:/kaihen/mods/<game folder>/game.ini` | what GameBanana and Nexus call the game |
| `sdmc:/kaihen/mods/nexus_apikey.txt` | your Nexus API key (you put it there) |
| `sdmc:/kaihen/mods/settings.ini` | KaiMods' settings |
| `sdmc:/kaihen/mods/.cache/compat/` | what KaiMods found in each site's mods |
| `sdmc:/kaihen/mods/.state/` | which mod put which file where |
| `sdmc:/kaihen/mods/.backup/` | files that were there before a mod replaced them |
| `sdmc:/kaihen/mods/kaimods.log` | the log (`kaimods.old.log` for the run before) |
| `sdmc:/kaihen-dump/<program ID>/` | dumps for modding (ZR) |
| `sdmc:/kaihen/contents/`, `exefs_patches/` | where kaiHEN reads mods: KaiMods only writes the files of mods you turn on |

Play modded games offline.

## Building

KaiMods is built in Docker, on the
[ounce-devkit](https://github.com/ouncebrew/ounce-devkit) image (devkitA64
with libounce, for Switch 2). Build that image once from its repository,
tagged `ounce-devkit`. Then, from this folder:

```
docker run --rm -v "$PWD:/w" -w /w ounce-devkit make
```

That makes `KaiMods.nro`. The PC tests need no devkit:

```
docker build -t kaimods-host tests
docker run --rm --security-opt seccomp=unconfined -v "$PWD:/w" -w /w/tests kaimods-host make
```

They run the PC tests (1233 checks, including the
kaiHEN sorting against saved GameBanana and Nexus answers) and the preview
run, which starts the real app with made-up games and saved answers, presses
buttons from a script and saves a picture of each screen in
`tests/preview_out/`. `make test` with `-e COMPAT_VERBOSE=1` prints each
mod's verdict. `make real DL=<folder>` installs the picks from their real
downloads; `make live LIVE=<folder>` checks GameBanana's answers of today;
`make tlslive` tries KaiMods' own HTTPS client. `tools/catalog/README.md`
explains how the Verified catalog is built.

When the console's own connection can't reach a server, KaiMods tries its own
HTTPS client (mbed TLS, with Mozilla's root certificates in
`romfs/cacert.pem`), and keeps using it once it works.

KaiMods talks to Nexus Mods as "KaiMods" with its version, as Nexus asks of
apps.

What changed in each version is in `CHANGELOG.md`.

## Credits and licence

The interface is built on KaiPlayer's renderer and fonts (MIT, Noto Sans OFL).
KaiMods also uses libcurl, mbed TLS, libarchive, libwebp, zlib, stb and
Mozilla's CA certificates (MPL 2.0). The PC connection (MTP) is adapted from
asuasu's ounce-mtp (MIT). The FTP server is KaiVideo USB's. Their licences are
in `third_party/`.

**Licence: KaiMods is GPLv2 or later.** USB drives use KaiVideo USB's copy of
libusbhsfs (`usb/`) with its NTFS (ntfs-3g) and ext4 (lwext4) code, which
is GPL. So the KaiMods program as a whole is under the GNU GPL v2 or later
(`LICENSE`).

KaiMods isn't made by or connected with Nintendo, GameBanana or Nexus Mods.
It doesn't come with any games, game files or keys: mods and dumps are for
games you own.
