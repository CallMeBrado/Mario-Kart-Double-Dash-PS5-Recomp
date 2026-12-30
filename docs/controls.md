# DualSense controls

Hold the first controller's touchpad for one second to open **Port settings**. Use L1 and R1 to switch tabs, Up and Down to select a row, and Left, Right or Cross to change it. Circle or a touchpad press closes the menu. Changes save immediately. Restart the title to apply changes to render resolution, widescreen or HD textures.

**Graphics → HD textures** switches an installed pack on or off. If the row says **Install...**, press Cross to open the uploader. Use **System → Upload texture pack** to [install or replace a ZIP from a browser](setup.md#hd-texture-packs). Press Circle when the transfer finishes and restart the game.

**Graphics** offers a 30, 60 or 120 fps cap and native 448p, 720p, 900p, 1080p, 1296p, 1440p or 2160p rendering. New settings start at 60 fps.

Since version 1.1.0, the game asks for a resolution before the first start: 2160p, 1440p (recommended), 1080p or 448p. Select with Up and Down, then press Cross. The choice applies right away. The console's output size follows at the next start, so 2160p is shown at 1440p until then. Players who update are asked once if they still use 448p.

Use R1 to cycle through Graphics, Picture, Play, Audio, View, Controls and
System. L1 goes in reverse. Press Square to reset an adjustment.

| Picture | Effect |
| --- | --- |
| Anisotropic filtering | Off by default. Try 4x for sharper roads at an angle. The highest option depends on the GPU. Higher levels can cost frame time. |
| Frame interpolation | On by default. At a 120 fps cap on a 120 Hz OpenGL display, insert intermediate race views. Switch off to see only original frames. |
| Brightness | Adjust midtones while preserving black and white. |
| Contrast | Change the separation between highlights and shadows. |
| Saturation | Change color intensity. All three picture controls default to 100% and range from 50% to 150%. |
| Graphics preset | Performance selects 1440p/120 Hz with low AA and 4x filtering. Quality selects 2160p/60 Hz with high AA and 16x filtering. Both use low sharpening. Restart after changing resolution or display mode. |

**Play** includes master volume (0-100%), left stick dead zone (0-32,
default 15) and steering sensitivity (50-150%, default 100%). The blue bands
on the stick meters show the dead zone. Release the left stick and increase
the dead zone if its position wanders outside either band. Lower sensitivity
for finer adjustments near the center. Full steering travel stays available.
These settings apply to all local controllers.

### Controller layouts and vibration

In **Controls**, choose **Player** first. Each local slot (P1–P4) remembers
its layout, custom bindings, stick swap, right-stick dead zone, trigger
threshold and vibration strength. Earlier shared bindings carry over to
all four slots. These preferences follow the slot when controllers change.

| Race action | Classic (default) | Modern |
| --- | --- | --- |
| Accelerate | Cross | R2 |
| Brake / reverse | Circle | L2 |
| Drift / left side attack | L2 | L1 |
| Drift / right side attack | R2 | Cross |
| Switch drivers | R1 | R1 |
| Use item | Square or Triangle | Square or Triangle |
| Pause | Options | Options |

**Modern** activates the triggers at 64/255 travel. **Classic** uses
234/255. Adjust **Trigger threshold** to change how far you need to press.
Acceleration and braking still use the game's digital inputs.

1. Choose **Button mapping**. Move up or down to highlight an action and
   see its button on the diagram.
2. Press Cross and then the new button on P1 or the selected controller.
   Press the touchpad to cancel. Occupied buttons swap automatically.
3. Editing a binding saves a **Custom** layout. You can switch between
   Classic, Modern and Custom without losing that map. Square restores
   one action to its Classic button. Circle returns to Controls.

**Vibration** starts at 70%. Select 0% to turn it off. **Test rumble**
sends a 350 ms pulse to the selected controller. Online races route only
the local seat's vibration to P1. **Restore player** resets that slot,
including its saved Custom layout.

**Button style** changes the shared prompts to PlayStation, Xbox or
GameCube. Physical positions stay the same. For example, Cross is shown
as A and Circle as B in both alternate styles. The PS5 touchpad shortcut
still requires touchpad input. A controller adapter must provide the
appropriate inputs and vibration support. Changing the style does not
pair a controller.

Classic, Modern and Custom affect driving only. In menus, including pause,
press Cross to select and Circle to go back. Use the D-pad to navigate.
The controller diagram still shows the driving layout of the player who
paused. The compact legend shows that player's menu controls.

**Audio** adjusts music, engine loops and other sounds before master
volume. **View** changes the driving camera's field of view and distance
relative to the original framing. Adjust the racing HUD scale and offsets
to fit your display. Square restores each highlighted slider to default.

**Graphics → Widescreen** defaults to On (16:9). Each race camera shows more scenery on the left and right at the original vertical field of view. The kart and HUD retain their proportions. Choose Off (4:3) and restart for the original framing throughout the game.

**View → Widescreen menus** defaults to On in v1.2.0. It takes
effect immediately when widescreen is active. The menus draw additional
background tiles and make room between choices. Text, driver portraits,
karts and course pictures keep their shape. The title screen uses checkered
side panels to preserve the entire illustration. Prerecorded movies keep
their original framing. Switch this setting off for 4:3 menus and 16:9 races.

For a 4K race, open **Graphics**, select **Render resolution**, choose **2160p (4K)** with **Widescreen** on and restart. Check **Current render size** in the menu after launch. If races slow down, try 1440p.

| Render resolution | 16:9 race | 4:3 race |
| --- | --- | --- |
| 1440p | 2560×1440 | 1920×1440 |
| 2160p | 3840×2160 | 2880×2160 |

The resolution setting controls how many pixels the renderer draws. OpenGL requests a 1080p output surface for settings through 1296p, a 1440p surface at 1440p and a 2160p surface at 2160p. The software renderer scales to a 1080p image. The final signal depends on your PS5 video settings and display.

For interpolated racing, select **1440p**, set **Frame rate cap** to **120 fps** and restart. Check for **Display 120 Hz**. The OpenGL renderer draws a halfway view between compatible race frames. The game clock, controls and physics keep their normal timing. Menus, camera cuts, missed deadlines and the software renderer can show fewer new frames. [See measured rates on Luigi Circuit](ps5-rendering.md#120-hz-tests).

Interpolation holds the original view for the next refresh, about 8.3 ms at 120 Hz. Switch to 60 fps to disable it. Restart to return the display to 60 Hz.

The debug panel sits at the left edge and the FPS counter at the right. Both fit above the race position, timer and split-screen player badges. The debug panel moves into the left margin on widescreen results screens to keep the standings visible.

**Anti-aliasing** and **Sharpness** each offer Off, Low and High. Both start off, apply immediately and save across launches. Anti-aliasing blends jagged edges in the final game image. Sharpness emphasizes local detail and skips edges that the anti-aliasing filter softened. The game HUD is part of that image. The port menu, debug panel and FPS counter draw afterward and stay unfiltered.

For softer edges at 1440p, try Low anti-aliasing first. If the image looks too soft, try Low sharpness. Turn both off for the most headroom during races.

**System** controls the FPS counter, debug panel and [game reports](reports.md).
The FPS counter and anonymous logs default to On. Debug info starts off.
**Send anonymous logs** covers performance data, periodic game
screenshots and [Live View](reports.md#live-view). Turning it off stops all
of them. Settings persist across updates.
**Notifications** shows [messages from the maintainer](reports.md#notifications-and-updates)
outside online play and defaults to On. **Updates** shows new versions and
what changed. Both need **Send anonymous logs**.
The menu consumes player one's input while open. Editing a controller's
mapping also captures that controller. The game continues to run. Pause
an offline race first if needed.

| Debug field | Reading |
| --- | --- |
| MKDD / PPC | Startup stage and the verified executable's entry address |
| FPS | Original plus interpolated frames per second, excluding repeats. Also shown at top right |
| GAME | Original game frames drawn per second |
| INTERP | Intermediate views drawn per second |
| OUT | Number of display updates per second, including repeated frames |
| VI | GameCube video interrupts per second. Expect about 60 at either display rate |
| AUDIO | Peak sample level seen in the last measurement interval |
| RENDER / DISPLAY | Active internal height and detected display refresh |
| PADS / LOGS | A number for each connected controller, a dash for each empty slot and the report upload status |

## Game controls

Use the **D-pad** or left stick to navigate the game menus. Hold a direction
to repeat it. The D-pad leaves race steering on the left stick. At **How
many players?**, Triangle opens [Online Play](online.md). Use Cross to
choose **VS Race**, **Balloon Battle**, **Shine Thief** or **Bob-omb Blast**,
then confirm your driver, partner and kart. Circle goes back one step.

On the mode screen, press Up from **VS Race** and Cross to open **My Stats**
without joining a lobby. Cross refreshes your record and Circle goes back.
Press R1 on the mode screen for **World rankings**. Left and Right change
category, Up and Down change page, and Square switches the time period.
In **My Stats**, L1 and R1 switch between the record, style, achievements,
favorites and match history. In **Friends**, Triangle adds a friend by
code. L1 and R1 switch lists. Press Cross on a player to join an open
room, manage a request or block the profile.

Press **L1** on the mode screen for [Time Trials](online.md#time-trials).
Choose a course and press Cross. On its records screen, Triangle starts
a solo attempt, Square selects your personal ghost and Cross selects the
highlighted racer's ghost. R1 switches between course and lap rankings.
Circle returns from the results to the updated board.

Square hosts a private room in the highlighted mode.
Triangle opens the eight-digit keypad. Use Cross to select a digit and
Square to delete one. The host starts with Triangle on the voting screen.
In a private room, press **L1** to inspect the [room settings](online.md#room-settings).
The host uses Up and Down to select a rule, Left and Right to change it,
Cross to apply or Circle to cancel.
In private rooms, guests press R1 to ready up. L2 changes your team.
Hosts can press Square, highlight a guest and press Triangle to transfer
hosting or remove the guest. Cross confirms and Circle cancels.

**Grand Prix** hosts a private championship. Press L1 in the room to
choose a cup. In the custom editor, Cross adds or removes the highlighted
course, Square removes the last pick and Triangle applies the route.
R1 opens saved cups. Square saves a slot and Cross loads it.
On the schedule, the D-pad browses courses, Cross returns to the next
course and Triangle starts the race for the host.

On **Quick Match**, Triangle switches between your local PS5 name and an
alias, Square swaps drivers and Cross joins the lobby. Press Cross on a
course or arena to vote or change your vote. On the ballot, press Square
or move right past the last map to select a player. Use Up and Down to
browse, then Cross to open or close the stats card. Square or Left returns
to voting. Private results return to
voting automatically. Circle leaves the room or dismisses public results.
During an online match, holding the touchpad for one
second leaves the match and forfeits its XP.

The examples below use the Classic layout and PlayStation symbols. Press **Options** to start. The circled **L** in the pause guide means move the left stick to steer.

Press **R1** to switch drivers. In shared-kart play, both players press **R1** together. Hold **L2** or **R2** while turning to drift. The rear player uses those triggers for side attacks. Press **L2 + R2** together for Random on selection screens.

| DualSense | GameCube |
| --- | --- |
| Left stick | Control Stick |
| Right stick | C Stick |
| D-pad | D-pad |
| Cross | A |
| Circle | B |
| Square | X |
| Triangle | Y |
| L2 or R2 | L or R |
| R1 | Z |
| Options | Start |

## Local multiplayer

Launch from the PS5 user who owns the save. Sign each extra controller into a separate user and check the four slots in **System → Debug info**. Select the number of players. For two separate karts, choose **P1 vs P2**. Co-op puts both players in the same kart.

Two-player races use the top and bottom halves of the screen. Three-player races put a spectator camera in the lower-right corner. Four-player races use all four views for players. The player badges and spectator border use the game's original dimensions even when an HD pack supplies larger textures.

Disconnected slots report neutral inputs. The 15-count dead zone on either side of stick center reduces drift. The left stick uses the [Double Dash recomp's steering ranges](https://github.com/ethannicholas/mariokartdd-recomp/blob/3c56e8379e6eef2e5db7ad68908e6c24ced358de/docs/dev/controls.md). [PS5 testing with virtual controllers](ps5-rendering.md#local-multiplayer) covers separate karts and simulated disconnects. Pairing and reconnecting several physical controllers still need testing.
