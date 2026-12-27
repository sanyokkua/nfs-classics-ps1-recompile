# The HLE BIOS: from PCSX-ReARMed `psxbios.c`

`runtime/bios/psx_bios.c` is the PlayStation kernel, emulated at high level, so no Sony BIOS image is needed.

## Upstream

- **PCSX-ReARMed** ([notaz/pcsx_rearmed](https://github.com/notaz/pcsx_rearmed)), file `libpcsxcore/psxbios.c`,
  commit `cb0b145bd7bf5bd41f35c7750ed8ac373b4868dc`. License GPL-2.0-or-later. Copyright Ryan Schultz, the PCSX-df
  team, the PCSX team, gameblabla, dmitrysmagin, senquack (the header in the file is kept as it was).
- Behaviour checked against the kernel description in psx-spx ([Kernel (BIOS)](https://psx-spx.consoledev.net/kernelbios/)).

The derived file stays GPL-2.0-or-later (its header says so); the new files around it (`runtime/bios/psx_bios_hooks.h`,
`runtime/bios/psx_threads.c`, `runtime/bios/psx_threads.h`, `runtime/bios/CMakeLists.txt`, `tests/bios_test.c`) are GPL-3.0-or-later. The combined runtime is GPL-3.0-or-later.

## What was taken

The kernel RAM layout (table of tables at 0x100, ExCB/PCB/TCB/EvCB, A0/B0/C0 tables with trap entries, fixed kernel
variables), the default interrupt chains and their handlers (`hleExc*`), events, the heap, CD init/remove, pad and card
low-level functions, the "bu" file functions, the exception handler. Only the calls the games need are wired; the
root-counter, Exec/Load and GPU DMA functions and most of stdio were left out.

## What was changed

1. **No interpreter loop.** `softCall()` becomes `psx_call()` (the CPU side runs a game function and returns).
   Handlers called from outside an exception still run with SR bits 0x404 cleared, as `softCall()` did.
2. **Exceptions.** `bios_exception()` is called from C. It saves the registers into the current TCB, walks the four
   priority chains (kernel handlers run as C, game handlers with `psx_call()`), then takes the custom exit (the
   `HookEntryInt` jmp_buf: registers loaded, v0 = 1, `psx_call(ra)`) or the default one. `ReturnFromException` restores
   the TCB registers and SR (`cop0_write(12)` then `cop0_rfe()`) and `longjmp`s back into `bios_exception()`, which
   returns. Called outside an exception it is logged and ignored.
3. **Syscalls** run directly in `psx_syscall_hle()` (no exception): every register except v0 is restored afterwards.
   EnterCriticalSection/ExitCriticalSection use mask 0x401 (IEc, IM2) because the SR is not pushed here; the kernel
   tests 0x404 in the pushed SR, which is the same bits.
4. **Waits.** `WaitEvent` and the CD init sequence advance time (`R.cycles = R.next_event; psx_events()`) instead of
   re-running the HLE call.
5. **Memory cards.** The `Mcd1Data/Mcd2Data` buffers are replaced by images the hardware layer attaches with
   `bios_card_attach(port, image, flush)`; `SaveMcd()` becomes the flush callback. No card in a slot gives timeout
   (0x100) events instead of PCSX's success. `buopen` with FCREAT looks for free directory frames (PCSX took the next
   frames whether free or not) and writes the full 32-bit file size.
6. **realloc** follows the kernel as psx-spx describes it (malloc, copy, free); PCSX freed first and did not copy.
7. **Pads.** The vblank pad read takes the buttons from `host_pad_buttons()` instead of the PAD plugin; it does not
   write when the buffer pointers are 0. `PAD_dr` does not write when no destination was set.
8. **Kernel addresses** (`bios_dispatch_kernel()`): the trap and chain-handler addresses in kernel RAM run the matching
   HLE function, replacing PCSX's HLE opcodes written into RAM.
9. Not in PCSX, added for this game: B0:38 `exit` and C0:19 `_ioabort` (logged and ignored), B0:47 `AddDrv` and B0:48
   `DelDrv` (no-op, return 1; return values not verified against a real kernel). Any other unimplemented call logs
   `bios: unimplemented A0:xx` once and returns 0.

## Added for Need for Speed II

Calls NFS1 never made, written after the same `psxbios.c` functions: A0 `atoi`/`atol` (10/11), `setjmp` (13; the
matching `longjmp` is not wired, no game here calls it), `strcat` (15), `strcmp` (17), `strncmp` (18), `strcpy` (19),
`strncpy` (1a), `strlen` (1b), `toupper` (25), `bzero` (28), `memcpy` (2a), `memset` (2b), `memchr` (2e), `rand` (2f),
`printf` (3f, to stderr); B0 `putchar` (3d), `puts` (3f), `rename` (44), `delete` (45), `undelete` (46; memory-card
directory frames, status 0xA0/0x50 as in `psxbios.c`), `GetC0Table` (56), `GetB0Table` (57).

## Added for Need for Speed III and High Stakes

A0 `strchr`/`index` (1e/1c), `strrchr`/`rindex` (1f/1d) and `strstr` (24), after the same `psxbios.c` functions.

## Added for Porsche Unleashed

Threads: B0 `OpenTh` (0e), `CloseTh` (0f) and `ChangeTh` (10), with the meaning they have in `psxbios.c`. Each PlayStation thread has its own C stack, a
coroutine in `runtime/bios/psx_threads.c`; only `ChangeTh` switches, so the order of everything stays the console's.
