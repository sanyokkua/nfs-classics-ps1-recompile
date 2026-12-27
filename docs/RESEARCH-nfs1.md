# Road & Track Presents: The Need for Speed (PlayStation): facts about the disc and the program

Facts only, each with how it was found. What is not verified says so. No game data: hashes, names, sizes and addresses, never bytes of the executable. How the port uses them: [PORTING-nfs1.md](PORTING-nfs1.md).

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, studio, year | Road & Track Presents: The Need for Speed; Pioneer Productions with EA Canada; US release 1996-03-15 | DuckStation game database; `ZPIONEER.XA` on the disc |
| Platform | PlayStation; MIPS R3000A (33.87 MHz) with GTE (COP2); GPU with 1 MB of picture memory; SPU with 512 KB; MDEC | platform facts |
| Region, revision, id | USA, SLUS-00204, Redump disc 14125 (Original and Greatest Hits), 1 data track MODE2/2352, 272,170 sectors | the image's SHA-1 and CRC32 match Redump exactly |
| Executable | `SLUS_002.04`, PS-X EXE, 839,680 B, t_addr `0x80010000`, t_size `0xCC800`, pc0 `0x80097268`, gp0 0, stack `0x801FFFF0` | read from the disc |
| Executable SHA-1 | `d8603521392560b763e03c2d1f77c276d14e3640`; the installer checks it (`games/nfs1/game.json`) | computed |
| SDK | early PsyQ: `sys.c 1.83 1995/05/25`, `intr.c 1.61 1995/05/18`, `vsync.c 1.15 1995/05/18`, "PS-X Control PAD Driver Ver 3.0"; text of libcd, libgpu, libgte, libspu and libpress (MDEC). Release about 3.0 to 3.1 (estimate, not verified) | strings |
| SYSTEM.CNF | `BOOT = cdrom:\SLUS_002.04;1`, TCB 4, EVENT 10, STACK 801FFFFC | disc |
| Title updates | none (disc console) | |

## 2. Disc facts

- 785 files: 755 in the root, 30 in `/MOVIES`.
- **No overlays.** The whole game is the one executable. `FRONT.CPE` (881,358 B) is a PsyQ developer executable. Its code is byte-identical to the executable over `0xCC024` bytes, with the same entry and no symbols, so it adds nothing.
- Textures and fonts: 452 `.PSH`, 8 `.PFN`. Tracks: 15 `.TRI`, and for each track and time of day 45 `.INF`, 45 `.LGS`, 46 `.LGT`. Props: 28 `.FAM` (`_POR` geometry, `_PSH` textures). Cars: 22 `.VSM`, 9 `.WSM` (BIGF archives).
- Sound: 30 `.VH`/`.VB` (EA banks, not Sony VAB), `SPEECH.VIV` 13.4 MB, `GSPEECH.VIV` 14.9 MB, 14 `.CNK` music streams.
- Movies: 30 `/MOVIES/*.XA`, really interleaved STR (Form-1 MDEC video, about 20 % Form-2 XA audio, submode 0x64). Only these files hold Form-2 sectors. The game opens them through `\MOVIES\%s`.
- Padding: `ZZZZZZZY.PAD` 11 MB, `ZZZZZZZZ.PAD` 21 MB (for seek times).
- Title picture: `ZTITLE.PSH`, entry `lay3`, 512×240, 8-bit with a BGR555 palette. The installer makes the app's icon from it.

## 3. Engine evidence

- EA **ORIGAMI** 3D library: `oriload`, "Could not load ORIGAMI header file", functions for materials, morphs and partitions, `buildprimlist`. Simulation: `simdata\tracks\`, `simdata\trackFam\`, `RoadSection`, `TrackSlices`, `RoadObjects`.
- Two players over the link cable (`gServer0/1`, `commcap.txt`), memory card (`CARD_*`), an own memory manager (`initmemmanadr`).
- File names built in the code: `z%s.tri`, `z%s%c.psh/inf/lgt/lgs`, `.vsm`, `.wsm`, `.viv`, `%straffic.cfg`, `con*_*16.vag`, `zfrntend.vh/vb`. Track ids: city, coastal, alpine, rusty, autumn, vertigo, lostveg; "%s RALLY".
- The ORIGAMI strings are absent from the discs of Need for Speed II to Porsche Unleashed. The engine is this game's alone; the later games share only the platform's runtime with it.
- The race is a fixed step on a timer: 33.3 steps a second, one picture each (measured, see [PORTING-nfs1.md](PORTING-nfs1.md#frame-rate-and-game-timing)).
- The game supports the digital pad and the NeGcon, 1 to 2 players and the link cable, and uses 1 block of the memory card (DuckStation game database).

## 4. References

| Source | What it gives | Licence | Used how |
|---|---|---|---|
| github.com/libretro/beetle-psx-libretro | the console's devices: GTE, SPU, CD, XA, MDEC, GPU | GPL-2.0-or-later (headers checked file by file) | part of the port: [beetle-psx.md](upstream-patches/beetle-psx.md) |
| github.com/notaz/pcsx_rearmed | the BIOS calls in C | GPL-2.0-or-later | part of the port: [pcsx-rearmed-bios.md](upstream-patches/pcsx-rearmed-bios.md) |
| github.com/AndyGura/tailslab (resources/TNFS_PSX.md) | file formats of this disc (PSH, FAM, INF, VSM/WSM, VH/VB) | see the repo | read |
| github.com/marcos2250/tnfs-1995 | physics, AI and camera of this game on DOS, PlayStation, 3DO and Windows 95, some with PlayStation addresses | see the repo | README read |
| github.com/OpenNFS/OpenNFS, LibOpenNFS | loaders for the files of NFS 1 to 6 | see the repo | README read |
| DuckStation game database | release date, controllers, card blocks | CC BY-NC-ND 4.0 | facts only, no code |

No decompilation of this game and no symbols for it were found.

## 5. Symbols found

None from Sony or EA. Names come from the PsyQ libraries' signatures, the debug strings of libcd and libgpu, and the notes of tnfs-1995 (for example `tnfs_carobj` near `0x80039604`, not verified on this executable).

### CPU projectors

The game projects most of its world on the CPU, not with the GTE's RTPS. Six functions write screen words (`y << 16 | x`) into primitives: `80045568`, `80045ab8`, `8004512c`, `80045294`, `8003ef2c`, `800458ac`. They share the form `x' = cx + (x * r) >> s`, with `r` from a reciprocal table at `*0x800dbdf4` indexed by depth, the centre at `0x800dbec0` / `0x800dbec4` and the near plane at `0x800dbe80`. The GTE (RTPS/RTPT) is used for the cars and some objects. The port hooks all six for [precise vertices](PORTING-nfs1.md#precise-vertices).
