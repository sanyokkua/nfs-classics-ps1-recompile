# The PlayStation layer

| Folder | What |
|---|---|
| `recomp/psxrecomp.py` | a PlayStation executable to C; Python's standard library only |
| `cpu/` | what that C includes, and the interpreter for code it did not find |
| `hw/` | the console's other chips as a game sees them: disc drive, DMA, timers, interrupts, movie decoder, sound, controllers, link cable, and the graphics chip's registers and timing |
| `kernel/` | the BIOS functions that games call, in C; no BIOS file is used |
| `gpu/gp0` | the graphics chip's command words, taken apart |
| `gpu/precise` | exact corner positions, found again by the word the game was given; of several points on one pixel one place for all polygons, and for each the depths that were projected together |
| `gpu/wide` | 2D that keeps its shape in a 16:9 or 16:10 picture |
| `gpu/draw_list` | commands to triangles and passes; no Metal |
| `gpu/renderer`, `gpu/shaders.h` | the picture memory on a Metal card: 1 to 8 times the size, with a copy one for one for indices and palettes, 1, 2 or 4 samples, four texture filters |
| `host/picture` | the picture in the window: scaling, effects, the settings menu over it, shown at a given time |
| `gpu/recording`, `tools/replay` | what a renderer was told over some fields, drawn again without the game |
| `tests/run.sh` | builds and runs the tests |

How the renderer works:
- The picture memory is one texture, 1024 x 512 times the scale squared. A 5-bit colour v is kept as v * 8, the mask bit in alpha,
  so every word can be read back: palettes, texture pages and 24-bit movies come from the same texture.
- A pass draws into a work texture of the drawing area's size and copies back what changed. It ends early only when a primitive
  reads what the pass has drawn (texture page, palette or copy).
- The shader reads the pixel that is already there (Apple cards keep the order), so the four ways to blend, the mask bit and
  the texel's own transparency need no change of state. With several samples this runs for each sample.
- All pipelines (3 sample counts x 4 filters) are made at the start.
- A pass that ends early keeps the resolved picture, not its samples: later drawing over an edge sees the edge's mean.
- It has no timing and answers no reads. The console's own chip, or what plays it, does that.

The recompiler follows a load into the next instruction, not over a jump: assemblers leave no load under way there. `tests/recomp_test`
compares it with the interpreter on random programs.

Not done: rectangles drawn mirrored (GP0(E1h) bits 12 and 13), and leaving out every second line while drawing in 480i.
