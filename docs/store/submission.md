# RecompStore submission draft

Use the [PS5 submission form](https://recompstore.com/submit) after the release is publicly downloadable. The email address and the rights confirmation belong to the submitter.

| Field | Value |
| --- | --- |
| Platform | PS5 |
| Type | Game port |
| Name | Mario Kart: Double Dash!! |
| Made by | CallMeBrado |
| GitHub repository | https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp |
| Release page | https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/tag/v{version} |
| Version | {version} |
| Title ID | PPSA94042 |
| Original console | Nintendo GameCube |
| Release file | `PPSA94042-*.zip` |
| Release tag | `v{version}` |
| Features | Online play, local multiplayer, co-op, split-screen, widescreen, 4K, 60 FPS, 120 FPS and up, texture packs, controller support |
| AI assistance | Yes. Code and writing. Codex and Claude assisted with the PS5 port, testing, release tooling and documentation. |

## One-line summary

Two drivers, one kart. Race four players on the couch or eight online, with private cups, three battle modes and widescreen racing up to 4K.

## What players need

A homebrew-enabled PS5 and your own uncompressed North American GameCube ISO (GM4E01). For setup, use a browser on the same local network.

## Description

Pick a pair of drivers, trade places mid-race and take on all 16 tracks. Play split screen or share a kart locally. Online, queue for a race or send friends an eight-digit room code. Vote for the next map, customize the engine class and items, or put together a Grand Prix with your own track order. Race with up to eight players or battle with up to four in Balloon Battle, Shine Thief and Bob-omb Blast. Online play uses one player per console.

Supply your own ISO on first launch. Open the address on the TV from a phone or computer on your home network and follow the prompts. You can add an optional HD pack at the same time. The upload stays on your network. The PS5 checks the disc and skips setup on future launches.

Hold the touchpad for a second to change graphics or controls. Race in widescreen, remap the DualSense and see your assignments on the pause screen. Choose up to 2160p and interpolated 120 fps on compatible displays. Frame rate varies. The first start asks for a resolution, with 1440p preselected. Press Triangle at How many players? to go online.

Each registered PS5 user has a separate save. Settings, the disc and optional HD pack stay outside the app folder on new installs. Anonymous reports start on and include performance data and periodic game screenshots, and let the maintainer watch a game live. One setting in System turns them off. Online play shows your racer name and level, and uses separate identifiers and match records for progression and moderation.

## Credits

PS5 port by CallMeBrado. Built on Ethan Nicholas's mariokartdd-recomp and gcn-recomp, the PS5 OpenGL project, PS5 Payload SDK, PS5 Vulkan tooling and the Pokopia PS5 port. Unofficial community project, unaffiliated with Nintendo or Sony.

## Reviewer notes

Single PS5 app directory at the ZIP root. The port includes a statically recompiled executable and a browser-based ISO uploader. The disc, HD packs and personal data are excluded. For manual setup the supported disc path is `/data/mkdd/game.iso`. Keep `/data/mkdd/` during updates. The older in-title `game/game.iso` path is still recognized. The store does not need to extract or convert the disc.
