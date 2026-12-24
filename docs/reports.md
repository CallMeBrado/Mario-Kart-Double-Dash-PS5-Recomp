# Anonymous boot logs

On PS5, **Send anonymous logs** defaults to **On**. A saved Off preference stays off.
Change it in Port settings under System. The first report goes out after five
seconds of gameplay startup and one per minute after that. Setup does not send reports.
Disabling reports cancels pending work. The collector may already have
received a report in transit. Host builds stay offline.

## Docker collector

The client follows the [Pokopia reporting protocol](https://github.com/CallMeBrado/Pokopia-PS5-Recomp/blob/bd1a2b5bbf982e08d6c2a446ea25989efb3f545b/gfx-bridge/telemetry.c).
It posts JSON to `http://logs.callmebrado.xyz/api/v1/ingest` with the
project key **mkdd-ps5**. The existing Docker collector accepts that key
alongside the Pokopia and Z-A projects. If deploying a new instance,
include the project key in its `PROJECTS` allowlist. Any HTTP 2xx status counts as delivery.
The client ignores the response body and redirects. Automated tests use a local loopback server.

To point the title at a different Docker host, put a single line such as
`192.168.1.20:8080` in `/data/mkdd/telemetry-server.txt` on PS5. Use the host's
LAN IPv4 address and published port. Omit the scheme and the path.
Remove this file to restore the default. A malformed override prevents
delivery. An IPv4 address bypasses DNS. Named hosts use an IPv4 DNS
lookup through 1.1.1.1 as in Pokopia.

## Data and limits

* Each report contains the port version, platform, seconds since enabling,
  loading, in-game or stopped state, integer boot status, DOL entry address,
  FPS, render height and connected controller count. The log is a single
  line generated from those values. Firmware and hardware fields are empty.
* The collector's install and session fields are two random 128-bit values.
  Both change on every launch and whenever reports are re-enabled. The
  port never writes them to disk.
* There are no screenshots, saves, account details, device identifiers,
  arbitrary log files or remote commands. The collector can see the source
  IP at connection time. HTTP is unencrypted. Check the retention policy of
  both the collector and any reverse proxy before enabling reports.
* One worker handles one snapshot at a time. The PS5 uses socket timeouts
  and polls for readiness without changing descriptor flags. Failed attempts wait for the next minute.
  No report queue persists across runs.
* `/data/mkdd/delivery.log` holds the last result on the console. For example,
  `HTTP 200` indicates acceptance. Failures before HTTP record a stage and
  a numeric diagnostic code. This file contains no server address or session IDs.

## Local verification

Run the following from the project root on Linux or WSL. The loopback
test binds an ephemeral port on 127.0.0.1. It checks actual requests,
response handling, cadence, cancellation and token rotation.

    mkdir -p .local/reports
    export TMPDIR="$PWD/.local/reports"
    cc -std=c11 -Isrc tests/reports_test.c src/reports.c -o .local/reports/offline
    .local/reports/offline
    cc -std=c11 -Isrc -pthread -DMKDD_REPORTS_LOOPBACK tests/reports_test.c src/reports.c -o .local/reports/loopback
    .local/reports/loopback
