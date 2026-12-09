# Need for Speed: Porsche Unleashed (PlayStation) research dossier

Written before and during bring-up (phases 0 and 1; method: the porting kit's [`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md)). Facts only, each with its
source and a date. No game data: hashes, names, sizes and addresses, never bytes of the executable.
Status: **go** (same platform stack as NFS1-NFS III; a different engine, and the recompiler needed swapped overlays).
Last updated: 2026-12-06.

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, studio, year | Need for Speed: Porsche Unleashed (EU: Need for Speed: Porsche 2000); Eden Studios (Lyon), published by Electronic Arts, 2000 | title screen "©2000 Electronic Arts Inc."; French developer strings in the executable; Wikipedia (2026-12-06) |
| Platform | PlayStation; same hardware as NFS1 | |
| Region, title id | USA, SLUS-01104; 15 tracks: track 1 MODE2/2352 (301.2 MB), tracks 2-15 CD audio (18.9-25.9 MB each, 2 s stored pregap each) | `.cue` of the Redump-named dump (2026-12-06) |
| Image | track 1 SHA-1 `37563b1a92cddaf96d0519a882a15200adc3daec` | shasum (not cross-checked with the Redump database) |
| Executable | `SLUS_011.04`, PS-X EXE, 378,880 B, t_addr `0x8005A800`, t_size `0x5C000`, pc0 `0x8009F838`, gp0 0 (set at run time: `0x800BDE30`), stack `0x801FFFF0`; SHA-1 `5fdbfe88b9ece70c11db970e7bf78b2d1a8f3912` | disc survey |
| Overlays | 17 code files `CDEURO/BIN/*.BIN` (section 2), SHA-1 each in `games/nfs5/disc.json` | disc survey |
| SDK | PsyQ: `sys.c 1.140 1998/01/12`, `intr.c 1.75 1997/02/07`, `bios.c 1.86 1997/03/28`; "Library Programs (c) 1993-1997" | strings |
| Linker | Metrowerks CodeWarrior: overlays carry an "MWo1" header | overlay headers |
| SYSTEM.CNF | `BOOT=cdrom:\SLUS_011.04;1`, TCB 4, EVENT 10, STACK 801ffff0 | disc |
| Memory card | files `BESLES-02700GAME`, `...EVOLA`, `...TDRVA` (the European serial, also on the USA disc) | strings |
| Controllers | digital pad, analog pad, NeGcon (DuckStation game database) | reference search 5 |

## 2. Disc facts

- 279 files: `SLUS_011.04`, `SYSTEM.CNF`; `CDEURO/` (17 code overlays in `BIN/`, 135 `.GRP` packs: menus, game modes,
  tracks, sound banks, music `SND/ZIK/DZIK*.GRP`; 54 `.SCC` scripts; 35 `.TIM` loading pictures; `ROOTCARS.PAK` 16 MB,
  `ROOTSPEC.PAK` 78 MB); `VIDEO/*.STR` (MDEC movies: `EA`, `INTRO`, `CHRONICL` 46 MB, `ERA1`-`ERA4`);
  `AUDIO/1.DA`-`14.DA`: ISO entries that point at the CD audio tracks 2-15 (LBA 134,440 on).
- **Code overlays, 17, swapped at run time.** Each file is loaded whole (its 0x30-byte "MWo1" header included) at the
  address in its header: header `+0` magic, `+4` id (2-18, unique), `+8` load address, `+0xc`/`+0x10` sizes, `+0x14`
  bss address, `+0x18` bss size. Evidence for "header included": `jal` targets inside each overlay land just after a
  `jr ra; nop` at file offset = target - load address for 758/772 (`INGAME`), 1,360/1,543 (`OUTGAME`), 415/430
  (`GAMEINIT`); with the header skipped, 18, 244 and 1. Code starts at `+0x40`.
  - `0x80010000`: game modes, 2-12 KB each: `CHASE`, `CR`, `CTF`, `DEMOS`, `DRACE`, `ETT`, `MPEV`, `MQRACE`,
    `MTDRIVER`, `PEVT`, `RACE`, `TDRIVER`, `TRY`, `WE`.
  - `0x80013000`: `INGAME.BIN` (286,720 B, the race) or `OUTGAME.BIN` (282,624 B, the front end).
  - `0x801D3800`: `GAMEINIT.BIN` (116,736 B).
  - The executable calls into them directly (`jal` into `0x80010000`-`0x80059000`: about 150 targets) and through
    pointers.
- **CD-DA**: 14 audio tracks; the game also has streamed/SPU music packs (`DZIK*.GRP`, loaded in the menu). Which one
  plays where: section 5.

## 3. Engine evidence

- Not the EA Seattle NFS engine of NFS1-NFS III: no `game/common/*.c` paths, no `GameSetup_k*` strings, no
  `.PSH`/`.BNK`/`.VIV` files. Instead: `edStream.c` and functions named `ed*` (`edReadMcardFileAt`,
  `edStream : time out in DecodeNextVlc()`), French developer messages (`ReadWriteMCardFile : limite atteinte`, two
  joke strings), file kinds `.GRP` / `.SCC` / `.PAK`, Metrowerks overlays. "ed" = Eden.
- Eden Studios made V-Rally (PS1) as Infogrames Lyon; a shared engine with V-Rally 2 is plausible but **unverified**
  (no source found; reference search 3).
- Consequence: nothing of the NFS III hooks carries over; the platform stack (recompiler, runtime, renderer,
  installer, overlay menu) does.

## 4. References (searched 2026-12-06)

| # | Search | Result |
|---|---|---|
| 1 | recomp / decomp / port of this game | github.com/alexbeavs-ps1-ports/need-for-speed-porsche-unleashed-recomp: a psxrecomp kit for SLUS-01104 generated from a census scaffold, needs a Sony BIOS, README: no play testing recorded (pushed 2026-11-26). Not used (psxrecomp code is not used in this repo). No PS1 decomp. PC game (EA Canada, different code): github.com/xfynx/prsche-disasm, github.com/Second-Boot/Open-Unleashed, OpenNFS: not the PS1 binary |
| 2 | same game elsewhere | PC (EA Canada, different engine and assets), GBA (Pocketeers). The PS1 game is Eden's own; no shared code known |
| 3 | same engine / SDK | Eden's V-Rally (PS1): only an auto-generated recomp kit by the same organisation as row 1; nothing for V-Rally 2. Engine relation unverified |
| 4 | symbols, prototypes, debug | none found. A hidden cheat mode shows "BETA 1.0C" (32bits.substack.com "Under the microscope: Need for Speed Porsche"); GameShark lists (duckstation/chtdb `SLUS-01104.cht`) give RAM addresses: race timer `0x800C1CE8`, laps left `0x800BD9DC`. The TCRF page could not be read (not used) |
| 5 | platform tooling, emulator notes | DuckStation game database: "NoIssues", controllers digital/analog/NeGcon. PCSX-ReARMed issue 306: analog controls on a PlayStation Classic. No widescreen or 60 fps codes found |

## 5. Decisions

- **Base**: this repo's stack; game hooks new. No code from DuckStation or psxrecomp (rows 1, 5).
- **Recompiler**: swapped overlays added to psxrecomp (`"swapped": true`): each overlay is analysed with the
  executable, its functions are named `f_<addr>_<overlay>` and called only while the overlay is resident (its first two
  words and the function's first word in RAM match). NFS1-NFS III generate byte-identical code.
- **Disc check**: the executable and all 17 overlays by SHA-1 (`disc.json`); the CD audio tracks by count only (14):
  their bytes are not hashed because rips differ in audio offset correction and they hold no code.
- **GPU**: same as the other games (Beetle software GPU + SwanStation Vulkan shadow).
- Go.
