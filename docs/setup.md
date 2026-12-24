# First launch, ISO and texture uploads

The game starts automatically when it finds a supported image. A console
with a valid `game/game.iso` in the installed title can keep using that
copy. New uploads live in `/data/mkdd/game.iso` so reinstalling the title
does not require another transfer.

## Upload from a browser

1. Launch the game. If it cannot find a valid image, leave the setup
   screen open. Connect the PS5 and the computer or phone to the same
   trusted home network.
2. Open the **HTTP** address shown on the TV. Use the displayed port,
   which is usually 8080. Enter the six-digit code from the TV if the
   page asks for it.
3. Select an uncompressed North American **GM4E01** GameCube ISO.
   The file can be a full dump or a trimmed image with all
   game data intact. The largest supported file is 1,459,978,240 bytes.
4. Optionally choose one [HD texture ZIP](#hd-texture-packs). Select
   **Send to PS5**. The browser sends the pack first, followed by the ISO.
5. Keep the browser open until verification finishes. The game starts
   automatically. If the connection drops, reopen the page and send the
   file from the beginning.

If the page does not open, check the TV for a changed address, verify
that the network allows devices to communicate with each other and use
`http://` in the address bar. A new setup session generates a new code.
If verification fails, check the game region and image format. Archives,
RVZ and compressed disc images are unsupported as game discs.

## HD texture packs

If your ISO is already installed, open the uploader from inside the game.

1. Hold the first controller's touchpad for a second. Select **System →
   Upload texture pack** and press Cross. Pause a race with Options first
   if you want to keep your place.
2. Visit the address on the TV from your phone or computer. Enter the TV
   code, choose a single ZIP and select **Send to PS5**. Leave the file
   zipped. This page only accepts textures and never asks for your ISO.
3. Wait for **Texture pack installed**, press Circle, then close and
   relaunch the game. A successful upload enables **Graphics → HD textures**.
   Switch it off and restart to return to the original artwork while
   keeping the pack installed.

Use a Dolphin pack for the US release with `tex1_` filenames. The loader
supports DX10 BC7 UNORM DDS files with embedded mipmaps and 8-bit PNG
files with optional `_mipN` levels. Choose one edition of Double Dash
ReRendered. DDS is smaller and the PS5 OpenGL renderer can upload its
compressed blocks directly. Both tested editions index 2,277 distinct
base textures. DualSense controller artwork and button prompts take priority.

Use a standard ZIP with stored or deflated entries. The maximum archive
size is 1,459,978,240 bytes. ZIP64, split and encrypted archives are unsupported.
The port checks the archive index, texture sizes, image headers and ZIP
checksums before replacing `/data/mkdd/textures.zip`. Allow space for the
incoming ZIP alongside the old copy. A cancelled or rejected transfer
keeps the installed copy. The loader reads the ZIP in place and decodes
textures in the background. Original artwork can appear briefly while
loading and stays visible for missing or undecodable replacements.

## What stays on the console

The setup server runs only during setup. The address and code belong to
the current session. Use a trusted LAN because HTTP is unencrypted. Do
not forward the setup port to the internet. The browser page is embedded
in the title and the transfer goes directly to the console. The anonymous
reporting setting is independent of setup.

The receiver writes to `/data/mkdd/game.iso.part`. Before renaming it,
the game checks the disc header, executable revision and file table,
including the range of each file. This catches incomplete transfers but
cannot detect every kind of damage to game assets. The listener closes
after a successful transfer. Saves and settings remain separate.

## Local verification

From the project root in WSL, run `python3 -B tests/setup_test.py` with
Clang and the source ISO available. The test uses only the loopback
interface and a disposable directory under `.local/server/`. It exercises
invalid codes, interrupted uploads, size limits, disc validation, a full
transfer, a subsequent launch and replacement from the settings menu.
The test compares the original and installed disc images by SHA-256. It needs temporary free space roughly equal to the ISO size.
