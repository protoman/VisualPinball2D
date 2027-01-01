# VXPinball

A 2D pinball player for Visual Pinball `.vpx` tables.
Target: Recalbox on a Raspberry Pi 3B+. Licence: GPL-2.0-or-later (`LICENSE`),
with an exception that allows linking with PinMAME (`LICENSE.exception`).

No code is copied from Visual Pinball (GPLv3+). This is an independent project,
not affiliated with or endorsed by the Visual Pinball team. Tables and ROMs are
not included.

## Build and run

    sudo apt install cmake g++ pkg-config libsdl2-dev libsdl2-image-dev libsdl2-mixer-dev zlib1g-dev bison git
    cmake -B build && cmake --build build -j
    ./build/vxpinball                      # menu of the tables in tables/
    ./build/vxpinball tables/example.vpx   # or one table, or another folder

Many tables need Visual Pinball's helper scripts (`core.vbs` and friends). They
are not part of VXPinball; fetch them once with `tools/get-scripts.sh`. They are
looked for beside the table and in `scripts/`. For safety, table scripts cannot
open files or run programs; what they save is kept by VXPinball (see below).

The first build downloads libwinevbs, the VBScript engine, and PinMAME, which
takes a while (`-DVXPINBALL_PINMAME=OFF` leaves PinMAME out). `--noscript` ignores
the table script.

## Downloads

Ready-built packages for Recalbox on a Pi 3, Linux and Windows are on the
[releases page](https://github.com/protoman/VisualPinball2D/releases); see
`docs/manual.md`. `tools/package-linux.sh` builds the `.deb` and AppImage (in
Docker) and `tools/build-windows.sh` the Windows zip (with llvm-mingw).

## Raspberry Pi with Recalbox

Tried on a Raspberry Pi 3B with Recalbox 10.1.2 (32-bit). Docker does the cross
build, and the installer copies it over SSH and adds VXPinball under Ports:

    tools/build-pi.sh --target vxpinball
    tools/install-pi.sh recalbox.local tables/example.vpx

More tables go in the share folder `vxpinball/tables`. Restart the Pi, or
EmulationStation, to see the menu entry. Large tables load more slowly, and
those that would not fit in memory load with smaller pictures and plainer sound.

## PlayStation 3 (experimental)

`tools/build-ps3.sh` makes `build-ps3/vxpinball.pkg`, for a console that can
run homebrew. It needs Docker, the ps3dev toolchain (`PS3DEV`) and a desktop
build in `build/`. It has been tried only in the RPCS3 emulator, never on a
console, so its speed there is unknown.

Tables go in the installed game's `USRDIR/tables`, or in `vxpinball/tables` on
a USB stick; the helper scripts go in `USRDIR/scripts`, and ROMs in
`USRDIR/roms` or the stick's `vxpinball/roms`. PinMAME is built in, without the
Pinball 2000 and Spike 1 machines, which the console could not run.

A table whose pictures are too large to unpack on the console (a white table,
as a lossless WebP picture of 7000 pixels makes) needs smaller copies, made on
a PC:

    cmake --build build --target shrink-pictures
    build/shrink-pictures tables/name.vpx

Copy the `name.pictures` folder beside the table. The table file is not changed.

## Tables with a ROM

Some tables run the program of the real machine under PinMAME. Put its ROM set,
zipped and named as PinMAME names it (`ij_l7.zip`, `galaxy.zip`), in `roms/`.
ROMs are copyrighted and not part of VXPinball. A set may need files of its parent
set too, in a zip of its own. Without the ROM the table is still playable, with
simple rules of our own; the score bar says which ROM is missing.

These behave like the machine: insert coins (`5`) and press start (`1`) once it
has finished its self-test, some ten seconds after the table opens. The first time
a machine is run it takes a few seconds longer to set up its memory. Its settings
and high scores are kept in `saves/pinmame/` (see below).

PinMAME has its own licence; parts of it do not allow selling.

## Backglass and table displays

A table's backglass is its `.directb2s` file, named like the table, beside it or
in a `backglass/` folder next to `tables/`. It is shown to the right of the
table where there is room, with its lamps, score reels and animations; `B` hides
it. Video
clips a table plays on its own display are looked for in the same two places,
under the names the script gives (such as `huntrx_lcd_clips/`).

Displays a script drives through FlexDMD or UltraDMD are drawn in place of the
score bar, in lettering of our own. Many tables have theirs switched off by default.

The menu's `DISPLAY: AT SIDE` moves the score or dot display above the backglass,
so the table gets the whole height; this suits wide screens. `TATE` turns the
picture for a monitor mounted on its side, `RIGHT` or `LEFT` according to which
way it was turned.

Music a table plays with `PlayMusic` is read from a `music` folder beside the table.

Hold `V` and press `Up`/`Down` to zoom in and out, or resize or maximise the
window. Zoomed in, the view follows the ball. The zoom is remembered. The game
starts in full screen; `Alt+Enter` switches to a window and back.

A machine's service menu is worked with `7` (cancel), `8` (down), `9` (up) and
`0` (enter), and `End` opens or shuts the coin door.

Keys: left/right `Shift` flippers, hold `Enter`/`Space`/`Down` and release to plunge,
`Z` `/` `Up` nudge, left/right `Ctrl` magna-save (some tables fire weapons with
it), `5` coin, `1` start, `R` restarts the table, `O` collision
outlines, `L` lighting on and off. `Esc` pauses, with a menu for restarting,
zoom, full screen, volume, lighting, the backglass, where the display goes, tate
mode, the table's own options, choosing another table and quitting. The table list
has an entry to quit.

The first run asks which button or key does each thing. Hold one for two
seconds to start; then keys, and the buttons, d-pads, sticks and triggers of
any controller, may be mixed. A stick or trigger counts only on a controller
that has had a button used. `MENU` passes over the optional ones. `Esc`, or
holding a button for two seconds, leaves things as they were, and `Delete`
restores the defaults. `SET UP CONTROLS` in the menus asks again. The defaults
below hold for whatever was not chosen.

Pictures are loaded at a size to suit the screen: smaller on one of up to 800
lines, which saves memory. A table that
would not fit in memory is loaded one size down again, with its sounds at
11 kHz; `VXPINBALL_TIGHT=1` or `0` forces that on or off. A log, `vxpinball.log` beside the settings, records
loading, memory and frame rate; the program leaves, rather than let a machine
without swap run out of memory.

On a gamepad: shoulders are the flippers, `A` or d-pad down the plunger, d-pad
left, right and up nudge, `X` coin, `Y` start, `Start` the menu, and `Select`
with d-pad up or down zooms. Triggers, or pressing the sticks in, are magna-save,
and the left stick works as the d-pad. A joystick SDL does not know gets buttons 1 to 8 as `A`, `B`,
`X`, `Y`, shoulders, `Select` and `Start`; `SDL_GAMECONTROLLERCONFIG` changes
that.

Settings are remembered in SDL's preference folder
(`~/.local/share/VXPinball/VXPinball/` on Linux), and in `saves/` there, one
file a table, what the table saves: its high scores and options. Tables without
a game of their own keep their five best scores. `--mute` turns sound off. Tests: `ctest --test-dir build`.

A table whose script has its own game (it handles the coin or start key) runs it,
and the bar at the top shows what it writes to its text boxes and score reels.
Any other table gets three balls and points for what the ball hits.

## Status

- [x] Load a table, draw playfield and object outlines
- [x] Ball, flippers, plunger, collisions 
- [x] Table scripts: events, timers, lights, kickers, drop targets, multiball
- [x] Score display and game flow
- [x] Sound: the table's own effects with their pitch changes, and music files.
      ROM tables without their ROM play only the sounds of their parts.
- [x] Visual Pinball helper scripts (core.vbs)
- [x] PinMAME: ROM tables, with their display and sound
- [x] Ramps and collidable 3D models
- [x] First graphics pass: table images, material colours, 3D models seen from above
- [x] Slightly tilted view: raised parts stand up and show their sides
- [x] Loading screen; pre-rendered ("baked") tables and GLF-framework scripts
- [x] Table menu, lamp lighting, script-controlled visibility and pictures
- [x] Blinking lamps; gates and spinners that swing; 3D parts the script moves.
      A table that animates without pause is redrawn less often.
- [x] Each table's flipper, bumper and plunger strength (in moderation)
- [x] Flashers (their light only), fading of lit 3D parts, model animations
- [x] Scripts can open gates, disable slingshots and throw the ball upwards
- [x] Underground runs: balls fall through holes, queue below the playfield, and
      are popped back up onto ramps
- [x] Moulded 3D ramps: the ball rolls on their floors, and cannot get under
      where they run low
- [x] Side spin from walls and flippers, and a ball seen to roll
- [x] Rolling friction; the table's surfaces (bounce, how it fades for hard
      hits, grip), including its physics materials
- [x] Flipper coil and rubber settings, as the table and its script set them
- [x] Sloped rims in the playfield's model, and model floors below it
- [x] B2S backglasses: artwork, lamps and score reels
- [x] FlexDMD: segment displays, and stages of boxes, text and video clips
- [x] Display beside the table, and tate mode
- [x] Surface scatter, UltraDMD, FlexDMD animations and effects
- [x] Backglass animations, started by the script, lamps or solenoids
- [x] Recalbox / Pi 3 (32-bit ARM) build
