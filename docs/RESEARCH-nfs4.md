# Need for Speed: High Stakes (PlayStation): research

Facts about the disc and the program, each with its source. No game data: hashes, names, sizes and addresses only. How the port uses them:
[PORTING-nfs4.md](PORTING-nfs4.md).

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, year | Need for Speed: High Stakes (Road Challenge in Europe), 1999 | disc, references below |
| Region, title id | USA, SLUS-00826; 1 data track MODE2/2352, no audio tracks | `.cue` of the Redump-named dump |
| Boot executable | `SLUS_008.26`, PS-X EXE, 30,720 B, loads at `0x801D0000` (t_size `0x7000`); SHA-1 `a2af9e9389d49ecffb20021857f295019bcfc73c`. A loader: its only file name string is `cdrom:nfs4.exe` | disc |
| Game program | `NFS4.EXE`, PS-X EXE, 1,245,184 B, t_addr `0x80010000`, t_size `0x12F800`, pc0 `0x800E4C38`, stack `0x801FFFF0`; SHA-1 `a5e2f0c5c4a630dc627509ed541907e9cd97c3a9` | disc |
| Overlay | `FRONT.BIN`, 281,048 B, SHA-1 `db9f8467d12000b49197a37cf6df7df68e0eff52`: the front end. Loaded at `0x80010000` into the zero region at the start of `NFS4.EXE` (71,000 zero words) | internal `jal` targets: at base `0x80010000` 2,496 of 2,586 land on function starts, the next best base 227 |
| SDK | PsyQ: `sys.c 1.140 1998/01/12`, `intr.c 1.75 1997/02/07`, `bios.c 1.86 1997/03/28` (libcd) | strings |
| SYSTEM.CNF | `BOOT = cdrom:\SLUS_008.26;1`, TCB 4, EVENT 10, STACK 801ffffc | disc |
| Memory card | save `BASLUS-00826NFS4` | a card written by the game |
| Controllers | digital pad, NeGcon, analog pad (left stick steers) | runs of the game |

## 2. Disc

- 652 files. Code: `SLUS_008.26` (loader), `NFS4.EXE`, `FRONT.BIN`. The small `.BIN` files (`ZGLUE.BIN`, `ZTRnn.BIN`,
  `ZTUNING.BIN`, `ZSCRIPTS.BIN`, ...) are 88 B to 2 KB: data.
- No `NFS4.MAP` and no `NFS4.SYM` on this disc. (The README of a decompilation says its "retail" disc has them.)
- No CD audio. Music, speech and front end data are in `.VIV` archives (`ZZZZYMUS.VIV` 93 MB, `ZZZZAMUS.VIV`,
  `ZZFE.VIV`, per language `ZZZZZ{ENG,GER,FRE,BRT}.VIV`, `ZZ{ENGL,GERM,FREN,SWED}.VIV`).
- Movies: `/MOVIES/*.XA` (`NFS4TITL`, `DEMO1AV` to `DEMO3AV`, `EADOLBY`), about 59 MB.
- Track and scenery data: `ZZZZVDnn.DCT`, `ZTRnn.BIN`, file name formats `%sTr%02d.cop`, `.trf`, `.qbe`, `.bes`,
  `.qcr`, `.crv`, `%sTr%02d%c.ctk`, `%sLoad%d%c.qps`; cars `%s%s.qda`, `.acc`, `.csp`, `.qcs`.

## 3. Engine

- The file name scheme of the PS1 versions of NFS II and NFS III carries on (`%sTr%02d...`, `%sDCT.BIN`, `.QPS`, `.PSH`, `.VIV`). The PsyQ
  generation is that of NFS III (sys.c 1.140 against 1.129). The front end is again an overlay read into a zero region of the
  executable, as in NFS II and NFS III.
- New: a loader as boot executable, and the game's own pad driver. It talks to the pad port directly and times it with
  root counter 2 (`0x80105ad4`, timeout helper `0x8010cc64`). The game never sets the counter up itself.
- The race runs in steps of 1/64 s on a tick of 128 Hz from root counter 2. Pictures are drawn on a separate path, at most one per step.

## 4. References

Searched 2026-12-06 on GitHub, the web, Hidden Palace and in emulator notes.

| Link | What it gives | Licence | Last updated | Use here |
|---|---|---|---|---|
| github.com/mayhemdotcpp/nfs4-recomp (on github.com/BlackLabelHQ/RecompOne) | static recompilation of SLUS-00826 to C# (Windows, Linux); widescreen by patching the camera's horizontal scale and GeomScreen; a patch of the movie player's poll; function map with about 2,100 names | GPL-3.0 (RecompOne: MIT) | 2026-10-23 (RecompOne 2026-12-05) | addresses as reference only, no code copied |
| github.com/bsimovic93/nfshs-rs | SLUS-00826 recompiled to Rust; 60 Hz and more by interpolating on the 64 Hz physics timeline; addresses of the game loop, step counter, camera, car list | none (all rights reserved) | 2026-11-08 | facts (addresses) only |
| github.com/Caesar0007/NFSHS-PSX-decomp | matching decompilation (about 0.5 %), notes on PS1 NFS formats | "all rights reserved, no licence" | 2026-11-20 | not used |
| github.com/psxports/NFS4-xport | C++ source reconstruction with HD rendering | MIT | 2026-11-16 | not used |
| github.com/OpenNFS/NFSHSX | old partial C translation of a disassembly | none | 2021-07-21 | README read |
| github.com/OpenNFS/OpenNFS | asset loaders; NFS4 PS1 about 50 % | MIT | 2026-12-02 | README read |
| github.com/duckstation/chtdb `cheats/SLUS-00826.cht` | 54 cheats (cash, unlocks, track detail, camera); no widescreen or 60 fps code | not checked | | file read |
| beetle-psx-libretro issues #898 ("hangs at first loading screen", Lightrec) and #531 (movies not playing) | emulator notes, both closed | | | titles read |
| Hidden Palace: NFS4 prototype of 1999-02-23 with a debug symbol file | symbols (download reported missing) | | | page read |

Not found: a decompilation of the PC version, symbols for this disc. How the PC and the PS1 code are related is not known.

### Addresses

From the two recompilations. "Confirmed" means that this port's hooks or runs show the same.

| What | Address | Confirmed |
|---|---|---|
| Main game loop | `0x800B7A20` | yes |
| Simulation step | `0x800B754C` | yes |
| Render player view | `0x800B4024` | yes |
| `Render_StartFrameRender` | `0x800B4078` | no |
| Camera update | `0x80083DFC` | no |
| `Camera_GetViewInfo` | `0x80085A2C` | yes |
| Scale constant `0xDC00` in it | `0x80085C80` | the constant: it scales the Y row for the screen's shape |
| `SetGeomScreen` | `0x800EB4F8` | no |
| VSync | `0x800F2C78` | no |
| Step counter; 128 Hz tick | `0x8011F368`; `0x8013EF8C` | yes; the counter goes up by one a step |
| Camera info, 0x110 B each | `0x80110570` | position and matrix inside it |
| Car list | `0x80110CA0` | yes |
| Render view (position +8, matrix +0x14) | `0x80118234` | the race's main view starts at `0x8011823C` |
