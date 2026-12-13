# Starter prompt: making a mod with any AI

Copy everything in the box below into a new chat with your AI (ChatGPT, Gemini,
Copilot, Claude or another) and fill in the [brackets]. Then upload or paste two
files:

- `MAKING_MODS_WITH_AI.md`, the full guide (in this folder);
- your game's `AI-README.md`, from `sdmc:/kaihen-dump/<PROGRAM ID>/` on the SD card
  (KaiMods writes it when you dump the game: Games tab, ZR, Quick dump).

If your AI can't take files, paste the guide's text after the prompt.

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
