# Mario Kart Double Dash!! for PS5

**First-load build Â· GM4E01 Â· installed PS5 title PPSA94042**

[Browser setup](docs/setup.md) Â· [Controls](docs/controls.md) Â· [Anonymous reports](docs/reports.md) Â· [PC split-screen capture](build/preview/four-player.png)

This folder contains a native PS5 test build made from the supplied North American disc. The game code has run on the PC through a Grand Prix start and a four-player race on Luigi Circuit. The PS5 loaded the game and played its opening movie.

## First PS5 run

ShadowMountPlus installed the complete folder under `/data/homebrew/PPSA94042`. All five file hashes matched the PC build after FTP transfer. The console accepted 120 Hz output and all five measured refresh intervals passed. The game ran at native 448p with a 60 fps cap. At 30 seconds it had processed 1,797 video interrupts and drawn 1,539 frames, averaging 59.9 Hz and 51.3 fps over startup. Audio samples were present. No controller was detected in these samples.

[15-second capture](build/console/ps5-15.png) Â· [30-second capture](build/console/ps5-30.png) Â· [Boot log](build/console/boot.log) Â· [Display log](build/console/platform.log)

This run used a one-shot `/data/mkdd/boot-test.once` marker to start without a controller. The app consumes the file before starting and writes two local framebuffer captures to `/data/mkdd/boot-15.bgra` and `boot-30.bgra`. They are never sent to the log server. Current builds boot automatically. Ordinary launches skip these captures.

## Installation and normal launch

1. Use the same homebrew setup as [Pokopia](https://github.com/CallMeBrado/Pokopia-PS5-Recomp). Check that `PPSA94042` is unused. If it belongs to another installed title, stop before copying.
2. For a new installation, copy the entire `build/setup/PPSA94042` folder into `/data/homebrew/`. This version excludes the ISO. The alternative private build in `build/title/PPSA94042` contains your game image. Both use the same title ID. Install only one.
3. Run ShadowMountPlus and launch the title. A valid `game/game.iso` or `/data/mkdd/game.iso` starts the game immediately. Otherwise use the [first-launch browser uploader](docs/setup.md) on your phone or computer. After verification the server closes and the game starts automatically. **Options** maps to Start.
4. Keep **Native 448p** and **60 fps** for the first race. Hold P1's touchpad for one second to open [Port settings](build/preview/settings.png). Tap R1 for **System** and enable **Debug info**. Close with Circle. Resolution changes take effect at the next launch.
5. Confirm the title screen, music, steering and a race start. For split screen, sign additional controllers into separate users and verify P1â€“P4. For a 120 Hz test, confirm **DISPLAY 120 HZ** before changing the cap. **VI** should stay near 60. **GAME** counts newly drawn game frames.

If the game fails to start, check the following files under `/data/mkdd/`. The local logs work independently of report uploads.

| File | Purpose |
| --- | --- |
| `platform.log` | PS5 startup, display negotiation, buffer and platform errors |
| `boot.log` | Disc verification, game startup, audio and first frame |
| `fatal.txt` | Runtime failure details if the fatal handler ran |
| `port-settings.ini` | Saved settings. Rename it while the app is closed to reset to defaults |
| `memcard_a.raw` | Virtual memory card shared across users in this prototype. Back up before testing saves |

**Send anonymous logs** defaults to On. An existing Off setting is respected. When enabled, the port sends a limited diagnostic report to the Pokopia Docker endpoint with the new project key `mkdd-ps5`. The collector may need that key enabled. The connection uses plain HTTP and the server can see the source IP. The [reporting guide](docs/reports.md) lists the fields, schedule, local server override and privacy limits. Automated tests use loopback only.

## What works on the PC

The recompiler translated 13,434 functions. The build checked 166 disc file entries, verified the DOL and compared the staged disc against the original. It links the translated code and GameCube runtime to a CPU renderer, four input ports, audio and a PS5 display backend. The PC harness runs the same translated game, renderer and menu using simulated controllers and a silent audio sink.

| Local test | Observed result |
| --- | --- |
| [60 Hz startup](build/timing-60.log) and [120 Hz startup](build/timing-120.log) | Both averaged 59.48 VI ticks per second including startup |
| [Four-player test](build/native-test.log) | A [race start](build/preview/four-player.png) and [driving](build/preview/driving.png) at native resolution. Over 23.2 seconds the game averaged 59.92 VI ticks and 48.12 rendered frames per second |
| [Four-player repeat](build/retest.log) | 59.81 VI ticks per second across startup, menus and racing at the 120 Hz output target |
| [Overlay test](build/overlay-test.log) | Switched to [System](build/preview/system.png), enabled debug info, started the game and reopened [Port settings over the game](build/preview/in-game-settings.png) |
| [Component tests](build/tests.log) | Settings, HUD, reporting, pad mapping, texture combining, audio, display tiling, mocked display modes and memory allocation passed |
| [PS5 build](build/package.log) | Native executable integrity passed. [File checksums](build/PPSA94042.sha256) cover all five staged files |

These are PC measurements. PS5 race performance, audible output, controller discovery, save persistence and long sessions remain unverified. The CPU renderer currently uses nearest sampling and has incomplete fog, indirect texture effects and framebuffer copies. Higher resolutions can reduce frame rate substantially.

## Timing and next steps

The GameCube clock runs at normal speed. A separate worker receives graphics commands so a slow render can skip older images while retaining texture changes. The PS5 backend checks for 120 Hz output and measures five refresh intervals, falling back to 60 Hz if the check fails. The current game still produces about 60 updates per second at most.

* **120 fps** requires another rendering pass between game updates. First verify repeatable race timing, kart trajectories, drift, collisions and items with identical inputs at both display rates. Then interpolate visual transforms while keeping the simulation and audio at normal speed. A stable VI rate alone cannot prove physics accuracy.
* **Online multiplayer** is future work. The four local input ports give us a place to record inputs per game tick and check that two runs stay in sync before adding a network transport. The reporting server has no gameplay role.

## Rebuild and verify

Run in PowerShell from this folder. The local tools are already staged. A normal rebuild reuses unchanged object files and never uploads a title.

```powershell
python -B build.py
python -B build.py --check
```

Use Python 3.11 or newer and Git. The build expects a single uncompressed GM4E01 ISO in this folder, or a path supplied with `--iso`. The supported DOL SHA-1 is `e389e50357d4a5076ab3d38672204658f411123d`. The input disc stays unchanged. The PS5 build checks the size of zero-filled load segments to catch the large static allocations that caused earlier port launch failures.

The Pokopia builder's Zig and PS5 tools are under `.local/zig/` and `.local/toolchain/`. The latter includes the SDK, native runtime, link recipe, builtins and native tool. For a fresh checkout, stage those tools and create `.local/guest.json` with these paths.

```json
{
  "sdk": ".local/toolchain/sdk",
  "zig": ".local/zig/zig.exe"
}
```

The first build fetches pinned upstream sources into `.local/dd/` if absent. Generated game code, the disc copy, binaries, captures and local test saves stay under `build/`. Keep that folder, the source disc and `.local/` out of source control.

Run the host tests after building. This machine has Clang and LLD in the PS5Build WSL distribution. The smoke test arguments set display Hz, seconds, number of pads and optional render height. It writes raw 1920Ã—1080 BGRA captures, a test settings file and a separate virtual card in `build/preview/`.

```powershell
wsl.exe -d PS5Build --exec sh tools/test.sh
wsl.exe -d PS5Build --exec python3 -B tests/setup_test.py
wsl.exe -d PS5Build --exec sh tools/smoke.sh 60 10 1
wsl.exe -d PS5Build --exec sh tools/smoke.sh 120 61 4
```

The smoke test checks for visible game output, the expected clock range, the debug HUD, the in-game overlay and the player menu in longer multiplayer runs. Inspect the captures to confirm the chosen race and split-screen layout.

## Sources

* [Pokopia PS5 Recomp](https://github.com/CallMeBrado/Pokopia-PS5-Recomp/tree/bd1a2b5bbf982e08d6c2a446ea25989efb3f545b) provided the menu, fonts, HUD conventions, controller headers, builder and reporting reference. See [GPLv3](LICENSE) and the embedded font notice in `src/ui/osk_font.h`.
* Ethan Nicholas's [mariokartdd-recomp](https://github.com/ethannicholas/mariokartdd-recomp/tree/3c56e8379e6eef2e5db7ad68908e6c24ced358de) and [gcn-recomp](https://github.com/ethannicholas/gcn-recomp/tree/8f55f2fc91d0d68ef7e25e3264a9fa2eeafe43a8) provide the game-specific analysis, translator and runtime. See the [MIT notice](docs/GCN-LICENSE.txt).
* The local builder uses [PS5_PayloadSDK](https://github.com/mihawk-99/PS5_PayloadSDK) and the native tooling from [PS5_Vulkan](https://github.com/mihawk-99/PS5_Vulkan). The toolchain revisions are recorded in `.local/toolchain/SOURCES.txt`. The first-load renderer uses direct video output.
