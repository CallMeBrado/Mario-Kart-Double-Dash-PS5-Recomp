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

The flat renderer tests indexed positions from the current vertex buffer
against the camera edges, including the extra width at 16:9. A merged
triangle run can be dropped only if every vertex lies outside the same
plane. Split cameras must match their tile and scissor exactly. This test
excludes HUD draws and batches that use depth freeze.
Interpolation uses the same indices twice, with separate
buffers for the midpoint and the endpoint positions. Shadow volumes retain
both draws and their order. For matching states only the culling direction
and blend equation need to change.

At 2160p, adjacent 608 × 448 color and Z16 copies to 304 × 224 textures
can share a single draw with two outputs. Z16 stores two bytes per texel
and the alpha mask stores one. Texture swizzles restore the original
channels when sampling. Copies that clear, write back to RAM or use
different rectangles follow the general path. At lower resolutions the
two fog passes stay separate to preserve depth rounding.

## 4K Mushroom Cup

A manually driven 50cc cup on PS5 used 3840 × 2160, 120 Hz, High AA,
widescreen, interpolation and the BC7 HD pack. The four driving windows
follow sustained controller activity in cup order. They include some
time around the starting signals. They exclude loading and results.

| Course | Seconds | Rendered FPS | Lowest five seconds | Longest update |
| --- | ---: | ---: | ---: | ---: |
| Luigi Circuit | 136.2 | 119.67 | 119.21 | 19.90 ms |
| Peach Beach | 126.1 | 119.70 | 119.06 | 20.78 ms |
| Baby Park | 120.1 | 119.72 | 119.08 | 19.50 ms |
| Dry Dry Desert | 173.2 | 119.73 | 119.10 | 20.40 ms |

The combined 555.6 seconds averaged 119.71 rendered FPS with 59.94
original and 59.77 interpolated frames per second. The game clock
averaged 59.94 Hz. Of 66,539 updates, 157 exceeded 12.5 ms and none
exceeded 21 ms. The three course changes had isolated gaps of 110,
35 and 131 ms respectively. No new HD uploads were submitted on those
three updates. These are application timings from one run.

## Controller and menu checks

The development build ran at 3840 × 2160 with 60 Hz output and the HD
texture pack enabled. Local captures covered player selection, the online
mode picker, driver and kart selection, course selection and the pause menu.
The Controls tab showed Modern's R2 and L2 assignments. Assigning Square
to acceleration moved the item action to R2. The test also switched the
prompts between PlayStation, Xbox and GameCube.

A tester holding the DualSense confirmed three separate pulses at 70%
strength. The PS5 accepted the start and stop commands for each pulse.
A scripted run on Luigi Circuit also sent vibration commands during play.
The four-player test used one physical controller and three simulated
controllers. It did not test four physical motors or an Xbox adapter.
The original test used R2 to resume with Modern controls. That exposed a
menu mapping bug. The corrected build uses Cross to select in every layout,
including on the compact pause menu.

After removing the temporary input script, the 2160p player-selection
test recorded 600 rendered frames over 10.01 seconds. The longest interval
was 17.73 ms. This measurement covers the menu at the 60 fps cap.

## Local multiplayer

One PS5 ran Luigi Circuit with widescreen, High AA, sharpness off, the
BC7 HD pack and 120 Hz output. A temporary test build supplied virtual
controllers to the normal game input conversion and used a separate
memory card. The game reported two player views in Grand Prix, three
player views plus a spectator camera in three-player Versus, and four
player views in four-player Versus.

| Players | Mode | Resolution | Rendered FPS | Lowest five seconds | Game clock | Longest update |
| --- | --- | --- | ---: | ---: | ---: | ---: |
| 2 | Grand Prix | 4K | 119.73 | 119.49 | 59.94 Hz | 18.58 ms |
| 3 | Versus | 4K | 119.65 | 119.46 | 59.94 Hz | 20.21 ms |
| 4 | Versus | 4K | 118.60 | 114.66 | 59.95 Hz | 19.37 ms |
| 4 | Versus | 1440p | 118.84 | 117.08 | 59.94 Hz | 21.11 ms |

The table uses complete one-second samples from 8 to 35 seconds after
grid entry, about 26 seconds per run. The inputs included acceleration,
steering, both drift triggers, item use and driver changes. Some karts
hit barriers and stopped. These short tests include interpolation and
do not establish full-lap performance or physical controller support.

The four-player countdown and opening seconds were slower. Complete
samples in the first eight seconds averaged 66.93 FPS at 4K and
81.29 FPS at 1440p. The slowest seconds were 62.69 and 66.47 FPS,
respectively. No screenshots were taken in either measured window.

After the driving samples, the game resumed reading virtual P2 and P4
on their original ports after separate 3.7-second disconnections.
Multiple physical DualSense controllers and PS5 user assignment still
need a hardware test.

### Four-player countdown retest

The GPU now uses separate programs for textured points and ordinary
triangles. Adjacent smoke and dust sprites can share a draw when only
their colors differ. The renderer also groups alternating shadow passes
when the reordered surfaces cannot overlap in either the original or
interpolated view. Six local 4K replays with disc textures matched the
previous output pixel for pixel.

Two further PS5 runs used the same Luigi Circuit setup, 4K output,
four virtual controllers and HD pack. No captures were taken during
these timing runs. Rates count original and interpolated views.

| Run | Start FPS | Lowest second at start | Driving FPS |
| --- | ---: | ---: | ---: |
| Before | 66.93 | 62.69 | 118.60 |
| Updated, run 1 | 117.39 | 114.20 | 119.65 |
| Updated, run 2 | 118.02 | 115.88 | 119.68 |

As above, only complete samples within 0–8 seconds and 8–35 seconds
after grid entry count. The two updated runs averaged 117.73 FPS and
119.67 FPS respectively across those windows. The samples crossing
grid entry had peak gaps of 53.66 and 51.70 ms. Including them drops the
combined start to 115.68 FPS. The 120 Hz target still has occasional
misses. These tests include scripted collisions and no full laps.

The starting signal uses vertex colors to carry the red and green tint.
Two known DDS and PNG replacements discard intensity from transparent
texels. For those exact archive members, the game uses the disc lamp
texture. Other replacements and the user's ZIP remain unchanged.

### Battle Mode visual checks

The arena flyover keeps unused digits to the left of the original frame
and slides its title out to the right. In widescreen the renderer now
clips this title layer to the original canvas. The arena still fills
the display and player badges keep their positions at the outer edges.

Short PS5 tests at 4K and 120 Hz with High AA, the HD pack and virtual
controllers covered the flyovers and early gameplay on a separate save.

| Arena | Mode | Players | Checked during play |
| --- | --- | ---: | --- |
| Cookie Land | Balloon Battle | 4 | Balloons, player labels and map |
| Block City | Shine Thief | 2 | Timers and Shine marker |
| Pipe Plaza | Bob-omb Blast | 3 | Score stars and spectator frame |
| Nintendo GameCube | Balloon Battle | 4 | Split views and map markers |

These checks did not cover the two unlockable arenas or match results.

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

## 120 Hz tests

### Interpolated racing

With a 120 FPS cap and a 120 Hz OpenGL display, the
[receiver](../guest/bridge.cpp) prepares an extra view between successive
race batches. It reads transformed vertices without modifying the game.
The [matcher](../guest/interpolate.cpp) checks materials, viewport, source
indices, triangle topology and motion. A rigid course transform helps
distinguish repeated objects. Rapidly spinning wheels move with the kart
but retain their shape and orientation from the newer frame. HUD elements
and unmatched geometry also use the newer frame.

The first pass draws the midpoint. The next refresh draws the original
batch, adding about one display interval (8.3 ms) before that view appears.
Texture uploads, eviction and game presentation counters advance once per
original batch. The renderer skips interpolation across dropped batches,
long gaps, insufficient matches, partial clears and guest memory writebacks.
It prioritizes the original view when the batch is already 14 ms old.
The simulation, input polling and audio clocks retain their normal rates.

At 2560 × 1440, a headless Mesa replay of 16 consecutive pairs from Luigi
Circuit produced a different intermediate image for every pair. Each
original image after interpolation was pixel-identical to the corresponding
ordinary draw. In eight three-frame tests, we withheld the middle frame,
interpolated its neighbors, and compared each image to the withheld frame.
Mean absolute RGB error on a 0–255 scale was 3.81 for interpolation, 9.56
for the earlier frame and 8.91 for the later frame. These are image tests.

### PS5 measurements at 1440p

One PS5 ran Luigi Circuit with widescreen, High anti-aliasing, sharpness
off and the two port counters visible. The first acceleration run used
60 Hz output with interpolation disabled. The 120 Hz runs used the
revised matcher and gave original frames priority when late.

| Run | Elapsed | VI ticks | Original | Extra | Rendered FPS | Gaps over 12.5 ms | Longest gap | Speedometer active |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 60 Hz acceleration | 10.010 s | 600 | 600 | 0 | 59.94 | — | 18.81 ms | 8.71 s |
| 120 Hz acceleration | 10.009 s | 600 | 600 | 599 | 119.79 | 3 | 16.93 ms | 9.21 s |
| 120 Hz grid and steering | 45.010 s | 2,698 | 2,698 | 2,680 | 119.48 | 26 | 18.80 ms | 17.15 s |

The display code reuses unchanged FPS and debug panel pixels. Before this
change, the acceleration and grid tests averaged 119.38 and 119.22 FPS,
with 7 and 35 gaps above 12.5 ms. Traffic, steering and stops varied.
The tests cannot isolate the cache's contribution. The timing comes from
the app and counts new draws. HDMI delivery was not measured separately.

The straight runs kept the same 600 retraces in about ten seconds. The
grid test included a countdown and stops against barriers. These tests
support normal game speed. Full laps, identical kart trajectories, drift,
collisions, items and multiplayer still need separate comparisons.

### Earlier runs without interpolation

On the same PS5, the OpenGL driver accepted 120 Hz at both resolutions.
In the original build, the display loop reused the last game texture
when there was no new GX batch. The guest ran at its original NTSC rate.

| 120 Hz run | Output updates/s | New game FPS | Gaps over 21 ms | Longest gap |
| --- | ---: | ---: | ---: | ---: |
| Standard, 1440p | 119.51 | 59.95 | 281 | 25.70 ms |
| Standard, 2160p | 118.96 | 59.93 | 629 | 27.64 ms |
| Scene redraw test, 1440p | 119.47 | 59.94 | 221 | 26.96 ms |
| Scene redraw test, 2160p | 117.10 | 59.94 | 143 | 30.89 ms |

The standard runs used `019c6a9`. A temporary test build drew the last
race batch again on spare refreshes. It re-uploaded the vertex and index
buffers and repeated drawing, framebuffer effects and filtering without
advancing the game or changing texture lifetimes. Counters confirmed
119.47 complete scene passes per second at 1440p and
117.10 at 2160p. Those extra passes reused the same positions.

The output column uses complete one-second samples inside the 35–80 second
window. It counts app updates, with no external HDMI measurement. The
other columns use the full 45-second grid interval and count gaps between
new game frames. The speedometer check did not verify sustained forward
motion. The kart could stop or face the wrong way. These tests exercise
the race scene and traffic, with different routes across runs.

A separate 1440p test held the accelerator for 10.010 seconds without
automatic steering. The regular build drew 600 new frames in 600 game ticks
(59.94 FPS), with 40 gaps above 21 ms and a longest gap of 25.78 ms.
Complete one-second samples within that interval averaged 119.85 display
updates per second. Captures outside the measured interval showed the kart
on the grid and then farther along the track at 25 mph against a barrier.

In these tests the standard build
produced about the same number of new frames at both caps and many fewer
long gaps at 60. At 120 Hz, one additional refresh before a new image can
stretch a nominal 16.7 ms interval to roughly 25 ms.

## Reproducing the console test

Build with `python -B build.py --opengl` after [SDK setup](../README.md#rebuild-and-verify).
Use the 120 FPS cap for interpolation or 60 FPS for a baseline. Restart
after setting the cap. Use widescreen, High anti-aliasing and sharpness off.
For each launch, these optional files under `/data/mkdd/` are consumed once.

| File | Contents | Effect |
| --- | --- | --- |
| `resolution-test.once` | `1440` or `2160` | Override this launch's render height and EGL output size. Saved settings stay unchanged. |
| `timing-test.once` | `1` | Sample frame counts and stage durations for up to five minutes. |
| `timing-test.once` | `2` | Collect the detailed local trace for up to 15 minutes, including renderer counters and controller activity. |
| `race-test.once` | `g` | Enter a race, accelerate and steer using the image. Physical controls cancel the test. |
| `race-test.once` | `r` | Accelerate straight for ten seconds after the race HUD appears. |
| `software.once` | Any | Skip EGL for one launch and use direct VideoOut. |

Check `platform.log` for the selected renderer, surface dimensions and
refresh rate, and `gl-gx.log` for the GX target and shader warmup. On EGL
initialization failure, the platform attempts direct VideoOut. If EGL
succeeds but the GX renderer cannot start, the CPU renderer can still send
its 1080p image through EGL. A separate `--software` build omits the driver.

In `boot.log`, divide GX frames by elapsed seconds in the grid summary.
The interval starts after the HUD appears and includes stops and collisions.
The speedometer estimate counts time with the second segment green. The
`over21ms` count measures gaps between newly drawn game frames. Use `gx`
in `timing.log` for original frames and `out` for the display loop. Each
row counts `mid` additional draws and `rendered` total draws, excluding
`repeats`. The detailed trace includes matched, moved and eligible vertex
counts. In the race summary `over12500us` counts intervals over 12.5 ms
between new images, including generated views. The trace field `over12500`
measures intervals between app updates even if the image repeated.
The OpenGL driver can wait for refresh during a drawing call. Those CPU
durations include waiting and cannot measure GPU execution time in isolation.

Mode 2 adds one `pad_active` bit per interval. It records whether any
connected pad used a face button, direction, R1 or Options. It ignores
sticks and triggers, so a zero can also mean coasting. No button values
or player identifiers are saved. The local counters `gl_draws`,
`gl_culled`, `gl_pairs` and `gl_shadows` count submitted geometry draws,
rejected runs, combined color/depth passes and shadow state switches per
interval. None of these fields are sent to the reporting service.

For HD packs, `hd_bytes` counts replacement texture bytes submitted during
the interval. `hd_max_us` is the longest app update that submitted any
replacement bytes. Compare `peak_hd_bytes` with `peak_queue_us`,
`peak_render_us` and `peak_present_us` on the slowest update. A zero byte
count rules out a new upload on that update, though earlier GPU work may
still be in flight. These measurements stay in the local timing log.

The OpenGL renderer starts preparing driver and kart sheets, HUD sprites
and other shared textures during startup and menus. It stops scheduling
speculative reads at 160 MiB of GPU texture data. Active requests take
priority. The cache retains up to 512 MiB of image payload across changes
to GX texture IDs and evicts unused images first. The original game image stays
visible until every mip level is ready. Both halves of an interpolated
frame use the same image.

The PS5 driver expands BC7 to RGBA8. The renderer estimates the space
needed for each mip chain using the driver's row pitch and page size.
Above a 1 GiB target it releases up to four idle images per original
frame. Live images stay available until the game retires their IDs.
The limit on image payload still applies during this cleanup.

The custom driver uses linear storage for immutable textures used only
for sampling, including the UI and nameplate atlas. These textures no
longer reserve a tiled render target as well. The hint is local to the
allocating thread and applies only during the matching storage call.
EFB copies, depth targets and scanout retain their normal layouts.

The PS5 prepares the known GX programs before starting the game. It
draws each program into a one-pixel viewport with the matching vertex
layout, then clears the offscreen framebuffer. This also prepares native
shader variants that the driver normally builds at first use. The GX
program list still persists in `gl-shaders.bin`. The port no longer
enables the driver's separate per-variant disk cache, whose synchronous
reads and writes can stall a race. Existing cache files are left intact.

During widescreen racing the renderer transfers at most 48 KiB of HD
data per display update, or 96 KiB during menus. BC7 transfers follow
4×4 blocks, including partial tiles at image edges. A new texture can
take several updates to appear. In the timing log, `hd_frame_bytes` and
`hd_peak_us` record the maximum transfer size and maximum time spent
servicing the HD cache in each interval. `peak_hd_us` measures cache work
on the slowest app update. `hd_preloaded`, `hd_reused`, `hd_binds` and
`hd_failed` are cumulative counts of speculative loads completed, new
IDs served from the cache, ID bindings and failed replacements.

The widescreen race HUD keeps both scrolling icons, their clipping bounds
and all four decorative layers together for each item slot. The single-player
clock uses the same positions as the original 608-pixel view from its left
edge. This leaves the course map and moving player markers at the right.
The CPU and OpenGL renderers share these placement rules.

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
