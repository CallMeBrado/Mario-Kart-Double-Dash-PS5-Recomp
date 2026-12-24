# Getting Double Dash to 60 FPS at 1440p

The first GPU experiment should replay the same race frames through the
upstream OpenGL backend on PS5. Keep the game clock unchanged. Use the current
software renderer as the reference for image quality, timing and fallback.

## What the console spent time on

Build `2e9c44d` ran Luigi Circuit in widescreen with a 2560 × 1440 internal
image and 1920 × 1080 output. The comparison covers about 136 seconds before
the port settings opened. Rates use total frames divided by measured time.
Rendering costs are weighted by frames drawn in each roughly one-second sample.

| Sample group | Submitted per second | Drawn per second | CPU drawing per frame |
| --- | ---: | ---: | ---: |
| Whole comparison | 59.96 | 55.14 | 15.66 ms |
| 54 samples below 55 FPS | 59.95 | 51.73 | 17.53 ms |

The entire frame budget at 60 FPS is 16.67 ms. In the slower samples drawing
alone exceeded that budget. Across the full interval the queue wait averaged
0.01 ms, conversion and display filtering 0.60 ms, and the flip 0.51 ms.
The software path in [guest/raster.cpp](../guest/raster.cpp) is the first
place to target. [The build](../tools/guest.py) currently excludes the
upstream OpenGL renderer, loader and shader generator.

## What other GameCube ports do on PS5

- [Dusklight's PS5 measurements](https://github.com/mshivam019/dusklight-ps5/blob/main/ps5/CURRENT_STATUS.txt#L12-L26)
  show 59.94–60 presented FPS in 300-frame samples in one scene at 3840 × 2160.
  Its [clock](https://github.com/mshivam019/dusklight-ps5/blob/main/src/dusk/game_clock.h#L5-L8)
  advances simulation at 30 Hz. [Interpolation and GPU rendering](https://github.com/mshivam019/dusklight-ps5/blob/main/ps5/RENDERER.md)
  let it present intermediate views using Dawn over Vulkan/RADV. Double Dash
  already submits about 60 frames per second in this race. Preserve those
  updates and spend the first experiment on drawing them.
- [Luigi's Mansion Recompiled](https://github.com/leafyjerk/PS5_LuigisMansion/blob/main/README.md#L146-L151)
  uses Aurora, Dawn and Vulkan/RADV for a static GameCube recompilation.
  It gives us a second route to the PS5 GPU if the OpenGL driver lacks the
  features we need.
- [Sunshine's PS5 tests](https://github.com/griches/PS5_Sunshine/blob/e01f5db1702ac21f2683666abc10917ff9dd206b/README.md#L158-L166)
  report 60 FPS at 2160p in Delfino Plaza and the first Bianco Hills episode
  on one console. Its [OpenGL implementation](https://github.com/griches/PS5_Sunshine/blob/e01f5db1702ac21f2683666abc10917ff9dd206b/README.md#L197-L211)
  uses small deferred pixel reads and draws full-screen effects with two
  triangles. Check when Double Dash consumes each depth result before
  deferring any reads. Sun glare and lens flare depend on occlusion.

## Local feasibility checks

The [pinned GX renderer](https://github.com/ethannicholas/gcn-recomp/blob/8f55f2fc91d0d68ef7e25e3264a9fa2eeafe43a8/runtime/gx/render_gl.h#L10-L47)
already accepts the game's shader keys and supports a program cache. The
PS5 target compiler produced objects for `render_gl.cpp`, `gl_load.cpp`,
`shadergen.cpp` and GLAD's `gl.c`. This check stopped before driver linkage,
context creation or drawing on a PS5.

From 159 local frames, 287,057 draws used 115 distinct pixel shader keys.
The [upstream list](https://github.com/ethannicholas/mariokartdd-recomp/blob/3c56e8379e6eef2e5db7ad68908e6c24ced358de/CMakeLists.txt#L21-L24)
contains 144 keys. It covered all 56 seen in the 45 route captures. Across
the larger set, 14 additional variants accounted for 4,723 draws in 27
frames, including split-screen frames. All 158 variants in the combined
set passed offline GLSL validation and linking with the shared vertex shader
using `glslangValidator -l` and dual-source blending enabled. Driver support
and coverage outside these captures remain open questions. These checks
describe a future GPU backend. The current CPU renderer never compiles GLSL.

## First hardware comparison

1. Link a PS5 Mesa/EGL runtime in a separate test target. Verify context
   creation, dual-source blending, framebuffer formats, program binary
   support and a visible flip. Keep color, depth and postprocessing on the
   GPU through presentation. Avoid a full-frame trip through CPU memory.
2. Replay identical recorded draw commands on both backends. Compare the
   widescreen edges, HUD, split screens, glare, track shadows and menu.
   Check the timing and values of the 2 × 2 depth copies. Collect image
   comparisons separately from performance runs.
3. Warm the known programs before racing. Log missing variants and driver
   stalls, keeping every draw visible. Measure first-run and warm-cache
   timings separately. Invalidate stored binaries on shader or driver changes.
4. Repeat the same Luigi Circuit run at 1440p with the same filtering and
   display mode. Record per-frame GPU time, CPU time, missed presentation
   deadlines and 95th and 99th percentile frame times. Separate the port
   settings and replay from the race and verify game speed against elapsed
   time. A 60 FPS average alone can hide repeated missed deadlines.
