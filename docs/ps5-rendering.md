# PS5 OpenGL renderer

The [GX adapter](../guest/gl_render.cpp) uses the pinned OpenGL backend with
the same camera, split-screen, HUD and results rules as the CPU renderer.
The PS5 driver runs two preparation workers. The
[display code](../platform/gl_display.c) applies anti-aliasing and sharpening
to the game texture, then draws the port's menu and counters on top. Regular
play keeps the game image on the GPU. Only explicit local diagnostics read
the image back to the CPU.

The first OpenGL build still sent over 2,000 draws on busy race frames.
After GX transforms the vertices, adjacent triangles with identical state,
packed vertex base and contiguous indices can share one draw. The
[batching rules](../guest/gl_batch.h) preserve ordering, orthographic HUD
draws, copy boundaries and depth-freeze behavior. A complete clear allows
the two color buffers to swap roles, avoiding a copy of every pixel. The
renderer also skips unused 2 × 2 depth probes with no clear or RAM writeback.

## Luigi Circuit grid results

One PS5 ran the same 45-second automated test on four builds at two
resolutions. Each run used widescreen, High anti-aliasing, no sharpening
and a 60 FPS cap. The GL driver reported a 60 Hz surface matching the
internal resolution in each test. Game logic ran at its original rate.

| Build | Resolution | Drawn / ticks | Drawn FPS | Gaps over 21 ms | Longest gap | Speedometer active |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Initial GL | 1440p | 2103 / 2697 | 46.72 | 931 | 57.27 ms | 30.5 s |
| Initial GL | 2160p | 1853 / 2700 | 41.15 | 1054 | 59.89 ms | 37.9 s |
| Batched draws | 1440p | 2697 / 2698 | 59.93 | 350 | 35.67 ms | 12.9 s |
| Batched draws | 2160p | 2698 / 2698 | 59.94 | 71 | 22.66 ms | 32.9 s |
| Earlier steering check | 1440p | 2641 / 2698 | 58.67 | 58 | 34.85 ms | 6.7 s |
| Earlier steering check | 2160p | 2695 / 2698 | 59.87 | 5 | 30.98 ms | 37.8 s |
| Queue timing | 1440p | 2698 / 2698 | 59.94 | 2 | 24.51 ms | 15.7 s |
| Queue timing | 2160p | 2698 / 2698 | 59.94 | 1 | 21.47 ms | 37.4 s |

The last two runs use the same executable. The final version gives the
display a brief chance to consume an early frame before replacing it and
can wait up to 8.2 ms for a late frame. The test driver uses a downscaled
image from the previous frame. It can hit barriers and spend time stopped.
Traffic and steering vary between runs, so these results cover the grid and
part of the course. Full laps, other courses and multiplayer still need
hardware testing. No interpolated images count toward the frame totals.

## Reproducing the console test

Build with `python -B build.py --opengl` after [SDK setup](../README.md#rebuild-and-verify).
Use the 60 FPS cap, widescreen, High anti-aliasing and sharpness off.
For each launch, these optional files under `/data/mkdd/` are consumed once.

| File | Contents | Effect |
| --- | --- | --- |
| `resolution-test.once` | `1440` or `2160` | Override this launch's render height and EGL output size. Saved settings stay unchanged. |
| `timing-test.once` | `1` | Sample frame counts and stage durations for up to five minutes. |
| `race-test.once` | `g` | Enter a race, accelerate and steer using the image. Physical controls cancel the test. |
| `software.once` | Any | Skip EGL for one launch and use direct VideoOut. |

Check `platform.log` for the selected renderer, surface dimensions and
refresh rate, and `gl-gx.log` for the GX target and shader warmup. On EGL
initialization failure, the platform attempts direct VideoOut. If EGL
succeeds but the GX renderer cannot start, the CPU renderer can still send
its 1080p image through EGL. A separate `--software` build omits the driver.

In `boot.log`, divide GX frames by elapsed seconds in the grid summary.
The interval starts after the HUD appears and includes stops and collisions.
The speedometer estimate counts time with the first segment green. The
`over21ms` count measures gaps between newly drawn game frames. Use `gx`
in `timing.log` to check unique game frames and `out` for the display loop.
The OpenGL driver can wait for refresh during a drawing call. Those CPU
durations include waiting and cannot measure GPU execution time in isolation.

## Earlier software measurements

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
This run used [guest/raster.cpp](../guest/raster.cpp) for all drawing.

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

## Local renderer checks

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
using `glslangValidator -l` and dual-source blending enabled. The PS5 build
warms the upstream 144 keys. New variants can still take time on first use.

Run `sh tools/test_gl.sh` in Linux with Clang and Mesa EGL to check both
resolutions, the framebuffer swaps, sampled depth, clipping, overlays,
shader cache and color channel order. Run `sh tools/test.sh` for the CPU
fallback, input, setup components and reporting checks.
