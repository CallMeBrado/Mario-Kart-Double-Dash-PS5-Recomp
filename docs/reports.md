# Game reports and Live View

Hold the touchpad for a second and press L1 for **System**. The PS5 port
has three reporting settings. Only performance reports start on. Players
can enable each image feature independently. Saved choices persist across
updates. Turning off **Send anonymous logs** disables all
three. To start offline, set `anonymous_logs = 0` in
`/data/mkdd/port-settings.ini` before launch.

| Setting | What the maintainer receives |
| --- | --- |
| Send anonymous logs | Performance and boot status after five seconds, then once a minute by default. |
| Game screenshots | A 480×270 game image around ten seconds after launch, then every five minutes by default. |
| Live View | A temporary stream of game images when a signed-in dashboard viewer requests it. |

System settings show the sharing preferences and Live View status. While
Live View is on, the maintainer can request a live stream of game images;
this happens silently, with no on-screen badge, and the System tab reports
when a viewing request is active.
Text inside the game, including initials, can appear.
The capture excludes audio, other apps, the console interface,
browser setup and port overlays. Disabling a feature cancels pending
work. A request in transit might already have reached the collector.

## Docker collector

The client follows the [Pokopia reporting protocol](https://github.com/CallMeBrado/Pokopia-PS5-Recomp/blob/bd1a2b5bbf982e08d6c2a446ea25989efb3f545b/gfx-bridge/telemetry.c).
It posts JSON to `https://logs.callmebrado.xyz/api/v1/ingest` with the
project key **mkdd-ps5**. The existing Docker collector accepts that key
alongside the Pokopia and Z-A projects. If deploying a new instance,
include the project key in its `PROJECTS` allowlist. Any HTTP 2xx status counts as delivery.
The client verifies the server's certificate and ignores redirects.
The dashboard can set the report interval to 5–900 seconds and the
screenshot interval to 15–3,600 seconds. A zero screenshot interval stops
periodic captures. The collector stores those images as PNG files.

Enable **Game reporting → Live View** for this project on the dashboard.
The game checks for viewers every five seconds. The normal feed uses JPEG
images up to 1280×720 at up to five frames per second. Light mode uses
480×270 at one frame per second. The server holds the latest live image
in memory separately from stored screenshots. The server and the game
each expire viewing requests after 20 seconds without a renewal.

To point the title at a different Docker host, put a single line such as
`192.168.1.20:8080` in `/data/mkdd/telemetry-server.txt` on PS5. Use the host's
LAN IPv4 address and published port. This legacy HTTP override allows
text reports only on a trusted LAN. Remove the file to use the HTTPS
collector and image features. A malformed override prevents delivery.

## Data and limits

* Each report contains the port version, platform, seconds since enabling,
  loading, in-game or stopped state, integer boot status, DOL entry address,
  FPS, render height and connected controller count. The log is a single
  line generated from those values. Firmware and hardware fields are empty.
* The collector's install and session fields are two random 128-bit values
  in `/data/mkdd/report-id.bin`. Relaunches, updates, user switches and
  disabling then re-enabling reports all retain the same dashboard entry.
  Removing the file with the game closed starts a new history.
* Reporting excludes save files, PS5 profile details, hardware IDs,
  arbitrary files and online profile keys. A reverse proxy can see
  source IPs. The persistent ID links reports from this installation.
* The renderer requests a small image from the game texture and checks
  for completion without blocking. A worker handles JPEG encoding and
  network transfers. Only one capture can be pending.
* `/data/mkdd/delivery.log` holds the last result on the console. For example,
  `HTTPS 200` indicates report acceptance. This file contains no server address or session IDs.

## Local verification

Run the following from the project root on Linux or WSL. The loopback
test binds an ephemeral port on 127.0.0.1. It checks actual requests,
response handling, cadence, cancellation, stable IDs and both image modes.

    mkdir -p .local/reports
    export TMPDIR="$PWD/.local/reports"
    cc -std=c11 -Isrc tests/reports_test.c src/reports.c -o .local/reports/offline
    .local/reports/offline
    cc -std=c11 -Isrc -pthread -DMKDD_REPORTS_LOOPBACK tests/reports_test.c src/reports.c -o .local/reports/loopback
    .local/reports/loopback
