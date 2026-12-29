# Anonymous reports and screenshots

To help find and fix problems, the PS5 port sends anonymous performance
reports and game screenshots to the maintainer. This is **on by default**.
To turn all of it off, hold the touchpad for a second, press L1 for
**System** and set **Send anonymous logs** to **Off**. The saved choice
persists across updates. To start without reporting, set `anonymous_logs = 0`
in `/data/mkdd/port-settings.ini` before launch.

| While Send anonymous logs is on | What the maintainer receives |
| --- | --- |
| Performance reports | Performance and boot status after five seconds, then once a minute by default. |
| Game screenshots | A 480×270 game image around ten seconds after launch, then every five minutes by default. |
| Live View (since 1.1.0) | Live pictures of the game, only while the maintainer is watching this session. |

Version 1.0.1 and earlier had a separate **Game screenshots** setting that
started off. Later versions ignore that saved choice: screenshots follow
**Send anonymous logs**.

Text inside the game, including initials, can appear. Screenshots and live
pictures exclude audio, other apps, the console interface, browser setup and
port overlays. Turning reports off cancels pending work. A request in
transit might already have reached the collector.

## Live View

Since version 1.1.0, the port can show the maintainer the game live on the dashboard.
Nothing on the console shows that someone is watching.

* It follows **Send anonymous logs**, so switching that off stops it at once.
  It is also off for the whole project until the maintainer ticks
  **Game reporting > Live view** on the dashboard.
* The game asks `/api/v1/poll` every five seconds whether someone is
  watching, with the project key and the two random IDs. The answer can also
  carry a message.
* While someone is watching, it posts JPEG pictures to `/api/v1/live`:
  1280×720 at five, ten or fifteen a second as the maintainer picks, or
  480×270 once a second in the light mode. Status reports follow every three seconds.
* The first answer without a viewer ends it. The server keeps saying yes for
  20 seconds after the maintainer leaves. If the server stops answering, the
  game stops after 20 seconds.
* It pauses during online play, from the online menu to the results, so the
  upload cannot slow a race. Screenshots keep their own schedule.
* The collector keeps the newest live picture in memory and never saves it.
* The GPU copy never waits. The network worker compresses each picture and
  sends it over one HTTPS connection while the next one is read. A slow
  connection lowers the rate, not the speed of the game.

## Notifications and updates

Version 1.1.0 adds two options to **System**. Both use the same server,
so they work only while **Send anonymous logs** is on.

* **Notifications** shows messages sent from the dashboard's **Notices** card,
  including its reminder to players on an older version. Each message covers
  the top of the screen for eight seconds, once per launch. It arrives with
  the next report or Live View check. Messages never appear during online
  play and wait until it ends. The setting is on by default, and a message
  received while it is off appears if it is switched on again during that
  launch. Screenshots never contain the message.
* **Updates** shows whether a newer version is out and its release notes. The
  game checks 20 seconds after reporting starts and then every 30 minutes, or
  after two minutes if a check fails. Opening the page or pressing Cross on it
  checks right away, at most once every ten seconds. The check sends only the
  project key and the version. The game never downloads or installs anything.

## Docker collector

The client follows the [Pokopia reporting protocol](https://github.com/CallMeBrado/Pokopia-PS5-Recomp/blob/bd1a2b5bbf982e08d6c2a446ea25989efb3f545b/gfx-bridge/telemetry.c).
It posts JSON to `https://logs.callmebrado.xyz/api/v1/ingest` with the
project key **mkdd-ps5**. The existing Docker collector accepts that key
alongside the Pokopia and Z-A projects. If deploying a new instance,
include the project key in its `PROJECTS` allowlist. Any HTTP 2xx status counts as delivery.
The update check posts to `/api/v1/release`. For that, the collector's
`GITHUB_REPOS` setting needs the entry
`mkdd-ps5=CallMeBrado/Mario-Kart-Double-Dash-PS5-Recomp`. Until then the page
says **No release yet**.
The client verifies the server's certificate and ignores redirects.
Once the game is running, the dashboard can set the report interval to 5–900 seconds and the
screenshot interval to 15–3,600 seconds. A zero screenshot interval stops
periodic captures. The collector stores those images as PNG files.

To point the title at a different Docker host, put a single line such as
`192.168.1.20:8080` in `/data/mkdd/telemetry-server.txt` on PS5. Use the host's
LAN IPv4 address and published port. This legacy HTTP override allows
text reports only on a trusted LAN. Remove the file to use the HTTPS
collector and screenshots. The override also stops Live View, update checks
and messages. A malformed override prevents delivery.

## Data and limits

* Each report contains the port version, platform, seconds since enabling,
  loading, in-game or stopped state, integer boot status, DOL entry address,
  FPS, render height and connected controller count. The log is a single
  line generated from those values, after any `[Alert]` lines.
* Reports also say which course is loaded, how often the game was slow or
  froze, and errors from the port. Slow means under 75% of the target for five
  seconds of a race: 60 FPS, or 30 with three or four local players. Frozen
  means no new game frame for ten seconds. A new problem is reported right
  away, at most once every 15 seconds.
* When the runtime stops the game with a fatal error, it saves the last report
  in `/data/mkdd/crash-report.pending` and the next start sends it. Closing the
  game normally or turning the reports off deletes the file. A crash of the
  process itself, a hard freeze or a power cut leaves no report.
* From 1.0.2, reports include the PS5 system software version and the part
  number of its processor, which tells a PS5, PS5 Slim and PS5 Pro apart.
  Every console of the same model and firmware sends the same values.
* The collector's install and session fields are two random 128-bit values.
  The install ID stays in `/data/mkdd/report-id.bin` through relaunches,
  updates and user switches, so a console remains one player on the
  dashboard. Removing the file with the game closed starts a new history.
* Every launch gets a new session ID, so earlier sessions keep their own
  status, logs and screenshots. Disabling then re-enabling reports during a
  launch continues its session. Versions 1.0.0 and 1.0.1 reused one session
  for every launch.
* Reporting excludes save files, PS5 profile details, serial numbers,
  arbitrary files and online profile keys. A reverse proxy can see
  source IPs. The persistent ID links reports from this installation.
* The renderer requests a small image from the game texture and checks
  for completion without blocking. A worker sends the RGB24 screenshot
  over HTTPS. Only one capture can be pending.
* `/data/mkdd/delivery.log` holds the last result on the console. For example,
  `HTTPS 200` indicates report acceptance. This file contains no server address or session IDs.

## Local verification

Run the following from the project root on Linux or WSL. The loopback
test binds an ephemeral port on 127.0.0.1. It checks actual requests,
response handling, cadence, cancellation, stable IDs, screenshot uploads,
Live View, notices and update answers.

    mkdir -p .local/reports
    export TMPDIR="$PWD/.local/reports"
    cc -std=c11 -Isrc tests/reports_test.c src/reports.c -o .local/reports/offline
    .local/reports/offline
    cc -std=c11 -Isrc -pthread -DMKDD_REPORTS_LOOPBACK tests/reports_test.c src/reports.c -o .local/reports/loopback
    .local/reports/loopback
