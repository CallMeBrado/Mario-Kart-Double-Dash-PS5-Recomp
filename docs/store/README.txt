Mario Kart: Double Dash!! for PS5
CallMeBrado  /  PPSA94042  /  Version {version}

This unofficial port needs a homebrew-enabled PS5 and your own North
American GameCube disc image (GM4E01). The ISO, mods and HD packs are
supplied separately.

First launch
------------
1. Launch as the registered PS5 user who will own the save.
2. Leave setup open. On a phone or computer connected to the same
   trusted local network, open the HTTP address on the TV. Enter the
   six-digit code if prompted. Keep this port off the public internet.
3. Choose an uncompressed GM4E01 ISO and, optionally, a Dolphin texture
   pack ZIP. Choose Send to PS5. Leave the page open through verification.
   Choose a resolution and the game starts. Later launches go from the PS5
   launch artwork straight into the game.

If setup rejects the image, check the region and revision. RVZ, compressed
images and ZIP files are not supported as game discs. For manual setup,
copy the ISO to /data/mkdd/game.iso while the game is closed.

Controls and display
--------------------
Options starts the game and pauses offline races. Use the D-pad or left
stick in menus, Cross to select and Circle to go back. By default, Cross
accelerates, Circle brakes, L2 or R2 drifts and R1 switches drivers.

Look for the touchpad icon beside Online Play on the How many players?
screen. Hold player one's touchpad for one second outside an online match
to open Port settings. Use L1 and R1 to switch tabs. The game asks for
a resolution on the first start. Change it later in Graphics. For 4K at
up to 120 fps, select 2160p and the 120 fps cap, leave frame interpolation on
in Picture, then restart. A 120 Hz display is required. Interpolation
adds race views while physics and inputs keep their normal timing.

In Controls, choose Player to set up each local controller. Classic keeps
the default layout. Modern uses R2 to accelerate, L2 to brake, L1 or Cross
to drift and R1 to switch drivers. Open Button mapping to edit actions on
the diagram. Your Custom layout stays saved when you switch presets.
Driving layouts only apply during play. On the pause screen and in
other menus, press Cross to select and Circle to go back.

Vibration starts at 70%. Set it to 0% to turn it off or select Test rumble
to feel a short pulse. Button style changes the shared prompts between
PlayStation, Xbox and GameCube. It does not change controller compatibility.

Widescreen menus are on by default when widescreen is active. Switch off
View > Widescreen menus to keep 4:3 menus with widescreen races. Movies
retain their original aspect ratio.

For HD textures, choose System > Upload texture pack. Use one compatible
Dolphin ZIP with BC7 DDS or 8-bit PNG images. Restart after installing.

Local mods
----------
Hold Player 1's touchpad for one second and open System > Mods > Import
mod ZIP. Open the address on your TV from a phone or computer on the same
network, enter the six-digit code and send one trusted ZIP. The importer
accepts replacement disc files such as Course/Luigi.arc. Executable
patches and modified ISOs are unsupported.

Press Circle to return to the eight-slot library. Cross toggles a pack.
Press Square twice to remove one. Higher slot numbers take priority when
two enabled packs replace the same file. Restart to apply changes.

Mods work in solo and local split-screen play. Online Play disables them
even in private rooms. If the game has already loaded a replacement,
restart when prompted. The next launch skips mods. You can also hold L1
while launching to skip mods and remove a pack that's causing problems.

Multiplayer
-----------
Sign additional controllers into separate PS5 users for local play.
For online play, press Triangle at How many players? Choose a team
before joining a race. Square creates a room and Triangle joins by code.
Online racing supports eight consoles and battles support four, with
one player per console. Hold the touchpad for one second in an online
match to leave it. Leaving forfeits that match's XP.

Quick Match looks for an open vote. If a public match is underway and
has room, you can wait for the next vote. Press Circle to cancel.
After a race or battle, stay on results for eight seconds to vote again
with the group. Press Circle on results to leave and keep your earned XP.
Queuing and public rematches require v1.1.1 or newer. Private rooms
stay separate from Quick Match.

Saves and updates
-----------------
Keep /data/mkdd/ when updating. It holds the uploaded ISO, shared
settings and texture pack, and each local user's profile and memory card.
Close the game before switching users. If upgrading from an old shared
save, launch first as its intended owner. Back up this folder before
reinstalling. Allow saving to finish before closing the game.

Network and privacy
-------------------
Anonymous reports are on by default. They include a persistent random
installation identifier, console model and system software version, boot
state, frame rate, render resolution, controller count, current course,
diagnostics for slowdowns, freezes and port errors, and periodic
480 x 270 game screenshots for the maintainer. The maintainer can also
watch a game live outside online play without an on-screen indicator.
Turn off Send anonymous logs in System to stop reporting and image sharing.
To start with reports off, set anonymous_logs = 0 in
/data/mkdd/port-settings.ini before launch. Updates keep this choice.
The separate screenshot setting from version 1.0.1 no longer applies.

Online play is separate. Your racer name and level are visible to other
players. The relay uses separate profile and installation identifiers
and stores match history and replay data for rankings and moderation.

Source and credits
------------------
The port builds on Ethan Nicholas's mariokartdd-recomp and gcn-recomp.
See LICENSE.txt and THIRD-PARTY.txt for software notices. The game's
names and artwork belong to their respective owners. This community
project is unaffiliated with Nintendo or Sony.
