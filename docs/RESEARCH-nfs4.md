# Need for Speed: High Stakes (PlayStation) research dossier

Written before and during bring-up (phases 0 and 1; method: the porting kit's [`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md)). Facts only, each with its
source and a date. No game data: hashes, names, sizes and addresses, never bytes of the executable.
Status: **go** (same stack as NFS1, NFS II and NFS III). Last updated: 2026-12-06.

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, year | Need for Speed: High Stakes (Road Challenge in Europe), 1999 | disc, references below |
| Platform | PlayStation; same hardware as NFS1-NFS III | |
| Region, title id | USA, SLUS-00826; 1 data track MODE2/2352 (no audio tracks) | `.cue` of the Redump-named dump (2026-12-06) |
| Boot executable | `SLUS_008.26`, PS-X EXE, 30,720 B, loads at `0x801D0000` (t_size `0x7000`); SHA-1 `a2af9e9389d49ecffb20021857f295019bcfc73c`. A loader: its only file name string is `cdrom:nfs4.exe` | disc survey |
| Game program | `NFS4.EXE`, PS-X EXE, 1,245,184 B, t_addr `0x80010000`, t_size `0x12F800`, pc0 `0x800E4C38`, stack `0x801FFFF0`; SHA-1 `a5e2f0c5c4a630dc627509ed541907e9cd97c3a9` | disc survey |
| Overlay | `FRONT.BIN`, 281,048 B, SHA-1 `db9f8467d12000b49197a37cf6df7df68e0eff52`: the front end. Loaded at `0x80010000` into the zero region at the start of `NFS4.EXE` (71,000 zero words) | internal `jal` targets: at base `0x80010000` 2,496 of 2,586 land on function starts, the next best base 227 |
| SDK | PsyQ: `sys.c 1.140 1998/01/12`, `intr.c 1.75 1997/02/07`, `bios.c 1.86 1997/03/28` (libcd) | strings |
| SYSTEM.CNF | `BOOT = cdrom:\SLUS_008.26;1`, TCB 4, EVENT 10, STACK 801ffffc | disc |

## 2. Disc facts

- 652 files. Code: `SLUS_008.26` (loader), `NFS4.EXE`, `FRONT.BIN`. The small `.BIN` files (`ZGLUE.BIN`, `ZTRnn.BIN`,
  `ZTUNING.BIN`, `ZSCRIPTS.BIN`, ...) are 88 B to 2 KB: data.
- **No `NFS4.MAP` / `NFS4.SYM`** on this disc (a decomp README says its "retail" disc has them: not on SLUS-00826 as
  dumped here).
- **No CD-DA.** Music, speech and front-end data are in `.VIV` archives (`ZZZZYMUS.VIV` 93 MB, `ZZZZAMUS.VIV`,
  `ZZFE.VIV`, per-language `ZZZZZ{ENG,GER,FRE,BRT}.VIV`, `ZZ{ENGL,GERM,FREN,SWED}.VIV`).
- Movies: `/MOVIES/*.XA` (`NFS4TITL`, `DEMO1AV`-`DEMO3AV`, `EADOLBY`), about 59 MB.
- Track and scenery data: `ZZZZVDnn.DCT`, `ZTRnn.BIN`, file-name formats `%sTr%02d.cop`, `.trf`, `.qbe`, `.bes`,
  `.qcr`, `.crv`, `%sTr%02d%c.ctk`, `%sLoad%d%c.qps`; cars `%s%s.qda`, `.acc`, `.csp`, `.qcs`.

## 3. Engine evidence

- The NFS II/NFS III PS1 file-name scheme carries on (`%sTr%02d...`, `%sDCT.BIN`, `.QPS`, `.PSH`, `.VIV`), same PsyQ
  generation as NFS III (sys.c 1.140 vs 1.129). The front end is again an overlay read into a zero region of the
  executable, as NFS II and NFS III.
- New: a boot loader executable, and the game's own pad driver that talks to the pad port directly and times it with
  root counter 2 (`0x80105ad4`, timeout helper `0x8010cc64`; found at boot, 2026-12-06).
- Third-party work (§4) names the race functions: a main game loop, a 64 Hz physics step on a 128 Hz root-counter-2
  tick, and a separate render path. To be measured on our stack before use.

## 4. References

| Link | What it gives | Licence | Last updated | Verified how |
|---|---|---|---|---|
| github.com/mayhemdotcpp/nfs4-recomp (on github.com/BlackLabelHQ/RecompOne) | static recomp of SLUS-00826 to C# (Windows/Linux); PGXP on; widescreen by patching the camera's horizontal scale and GeomScreen; a movie-player poll patch; function map with about 2,100 names | GPL-3.0 (RecompOne: MIT) | 2026-10-23 (RecompOne 2026-12-05) | README, config, `apply_patches.py` read (2026-12-06); used as reference for addresses only, no code copied |
| github.com/bsimovic93/nfshs-rs | SLUS-00826 recompiled to Rust with its own runtime and renderer; 60 Hz+ by interpolating render poses on the 64 Hz physics timeline; addresses of the game loop, sim counter, camera, car list | none (all rights reserved) | 2026-11-08 | README and source read by an agent; facts (addresses) only |
| github.com/Caesar0007/NFSHS-PSX-decomp | matching decomp (about 0.5 %), PS1 NFS format docs | "all rights reserved, no licence" | 2026-11-20 | README, LICENSE; not used |
| github.com/psxports/NFS4-xport | C++ source reconstruction with HD rendering | MIT | 2026-11-16 | tree; not used |
| github.com/OpenNFS/NFSHSX | old partial C translation of a disassembly | none | 2021-07-21 | README |
| github.com/OpenNFS/OpenNFS | asset loaders; NFS4 PS1 about 50 % | MIT | 2026-12-02 | README |
| github.com/duckstation/chtdb `cheats/SLUS-00826.cht` | 54 cheats (cash, unlocks, track detail, camera); no widescreen or 60 fps code | not checked | | file read |
| beetle-psx-libretro issues #898 ("hangs at first loading screen", Lightrec) and #531 (FMVs not playing) | emulator notes, both closed | | | issue titles |
| Hidden Palace: NFS4 prototype of 1999-02-23 with a debug symbol file | symbols (download reported missing) | | | page read |

### Searches run

| Query | Where | Date | Result |
|---|---|---|---|
| 1. Recomp, decomp or port of this exact game (`nfs4 recomp`, `nfs4 decomp`, `high stakes psx`, `NFSHS`, `SLUS-00826`, `road challenge psx`, `RecompOne`, `NFS4 PSX`) | GitHub | 2026-12-06 | the C# recomp (GPL), the Rust recomp (no licence), a matching decomp (no licence), an MIT source reconstruction |
| 2. Same game on another platform | GitHub, web | 2026-12-06 | PC NFS4: no decomp found; relation of PC and PS1 code not known |
| 3. Same engine or SDK | GitHub | 2026-12-06 | NFS II / NFS III PS1 (this repo); OpenNFS format loaders; no NFS5 PS1 code project |
| 4. Symbols | disc, GitHub, Hidden Palace, TCRF | 2026-12-06 | none on our disc; a 1999-02-23 prototype with a symbol file (not available); the C# recomp's function map carries names. The TCRF page was not used |
| 5. Platform tooling and emulator notes | GitHub, web | 2026-12-06 | own recompiler and runtime; two closed Beetle issues (loading hang with Lightrec, FMVs); no DuckStation game-db entry found |

### Third-party addresses (facts, to be checked on our build)

From the two recomps (2026-12-06): main game loop `0x800B7A20`, sim schedule `0x800B754C`, render player view
`0x800B4024`, `Render_StartFrameRender` `0x800B4078`, camera update `0x80083DFC`, `Camera_GetViewInfo` `0x80085A2C`
(horizontal scale constant `0xDC00` at `0x80085C80`), `SetGeomScreen` `0x800EB4F8`, VSync `0x800F2C78`; RAM: sim
counter (128 Hz units, physics on even counts) `0x8011F368`, 128 Hz tick `0x8013EF8C`, camera info `0x80110570`
(0x110 B each), car list `0x80110CA0`, render view `0x80118234` (position +8, matrix +0x14).

## 5. Risks

| Risk | Evidence | Mitigation |
|---|---|---|
| Loader executable | boot `SLUS_008.26` only runs `NFS4.EXE` | recompile `NFS4.EXE`; the importer matches the disc by the loader (`boot_sha1`) and checks `NFS4.EXE` (`exe_sha1`) |
| Root counters never set up by the game | the pad driver hung on counter 2 (2026-12-06) | the entry hook writes the counters' modes as the boot does |
| Movie and CD timing | a C# recomp needed a movie-player poll patch; Beetle issue #531 | measure the movie player on our stack |
| 60 fps | 64 Hz physics on a 128 Hz tick | the NFS1/NFS III method (time-placed blend), measured |

## 6. Decision

**Go**, 2026-12-06: the NFS1-NFS III stack as it is (recompiler with overlays, runtime, Beetle, SwanStation). Recompiled
program: `NFS4.EXE` with `FRONT.BIN` at `0x80010000`; the loader is not run. Disc check: SHA-1 of the loader, of
`NFS4.EXE` and of `FRONT.BIN` (`games/nfs4/disc.json`). The C# and Rust recomps are reference only (licences); no
code is copied from them.
