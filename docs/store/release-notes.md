# Mario Kart: Double Dash!! for PS5 v{version}

## Local mod support

You can now import ZIPs of replacement game files for solo and local split-screen play. Thanks to @frances012345678-cloud for requesting mod support in [issue #2](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/issues/2).

1. Hold Player 1’s touchpad for one second. Choose **System → Mods → Import mod ZIP**.
2. Open the address on the TV from a phone or computer on the same network. Enter the six-digit code and send a trusted ZIP.
3. Press **Circle** to return to the library. New packs start enabled. Restart the game to apply changes.

Keep up to **eight packs** installed. Press **Cross** to toggle a pack or **Square** twice to remove it. When two enabled packs replace the same file, the higher slot number wins. Hold **L1** while launching to skip all mods for that session.

The importer supports replacement courses, arenas, menus, audio and other compatible disc files. Executable patches and modified ISOs are unsupported. Use **System → Upload texture pack** for Dolphin HD textures. [See the ZIP layout and size limits](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/setup.md#pack-format).

## Online play

All online modes automatically disable imported mods, including private rooms and online Time Trials. If the game has already loaded a replacement, it asks you to restart once. The next launch skips mods and keeps your library intact.

On a PS5 at 4K, both split-screen players saw five laps with a test pack enabled. In a private LAN race against a PC player, the PS5 used the original three laps and read zero mod files.

## Install or update

Download [`PPSA94042-{version}.zip`](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/download/v{version}/PPSA94042-{version}.zip) and extract the `PPSA94042` folder to `/data/homebrew/` on a homebrew-enabled PS5.

**Updating?** Wait for saving to finish, close the game and replace the existing Double Dash folder. Keep `/data/mkdd/` intact to preserve your uploaded ISO, packs, settings and saves.

**First install?** Supply your own uncompressed North American GameCube ISO (`GM4E01`) through the browser on first launch. The download contains no ISO, mods or HD texture packs.

[Setup](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/setup.md) · [Controls](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/controls.md) · [Online play](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/blob/v{version}/docs/online.md) · [SHA-256](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases/download/v{version}/SHA256SUMS)
