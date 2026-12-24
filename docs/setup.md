# First launch and ISO upload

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
3. Select an uncompressed North American **GM4E01** GameCube ISO and
   send it. The file can be a full dump or a trimmed image with all
   game data intact. The largest supported file is 1,459,978,240 bytes.
4. Keep the browser open until verification finishes. The game starts
   automatically. If the connection drops, reopen the page and send the
   file from the beginning.

If the page does not open, check the TV for a changed address, verify
that the network allows devices to communicate with each other and use
`http://` in the address bar. A new setup session generates a new code.
If verification fails, check the game region and image format. Archives,
RVZ and compressed disc images are unsupported.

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
transfer and a subsequent launch. The test compares both images by
SHA-256. It needs temporary free space roughly equal to the ISO size.
