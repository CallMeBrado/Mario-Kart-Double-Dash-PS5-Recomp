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

## Local mods

The mod importer is in the development build. The published v1.2.0 ZIP
predates this feature. Install only packs you trust. A valid archive can
still contain data the game cannot use.

1. Hold Player 1's touchpad for one second. Press **L1** for **System**,
   then open **Mods → Import mod ZIP**.
2. On a phone or computer on the same trusted network, open the address
   shown on the TV, enter the six-digit code and send one ZIP. The game
   checks the files against the installed US disc before adding the pack.
3. Press **Circle** to return to the library. New packs start enabled.
   Use **Cross** to toggle a pack. Press **Square** twice to remove one,
   or **Circle** to cancel removal. Restart the game to apply changes.

All eight slots are shared by the console's users. If two enabled packs
replace the same file, the higher slot number wins. The installer writes
separate files in `/data/mkdd/` and leaves the ISO and memory cards alone.
If a pack stops the game from starting, **hold L1 while launching** to skip
mods for that session. Disable or remove the pack in Mods and restart.

### Pack format

Use a standard stored or deflated ZIP of replacement files for the North
American `GM4E01` disc. Preserve the disc paths, for example
`Course/Luigi.arc` and `Course/LuigiL.arc`. Include the variants you need
for different player counts. An outer pack folder or `files/` prefix is
fine. A loose file at the ZIP root must have an unambiguous disc filename.

- Supported targets include course, arena, menu and resource archives
  (`.arc`), course labels (`.bti`), audio assets (`.ast`, `.aw`, `.baa`,
  `.bsft`, `.bstn`), movies (`.thp`) and staff ghosts (`.ght`).
- Replace entire disc files. The importer cannot add new course slots,
  patch individual files inside an archive, execute scripts, or install
  modified executables, cheat codes, binary patches or disc images.
  Use [HD textures](#hd-texture-packs) for Dolphin texture packs.
- The importer ignores plain text and Markdown notes. Unknown targets,
  duplicate targets, unsafe paths and invalid ZIP checksums reject the
  upload. Each unpacked member can be up to 96 MiB. Keep each unpacked
  pack and the combined active replacements within 512 MiB.

### Switching to online play

Mods work in single-player and local split-screen. Opening **Online Play**
automatically disables imported replacements before matchmaking, including
private rooms and online Time Trials. If the game has already read any
replacement, it asks for a restart and skips mods on the next launch.
This clears cached game data without changing your enabled slots. You can
also hold **L1** at launch to go straight to a clean session. A subsequent
normal launch loads your enabled packs again.

## Saves and updates

Launch Double Dash from a registered local PS5 user. That profile owns
player one and the active memory card for the whole session, including
split screen. To change saves, close the game, switch PS5 users and
relaunch. The port stops before gameplay if it cannot verify a registered
user. The ISO, HD pack and port settings are shared.

**Upgrading from a shared save** — Launch first as the user who should
inherit the old card. The port copies the entire card once, preserving
the serial number, records and unlocks. It keeps the original
`/data/mkdd/memcard_a.raw` unchanged. The local file
`/data/mkdd/profiles/legacy-owner` records which profile claimed it.
Other users get a fresh card and can accept the game's save creation
prompt. Existing per-user cards take priority over any shared file.

**Installing an update** — Wait for the game to finish saving, close it
and replace only the installed title in `/data/homebrew/PPSA94042`.
Keep `/data/mkdd/` intact. Progress persists at the game's normal save
points. Closing mid-cup can lose unsaved progress.

**Backups** — Each card is stored in
`/data/mkdd/profiles/<eight-digit hex user ID>/memcard_a.raw`. The game
writes a temporary file, syncs it and replaces the card on success.
At launch an existing card with valid metadata is copied to
`memcard_a.raw.bak` in the same folder. The backup represents the
beginning of that session. The profile directories are private to the
game. A file service running under another account may show permission
denied. With local access to those files, back up all profiles by copying
the entire `profiles` directory while the game is closed.

If a card is unreadable or its metadata fails validation, the port stops
instead of formatting it. Check free space first. To restore a backup,
close the game, copy the entire profile folder somewhere safe and move
the damaged primary file aside. On the next launch a valid backup in
that same profile is restored if the primary file is missing.

For a one-time migration check, create an empty `/data/mkdd/save-test.once`
before the next launch. The local `save-test.log` reports whether the
loaded card matches the active file, launch backup and original shared
image. A different shared image is expected after saving new progress.
Only the profile that inherited the old card can compare it. This check
does not send any account information or saves to the reporting server.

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

For the save test, stage the disc, build the host archive with
`python3 -B tools/guest.py host` and run `python3 -B tests/save_boot.py`.
The test uses temporary profiles and seeds distinct kart unlock values
in a host-only executable. It checks the game's own save and load paths
across process restarts and a change to the ISO-free installation layout.
