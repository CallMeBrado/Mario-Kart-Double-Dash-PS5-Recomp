# Online Play on a private network

Run one relay on a computer that the consoles can reach. Use the same game
build and relay version on every machine. Each console needs its own supported
disc image and runs the full game locally. A match uses one controller and
one full-screen camera per console. Local split screen stays separate.

## Join a race

1. At **How many players?** press **Triangle**, then **Cross** to find a race.
2. Choose one of the four pictures with the D-pad. Cross casts or changes
   your vote. The yellow frame marks the cursor. **YOU** marks the saved vote.
3. The first racer can vote immediately. A second racer starts the 60-second
   countdown. More arrivals keep that deadline. If only one racer remains,
   the countdown resets until another joins. With eight racers the room
   allows up to five more seconds and starts sooner if everyone has voted.
4. Each room draws four different courses from the sixteen in cup order.
   The largest vote total wins. The server draws among tied leaders, or
   among all four choices when nobody votes. Everyone sees the same ballot.
   The console reads the photos from the local course selection archive.
5. Race in 100cc VS with standard items and laps. The starting seat assigns
   a fixed team and kart. Hold the touchpad for one second to leave the race.
   Circle backs out of the lobby or dismisses results.

The first finisher starts a 45-second race clock. When the third racer
finishes, at most 30 seconds remain. The timer counts simulation ticks so
all consoles end on the same update. The usual finish still ends the race
sooner if only one kart remains. The countdown is independent of the
60-second lobby timer. Leaving before results forfeits that race's XP.

Before loading, empty seats are removed. After the ballot closes, the native
computer driver takes over disconnected karts. A room can continue with one
human driver. A relay outage or a detected simulation mismatch ends online
play. A frozen client can briefly stall the race until the relay detects it.

The relay waits for all remaining clients to agree on first place. Each
connected racer earns 25 XP and the winner earns 25 more. Each 100 XP adds
a level up to level 100. The server awards nothing to disconnected seats.
The separate Grand Prix card and unlocks do not supply or store online XP.

## Set up a trusted LAN

Install Python 3.11 or newer on the relay computer. From the project root
run the following command with your own LAN IPv4 address in place of the
example. Keep the terminal open while playing.

```powershell
python -B online/server.py --host 192.168.1.20 --port 31942
```

Put a single line in `/data/mkdd/online-server.txt` on each console. Use the
same host and TCP port. An optional third field sets a display name of 1 to
12 letters, numbers or underscores. Omit the name for a generated nickname
per launch profile.

```text
192.168.1.20 31942 RoadRunner
```

The game reads this file on entering Online Play. It connects only after
**Find a race**. It creates `profiles/<user>/online.key` separately for each
local user. Keep this file private and back it up with that profile. Deleting
it creates a new identity on the next visit. The relay stores a digest of
the key and cumulative XP in `build/online-server/profiles.sqlite3` by default.
Moving to a new host requires moving that database with both services stopped.

## Run with Docker Compose

The `online` folder contains the entire service. The image includes only
the Python relay. Compose binds loopback by default. Set `RACE_BIND` to
the server's LAN address for console access.

```sh
cd online
RACE_BIND=192.168.1.20 docker compose up --build -d
docker compose logs races
```

The named volume `race_profiles` holds `/data/profiles.sqlite3`. Keep that
volume on upgrades. To stop the service, run `docker compose down` in the same
directory. This relay has no dependency on the anonymous reporting service.

## Scope and verification

This is a trusted-network prototype. Traffic is unencrypted. The relay sees
source addresses, a separate random profile key, display names, votes, packed
controller input, periodic simulation checks and the agreed winner. Other
racers receive roster names, levels, XP, votes and synchronized controls.
Peers supply results and could collude. Keep the service off the public
Internet. No game files, screenshots, PS5 user IDs or memory cards are sent.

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
