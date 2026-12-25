# Online Play

Use an up-to-date relay and game build. The PS5
defaults to `wss://kart.callmebrado.xyz/race`. Each console needs its own supported
disc image and runs the full game locally. A match uses one controller and
one full-screen camera per console. Local split screen stays separate.

## Join a race

1. At **How many players?** press **Triangle** to open Online Play.
2. Use the D-pad or left stick to choose your driver, partner and kart.
   Press **Cross** to confirm each pick or **Circle** to go back one step.
   The two characters must be different. Other racers can pick the same team.
   A padlock marks a character or kart you haven't unlocked on this profile.
   The heavier driver sets the kart class. The Parade Kart fits any team.
3. On **Quick Match**, check the lineup and the public name under
   **Racing as**. **Triangle** switches between your PS5 name and an
   alias. **Square** swaps the starting driver and partner.
   **Circle** returns to kart selection.
   Press **Cross** on **Find a race** to enter matchmaking. Selection is
   offline until this step. The port remembers the last submitted choices
   in `profiles/<user>/online-team.txt` and rechecks them against the active
   save on each visit. The memory card is unchanged.
4. Choose one of the four pictures with the D-pad or left stick. Cross casts or changes
   your vote. The yellow frame marks the cursor. **YOU** marks the saved vote.
5. The first racer can vote immediately. A second racer starts the 60-second
   countdown. More arrivals keep that deadline. If only one racer remains,
   the countdown resets until another joins. With eight racers the room
   allows up to five more seconds and starts sooner if everyone has voted.
6. Each room draws four different courses from the sixteen in cup order.
   The largest vote total wins. The server draws among tied leaders, or
   among all four choices when nobody votes. Everyone sees the same ballot.
   The console reads the photos from the local course selection archive.
7. Race in 100cc VS with standard items and laps. Press **R1** to switch
   drivers during play. Hold the touchpad for one second to leave the race.
   Circle backs out of the lobby or dismisses results.

The first finisher starts a 45-second race clock. When the third racer
finishes, at most 30 seconds remain. The timer counts simulation ticks so
all consoles end on the same update. The usual finish still ends the race
sooner if only one kart remains. The countdown is independent of the
60-second lobby timer. Leaving before results forfeits that race's XP.

Before loading, empty seats are removed. After the ballot closes, the native
computer driver takes over disconnected karts. A room can continue with one
human driver. A replacement CPU keeps the original drivers and kart.
A relay outage or a detected simulation mismatch ends online
play. A frozen client can briefly stall the race until the relay detects it.

The relay waits for all remaining clients to agree on first place. Each
connected racer earns 25 XP and the winner earns 25 more. Each 100 XP adds
a level up to level 100. The server awards nothing to disconnected seats.
The separate Grand Prix card and unlocks do not supply or store online XP.

## Your PS5 profile

The signed-in local PS5 user who launches the game owns the online profile,
favorite team and active memory card. Switching to a different user while
playing ends that online session. Relaunch from the new user to load their
own card and online profile. The game does not sign in to PlayStation
Network or sync profiles between consoles.

**Racing as** previews the name other players will see. Local names can
include spaces and hyphens. If the console cannot supply a name or the
name falls outside the supported 1–16 printable ASCII characters, the
game uses a generated alias or your configured alias. The port remembers
your name choice separately for each local user. If a name changes between
selection and joining, check the refreshed preview and press Cross again.

Your online key stays the same when you change names. Two users with
identical names keep separate progress. The last confirmed level and XP
are cached in `profiles/<user>/online-profile.txt` for the pre-race preview.
The first visit shows a placeholder until you join. Each lobby refreshes
the value from the relay, which remains the authority for XP.

## Host with Docker and Nginx Proxy Manager

Update the relay before distributing a new client. Version 5 supports
both current profiles and version 4 team-selection clients in one room.
Older clients see names shortened to 12 characters with unsupported
characters replaced by underscores. Version 3 clients with fixed teams
remain in separate rooms. All versions use the same profile database.
The relay validates IDs
and kart classes. The console checks unlocks locally and sends only the
chosen driver, partner and kart IDs alongside its normal join request.

The `online` directory contains the entire server. From that directory,
set the Docker host's private interface in `.env` when the proxy is on
another machine. Compose defaults to loopback. Use the LAN address of
the Docker host in place of the example below.

```dotenv
RACE_BIND=192.168.1.20
RACE_PORT=31943
```

```sh
docker compose up -d --build --wait
docker compose ps
curl --fail http://192.168.1.20:31943/healthz
```

For an offline deployment, load a previously built image using
`docker load -i kart-server.tar`, then run
`docker compose up -d --no-build --pull never --wait`. The image runs
as UID 10001. The named volume `race_profiles` holds
`/data/profiles.sqlite3`. Keep the same Compose project and volume on
upgrades. The log collector runs independently.

Point the DNS A record at the public address of the reverse proxy.
In [Nginx Proxy Manager](https://nginxproxymanager.com/guide/), add a Proxy Host.

| Setting | Value |
| --- | --- |
| Domain Names | `kart.callmebrado.xyz` |
| Scheme | `http` |
| Forward Hostname / IP | Docker host's LAN address |
| Forward Port | `31943` or the configured `RACE_PORT` |
| Websockets Support | On |
| SSL | Valid public certificate for this domain, Force SSL on |

Forward the whole hostname and preserve the paths. Both the proxy and
container need to permit [WebSocket upgrades](https://nginx.org/en/docs/http/websocket.html).
Leave the internal port private and restrict access to the proxy and
trusted LAN. TLS ends at the proxy. The connection from the proxy to the
container is HTTP. The game listener is bound only inside the container.

Check `https://kart.callmebrado.xyz/healthz` for HTTP 200 and the text
`ok`. A normal browser visit to the root returns 404 by design.
Test the WebSocket upgrade by entering Online Play and finding a race.
The console needs IPv4 connectivity, DNS access and a correct system clock.

## Console settings

An existing `/data/mkdd/online-server.txt` overrides the default. Remove
a previous LAN override to use the built-in address, or store a single
line like the one below. The optional alias is a single word of up to 16
printable ASCII characters. Configuring an alias makes it the initial choice
unless that user has already selected a name in Quick Match.

```text
wss://kart.callmebrado.xyz/race RoadRunner
```

### Direct LAN alternative

Install Python 3.11 or newer on the relay computer. From the project root
run the following command with your own LAN IPv4 address in place of the
example. Keep the terminal open while playing.

```powershell
python -B online/server.py --host 192.168.1.20 --port 31942
```

Use the same IPv4 address and TCP port in the console settings file.
This legacy connection is unencrypted. Use it only on a trusted network.

```text
192.168.1.20 31942 RoadRunner
```

The game reads this file on entering Online Play. It connects only after
**Find a race**. It creates `profiles/<user>/online.key` separately for each
local user. Keep this file private and back it up with that profile. Deleting
it creates a new identity on the next visit. The relay stores a digest of
the key and cumulative XP in `build/online-server/profiles.sqlite3` by default.
Moving to a new host requires moving that database with both services stopped.

## Scope and verification

The proxy sees source addresses. The relay receives
a separate random profile key, display names, votes, packed
controller input, periodic simulation checks and the agreed winner. Other
racers receive roster names, levels, XP, votes and synchronized controls.
Peers supply results and could collude. This is a casual matchmaking service
without anti-cheat or account recovery. No game files, screenshots,
PS5 user IDs or memory cards are sent.

The PS5 build pins [Mbed TLS](https://github.com/Mbed-TLS/mbedtls/releases/tag/mbedtls-3.6.8)
and the [Mozilla CA extract](https://curl.se/docs/caextract.html) by SHA-256.
Only the first build needs to download them. The client verifies the
certificate and server name before sending any profile or controller data.
The PS5 sends an A-record query to Cloudflare DNS for the configured hostname.
A failed secure connection never retries in plaintext.

For WebSocket integration tests, install `online/requirements.txt` in the
test environment and run `python3 -B online/test_gateway.py` and
`python3 -B tests/secure_relay.py` from the project root in WSL. The
second test uses OpenSSL to create short-lived local certificates and
checks that both wrong-host and untrusted certificates are rejected.

The relay sends frame inputs in slot order. The game schedules two neutral
ticks initially and waits for missing input on the simulation thread.
Display interpolation and the rendering resolution are independent. The
client compares kart positions, lap and order every 30 simulation steps.

Run `sh tools/test.sh` for the offline and loopback checks. After staging a
disc and running `python3 -B tools/guest.py host`, run the following in WSL
for independent game processes with disposable profiles.

```sh
python3 -B tests/net_race.py --racers 2 --ticks 1150 --drop
python3 -B tests/net_race.py --racers 8 --ticks 1260 --drop
```

The first test waits the real minute. The second fills the lobby. Both
use the normal menu controls, join the ballot, vote and leave a moving
kart to the CPU. These short tests do not cover a full race on each course.
