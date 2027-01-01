<div align="center">

<img src="docs/images/banner.jpg" alt="Mario and Peach racing alongside Yoshi and Daisy" width="100%">

# Mario Kart: Double Dash!! on PS5

**Two drivers, one kart. Race with up to four players on one PS5 or eight online in this native GameCube port.**

![Platform](https://img.shields.io/badge/platform-PS5%20homebrew-0070D1?style=for-the-badge&logo=playstation&logoColor=white)
[![Release](https://img.shields.io/github/v/release/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp?style=for-the-badge&color=FFC933&label=release)](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/latest)
![Frame rate](https://img.shields.io/badge/up%20to-120%20fps-7B4DFF?style=for-the-badge)
![Resolution](https://img.shields.io/badge/up%20to-4K-3EC98A?style=for-the-badge)

[![Get it on RecompStore](https://recompstore.com/assets/press/badge-dark.svg)](https://recompstore.com/game/PPSA94042)

[**Download**](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/latest) · [Features](#features) · [Install](#install) · [First launch](#first-launch) · [Local mods](#local-mods) · [Picture choices](#picture-choices) · [PS5 settings](#ps5-settings) · [Help](#help) · [Build it](#build-it)

</div>

---

## Features

- 🎮 **Play on the couch.** Race in split screen or share a kart with a friend. One drives while the other handles items and side attacks.
- 🌐 **Race online.** Vote for a course, stay together between rounds or host a private Grand Prix with your own cup and rules.
- 🎈 **Battle with up to four players** in Balloon Battle, Shine Thief or Bob-omb Blast.
- 🏁 **Chase a ghost** in Time Trials, compare lap times and climb the world rankings.
- ⚡ **Race in widescreen** at up to 4K and up to 120 fps with frame interpolation on a 120 Hz display.
- 🔘 **Set up each controller.** Choose Classic, Modern or Custom, adjust rumble and pick PlayStation, Xbox or GameCube prompts.
- 🎨 **Add an HD texture pack** from a phone or computer, at setup or later.
- 🧩 **Import [local mods](#local-mods)** for solo and split-screen play. Keep up to eight packs installed and switch them on or off individually.
- 💾 **Keep separate saves** for registered PS5 users, including trophies and unlocks.

> [!NOTE]
> **New in [v1.3.0](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/tag/v1.3.0)** · Hold Player 1’s touchpad for one second and choose **System → Mods → Import mod ZIP**. Online Play automatically switches back to the original game files.

## Screenshots

Captured on PS5 with an optional HD texture pack. Select a picture to see it at full size.

| Rainbow Road | Daisy Cruiser |
| :---: | :---: |
| [<img src="screenshots/01-rainbow-road.png" alt="Mario and Luigi racing on Rainbow Road">](screenshots/01-rainbow-road.png) | [<img src="screenshots/02-daisy-cruiser.png" alt="Karts racing across the deck of Daisy Cruiser">](screenshots/02-daisy-cruiser.png) |
| **DK Mountain** | **Shine Thief** |
| [<img src="screenshots/03-dk-mountain.png" alt="Three karts airborne on DK Mountain">](screenshots/03-dk-mountain.png) | [<img src="screenshots/04-shine-thief.png" alt="Four players chasing the Shine on the Nintendo GameCube arena">](screenshots/04-shine-thief.png) |

## What you need

| | |
| --- | --- |
| **PS5** | A homebrew-enabled PS5 running [ShadowMountPlus](https://github.com/drakmor/ShadowMountPlus) and a registered local user for your save |
| **Game** | Your own uncompressed North American GameCube ISO (`GM4E01`). The download contains the port and runtime. |
| **Phone or computer** | A browser on the same trusted network as the PS5 for the first upload |
| **Storage** | Room for the app, your ISO and any optional texture ZIP |
| **TV** | A 120 Hz display for 120 fps. The game starts at 60 fps. |

## Install

### With RecompStore

1. Open **Games** in RecompStore on your PS5.
2. Find [Mario Kart: Double Dash!!](https://recompstore.com/game/PPSA94042) by **CallMeBrado** and choose **Install**.
3. Launch it from the home screen and follow [First launch](#first-launch).

### Manually

1. Download [`PPSA94042-1.3.0.zip`](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/download/v1.3.0/PPSA94042-1.3.0.zip) from the [release page](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/tag/v1.3.0). You can verify it with [SHA256SUMS](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/download/v1.3.0/SHA256SUMS).
2. Unzip it. Check that another app isn't already using the title ID `PPSA94042`.
3. Use FTP to copy the whole `PPSA94042` folder to `/data/homebrew/` on the PS5. Check that the executable is here.

   ```text
   /data/homebrew/PPSA94042/eboot.bin
   ```

4. Run ShadowMountPlus and open the game from the home screen.

### Update

> [!IMPORTANT]
> Wait for saving to finish, close the game and **keep `/data/mkdd/` intact**. It holds your uploaded ISO, HD textures, local mods, port settings and [per-user saves](docs/setup.md#saves-and-updates).

Install the update in RecompStore or copy the new `PPSA94042` folder over the existing one. If you're moving from an older shared save, launch first as the user who should inherit it. To change saves, close the game, switch PS5 users and relaunch.

## First launch

1. **Choose your PS5 user.** Launch as the registered user who should own the save.
2. **Open the upload page.** On your phone or computer, open the HTTP address shown on the TV. Enter the six-digit code if prompted.
3. **Send your game.** Choose your uncompressed `GM4E01` ISO and, optionally, one [Dolphin HD texture ZIP](docs/setup.md#hd-texture-packs). Select **Send to PS5** and leave the page open through verification.
4. **Pick a resolution.** Use Up or Down and press Cross to confirm. 1440p is preselected.
5. **Press Options** on the title screen. Later launches skip the upload when the game finds a valid ISO.

Keep the upload page on your trusted local network. It closes automatically after setup.

## Play online

Press **Triangle** at **How many players?** Each PS5 runs the game locally and contributes one online player. Local split screen stays separate.

| Mode | How to play |
| --- | --- |
| **Quick Match** | Press Cross on VS Race or a battle mode, pick your team and vote. If a compatible match is underway and has room, you can wait for the next vote. |
| **Private room** | Press Square to host or Triangle to join with an eight-digit code. Set the engine class, items, CPU opponents and race count. |
| **Grand Prix** | Choose Grand Prix to host a private cup. Pick a standard cup or build your own track order. |
| **Time Trials** | Press L1 on the mode screen to see course records and race ghosts. |

Stay on public results for eight seconds to vote again with the group. Press Circle on results to leave and keep your XP. See the [online guide](docs/online.md) for friends, rankings, room settings and [hosting a relay](docs/online.md#host-with-docker-and-nginx-proxy-manager).

## Picture choices

Choose a resolution on first launch. You can also use **Picture → Graphics preset** in Port settings.

| Choice | Resolution | Frame cap | Anti-aliasing | Texture filtering |
| --- | --- | --- | --- | --- |
| **Performance** | 1440p | 120 fps | Low | 4× |
| **Quality** | 2160p (4K) | 60 fps | High | 16× |

For **4K at up to 120 fps**, select **2160p** and the **120 fps** cap in Graphics. Leave **Picture → Frame interpolation** on and restart. Interpolation adds frames between game updates while the simulation keeps its original timing.

In [one 4K Mushroom Cup run on PS5](docs/ps5-rendering.md#4k-mushroom-cup), the four driving sections averaged **119.71 rendered fps** including interpolated frames. Loading and results were excluded. Performance varies by course, effects and player count.

## PS5 settings

Hold **Player 1’s touchpad for one second** outside an online match to open **Port settings**. Use **L1 / R1** to switch tabs. Pause an offline race first if you want to stop the action.

| Tab | What you can change |
| --- | --- |
| **Graphics** | Frame cap, render resolution, widescreen, anti-aliasing, sharpening and HD textures |
| **Picture** | Presets, anisotropic filtering, interpolation, brightness, contrast and saturation |
| **Play** | Master volume, left stick dead zone and steering sensitivity |
| **Audio** | Music, engines and effects |
| **View** | Camera distance, field of view, HUD size and position, and widescreen menus |
| **Controls** | Per-player layout, button mapping, vibration, trigger threshold and shared button style |
| **System** | FPS counter, debug info, anonymous logs, notifications, texture upload, update checks and [Mods](docs/setup.md#local-mods) |

Widescreen menus are on by default. They keep text, characters and karts in proportion. Turn off **View → Widescreen menus** to keep races wide and menus in 4:3. The title illustration has checkered side panels. Movies retain their original framing.

### Local mods

Use trusted ZIPs that replace existing disc files such as courses, battle arenas, menus or audio. The importer keeps your ISO intact. Executable patches and modified ISOs aren't supported. For Dolphin texture packs, use **System → Upload texture pack**.

1. Hold Player 1’s touchpad for one second. Press **L1** for **System**, then choose **Mods → Import mod ZIP**.
2. Open the address on the TV from a phone or computer on the same network. Enter the six-digit code and send the ZIP.
3. Press **Circle** to return to the library. New packs start enabled. Press **Cross** to toggle a pack or **Square** twice to remove it. Restart to apply changes.

**Going online?** All online modes use the original disc files, including private rooms. If a replacement is already in memory, the game asks you to restart once and skips mods on the next launch. Your enabled packs stay installed.

**Trouble starting?** Hold **L1** while launching to skip mods for that session. [Check the ZIP layout, file limits and pack priority](docs/setup.md#pack-format).

### Controller layouts

| Action | Classic (default) | Modern |
| --- | --- | --- |
| Accelerate / brake | Cross / Circle | R2 / L2 |
| Drift or side attack | L2 / R2 | L1 / Cross |
| Switch drivers | R1 | R1 |
| Use item | Square or Triangle | Square or Triangle |
| Select / back in menus | Cross / Circle | Cross / Circle |

Choose **Controls → Player** and open **Button mapping** to edit a layout. The diagram highlights the selected action. Vibration starts at 70%. The [controller guide](docs/controls.md#controller-layouts-and-vibration) covers custom bindings, rumble and button styles.

## Help

| What you see | What to do |
| --- | --- |
| Setup won't open | Use the exact `http://` address and port shown on the TV. Check that both devices are on the same network. |
| The ISO is rejected | Check the region and revision. Use an uncompressed full or trimmed `GM4E01` ISO with all game data intact. RVZ and ZIP files won't work as discs. |
| You want to add textures later | Choose **System → Upload texture pack**, send the ZIP and restart. |
| 4K still looks like 1440p | Full 4K output begins on the next launch after you choose 2160p during setup. |
| The game stays at 60 fps | Check that your display and PS5 output support 120 Hz, select the 120 fps cap and enable frame interpolation. Restart the game. |
| Your save is missing | Close the game and launch as the same registered PS5 user. Keep the contents of `/data/mkdd/` when updating. |

[Setup and troubleshooting](docs/setup.md) · [Controls](docs/controls.md) · [Online play](docs/online.md) · [Open an issue](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/issues)

## Privacy

- **Anonymous reports are on by default.** The maintainer receives performance data, the course being played, diagnostics for slowdowns, freezes and port errors, the console model and system software version, a persistent random installation ID and periodic 480 × 270 game screenshots.
- Outside online play, the maintainer can also watch the game live without an on-screen indicator. Game images can show names and initials.
- Turn off **System → Send anonymous logs** to stop reports and image sharing. Before first launch, you can set `anonymous_logs = 0` in `/data/mkdd/port-settings.ini`. This choice persists across updates. Update checks and notifications also require reports to be on. [Reporting details](docs/reports.md)
- Online play uses separate player and installation identifiers. Other racers see your name and level. The relay keeps connection and match records for progression, rankings and moderation. [Online play and data](docs/online.md)

## Build it

To build the current release from source, check out [v1.3.0](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/tree/v1.3.0). For the corrected v1.2.0 ZIP, use [the menu fix commit](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/commit/454ace866d56e6ea5a126c08552e9953af881527).

Use Windows, PowerShell, Git, Python 3.11+, FFmpeg with AVIF support and the local PS5 toolchain described below. Place a single uncompressed `GM4E01` ISO in the project root or pass its path with `--iso`.

After [setting up the toolchain](#rebuild-and-verify), run these commands in the project root.

```powershell
python -B tools/opengl.py
python -B build.py --opengl
python -B build.py --check
```

The installable folder is `build/setup/PPSA94042`. Keep `build/title/PPSA94042` private because it contains your ISO. See the [release guide](docs/store/packaging.md) to package the ZIP and checksum.

<details>
<summary><b>What's in this repository</b></summary>

| Path | What it contains |
| --- | --- |
| [`src/`](src/) | Port settings, browser setup, online menus, texture packs and reporting |
| [`guest/`](guest/) | Game hooks, renderer, widescreen layouts, input mapping and saves |
| [`platform/`](platform/) | PS5 display, audio, controllers and title metadata |
| [`online/`](online/) | Matchmaking, race relay, rankings and Docker deployment |
| [`tools/`](tools/) | Build, packaging and test scripts |
| [`tests/`](tests/) | Tests for rendering, controls, uploads, profiles and multiplayer |
| [`docs/`](docs/) | Player guides, technical notes and release instructions |
| [`screenshots/`](screenshots/) | The four gallery images above |

</details>

<details>
<summary><b>Toolchain setup, rebuild and verification</b></summary>

## Rebuild and verify

The builder reuses unchanged object files. It selects OpenGL when the SDK is installed. Use `--opengl` to require it or `--software` for the CPU-only version. Neither uploads the title.

The supported DOL SHA-1 is `e389e50357d4a5076ab3d38672204658f411123d`. The input disc stays unchanged. The PS5 build checks the size of zero-filled load segments to catch earlier launch failures.

Put the Pokopia builder's Zig tools in `.local/zig/` and the SDK, native runtime, link recipe, builtins and native tool in `.local/toolchain/`. Create `.local/guest.json` with these paths.

```json
{
  "sdk": ".local/toolchain/sdk",
  "zig": ".local/zig/zig.exe"
}
```

For OpenGL, install GitHub CLI, Mako, PyYAML, tar and GNU patch. Run `python -B tools/opengl.py` on the first build or if the local driver predates the sample-only texture optimization. The installer verifies the [PS5 OpenGL 1.0.2 archive](https://github.com/JMUtechnologies/ps5-opengl/releases/tag/v1.0.2) and builds the two-worker driver in `.local/opengl`. The SDK retains its license files and third-party notices.

The **How many players?** screen uses the supplied [DualSense artwork](assets/dualsense.avif) for all ten icons. FFmpeg decodes it into `build/art/`. If WSL lacks FFmpeg, run `python -B tools/embed_controller.py` once in PowerShell before the host tests.

For release builds, supply a 512 × 512 RGB or RGBA PNG at `.local/icon0.png` and a 16:9 JPEG at `.local/mkdd-launch-source.jpg`. You can use [the banner above](docs/images/banner.jpg) as the launch artwork. The builder uses FFmpeg's Lanczos scaler and `etcpak` for the PS5 texture format. Local builds without a custom icon can fall back to the disc banner.

The first build fetches pinned upstream sources into `.local/dd/` if absent. Generated game code, the disc copy, binaries, captures and local test saves stay under `build/`. Keep that folder, the source disc and `.local/` out of source control.

Run the host tests after building. This machine has Clang and LLD in the PS5Build WSL distribution. The smoke test arguments set display Hz, seconds, number of pads and optional render height. It writes raw 1920×1080 BGRA captures, a test settings file and a separate virtual card in `build/preview/`.

```powershell
wsl.exe -d PS5Build --exec sh tools/test.sh
wsl.exe -d PS5Build --exec sh tools/test_gl.sh
wsl.exe -d PS5Build --exec python3 -B tests/setup_test.py
wsl.exe -d PS5Build --exec python3 -B tests/save_boot.py
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 10 1
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 36 4 1440 menu
wsl.exe -d PS5Build --exec sh tools/smoke.sh 120 33 4 1440 menu
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 31 1 1440 probe
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 32 1 1440 probe2
wsl.exe -d PS5Build --exec sh tools/smoke.sh 120 61 4
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 51 1 1440
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 59 1 1440 race
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 85 1 1440 grid
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 59 1 1440 filters
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 56 4 1440
```

The smoke test checks for visible game output, the expected clock range, the debug HUD, the in-game overlay and the player menu in longer multiplayer runs. Inspect the captures to confirm the chosen race and split-screen layout. The optional `menu` mode alternates stick directions with two to four virtual controllers and times the first rendered frame showing the expected player count. The `probe` mode exercises the one-time menu test with no physical input. The `race`, `grid` and `filters` modes check for a new result in the local log.

## Build a RecompStore release

After [building with OpenGL](#rebuild-and-verify), run the following commands
from the project root. Release builds require both the icon and the
launch backdrop described above.

```powershell
python -B tools/store_release.py
python -B tools/store_release.py --check
python -B tests/store_release_test.py
```

The [release guide](docs/store/packaging.md) covers the archive, source
and listing. The release script only writes local files.

</details>

<details>
<summary><b>Earlier development measurements and installation checks</b></summary>

These historical runs used earlier builds. For current instructions, see [Install](#install) and the [PS5 renderer notes](docs/ps5-rendering.md).

## Earlier software widescreen checks

The PS5 ran Luigi Circuit at 2560×1440 internal resolution, a 60 fps cap and 120 Hz output with High anti-aliasing and sharpness off. The test verified TIME and LAP before and after each ten-second acceleration interval. The grid figure covers 30–40 seconds after startup.

| 16:9 build | Grid fps | Acceleration fps | Drawn frames / ticks | Gaps over 21 ms | Longest gap |
| --- | ---: | ---: | ---: | ---: | ---: |
| First console test | 52.67 | 56.94 | 570 / 600 | 29 | 26.1 ms |
| `748214a` | 55.19 | 57.94 | 580 / 600 | 34 | 25.0 ms |

Both acceleration intervals lasted 10.010 seconds. The second run drew more frames and had more gaps over 21 ms. These short runs do not establish sustained 60 fps. Both used the older 1920×1080 VideoOut path.

On the PC, one through four players reached Luigi Circuit using simulated controllers. The three-player spectator border was checked again after adjusting its corners. At 1440p, replaying 97 captured scenes gave identical pixels and intermediate textures before and after the performance changes in both aspect ratios. With widescreen and filters off, the same scenes matched the previous 4:3 release. Split screen with physical PS5 controllers still needs testing.

### Manual race and follow-up tests

A five-minute manual PS5 trace on `0d559d2` used 1440p widescreen, High anti-aliasing, sharpness Off, a 60 fps cap and 120 Hz display output. Three sustained drops started 68.4, 110.8 and 153.2 seconds after launch. They lasted 10–13 seconds each and averaged 30.0 fps combined. Other samples between 44.2 and 190.6 seconds averaged 56.0 fps. The game continued submitting about 60 frames per second. The player confirmed the results or replay was visible during the final stretch, which averaged 31.1 fps from 190.6 to 300.2 seconds. The trace did not record the exact point on the course or the transition to results.

The following measurements replayed captured Luigi Circuit frames on a PC with the same resolution and filters. Each value averages the median times of two 31-repeat runs per frame, with the build order reversed for the second run. Times include geometry preparation, drawing and filtering. They exclude simulation, frame pacing and the system display flip.

| Scene | Renderer from `0d559d2` | Updated renderer |
| --- | ---: | ---: |
| Sun glare, two frames | 18.43 ms | 12.22 ms |
| Standings | 16.37 ms | 9.33 ms |
| Close-up during the transition | 20.89 ms | 10.77 ms |
| Race frame without glare | 9.98 ms | 10.02 ms |

The glare changes preserved every display pixel and intermediate texture in 159 captures tested in both aspect ratios with High anti-aliasing. The standings layout was corrected separately. A console retest is needed to establish which effects caused the recurring drops and how the new build performs during a full race.

## Earlier 4:3 checks

* **PS5 player selection** was measured in two 150-second runs at 1440p internal resolution, a 60 fps cap and measured 120 Hz output. One controller was connected. With one player highlighted, 7,796 game frames were drawn in 130.14 seconds (59.91 fps). With two players highlighted, 7,799 frames were drawn in 130.85 seconds (59.60 fps). Both runs measured 59.94 game clock ticks per second.
* **Frame pacing** was steady except for the optional diagnostic capture. Writing the second screenshot took one frame to 751 ms. After that capture the PS5 drew all 7,200 submitted frames in 120.12 seconds (59.94 fps), with no display intervals over 21 ms. Ordinary launches skip the capture.
* **Open issue** — the initial manual session reported 20 fps at 65 and 125 seconds. The player confirmed the first sample came from player selection. Both longer tests reported 60 fps at those times. The cause of the original drop remains unknown. The two menu tests did not cover character selection or racing.
* **Browser setup** accepted a 491,004,992-byte image on loopback, verified the executable and all 166 file extents, and started automatically. The saved copy matched the source SHA-256. The next launch skipped setup. On-console browser transfer speed still needs testing.
* **Player selection at 1440p** averaged 59.73 fps on the PC with a 60 Hz target and four virtual controllers, up from 48.42 fps. All 31 moves registered. Median time from simulated stick input to a visible selection change fell from 81.1 to 53.2 ms. These figures exclude physical controller and display latency.
* **PS5 character and kart selection** improved from 106 frames in 5.013 seconds (21.1 fps) to 300 frames in 5.005 seconds (59.9 fps) between 20 and 25 seconds into the same automated route. The two tests of that optimization had no frame gaps over 21 ms in that interval. This is a different screen from the player count menu.
* **PS5 single-player racing** on Luigi Circuit used 1440p internal rendering, a 60 fps cap and 120 Hz display output. Each run accelerated for ten seconds with the single-player HUD visible at both ends. Screenshot capture was off.

| Build | Change | Drawn frames | Drawn fps | Gaps over 21 ms | Longest gap |
| --- | --- | ---: | ---: | ---: | ---: |
| `eb7f215` | Previous baseline | 329 / 601 ticks | 32.84 | 329 | 50.0 ms |
| `a46d0b1` | Balance sky, particles and scanout | 425 / 599 ticks | 42.50 | 321 | 34.9 ms |
| `64a24d2` | Specialize shading and overlap late flips | 472 / 600 ticks | 47.15 | 130 | 35.0 ms |
| `4811e54` | Wait briefly for the next GX frame | 582 / 600 ticks | 58.15 | 28 | 25.0 ms |
| `f99983a` | Prepare geometry on the receiver thread | 599 / 600 ticks | 59.85 | 2 | 25.0 ms |
| `eccf45f` | Anti-aliasing and sharpness on High | 598 / 600 ticks | 59.79 | 3 | 25.1 ms |

With the filters off, the interval from 30 to 40 seconds around the race start improved from 33.1 to 57.6 fps. The 599-frame drive took 10.009 seconds. The game clock ran at 59.95 Hz. With both filters on High, the start averaged 57.28 fps and the ten-second drive averaged 59.79 fps. A single pair of runs cannot isolate the cost of the filters. Gaps are measured between newly rendered game frames, independently of the display refresh rate.

**PS5 grid start** on `9245559` used automatic acceleration and steering with both filters off. The game drew 2,621 frames over 45.003 seconds (58.24 fps), including 108 gaps over 21 ms. The first green speedometer segment was active for 20.072 seconds. The average includes stops and low-speed driving. The longest gap was 30.7 ms. This does not establish a sustained 60 fps across a full lap.

* **Rendering checks** compared eight captured frames at 1080p, 1296p and 1440p against `eb7f215`. All 24 comparisons matched byte for byte at scanout and in the copied textures before post-processing. The test includes character selection, START and races with one and four players. A separate test checks the nine combinations of anti-aliasing and sharpness pixel by pixel against the scalar implementation.
* **Live graphics options** default to Off. On three single-player PC captures at 1440p, enabling both filters on High added 0.05 to 0.09 ms to the median final image conversion. The cost varies with the scene and machine. See [Graphics controls](docs/controls.md).
* **PC single-player racing** uses simulated controls and a silent audio sink. With both filters set to High through the settings file, the PC drew 597 frames over 10.003 seconds (59.68 fps). No gap exceeded 21 ms.
* **PC split screen** reached Luigi Circuit with four virtual controllers at 1440p. An earlier test drew 801 frames in 14.093 seconds of racing (56.8 fps). The prior run averaged 19.3 fps over 12.2 seconds. These short samples cover slightly different race intervals. Four physical controllers on PS5 still need testing.

For local startup diagnostics, `/data/mkdd/boot-test.once` requests counters and two game framebuffer captures at 15 and 30 seconds. The app consumes the marker before booting. Ordinary launches skip captures. Captures stay on the console unless manually retrieved.

To inspect a specific scene while the game runs, create the empty marker `/data/mkdd/capture.once`. The game checks twice a second and consumes one request per capture. It replaces `/data/mkdd/capture.bgra` after the 1920×1080 BGRA frame is fully written. The file includes game and port overlays. Saving a frame can briefly pause rendering, so keep it separate from performance measurements. The reporting service never sends this file.

The separate `/data/mkdd/menu-test.once` marker enables a one-time player-count test. It sends Cross during the intro and stops at player selection. A marker starting with the digit `2` adds one downward stick movement to highlight two players without confirming. Once the menu settles, the test records ten seconds of frame counts and gaps in `boot.log`. A button press or left stick movement cancels the test. This marker alone saves no images. Ordinary launches send no automatic inputs.

Use `/data/mkdd/race-test.once` for the single-player check. The game presses Cross through the default choices, looks for TIME and LAP on the race HUD and holds acceleration from about 42 seconds after startup. It records ten seconds of game clock ticks, drawn frames and frame gaps in `boot.log`. Controller input cancels automation. The test stops within 58 seconds and leaves the game running. This marker saves no screenshots. Use only one automatic input test per launch.

To compare the two filters, start the same marker with a lowercase `f`. It enables High anti-aliasing and High sharpness for the short race test only. The regular choices apply again on completion, timeout or controller takeover. No settings file is changed.

For a 45-second grid start, put a lowercase `g` at the start of `race-test.once`. This test starts accelerating around 35 seconds after startup and steers toward grey road pixels on Luigi Circuit. It stops within 88 seconds. The local log estimates motion from the first green speedometer segment. This test can go off track, hit a wall or turn the wrong way. A controller input ends automation immediately.

For a longer passive test, `/data/mkdd/timing-test.once` starts a 150-second trace in `/data/mkdd/timing.log`. Each five-second interval gives elapsed milliseconds, display submissions, retraces, guest frames submitted and drawn, frames on player selection, the last highlighted row and average microseconds spent on input, the app, flip submission and display waiting. The last three fields show the longest interval, the number over 21 ms and the number that took more than 16.683 ms from input through flip submission. Physical input stays active. These measurements stay on the PS5 and this marker saves no images.

For a manual race, start the marker with the digit `1` to sample every second for five minutes. The game consumes the marker at startup and leaves all inputs to the players. Each row adds the number of output frames using the expanded camera, the mean GX command and triangle counts of the displayed batches, and the batch counts at the longest app update. An update includes waiting for a batch, rendering, filters and UI. Repeated frames contribute zero triangles and commands. The widescreen flag includes grid and course previews. The trace records no course name or kart position. Use the latest time reset in the log to isolate a run and divide total `rendered` by elapsed seconds for displayed scene FPS. The `gx` and `mid` counts separate original and interpolated frames.

The detailed trace also averages the time in microseconds spent acquiring a game frame (`queue_us`), drawing it (`render_us`) and preparing the display image including filters (`present_us`). The display flip is timed separately. `results` counts frames showing the widescreen standings table. `compact` counts frames using the optimized sample layout for high resolutions. These fields stay in the local timing log. Normal play skips the extra clock reads.

## Installation and normal launch

1. Use the same homebrew setup as [Pokopia](https://github.com/CallMeBrado/Pokopia-PS5-Recomp). Check that `PPSA94042` is unused. If it belongs to another installed title, stop before copying.
2. For a new installation, copy the entire `build/setup/PPSA94042` folder into `/data/homebrew/`. This version excludes the ISO. The alternative private build in `build/title/PPSA94042` contains your game image. Both use the same title ID. Install only one.
3. Run ShadowMountPlus and launch the title. A valid `game/game.iso` or `/data/mkdd/game.iso` starts the game immediately. Otherwise use the [first-launch browser uploader](docs/setup.md) on your phone or computer. After verification the server closes and the game starts automatically. **Options** maps to Start.
4. Choose **448p** on the first start and keep **60 fps** for the first race. Hold P1's touchpad for one second to open **Port settings**. Tap L1 for **System** and enable **Debug info**. Close with Circle. Resolution changes take effect at the next launch.
5. Confirm the title screen, music, steering and a race start. For split screen, sign additional controllers into separate users and verify P1–P4. For a 120 Hz OpenGL test, set the cap to 120, restart, and confirm **DISPLAY 120 HZ**. **VI** should stay near 60. In a race, check **GAME** for original views and **INTERP** for generated views.

If the game fails to start, check the following files under `/data/mkdd/`. The local logs work independently of report uploads.

| File | Purpose |
| --- | --- |
| `platform.log` | PS5 startup, display negotiation, buffer and platform errors |
| `boot.log` | Disc verification, game startup, audio and first frame |
| `delivery.log` | Last anonymous report result. The live PS5 test returned HTTP 200 |
| `fatal.txt` | Runtime failure details if the fatal handler ran |
| `port-settings.ini` | Saved settings. Rename it while the app is closed to reset to defaults |
| `profiles/<user>/memcard_a.raw` | The launch user's virtual memory card. A validated card is backed up at the next launch |
| `memcard_a.raw` | Original shared card from earlier versions, preserved after one-time import |

**Send anonymous logs** defaults to On and covers performance data, game
screenshots and Live View. To turn all of it off, hold the touchpad and press L1 for **System**.
That also stops update checks and messages from the maintainer.
The saved choice persists across updates. See the
[reporting guide](docs/reports.md) for details.

## What works on the PC

The recompiler translated 13,434 functions. The build checked 166 disc file entries, verified the DOL and compared the staged disc against the original. It links the translated code and GameCube runtime to the selected renderer, four input ports, audio and a PS5 display backend. The PC smoke harness uses the CPU renderer, simulated controllers and a silent audio sink. Separate headless EGL tests exercise the GPU path.

The test suite covers settings, HUD, reporting, controller mapping, texture combining, audio, display tiling, mocked refresh modes and memory allocation. The CPU renderer uses nearest sampling and has incomplete fog, indirect texture effects and framebuffer copies. Further checks should cover other tracks, four physical controllers and long sessions on PS5.

## Save verification

The host integration test loaded distinct unlocks for two profiles across six launches, including a switch to the ISO-free setup layout. On PS5, the first launch imported a populated shared card. After an executable update and relaunch, the active card and backup both matched all 524,288 original bytes.

A separate PS5 test used disposable cards for two registered local user IDs while one user remained signed in. A temporary build passed simulated Grand Prix results to the game's award routine. Second place awarded neither test kart. First place awarded a different kart for each profile. After installing a second build without the simulated results, the game's kart availability check confirmed that each profile retained only its own award.

On both launches that created a new card, the menu test hit its 22-second limit before reaching player selection. Both subsequent launches reached player selection. The updated card driver now syncs once per 8 KiB sector. On PS5, a fresh card went from 456 file replacements to 8. The test measured 26 audio buffer underruns during creation before the change and zero afterward. Switching signed-in users through the PS5 menu remains untested.

In a separate manually driven 50cc Mushroom Cup, the PS5 saved gold, all 40 points and Green Fire. The game loaded the same trophy, points, time and kart unlock after a restart and again with the updated card driver.

## Timing and next steps

The GameCube clock runs at normal speed. A separate worker receives graphics commands so a slow render can skip older images while retaining texture changes. The PS5 controller worker samples independently of rendering with a 4 ms sleep between polls and holds short button taps for one game update. Frame-based polling remains available if the worker fails to start. The PS5 backend checks for 120 Hz output and measures five refresh intervals, falling back to 60 Hz if the check fails. The current game still produces about 60 updates per second at most.

With a 120 Hz presentation target on the PC, player selection at 1440p averaged 59.95 drawn fps and 59.89 game clock ticks per second. All 26 simulated movements registered. Race physics still need a separate comparison.

* **120 fps validation** needs more full laps and split-screen tests. Compare kart trajectories, drift, collisions and items with repeatable inputs at both display rates. A stable VI rate alone cannot prove physics accuracy.
* **[Online multiplayer](docs/online.md)** uses a separate matchmaking server. Reporting is independent of race traffic.

</details>

## Credits

- **Nintendo** made the original GameCube game.
- **Ethan Nicholas** provided the game analysis, translator and runtime through [mariokartdd-recomp](https://github.com/ethannicholas/mariokartdd-recomp/tree/3c56e8379e6eef2e5db7ad68908e6c24ced358de) and [gcn-recomp](https://github.com/ethannicholas/gcn-recomp/tree/8f55f2fc91d0d68ef7e25e3264a9fa2eeafe43a8).
- [Pokopia PS5 Recomp](https://github.com/CallMeBrado/Pokopia-PS5-Recomp/tree/bd1a2b5bbf982e08d6c2a446ea25989efb3f545b) provided the menu, fonts, HUD, controller headers, builder and reporting reference.
- [PS5_PayloadSDK](https://github.com/mihawk-99/PS5_PayloadSDK), [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan) and [PS5 OpenGL](https://github.com/JMUtechnologies/ps5-opengl) provide platform tools and graphics support. Local toolchain revisions are recorded in `.local/toolchain/SOURCES.txt`.
- [stb_image](https://github.com/nothings/stb/blob/1da9ade1e66195252114f5da497f244704a6c58d/stb_image.h) handles ZIP deflate streams and PNG decoding. [bcdec](https://github.com/iOrange/bcdec/blob/80859ed3b7afb1c527a2a99d70c61457bea72d0c/bcdec.h) decodes BC7 where needed. Texture lookup follows [Dolphin's naming convention](https://github.com/dolphin-emu/dolphin/blob/master/Source/Core/VideoCommon/TextureInfo.cpp).

## License

The port's own code is under [GPL-3.0-or-later](LICENSE). See the [GameCube runtime's MIT notice](docs/GCN-LICENSE.txt), the [font notice](src/ui/osk_font.h) and the licenses in [`src/third_party/`](src/third_party/). The release ZIP includes `LICENSE.txt` and `THIRD-PARTY.txt`.

## Legal

This is an unofficial fan project. Nintendo and Sony have no affiliation with it and do not endorse it. The original game's disc image is never included. Names, trademarks and artwork belong to their respective owners. Rights holders can [contact the maintainer](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/issues).
