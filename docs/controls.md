# DualSense controls

Hold the first controller's touchpad for one second to open **Port settings**. Use L1 and R1 to switch tabs, Up and Down to select a row, and Left, Right or Cross to change it. Circle or a touchpad press closes the menu. Changes save immediately. Restart the title to apply changes to render resolution or widescreen.

**Graphics** offers a 30, 60 or 120 fps cap and native 448p, 720p, 900p, 1080p, 1296p or 1440p rendering. Start at native 448p and 60 fps. Higher settings increase CPU work. A 120 fps cap allows faster presentation if the display supports it. The current renderer does not generate intermediate game frames.

**Widescreen** defaults to On (16:9), including on upgrades that have no saved widescreen preference. Each race camera shows more scenery on the left and right at the original vertical field of view. The kart and HUD retain their proportions. Menus and movies remain centered in 4:3. Choose Off (4:3) and restart to restore the original framing for races. At 1440p the internal race image is 2560×1440 in widescreen or 1920×1440 in 4:3. Both use 1920×1080 display output.

On the widescreen results screen, the standings and lap times stay centered over a full-width background. The optional debug panel uses smaller text in the left margin to keep the standings visible.

**Anti-aliasing** and **Sharpness** each offer Off, Low and High. Both start off, apply immediately and save across launches. Anti-aliasing blends jagged edges in the final game image. Sharpness emphasizes local detail and skips edges that the anti-aliasing filter softened. The game HUD is part of that image. The port menu, debug panel and FPS counter draw afterward and stay unfiltered.

For softer edges at 1440p, try Low anti-aliasing first. If the image looks too soft, try Low sharpness. Turn both off for the most headroom during races.

**System** controls the FPS counter at the top right, the debug panel at the top left and [anonymous diagnostic uploads](reports.md). The FPS counter and anonymous logs default to On. Debug info starts off. A saved Off choice for logs takes precedence. The menu consumes player one's input while open. The game continues to run and players two through four retain control. Press Options first if you want to pause a race.

| Debug field | Reading |
| --- | --- |
| MKDD / PPC ENTRY | Startup stage and the verified executable's entry address |
| GAME | Newly drawn game frames per second, also shown by the FPS counter |
| OUT | Number of display updates per second, including repeated frames |
| VI | GameCube video interrupts per second. Expect about 60 at either display rate |
| AUDIO | Peak sample level seen in the last measurement interval |
| RENDER / DISPLAY | Active internal height and detected display refresh |
| PADS / LOGS | Connected controller slots and upload status |

## Game controls

| DualSense | GameCube |
| --- | --- |
| Left stick | Control Stick |
| Right stick | C Stick |
| D-pad | D-pad |
| Cross | A |
| Circle | B |
| Square | X |
| Triangle | Y |
| L1 or R1 | Full press of L or R |
| L2 or R2 | Analog L or R, with a click at 234 of 255 |
| L3 or R3 | Z |
| Options | Start |

Sign each controller into a separate user and check the four slots in Debug info. Disconnected slots report neutral inputs. The 15-count dead zone on either side of stick center reduces drift. The left stick uses the [Double Dash recomp's steering ranges](https://github.com/ethannicholas/mariokartdd-recomp/blob/3c56e8379e6eef2e5db7ad68908e6c24ced358de/docs/dev/controls.md). Four virtual controllers reached a split-screen race on the PC. Controller discovery, steering feel and split-screen performance still need console testing.
