# RecompStore release guide

The build and release commands run from the project root. The release
script does not create tags, publish GitHub releases or submit a listing.

## Build

1. Use the [local toolchain instructions](../../README.md#rebuild-and-verify).
   Supply an approved 512 × 512 PNG at `.local/icon0.png`. The release
   guard requires the custom tile to avoid shipping a disc-derived fallback.
   Supply a 16:9 JPEG at `.local/mkdd-launch-source.jpg`. Install FFmpeg
   and the Python package `etcpak` (tested with 0.9.15). The build creates
   matching 3840 × 2160 BC7 textures for `sce_sys/pic0.dds` and `pic1.dds`.
2. Match `contentVersion` in `platform/param.json` to `REPORT_VERSION` in
   `src/reports/wire.h`. For example, `01.000.000` maps to `1.0.0`.
   Keep `PPSA94042` stable for updates.
3. Run `python -B build.py --opengl` and the tests listed in the README.
4. Run `python -B tools/store_release.py`, then repeat with `--check`.
   Run `python -B tests/store_release_test.py` to check the package guards.

## Inspect the artifacts

The version folder under `build/release/` contains the installable ZIP,
`SHA256SUMS`, release notes and a submission draft. The ZIP has a single title folder
with the executable, runtime, metadata, custom tile, both backdrops, player guide,
license and third-party notices.

The ISO, optional packs, saves and settings belong to the player. Never
upload `build/title/`, the build workspace, console files, logs or keys.
Check the exact ZIP with a clean install and an update. Verify that
launching with no disc opens the browser uploader, that a valid disc
skips it, and that a returning user's save loads.

## Listing handoff

Use [the project's GitHub releases](https://github.com/CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp/releases)
with the corresponding source, license, dependencies and build
instructions. Check permissions for the executable, art, controller
reference and any optional pictures before confirming distribution rights.

Use `v<version>` for the release tag. Attach only the ZIP and `SHA256SUMS`.
Use the generated release notes as the body. Keep the full reporting
details in the README and reporting guide. Don't repeat the logging
overview or list Player Logs dashboard changes in game release notes.
Keep the four published gallery PNGs in `screenshots/` and use relative
paths in the README.
Keep raw captures outside Git and the installable ZIP.
Confirm that the public download matches the verified checksum without
signing in.

Check the [title ID registry](https://recompstore.com/ids) again, then use
the [PS5 submission form](https://recompstore.com/submit). Supply the
public repository, `PPSA94042-*.zip` asset pattern, submission draft
fields and a contact email. Review the rights declaration personally.
Images are optional. Keep private room codes, names and debug information
out of listing pictures. The port's browser handles the player's ISO.
