# Need for Speed III: Hot Pursuit (PlayStation) research dossier

Written before and during bring-up (phases 0 and 1; method: the porting kit's [`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md)). Facts only, each with its
source and a date. No game data: hashes, names, sizes and addresses, never bytes of the executable.
Status: **go** (same stack as NFS1 and NFS II). Last updated: 2026-12-05.

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, studio, year | Need for Speed III: Hot Pursuit; EA Seattle (the executable's credit string "Send resume to: EA Seattle"), 1998 | strings in `SLUS_006.20`; loading screen "©1998 Electronic Arts" |
| Platform | PlayStation; same hardware as NFS1 | |
| Region, title id | USA, SLUS-00620; 1 data track MODE2/2352, 224,690 sectors (no audio tracks) | `.cue` of the Redump-named dump (2026-12-05) |
| Image | `Need for Speed III - Hot Pursuit (USA).bin`, SHA-1 `a4c5e5a54f63e04d2a93b170749f9d5261afb879` | shasum (not cross-checked with the Redump database: no network check run) |
| Executable | `SLUS_006.20`, PS-X EXE, 1,144,832 B, t_addr `0x80010000`, t_size `0x117000`, pc0 `0x800C6CA8`, gp0 0, stack `0x801FFFF0`; SHA-1 `ef3c954325c7942d72d8e802662c2828e8fcc1ba` | disc survey |
| Overlay | `FRONT.BIN`, 224,240 B, SHA-1 `c417a32bfb49b4b3acd652a7621c9b47402fb8c4`: the front end (menus, car showroom, options). Loaded at `0x80010008` into a region of the executable that is all zeros on disc (56,500 words) | load address from internal `jal` targets: at base `0x80010008` 2,156 of 2,167 internal calls land on function starts, the next best base 311 |
| SDK | PsyQ: `sys.c 1.129 1996/12/25`, `intr.c 1.76 1997/02/12`, `bios.c 1.86 1997/03/28` (libcd), "PS-X Control TAP Driver Ver 3.0" (multitap), analog pad strings | strings |
| SYSTEM.CNF | `BOOT = cdrom:\SLUS_006.20;1`, TCB 4, EVENT 10, STACK 801FFFFC | disc |
| Memory card | file `BASLUS-00620` | strings in `FRONT.BIN` |

## 2. Disc facts

- 781 files. The only code files are `SLUS_006.20` and `FRONT.BIN` (every file under 3 MB scanned for `jr ra`: 2,329
  and 448; no other file has 5 or more; the larger ones are track streams, speech, music and movies).
- **Overlay, one**, as in NFS II: `FRONT.BIN` over the zero region at `0x80010008`. `ZDCT.BIN` (65,535 B) is data.
- **No CD-DA.** Music is streamed from data files: `ZZSHOW.MUS`, `ZZMENU5.MUS`, `ZZCREDIT.MUS` (front end), and per
  track `ZZZTRnnB.TRM` with `ZTRnnROK.MAP` / `ZTRnnTEC.MAP` (format strings `%szztr%02db.trm`, `%str%02drok.map`,
  `%str%02dtec.map`). Sound banks: 70 `.BNK`; speech `ZZENGL.VIV` and five other languages.
- Movies: 5 `/MOVIES/*.XA` (`NLOGVA`, `TITLEAV`, `DEMO1AV`-`DEMO3AV`), 62 MB.
- Tracks: `ZTRnn{A,B}` sets (`.COL`, `.CCM`, `.DPQ`, `.HRZ`, `.VIS`, `.PSH`, `.CLR`, `.BNK`, `.COP`, ...) and the big
  streams `ZZZTRnnA.TRJ` / `ZZZTRnnB.TRM` (00-04 on disc as named files; `%szztr05a.trj` and `%szztr07b.trm` are also
  formatted by the executable). Loading pictures `ZLOADTn{A,B}.QPS` for tracks 0-8.
- Cars: `.GEO` models and `.PSH` textures (45 / 144), `.QDA` per car.
- Padding: `MOVIES/ZZZZZZZY.PAD`, `ZZZZZZZZ.PAD`, 32 MB.

## 3. Engine evidence

- Source paths in assertions: `game/common/colrdr.cpp`, `game/psx/stmrdpsx.cpp`: the NFS II code base (its
  `game/common/colrdr.c`, `game/psx/stmrdpsx.c`), now compiled as C++. Same `GameSetup_k*` enum strings (`kSingleRace`,
  `kTournament`, `kKnockOut`, `kPracticeRace`, `kArcadeStyle`, `kSimStyle`, `kSplitScreen`, `kLink`, `kModem`,
  `kNetWork`) plus new ones (`kRegularCop`, `kSuperCop`, `kTraffic`, `kIForce`, `kCyberImpact`, cars `kChevy_Corvette`,
  `kFerrari_355`, `kFerrari_550`, `kItaldesign_NazcaC2`, `kJaguar_XJR15`, `kLamborghini_Countach`,
  `kLamborghini_Diablo`, `kMercedes_CLK`). Pad key names `PSX_*`.
- Same NFS II file-name scheme (`%sTr%02d...`, `%sDCT.BIN`, `.QPS`, `.PSH`, `.BNK`, `.VIV`, `.MAP`/`.MUS` music).
- Conclusion: the "EA Seattle NFS II" engine, one generation on. Game hooks are per game (addresses differ); the method
  of NFS II (race loop, fixed step on a timer tick, render hook) is expected to carry over: to be measured.
- GTE use (command words in the executable; counts include some data words): RTPS about 100, RTPT 27, MVMVA 59,
  NCLIP 15, DPCS 14, NCCS 13, AVSZ4 12. More GTE perspective work than NFS II (RTPS 11, RTPT 10).

## 4. References

| Link | What it gives | Licence | Last updated | Verified how |
|---|---|---|---|---|
| github.com/alexbeavs-ps1-ports/need-for-speed-iii-hot-pursuit-recomp | psxrecomp kit for SLUS-00620 (needs a Sony BIOS); `game.toml` entry/load/size match ours; README: no play testing recorded | no licence recognised by GitHub (NOASSERTION); built on psxrecomp (PolyForm NC): black box only | 2026-11-26 | README, file list, `game.toml` (2026-12-05) |
| github.com/gutster95/nfs3-psp-recomp | SLUS-00620 / SLES-01154 recompiled for the PSP (own GPU/GTE/SPU/CD/MDEC), has 16:9 | MIT | 2026-12-03 | README (2026-12-05); no code read |
| github.com/Caesar0007/NFSHS-PSX-decomp | NFS4 (High Stakes) PS1 matching decomp; `docs/nfs-psx-formats/` documents NFS3 PS1 track files (TRK, COL, CCM, COP) and says `SLUS_006.20` matches its analysis image with `FRONT.BIN` at `0x80010008` | NOASSERTION | 2026-11-20 | README, docs list (2026-12-05) |
| github.com/mayhemdotcpp/nfs4-recomp, github.com/psxports/NFS4-xport | NFS4 PS1 recomp / decomp port (next engine generation) | GPL-3.0 / MIT | 2026-10-23 / 2026-11-16 | descriptions |
| github.com/OpenNFS/OpenNFS, OpenNFS/LibOpenNFS | engine and parsers for NFS1-6 assets incl. NFS3 PS1 (tracks 90 %, cars 40 %) | MIT | 2026-12-02 | README |
| github.com/melroy89/nfs3-re, github.com/eriken/nfs3hp-recomp, github.com/Buyukcaglar/NFS3 | PC NFS3 decomp / macOS recomp / native port (a different code base from the PS1 game: unverified) | Apache-2.0 / BSD-3 / MIT | 2026-12-01 .. 12-05 | descriptions |
| github.com/duckstation/chtdb `cheats/SLUS-00620.cht` | GameShark codes (unlocks); no 60 fps or widescreen code | not checked | | file list |
| everything in `RESEARCH-nfs1.md` §4 (Beetle, SwanStation, PCSX-ReARMed, psx-spx) | the platform stack | | | |

### Searches run

| Query | Where | Date | Result |
|---|---|---|---|
| 1. Recomp, decomp or port of this exact game (`need for speed 3 recomp`, `nfs3 recomp`, `nfs3 decomp`, `hot pursuit psx`, `need for speed iii`, `SLUS-00620`), the alexbeavs-ps1-ports org | GitHub | 2026-12-05 | psxrecomp kit (non-commercial base), PSP recomp (MIT). No decomp of the PS1 version |
| 2. Same game on another platform | GitHub, web | 2026-12-05 | PC NFS3: decomp (nfs3-re), macOS recomp, native ports, Modern Patch. Relation to the PS1 code: not checked |
| 3. Same engine or SDK | GitHub | 2026-12-05 | NFS II PS1 (this repo) shares the engine (§3); NFS4 PS1 decomp/recomps (next generation); OpenNFS format parsers |
| 4. Symbols | disc, GitHub, TCRF | 2026-12-05 | none on the disc (stripped; assertion paths only). NFS3 betas exist (1998-02-24 "Reviewable", Japan demo: Redump listings); no public .MAP/.SYM found. The TCRF page fetch returned no usable content |
| 5. Platform tooling and emulator notes | GitHub, web | 2026-12-05 | own recompiler and runtime (NFS1/NFS II); enge-js lists the game "Playable" (2026-10-08); no NFS3-specific timing, PGXP or 60 fps notes found |

## 5. Risks

| Risk | Evidence | Mitigation |
|---|---|---|
| Overlay code | `FRONT.BIN` at a fixed base into zeros | the recompiler's `overlays` (NFS II) |
| BIOS calls NFS1/NFS II did not use | A0 `strchr`, `strstr` (found at boot, 2026-12-05) | add to the HLE BIOS (PCSX-ReARMed semantics) |
| Frame rate, timing, 60 fps | unknown; NFS II's 60 fps took three play-test rounds | measure the race loop first; time-based blend alpha (NFS1 method) from the start |
| Cop chases, traffic, split screen | new game modes | check each in the play-test |

## 6. Decision

**Go**, 2026-12-05: the NFS1/NFS II stack as it is (recompiler with overlays, runtime, Beetle, SwanStation), more HLE
BIOS calls. Disc check: SHA-1 of `SLUS_006.20` and of `FRONT.BIN` (`games/nfs3/disc.json`). The psxrecomp kit and the
PSP recomp are not used (licence, and our own stack already covers the platform). First result the same day: boots
through the logos, title, menus and loading into a race (headless).
