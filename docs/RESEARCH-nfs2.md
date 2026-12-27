# Need for Speed II (PlayStation) research dossier

Facts about the disc and the program, each with its source. No game data: hashes, names, sizes and addresses, never bytes of the program.
How the port uses them: [PORTING-nfs2.md](PORTING-nfs2.md).

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, studio, year | Need for Speed II; EA Seattle (the executable's own credit string), 1997 | strings in `SLUS_002.76` and `FRONT.BIN`; title screen "© 1997 Electronic Arts" |
| Platform | PlayStation; same hardware as NFS1 | |
| Region, title id | USA, SLUS-00276; 1 data track MODE2/2352 (no audio tracks) | `.cue` of the Redump-named dump |
| Image | `Need for Speed II (USA).bin`, SHA-1 `a1162dfeb2b25e5ed29a77242d394dd66d8ca321` | shasum (not cross-checked with the Redump database: no network check run) |
| Executable | `SLUS_002.76`, PS-X EXE, 813,056 B, t_addr `0x80010000`, t_size `0xC6000`, pc0 `0x8008C964`, gp0 0, stack `0x801FFFF0`; SHA-1 `858fcbe5f4759bdab465020938267517e30a5c3a` | disc survey |
| Overlay | `FRONT.BIN`, 154,688 B, SHA-1 `56b749b516b714e242122f327f0b61865c749e76`: the front end (menus, records, movies). Loaded at `0x80010008` into a region of the executable that is all zeros on disc (38,672 of 38,674 words; the first two words are a `jr ra` stub) | load address from internal `jal` targets: at base `0x80010008` 1,561 of 1,563 internal calls land on function starts, the next best base 232 |
| SDK | PsyQ: `sys.c 1.129 1996/12/25`, `intr.c 1.73 1995/11/10`, `bios.c 1.77 1996/05/13` (libcd), "PS-X Control PAD Driver Ver 3.0" | strings |
| SYSTEM.CNF | `BOOT = cdrom:\SLUS_002.76;1`, TCB 4, EVENT 10, STACK 801FFFFC | disc |
| Memory card | file `BASLUS-00276`, title "NEED FOR SPEED 2" | strings |

## 2. Disc facts

- 437 files. The only code files are `SLUS_002.76` and `FRONT.BIN` (every file under 3 MB scanned for `jr ra`; the
  larger ones are tracks, speech, music and movies).
- **Overlay, one.** The executable names `front.bin` and `%sDCT.BIN` (`ZDCT.BIN`, 65,535 B of data: no code). Calls
  from the executable body into the overlay region: `0x8002af70`, `0x8002b1cc`, `0x8002c2c4`, `0x8002c344`.
- **No CD-DA.** The image has one data track. Music is streamed from data files: `ZZSHOW.MUS`, `ZZCREDIT.MUS`
  (front end and credits); a race reads its music from the track's `.TRM` file, steered by `ZTRnnROK.MAP` or
  `ZTRnnTEC.MAP` (seen in a run). Also on the disc: `ZZ*.PSE` (10 files), sound banks `.BNK` (56), speech `ZZENGL.VIV`,
  `ZZENGLC.VIV`.
- Movies: 13 `/MOVIES/*.XA` (153 MB), opened as `\MOVIES\%s.XA;1` from `FRONT.BIN`.
- Tracks: 7 (`ZTR00`, `02`, `03`, `05`, `06`, `07`, `08`), each `.TRK` + `.TRJ` + `.TRM` + `.COL` + `.QPS` and more.
- Cars: `.SHW` models and `.PSH` textures (`ZZFERR`, `ZZGT1`, `ZZGT90`, `ZZIND`, `ZZISD`, `ZZITL`, `ZZJAG`, `ZZLV8`, ...).
- Padding: 2 `.PAD` files, 32 MB.

## 3. Engine evidence

- Source paths in assertions: `game/common/colrdr.c`, `game/common/newton.c`, `game/common/r3dcar.c`,
  `game/common/simrdr.c`, `game/common/stmrd.c`, `game/psx/stmrdpsx.c`. Debug tags `AEL`, `AI-POACL`, `AI-CA`,
  `AI-AIP`, `NEWTON-URI`, `NEWTON-ATLOG`.
- Game setup enums as strings: `GameSetup_kSingleRace`, `kTournament`, `kKnockOut`, `kPracticeRace`, `kArcadeStyle`,
  `kSimStyle`, `kSplitScreen`, `kLink`, `kModem`, `kNetWork`, cars `kMacLaren_F1`, `kFerrari_F50`, `kFord_GT90`,
  `kFord_INDIGO`, `kJaguar_XJ220`, `kLotus_GT1`, `kLotus_V8`, `kItalD_CALA`, `kIsdera_112i`; key names `SC_*`
  (PC scancodes) next to `PSX_*`. A shared PC/PlayStation code base (the PC game has modem and network play).
- **Not ORIGAMI:** no `oriload`/ORIGAMI strings. The porting kit calls this engine "EA Seattle NFS II".
- GTE use (command words in the executable and overlay): RTPS 11 sites, RTPT 10, NCLIP 5, NCDS 3, MVMVA 1. The RTPS/RTPT
  sites cluster at `0x80081500`–`0x80082780` (the 3D renderer). The game also projects on the
  processor: `0x800a87a8` (corners cut at the near plane, the sky).

## 4. References

| Link | What it gives | Licence | Last updated | Verified how |
|---|---|---|---|---|
| github.com/alexbeavs-ps1-ports/need-for-speed-ii-recomp | psxrecomp kit for SLUS-00276 (needs a Sony BIOS) | no licence file recognised by GitHub; built on psxrecomp (PolyForm NC): black box only | 2026-11-26 | README, file list (2026-12-05) |
| github.com/thiekus/re-nfs2 | reconstruction of the PC NFS II from its demo | GPL-3.0 | 2026-03-05 | description, file list |
| github.com/zaps166/NFSIISE | NFS II SE (PC) wrapper with 3D acceleration | MIT | 2026-05-01 | description |
| github.com/eriken/nfs2sea-recomp | NFS II SE (PC) native macOS port | BSD-3-Clause | 2026-12-02 | description |
| [RESEARCH-nfs1.md](RESEARCH-nfs1.md) | the references for the console itself | | | |

### Searches run

| Query | Where | Date | Result |
|---|---|---|---|
| 1. Recomp, decomp or port of this exact game | GitHub (`need for speed 2 recomp`, `nfs2 psx`, `nfs2 decomp`, `need for speed II`), the psxrecomp-ports org | 2026-12-05 | psxrecomp kit (non-commercial base). No decomp of the PS1 version |
| 2. Same game on another platform | GitHub | 2026-12-05 | PC NFS II / II SE: re-nfs2 (reconstruction), NFSIISE wrapper, several SE ports to macOS/Vita/iOS |
| 3. Same engine or SDK | GitHub | 2026-12-05 | PC NFS II SE shares the engine (source paths `game/common/*.c`); no other PS1 game on it found |
| 4. Symbols | disc, GitHub | 2026-12-05 | none on the disc; assertion file names only |

## 5. What this disc needs

| Need | Settled |
|---|---|
| A code file over a zero region (`FRONT.BIN`) | translated into the same image (`games/nfs2/recomp.json`, `overlays`) |
| BIOS calls that the first game does not make: A0 string, memory and print calls, `setjmp`, B0 `GetC0Table`, card `rename` and `delete` | in `runtime/bios/psx_bios.c` |
| Frame rate and timing | about 64 steps a second on a timer, 34 to 40 pictures a second in a race |
| Disc check | SHA-1 of `SLUS_002.76` and of `FRONT.BIN` (`games/nfs2/game.json`) |
