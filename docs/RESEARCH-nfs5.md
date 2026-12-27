# Need for Speed: Porsche Unleashed (PlayStation): research

Facts about the disc and the program, each with its source. No game data: hashes, names, sizes and addresses only. How the port uses them:
[PORTING-nfs5.md](PORTING-nfs5.md).

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, studio, year | Need for Speed: Porsche Unleashed (EU: Need for Speed: Porsche 2000); Eden Studios (Lyon), published by Electronic Arts, 2000 | title screen "©2000 Electronic Arts Inc."; French developer strings in the executable; Wikipedia |
| Region, title id | USA, SLUS-01104; 15 tracks: track 1 MODE2/2352 (301.2 MB), tracks 2 to 15 CD audio (18.9 to 25.9 MB each, 2 s stored pregap each) | `.cue` of the Redump-named dump |
| Image | track 1 SHA-1 `37563b1a92cddaf96d0519a882a15200adc3daec` | shasum (not compared with the Redump database) |
| Executable | `SLUS_011.04`, PS-X EXE, 378,880 B, t_addr `0x8005A800`, t_size `0x5C000`, pc0 `0x8009F838`, gp0 0 (set at run time: `0x800BDE30`), stack `0x801FFFF0`; SHA-1 `5fdbfe88b9ece70c11db970e7bf78b2d1a8f3912` | disc |
| Overlays | 17 code files `CDEURO/BIN/*.BIN` (section 2), SHA-1 of each in `games/nfs5/game.json` and the [game notes](games/nfs5.md) | disc |
| SDK | PsyQ: `sys.c 1.140 1998/01/12`, `intr.c 1.75 1997/02/07`, `bios.c 1.86 1997/03/28`; "Library Programs (c) 1993-1997" | strings |
| Linker | Metrowerks CodeWarrior: overlays carry an "MWo1" header | overlay headers |
| SYSTEM.CNF | `BOOT=cdrom:\SLUS_011.04;1`, TCB 4, EVENT 10, STACK 801ffff0 | disc |
| Memory card | the USA game saves `BASLUS-01104GAME`; the executable also names the European files `BESLES-02700GAME`, `...EVOLA`, `...TDRVA` | a card written by the game; strings |
| Controllers | digital pad, analog pad, NeGcon | DuckStation game database |

## 2. Disc

- 279 files: `SLUS_011.04`, `SYSTEM.CNF`; `CDEURO/` (17 code overlays in `BIN/`, 135 `.GRP` packs: menus, game modes,
  tracks, sound banks, music `SND/ZIK/DZIK*.GRP`; 54 `.SCC` scripts; 35 `.TIM` loading pictures; `ROOTCARS.PAK` 16 MB,
  `ROOTSPEC.PAK` 78 MB); `VIDEO/*.STR` (MDEC movies: `EA`, `INTRO`, `CHRONICL` 46 MB, `ERA1` to `ERA4`);
  `AUDIO/1.DA` to `14.DA`: ISO entries that point at the CD audio tracks 2 to 15 (sector 134,440 on).
- **17 code overlays, swapped at run time.** Each file is loaded whole (its 0x30-byte "MWo1" header included) at the
  address in its header: header `+0` magic, `+4` id (2 to 18, unique), `+8` load address, `+0xc`/`+0x10` sizes, `+0x14`
  bss address, `+0x18` bss size. Evidence for "header included": `jal` targets inside each overlay land just after a
  `jr ra; nop` at file offset = target - load address for 758 of 772 (`INGAME`), 1,360 of 1,543 (`OUTGAME`), 415 of 430
  (`GAMEINIT`); with the header skipped, 18, 244 and 1. Code starts at `+0x40`.
  - `0x80010000`: game modes, 2 to 12 KB each: `CHASE`, `CR`, `CTF`, `DEMOS`, `DRACE`, `ETT`, `MPEV`, `MQRACE`,
    `MTDRIVER`, `PEVT`, `RACE`, `TDRIVER`, `TRY`, `WE`.
  - `0x80013000`: `INGAME.BIN` (286,720 B, the race) or `OUTGAME.BIN` (282,624 B, the front end).
  - `0x801D3800`: `GAMEINIT.BIN` (116,736 B).
  - The executable calls into them directly (`jal` into `0x80010000` to `0x80059000`: about 150 targets) and through
    pointers.
  - The game writes into the header of a loaded game mode, so the header does not show which overlay is in memory.
- **Music:** races play the 14 CD audio tracks; the menus play music packs (`DZIK*.GRP`) through the sound chip.

## 3. Engine

- Not the EA Seattle engine of the earlier games: no `game/common/*.c` paths, no `GameSetup_k*` strings, no
  `.PSH`/`.BNK`/`.VIV` files. Instead: `edStream.c` and functions named `ed*` (`edReadMcardFileAt`,
  `edStream : time out in DecodeNextVlc()`), French developer messages (`ReadWriteMCardFile : limite atteinte`, two
  joke strings), file kinds `.GRP` / `.SCC` / `.PAK`, Metrowerks overlays. "ed" is probably Eden.
- The race runs in steps of 1/30 s, one per picture, and does not wait for the screen.
- The race is loaded on a second BIOS thread. The game rewrites numbers in its own code at run time.
- Eden Studios made V-Rally (PS1) as Infogrames Lyon. A shared engine with V-Rally 2 is plausible but **not verified** (no source found).

## 4. References

Searched 2026-12-06.

| Search | Result |
|---|---|
| Recompilation, decompilation or port of this game | github.com/alexbeavs-ps1-ports/need-for-speed-porsche-unleashed-recomp: a kit for SLUS-01104 made with the PolyForm-licensed project named psxrecomp; needs a Sony BIOS; its README records no play testing (pushed 2026-11-26). Not used. No PS1 decompilation. The PC game (EA Canada) is different code: github.com/xfynx/prsche-disasm, github.com/Second-Boot/Open-Unleashed, OpenNFS |
| Same game elsewhere | PC (EA Canada, different engine and assets), GBA (Pocketeers). No code shared with the PS1 game is known |
| Same engine | Eden's V-Rally (PS1): only a generated kit by the same organisation as above; nothing for V-Rally 2 |
| Symbols, prototypes, debug | none found. A hidden cheat mode shows "BETA 1.0C" (32bits.substack.com "Under the microscope: Need for Speed Porsche"). GameShark lists (duckstation/chtdb `SLUS-01104.cht`) give RAM addresses: race timer `0x800C1CE8` (confirmed in runs), laps left `0x800BD9DC` |
| Emulator notes | DuckStation game database: "NoIssues". PCSX-ReARMed issue 306: analog controls on a PlayStation Classic. No widescreen or 60 fps codes found |
