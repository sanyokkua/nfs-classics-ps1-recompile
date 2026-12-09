# Road & Track Presents: The Need for Speed (PlayStation) research dossier

Written before code (phases 0 and 1; method: the porting kit's [`docs/preparation.md`](https://github.com/sanyokkua/porting-kit/blob/main/docs/preparation.md)). Facts only, each with its source and a date.
Mark what is unverified. No game data: hashes, names, sizes and addresses, never bytes of the executable.
Status: **go** (own recompiler + runtime). Last updated: 2026-12-04.

## 1. Identity

| Item | Value | How found |
|---|---|---|
| Game, studio, year | Road & Track Presents: The Need for Speed; Pioneer Productions with EA Canada; US release 1996-03-15 | DuckStation gamedb entry; `ZPIONEER.XA` on disc |
| Platform, CPU, GPU | PlayStation; MIPS R3000A (33.87 MHz) + GTE (COP2); Sony GPU, 1 MB VRAM; SPU 512 KB; MDEC | platform facts |
| Region, disc revision, title id | USA, SLUS-00204, Redump disc 14125 (covers Original and Greatest Hits), 1 data track MODE2/2352, 272,170 sectors, no LibCrypt | image SHA-1 and CRC32 match Redump exactly (2026-12-04) |
| Executable (name, format) | `SLUS_002.04`, PS-X EXE, 839,680 B, t_addr `0x80010000`, t_size `0xCC800`, pc0 `0x80097268`, gp0 0, stack `0x801FFFF0` | disc survey script |
| SDK | early PsyQ: `sys.c 1.83 1995/05/25`, `intr.c 1.61 1995/05/18`, `vsync.c 1.15 1995/05/18`, "PS-X Control PAD Driver Ver 3.0"; libcd, libgpu, libgte, libspu, libpress (MDEC) text present. Release ~3.0-3.1 (estimate, unverified) | strings |
| SYSTEM.CNF | `BOOT = cdrom:\SLUS_002.04;1`, TCB 4, EVENT 10, STACK 801FFFFC | disc |
| Title updates | none (disc console) | |

## 2. Disc facts

- 785 files: 755 in root, 30 in `/MOVIES`.
- **No overlays.** The whole game is the one exe. `FRONT.CPE` (881,358 B) is a PsyQ CPE dev executable whose code is
  byte-identical to the exe over `0xCC024` bytes, same entry, no symbol chunks: no extra value.
- Textures/fonts: 452 `.PSH`, 8 `.PFN`. Tracks: 15 `.TRI`, per track and time of day 45 `.INF`, 45 `.LGS`, 46 `.LGT`.
  Props: 28 `.FAM` (`_POR` geometry, `_PSH` textures). Cars: 22 `.VSM`, 9 `.WSM` (BIGF archives).
- Sound: 30 `.VH`/`.VB` (EA banks, not Sony VAB), `SPEECH.VIV` 13.4 MB, `GSPEECH.VIV` 14.9 MB, 14 `.CNK` music streams.
- Movies: 30 `/MOVIES/*.XA`, really interleaved STR (Form-1 MDEC video, ~20% Form-2 XA audio, submode 0x64). Only
  these files hold Form-2 sectors. Opened through `\MOVIES\%s`.
- Padding: `ZZZZZZZY.PAD` 11 MB, `ZZZZZZZZ.PAD` 21 MB (seek-time padding).
- Exe SHA-1 `d8603521392560b763e03c2d1f77c276d14e3640` (goes in the importer manifest).

## 3. Engine evidence

- EA **ORIGAMI** 3D library: `oriload`, "Could not load ORIGAMI header file", material/morph/partition functions,
  `buildprimlist`. Simulation: `simdata\tracks\`, `simdata\trackFam\`, `RoadSection`, `TrackSlices`, `RoadObjects`.
- Link-cable 2P (`gServer0/1`, `commcap.txt`), memory card (`CARD_*`), own memory manager (`initmemmanadr`).
- File names built in code: `z%s.tri`, `z%s%c.psh/inf/lgt/lgs`, `.vsm`, `.wsm`, `.viv`, `%straffic.cfg`,
  `con*_*16.vag`, `zfrntend.vh/vb`. Track ids: city, coastal, alpine, rusty, autumn, vertigo, lostveg; "%s RALLY".
- Conclusion: NFS1-only engine. ORIGAMI strings are absent from the NFS II–V discs, so engine hooks are not shared;
  only the platform runtime is.

Other discs (for the shared repo): NFS II `SLUS_002.76` 813,056 B single exe; NFS III `SLUS_006.20` 1,144,832 B;
High Stakes `SLUS_008.26` 30,720 B loader at `0x801D0000` (real code in other files: overlays/loader);
Porsche Unleashed `SLUS_011.04` 378,880 B at `0x8005A800`, 14 CD-DA tracks. The runtime must later support overlays
and CDDA; NFS1 needs neither.

## 4. References

| Link | What it gives | Licence | Last updated | Verified how |
|---|---|---|---|---|
| github.com/alexbeavs-ps1-ports/road-and-track-presents-the-need-for-speed-recomp | psxrecomp kit for this exact disc (same SHA-1), 1,725 seeded call targets; "no play testing recorded" | PolyForm Noncommercial 1.0.0 | 2026-11-26 | README, file list |
| github.com/RetroPortingToolKit/psxrecomp | mature PS1 static recompiler (C++, rabbitizer, OpenBIOS, PGXP, widescreen, xBR, macOS arm64 build) | PolyForm Noncommercial 1.0.0 (LICENSE read 2026-12-04) | 2026-11-29 | docs only |
| github.com/BlackLabelHQ/RecompOne | PS1 recompiler to C#/.NET, HLE BIOS | MIT | 2026-12-04 | README, file names |
| github.com/mayhemdotcpp/nfs4-recomp | NFS High Stakes on RecompOne: PGXP on, widened FOV for 16:9 | GPL-3.0 | 2026-10-23 | README |
| github.com/marcos2250/tnfs-1995 | NFS1 physics/AI/camera RE from DOS, PSX, 3DO, Win95; Ghidra projects with PSX addresses | see repo | 2026 | README |
| github.com/AndyGura/tailslab (resources/TNFS_PSX.md) | byte-level file formats of this disc (PSH, FAM, INF, VSM/WSM, VH/VB) | see repo | 2026 | read |
| github.com/Caesar0007/NFSHS-PSX-decomp | NFS4 decomp; NFS1 track notes | all rights reserved: read only | 2026 | README |
| github.com/OpenNFS/OpenNFS, LibOpenNFS | NFS1–6 asset loaders | see repo | | README |
| github.com/libretro/beetle-psx-libretro | Mednafen PSX: GTE, SPU, CD, XA, MDEC, GPU; PGXP; parallel-psx Vulkan renderer | GPL-2.0-or-later (headers); parallel-psx ISC | | headers checked per file at import |
| github.com/grumpycoders/pcsx-redux | full PSX emulator, OpenBIOS (MIT) | GPL-2.0-or-later | | headers |
| github.com/Decompollaborate/rabbitizer | MIPS decoder | MIT | | |
| github.com/stenzek/duckstation | reference emulator, gamedb | CC BY-NC-ND 4.0: black-box only, no code | | LICENSE |

### Searches run

| Query | Where | Date | Result |
|---|---|---|---|
| 1. Recomp, decomp or port of this exact game | GitHub search (recomp, decomp, port), psxrecomp-ports index | 2026-12-04 | psxrecomp kit (untested, PolyForm NC). No decomp. |
| 2. Same game on another console or PC | GitHub, Wikipedia, Sega Retro | 2026-12-04 | tnfs-1995/1994 RE of DOS/3DO/PSX; OpenNFS1 remake; 3DO original has fewer tracks |
| 3. Same engine or SDK | GitHub | 2026-12-04 | No other ORIGAMI game found. Same publisher's PS1 racer: nfs4-recomp |
| 4. Symbols | TCRF, Retro Reversing, disc | 2026-12-04 | none; FRONT.CPE has no symbols. tnfs-1995 Ghidra names a few PSX functions |
| 5. Platform tooling | GitHub, emulator sources | 2026-12-04 | psxrecomp, RecompOne, psxport, nicoSWD/psx-recomp; Beetle, PCSX-Redux, SwanStation (GPL-3), DuckStation (NC-ND) |

Emulator notes: DuckStation gamedb rates SLUS-00204 NoIssues, digital pad + NeGcon, 1–2 players, link cable, 1 card
block, no PGXP overrides. Cheat db has only a max-speed code. No widescreen or 60 fps codes found anywhere.
Frame rate: Digital Foundry retro says the PS1 version runs uncapped, ~33 fps average (read from a mirror, unverified).

## 5. Symbols found

None from Sony/EA builds. Names come from: PsyQ library signatures (Ghidra psx loader), libcd/libgpu debug strings,
tnfs-1995 Ghidra notes (e.g. `tnfs_carobj` near `0x80039604`, unverified on this exe).

### CPU projectors (found 2026-12-05, used for precise vertices)

The game projects most of its world in C on the CPU, not with the GTE's RTPS: six functions write screen words
(`y << 16 | x`) into primitives: `80045568`, `80045ab8`, `8004512c`, `80045294`, `8003ef2c`, `800458ac`. They share
the form `x' = cx + (x * r) >> s` with `r` from a reciprocal table at `*0x800dbdf4` indexed by depth, the centre at
`0x800dbec0` / `0x800dbec4` and the near plane at `0x800dbe80`. `800458ac` is also the widescreen hook point. The GTE
(RTPS/RTPT) is used for cars and some objects.

## 6. Risks

| Risk | Evidence | Mitigation |
|---|---|---|
| No GPL-compatible PS1 recompiler | psxrecomp is PolyForm NC; RecompOne emits C# | write own C++ recompiler (spike first) |
| Runtime and GPU coverage | Beetle/Mednafen components are GPL-2+ and proven | vendor per file, check headers |
| Uncapped frame-time-driven game loop | DF: ~33 fps uncapped | measure VSync/root-counter use before any 30/60 work |
| Compile time of generated code | not measured | measure after first full lift |
| Legal | own disc only; no Sony BIOS needed (HLE) | no BIOS, no game bytes in git |

## 7. Decision

**Go**, 2026-12-04. Own GPL-3.0-or-later MIPS→C recompiler and a native runtime; Beetle/Mednafen GPL-2-or-later
hardware components where useful; HLE BIOS so no Sony BIOS is needed. First goal: recompiled code identical to an
interpreter (spike), then boot to the EA/Pioneer logos.

- GPU approach: register-level GPU emulation (GP0/GP1 command stream) drawn on Vulkan (MoltenVK) with internal
  resolution scaling; a software path as the accuracy reference.
- Disc check: SHA-1 of `SLUS_002.04` (Redump dumps are bit-identical; the whole image also matches Redump).
