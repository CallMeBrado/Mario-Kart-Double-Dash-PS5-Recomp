# Online Play

Use an up-to-date relay and game build. The PS5
defaults to `wss://kart.callmebrado.xyz/race`. Each console needs its own supported
disc image and runs the full game locally. A match uses one controller and
one full-screen camera per console. Local split screen stays separate.

Online Play automatically disables [local mods](setup.md#local-mods)
for every mode, including private rooms. If any replacements are already in memory, restart
when prompted. The next launch skips mods without uninstalling them.

## Choose a mode

At **How many players?** press **Triangle** to open Online Play.
Select a mode with **Cross** for public matchmaking or **Square** to host.
Press **Triangle** again to join a private room by code.
Select **[My Stats](#player-stats)** below the four modes to see your own record.
Select **[Grand Prix](#online-grand-prix)** next to it to host a private cup.
Press **L1** for [Time Trials](#time-trials).
Select **Friends** on the bottom row to see your friend code and contacts.

The green **online** count shows connected players across public and private
lobbies and matches on the selected server. It excludes CPU karts and
people still choosing a mode or team. The number beside it on the voting
screen shows seats filled in your room. A failed count lookup displays
**Unavailable** and doesn't prevent you from joining.

| Mode | Players | Goal |
| --- | --- | --- |
| VS Race | 2–8 | Finish first in a 100cc race with standard items and laps. |
| Balloon Battle | 2–4 | Start with three balloons. Be the last kart with a balloon left. |
| Shine Thief | 2–4 | Hold the Shine until the timer reaches zero. |
| Bob-omb Blast | 2–4 | Hit rivals with bombs to reach the star target first. |

In Battle Mode, the strip at the top shows everyone's balloons, time or
stars. **YOU** marks your kart. A gold background marks the Shine holder.

In races and battles, nearby opponents have a translucent nameplate with
their display name and level. Labels fade with distance and prioritize the
nearest drivers when karts bunch up. Each console checks the view from
its own camera. A wall hides a nameplate when it blocks both the driver's
head and body. Your own kart and CPU replacements have no label.

## Friends

Open **Friends** in Online Play. Your eight-digit friend code belongs to
this online profile and server. It is separate from a room code. Use
**Triangle** to enter a friend's code and choose **Send**. They can
accept or decline on the Requests tab. L1 and R1 switch between Friends,
Requests, Sent, Recent and Blocked. Left and Right change pages.
Use **Cross** on a player to choose an action and Circle to go back.

Only accepted friends see each other's activity. A green dot means a
friend is online. The list refreshes automatically or with Square.
Presence can take up to 45 seconds to expire after exiting the menu.
When a friend hosts an open private lobby with space, select their name
and **Join room**. Pick a team and confirm joining. The game supplies
the room code. Friends can join between races.

Recent lists up to 24 people you shared a lobby with, including players
who left before the race. Blocking removes requests and the friendship,
hides presence and prevents the two profiles sharing a new public or
private lobby. Unblocking does not restore the friendship. This affects
the selected racer profile on this relay. It does not block someone on PSN.

The relay stores your chosen racer name, a random friend code and
contact relationships. The game uses your existing online key for menu
presence on the secure relay. Friend codes never include your login key
or PlayStation account ID.

## Play with friends

1. **Host** — Highlight VS Race or a Battle mode and press **Square**.
   Choose your driver, partner and kart. Confirm **Create room**, then
   share the eight digits above the voting choices with your friends.
2. **Guests** — Press **Triangle** on the mode screen. Use the D-pad or
   stick and **Cross** to enter the digits, including any leading zeros.
   **Square** deletes one digit. Select **Next**, pick your team and
   confirm **Join room**. The code selects the host's mode automatically.
   If a code fails, **Circle** returns to the keypad with your team saved.
3. Everyone can vote in VS or Battle. Guests press **R1** to ready up.
   The host can press **L1** to change room settings, then **Triangle**
   to start when all guests are ready with at least two karts. A solo host needs
   CPU opponents for practice. Private rooms wait for the host even when full. If the
   host leaves during voting, the next player takes over with the same code.

4. **Next round** — After about six seconds on the results screen, everyone
   still connected returns to the same private room. Keep your team and
   kart, vote for a new course or arena, and wait for the host to press
   **Triangle**. The next ballot excludes the map you just played.

The code stays the same until the last player leaves. Press
**Circle** on results or during voting to leave independently. If the host
leaves, the first remaining player takes over. CPU replacements leave at
the end of the round. Friends can use the same code to fill open seats
while voting is open, including when only one player remains.

Public matchmaking never fills a private room. Each round awards XP and
has its own integrity checks and race review. Everyone needs the updated
game build for managed rooms.

### Managing the lobby

Each player has a ready indicator and a recent round-trip time to the
relay in milliseconds. A dash means the first measurement is pending.
The host is automatically ready. Press **R1** as a guest to toggle
readiness. A new round or rule change clears guest readiness.

Press **L2** to change drivers and kart in the lobby. The game checks your
current unlocks. Confirming the kart returns you to the same room. Guests
must ready up again after opening team selection.

As host, press **Square**, highlight another player and press **Triangle**
to manage them. Select **Make host** or **Remove from room**. Press **Cross**
to review and **Cross** again to confirm. **Circle** cancels. A removed
profile cannot rejoin that room. This has no effect on other rooms.

If your network drops while another person keeps the room open, the game
tries to reconnect automatically. A temporary CPU finishes an interrupted
round. You return at the next lobby with earlier points and no credit for
the missed finish. The relay holds your place for 90 seconds in the lobby.
The clock stops while a round is running.
If the host disconnects, another player takes over. Returning does not
automatically reclaim hosting. **Circle** cancels a reconnect attempt.
Leaving deliberately releases your spot.

### Online Grand Prix

Select **Grand Prix** in Online Play, choose your team, then confirm **Create
room**. Share the eight-digit code. Up to eight players can race together.
Friends join with **Triangle** on the mode screen. Everyone in the room
needs the cup update.

The room starts with Mushroom Cup. Press **L1**, highlight **Cup** and
use **Left/Right** to choose Mushroom, Flower, Star, Special, All-Cup Tour
or Custom Cup. The four standard cups use their original course order.
All-Cup Tour starts at Luigi Circuit, shuffles the middle fourteen courses
and ends at Rainbow Road. The server picks one order for everyone.
You can also switch an existing room to **Grand Prix** under **Game mode**.

For **Custom Cup**, press **Cross** to open the course grid. Pick 2–16
different courses in race order. **Cross** adds or removes a course.
**Square** removes the last pick. Press **Triangle** to apply the cup or
**Circle** to go back. A custom route stays with the room until you
change it or everyone leaves.

To keep a route for another session, press **R1** in the custom course
editor. Choose one of six slots for the signed-in PS5 user. **Square** saves
your selection. Press it twice to replace an occupied slot. **Cross** loads
the route into the editor and **Triangle** applies it to the room. The files
are `profiles/<user>/online-cup-1.txt` through `online-cup-6.txt`.

The schedule replaces voting. Browse previews with the D-pad or left stick.
**Cross** returns to the next course. **Triangle** starts each race for the
host. Changing the rules restarts the championship. Players who join between
races start at zero points.

Every console reports the finishing order, including CPUs. The relay
requires agreement on every position. At the finish countdown limit,
unfinished karts use their current race positions. First through eighth
earn **10, 8, 6, 4, 3, 2, 1 and 0** points. A tie goes to the driver with
more wins, then the better finish in the latest race. The final podium
shows the top three remaining participants. The room keeps its code for
the next cup and clears the standings. Multiplayer races count toward
online VS stats. Solo practice earns no XP or career stats. Online cups
do not change local Grand Prix trophies or unlocks.

### Room settings

Press **L1** on the private ballot. Everyone can see the settings. The host
uses **Up/Down** to select a rule and **Left/Right** to change it. Press
**Cross** to apply all changes or **Circle** to discard them. Before the
next start, players see the confirmed rules below the vote.

| Setting | Choices |
| --- | --- |
| Game mode | VS Race, Grand Prix, Balloon Battle, Shine Thief or Bob-omb Blast |
| Engine class | 50cc, 100cc, 150cc or Mirror for VS and Grand Prix |
| Items | Standard, No items, Basic or Frantic for VS and Grand Prix |
| CPU opponents | Off, a maximum number of CPUs, or Fill grid |
| Races or Battles | 1–16 rounds per set |
| Cup | Preset or custom schedule in Grand Prix |

The default is one round, no added CPUs and, for VS, 100cc with standard
items. Battle uses each arena mode's original engine and item rules. A
switch to battle requires four or fewer people. Switching modes draws a
new ballot and clears votes. Other rule changes preserve votes. Changing
any rule resets the current set, including round wins.

Friends always take priority over CPUs. The relay adds CPUs when the host
starts, up to eight karts in VS or four in battle. Starting alone with
CPUs is practice and earns no XP or career stats. Disconnect replacements
still work with CPU opponents set to Off.

In VS and Battle, each round has a fresh vote and the host starts it with **Triangle**.
Results show round wins for the set. The most wins takes the set, with
ties shared. After the final round the same room opens voting for a new
set with the same rules. Only current participants count toward the final
standings. Set wins are separate from career totals.

## Join a public match

1. Use the D-pad or left stick to choose your mode, driver, partner and kart.
   Press **Cross** to confirm each pick or **Circle** to go back one step.
   The two characters must be different. Other racers can pick the same team.
   A padlock marks a character or kart you haven't unlocked on this profile.
   The heavier driver sets the kart class. The Parade Kart fits any team.
2. On **Quick Match**, check the lineup and the public name under
   **Racing as**. **Triangle** switches between your PS5 name and an
   alias. **Square** swaps the starting driver and partner.
   **Circle** returns to kart selection.
   Press **Cross** on **Find a race** or **Find a battle** to enter matchmaking.
   Quick Match looks for an open vote first. If a compatible public match
   is already loading, running or showing results and has space, the game
   reserves a place for the next vote. The waiting screen shows the current
   course or arena and your place in line. Press **Circle** to cancel.
   Waiting players have no kart, inputs or rewards in the current round.
   A full room starts a separate search. Private rooms stay invite-only.
   The menu checks the player count, updates presence and requests the
   information needed for the pages you open. The port remembers the last team
   in `profiles/<user>/online-team.txt` and rechecks it against the active
   save on each visit. The memory card is unchanged.
3. Choose one of the four pictures with the D-pad or left stick. Cross casts or changes
   your vote. The yellow frame marks the cursor. **YOU** marks the saved vote.
4. The first player can vote immediately. A second player starts the 60-second
   countdown. More arrivals keep that deadline. If only one player remains,
   the countdown resets until another joins. A full room (four players in a
   battle or eight in VS) starts within five seconds, or as soon as everyone votes.
5. Each room draws four different options at random from all sixteen VS courses
   or all six battle arenas. Everyone sees the same ballot.
   The largest vote total wins. The server draws among tied leaders, or
   among all four choices when nobody votes. The console reads the previews
   from the local game disc.
6. Press **R1** to switch drivers. Hold the touchpad for one second to leave a match.
   Press **Circle** to leave the lobby or exit from results.
7. Stay on public results for eight seconds to vote again with the same
   group. Waiting racers join automatically. The next ballot excludes
   the course or arena you just played. If everyone leaves before the
   finish, the waiting group can start voting right away.

In VS, the first finisher starts a 45-second race clock. When the third racer
finishes, at most 30 seconds remain. The timer counts simulation ticks so
all consoles end on the same update. The usual finish still ends the race
sooner if only one kart remains. The countdown is independent of the
60-second lobby timer. Battles end when a player meets the mode's goal.

Before loading, empty seats are removed. Once the first human reaches
the starting grid, the relay waits eight seconds for the other consoles.
On the next server check, a CPU takes over any seat still loading.
Disconnects after voting also hand the player's team and kart to a CPU.
VS uses the game's computer driver. Battle bots chase the nearest rival
or the Shine and try to evade pursuers while carrying it. A match can
continue with one human player.
A relay outage or a detected simulation mismatch ends online
play. A clean disconnect triggers immediate CPU takeover. On a short
interruption, the relay holds the player's last controls for up to six
ticks, then lets the kart coast. After 1.15 seconds without controller samples,
the relay assigns that seat to a CPU on the next tick. All consoles use
the same cutover tick. Private rooms let the player reconnect between
rounds. In public matchmaking, the player must join another match.

The relay waits for all remaining clients to agree on the winner. VS and
battles share the same level and XP. Each connected player earns 25 XP and
the winner earns 25 more. Every 100 XP adds a level up to level 100.
Leaving before results forfeits the match's XP.
The separate Grand Prix card and unlocks do not supply or store online XP.

## Time Trials

Press **L1** on the Online Play mode screen, select one of the 16 course
previews and press **Cross**. The course board shows your personal best,
best lap and place. Use **Up/Down** to select a racer, **Left/Right** to
change pages, **R1** to switch between course and best-lap rankings and
**L1** to refresh. Equal times share a rank.

* **Triangle** starts a solo run, including the first record on a course.
* **Cross** races the selected player's ghost. The first entry in the
  course-time ranking is the current world record on that server.
* **Square** races your personal ghost once you have a completed run.

Choose your team and confirm **Start trial**. The game downloads the
selected full-run replay into memory and plays it using native Time Trial
controls. The gap below the clock compares elapsed times at the same
course progress. Green means ahead or even and red means behind. The gap
updates as you advance and can lag during a network slowdown.

Each finish lists every lap in milliseconds and highlights the fastest.
Press **Circle** to see the updated rankings. A quicker individual lap is
saved even if the total is slower. Ghosts always represent the player's
fastest complete run. The native recorder holds 17,864 input frames
including the countdown, about 4 minutes 54 seconds of timed driving.
Longer or disconnected runs cannot publish a record. Hold the touchpad
for one second to leave. These runs do not affect VS wins, XP or the
offline ghost on your memory card.

Online trials send the selected racer name, team, controller inputs,
positions, progress and times to the relay. The relay keeps a best replay
and best-lap time per profile and course. Players can download the replay
by selecting it on the board. The game checks its disc data on the secure
relay. The server checks the simulation clock against elapsed time, input
continuity, lap count, splits, movement and course progress. Inconsistent
runs are rejected and flagged in **Race review & bans**. These checks
do not independently simulate the full course or prove client integrity.

## World rankings

Press **R1** on the Online Play mode screen. **Left/Right** changes the
category, **Up/Down** changes the page and **Square** switches between
this week and all time. Press **Cross** to refresh or **Circle** to go back.
You can see your place below the category list even on another page.
Equal scores share a rank. Weekly results reset Monday at 00:00 UTC.

The server publishes your chosen racer name and scores when you finish
an online multiplayer match. Choose an alias on the team confirmation
screen if you prefer. Rankings cover XP earned, total wins, Grand Prix
titles, VS wins and each battle mode. GP races count as VS races. XP
earned keeps accumulating on the board past the profile level cap.
Solo practice and CPU slots do not score. Players with zero in a category
are unranked there.

All-time XP starts with your previously saved XP, and all-time wins start
with your recorded wins. Old profiles appear as **Racer** until their
next finish. Titles and weekly rankings start with the rankings update.

## Player stats

In **My Stats**, press **L1/R1** to switch between Stats, Style, Achievements,
Favorites and History. Style lets you change the nameplate color, collectible
badge and title. Use Up/Down to choose a row, Left/Right to cycle unlocked
options and Cross to save. Other racers see your color on the course and
your equipped badge and title on your player card.

Ten multiplayer achievements unlock badge and title pairs. Results announce
new awards. Existing career milestones count. Favorites count both characters
and the kart on completed multiplayer matches, and the course on finished
races. History lists the most recent eight multiplayer finishes. Both start
with the profile update.

At level 100 you can choose Prestige in Style. Confirm twice with Cross
to start the next prestige at level 1 with zero level XP. All-time and weekly
ranking XP, career records and unlocks stay intact. Prestige caps at 99.

From **VS Race**, press **Up** once and **Cross** to open **My Stats**.
This reads the signed-in user's record from the selected server without
joining a room or counting you as an online player. Press **Cross** to
refresh or retry a failed lookup. **Circle** returns to mode selection.

On a public or private ballot, press **Square** or move right past the
last map. Highlight a player with the D-pad or left stick and press
**Cross** to view their online record. Up and Down switch players while
the card is open. **Square** or **Left** returns to the ballot. Your vote
stays in place and the countdown continues.

The card shows wins and losses by mode, overall W/L and win percentage,
estimated miles driven, completed matches, time in those matches, and
current and best win streaks. Results show the updated W/L beside each
player's name. W/L is wins divided by losses. A record of three wins and
no losses appears as **3:0**. A player with no completed matches shows **--**.

Stats start with matches completed after the stats update. Existing XP
and levels carry over. The relay updates the record once per player when
the remaining players agree on the winner. Each other connected player
receives a loss. CPU slots, early departures and canceled matches do not
add to the totals. Distance uses the existing half-second position samples,
ignores large recovery jumps, and can undercount turns or hills.

These totals are stored with your online profile on the relay. Other
players in the same room can see them. Changing your display name keeps
your record. Offline play and the Grand Prix memory card are separate.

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
**My Stats** and each lobby refresh the preview from the relay, which
remains the authority for XP.

## Host with Docker and Nginx Proxy Manager

Update the relay before distributing a new client. The public Docker
deployment requires protocol 8 for online integrity checks and moderation.
The updated client requests public rematches with the `NEXT` option.
Older clients can play alongside it in open lobbies and exit at results
as before. Only updated clients can queue and stay for another round.
Friends need the updated build. The direct development relay still accepts
older clients. Existing players keep their XP and teams across the update.
The relay validates the mode, team IDs and kart classes. The console checks
unlocks locally and sends the chosen team IDs when joining.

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

The game reads this file on entering Online Play. Checking the player count
uses no profile key. Profiles, friend activity, rankings and matches use
the configured transport. The game creates `profiles/<user>/online.key`
for each local user. Keep it private and back it up with that profile. Deleting
it creates a new identity on the next visit. The relay stores a digest of
the key and cumulative XP in `build/online-server/profiles.sqlite3` by default.
Moving to a new host requires moving that database with both services stopped.

## Matchmaking activity in Player Logs

Sign in to [Player Logs](https://logs.callmebrado.xyz/) and select
**mkdd-ps5**. The **Matchmaking** panel refreshes every five seconds while
the tab is visible. **Players online** uses the same count as the game.
It includes people in rooms from voting through results and players waiting
for the next public vote. It excludes CPU
seats, disconnected players and people checking the menu. **Reporting now**
is a separate count from game reports and can include offline play.

Each race in progress counts once, including an active Grand Prix round.
Battles, time trials and voting lobbies have their own counts. Loading and
results do not count as races. If the relay is unreachable, the panel
shows dashes and retries.

**Completed races** counts each finished VS or Grand Prix round with
at least two human starters once. The total starts with retained reviews
since public launch, then persists independently of review expiry. It
excludes solo practice, time trials, battles and interrupted races.

Each live room shows its mode, phase, course or arena when selected,
elapsed game time, connected players, CPU seats and waiting players.
Room numbers last for the life of the relay process and cannot be used to
join a room. Private invite codes and player names stay off this panel.

Open **Connection log** for local timestamps, request types, outcomes and
rejection reasons. A join attempt is a request to enter a room or trial.
Retries count separately. All requests also includes rejected WebSocket
handshakes, profile and leaderboard lookups, presence and player-count
checks. Health checks and traffic stopped before reaching the gateway are
outside this log.

The relay stores this history separately from performance reports, even
when reporting is off. The newest one million entries are available for
up to 30 days. The log contains no IP addresses, player names, identifiers,
room codes or message bodies. The 24-hour totals cover retained entries only.

## Integrity checks and race review

Before joining a secure race, the port reads the game executable and
79 disc archives. It sends a SHA-256 digest of their contents and archive
names and lengths. The official relay compares this to the supported
GM4E01 release. This works with full and trimmed images. The external HD
texture pack is separate and stays allowed. An unexpected digest blocks
joining and creates a review flag. Check for damaged files before treating
a mismatch as intentional.

Online play creates a random installation key in `online-install.key`
shared by local players and separate from the per-user online key. These
are independent of anonymous reporting. Neither key is a hardware ID.
Players who use online play participate in race verification even if they
turn off performance reporting.

On the **mkdd-ps5** tab in [Player Logs](https://logs.callmebrado.xyz/),
choose [Race review & bans](https://logs.callmebrado.xyz/kart/review).
The signed-in dashboard can review completed and interrupted matches,
filter flags, search by player or course, and play or scrub a top-down
position history. The relay retains up to 500 reviews for 30 days. Each
contains pseudonymous IDs, display names, level, team, vote, mode, course,
outcome, timing, events and reported kart coordinates and rank twice a
second for up to 15 minutes. Position history is a sampled reconstruction.
It excludes video, audio and raw controller recordings.

**Ban player** blocks that online profile even after a rename.
**Ban installation** also covers other profiles sharing that installation,
including new profiles. Check the confirmation preview, enter a reason,
and confirm the action. **Bans** lists active restrictions and allows
lifting them. Decisions and reasons remain in the moderation history.
The server never bans automatically. A disagreement between consoles can
end a race without establishing who caused it.

These checks depend on data sent by the game. A modified client can
misreport its files or positions and a reset installation can obtain a
new identity. The system does not provide PSN or hardware attestation.
For deployment details, see [the dashboard adapter](../online/dashboard/README.md).

## Scope and verification

The proxy sees source addresses. In addition to the verification data
above, the relay receives packed controller input, periodic simulation
checks and the agreed winner. Other
racers receive roster names, levels, XP, votes and synchronized controls.
Peers supply results and could collude. The relay does not receive
game files, screenshots, PS5 user IDs or memory cards.

The menu requests the count in the background about every eight seconds
and after the room size changes. The HTTPS endpoint `/online` returns an aggregate
number only. It receives no profile keys or invitation codes. Route it
to the same gateway as `/race` and `/healthz`. The direct LAN relay uses
the `COUNT` command.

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

The relay starts when each player sends their first sample, allowing up
to 150 ms after the grid is ready. It sends one common set of controls in
seat order at 59.94 ticks per second. Late samples cannot rewrite frames
that have already been sent. Each seat buffers recent controls separately.
After repeated gaps, the relay builds a reserve of up to three samples for
that player, then trims it as delivery stabilizes.

Clients start with two neutral inputs and buffer incoming frames to
absorb jitter. A console that falls behind can shorten its own sleeps by
up to 2 ms per tick to catch up without dropping physics steps. The local
view can still pause during a long interruption. A client that exhausts
the 96-frame history leaves the match. Display interpolation and the
rendering resolution are independent. The client checks kart positions
and ranks every 30 simulation steps, along
with laps in VS or scores in Battle Mode.

Run `sh tools/test.sh` for the offline and loopback checks. After staging a
disc and running `python3 -B tools/guest.py host`, run the following in WSL
for independent game processes with disposable profiles.

```sh
python3 -B tests/net_race.py --racers 2 --ticks 1150 --drop
python3 -B tests/net_race.py --racers 8 --ticks 1260 --drop
python3 -B tests/net_race.py --private --players 3 --ticks 940 --drop
python3 -B tests/net_race.py --private --mode bomb --players 2 --ticks 940 --drop
for mode in balloon shine bomb; do
    python3 -B tests/net_race.py --mode "$mode" --players 4 --ticks 1050 --drop
done
```

The first test waits the full minute. Private tests use the host's start
control and enter the code on each guest. The others fill the lobby. Each test
uses the normal menu controls, votes and disconnects one player mid-match
to check CPU takeover. These short tests cover match starts and handoffs.

## Measure relay capacity

Run `python3 -B tests/relay_load.py --soak 120` with the gateway dependencies
installed. It starts a separate gateway on loopback with a temporary database.
It fills 1, 4, 6, 8 and 16 simultaneous VS rooms, verifies that the 129th client
gets HTTP 503 and checks frame order, room isolation and XP at the finish.
The 128-client limit includes clients in voting, loading and results.

To run on a Docker host without exposing a port or touching the live database,
use the local server image and pass the script over stdin from the project root.

```sh
docker run --rm --pull never --network none --read-only --cap-drop ALL \
  --security-opt no-new-privileges --memory 512m --cpus 3 \
  --tmpfs /data:rw,uid=10001,gid=10001,size=16m \
  --entrypoint python -i kart-server:12 -B - --soak 120 < tests/relay_load.py
```

Use `--headroom` for a 16–40 room sweep or `--headroom --hold 24 --soak 120`
for one longer run. These options raise the limit to 320 only in a temporary
copy. Each room uses eight simulated clients sending 60 inputs per second.
The JSON reports input-to-frame latency including the scheduled wait for
the input's turn, gaps between frames, simulation
throughput and gateway CPU as a percentage of one core. CPU and memory
readings require Linux. The test excludes game rendering, internet transit,
TLS and reverse proxy overhead.
