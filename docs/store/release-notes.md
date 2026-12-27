# Mario Kart: Double Dash!! for PS5 · v{version}

**Privacy change:** periodic 480 × 270 game screenshots are now part of **Send anonymous logs**, which is on by default. The separate **Game screenshots** setting is gone, so screenshots start after this update if anonymous logs are on, even if you had left them off. Reports now also include the console model and system software version. Turn off **System → Send anonymous logs** to stop all of it. Existing saves, control mappings and your anonymous logs choice carry over.

**Updating from an earlier version?** Close the game, update the existing `PPSA94042` folder and keep `/data/mkdd/` intact. You can keep using your installed ISO and texture pack.

**Bring your own North American GameCube ISO (GM4E01).** Download [`PPSA94042-{version}.zip`](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/download/v{version}/PPSA94042-{version}.zip) and extract the `PPSA94042` folder to `/data/homebrew/` on your homebrew-enabled PS5. Do not overwrite another title using this ID.

1. Launch the game. Open the address on the TV from a phone or computer on the same trusted network.
2. Enter the displayed code and send your uncompressed ISO. A compatible Dolphin texture ZIP is optional.
3. After verification, the game starts automatically. Hold the touchpad for one second to open settings.

## Fixed in this version

- Earlier report sessions are kept. Each launch used to replace the last one.
- The widescreen pause menu and trophy scene now dim the whole picture, not just the middle.
- Split-screen name tags stay on their karts after you change the HUD size or position.
- Sharper menus and 2D art at 448p widescreen, the default resolution.
- HD textures skipped while memory was full are tried again the next time the game loads them.
- Leaving a private race no longer tries to rejoin it. If your connection drops while a race loads, the game now returns to player selection and reconnects.
- Joining a friend works after they reopen their room, and leaving while a race loads frees your spot.
- Disc and texture uploads can run past 30 minutes on slow Wi-Fi. An upload cut off by closing the game no longer takes up storage.
- A crash during the first save import can no longer block new players.

## Highlights

- A 4K PS5 launch backdrop fades into the game or first-time setup without an extra button press.
- Widescreen race cameras, adjustable resolution up to 2160p, anti-aliasing, sharpening and optional HD textures.
- Up to 120 fps with frame interpolation on a 120 Hz display. The original simulation timing is preserved.
- Remappable DualSense controls and matching pause-menu diagrams.
- Local split screen and shared-kart co-op. Online VS, private cups, Balloon Battle, Shine Thief, Bob-omb Blast, friends, time trials and rankings.
- Separate saves for registered PS5 users. Keep `/data/mkdd/` when updating.

## Before you play

New installations start at 448p and 60 fps. Restart after changing resolution, display mode or HD textures. Press Triangle at **How many players?** for online play. Each console contributes one online player. Performance varies with the course, effects and network.

Anonymous reporting starts on and includes performance data and periodic game screenshots. Turn it off with **System → Send anonymous logs**. Online play uses separate player and installation identifiers. See the project's setup, controls, reporting and online guides for more detail.

The release includes the native port, its runtime, icon, launch artwork and notices. It contains no disc image, texture pack, save or private settings.

[Setup](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/setup.md) · [Controls](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/controls.md) · [Online play](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/online.md) · [Reporting](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/reports.md) · [SHA-256](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/download/v{version}/SHA256SUMS)
