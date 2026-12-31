---
title: VXPinball
subtitle: User manual, version 0.1.0
---

VXPinball is a small, free 2D pinball player for Visual Pinball (`.vpx`) tables, made for the Raspberry Pi 3 running Recalbox. It also runs on Linux and Windows PCs.

This is an early release. It has been tried on a Raspberry Pi 3 Model B with Recalbox 10.1.2 (32-bit), with a handful of tables. Not every table feature works, and some tables may not run at all.

VXPinball is an independent project, not affiliated with or endorsed by the Visual Pinball team. **No tables or ROMs are included.**

# What you need for Recalbox

- A Raspberry Pi 3 (3B or 3B+) with a 32-bit Recalbox 10. Other boards and systems are untested.
- About 660 MB free on the Recalbox system partition (`/overlay`), mostly for a swap file.
- A computer with Linux or macOS on the same network, with `ssh`, and `git` for the helper scripts. Windows is untested.
- Your own `.vpx` tables. Use only tables you are allowed to use.
- A joystick, gamepad or keyboard.

# Installing on a Linux PC

For 64-bit Intel or AMD computers with Debian 12, Ubuntu 24.04, Linux Mint 22 or anything newer. Get the files from the [releases page](https://github.com/protoman/VisualPinball2D/releases).

**Debian, Ubuntu, Mint and the like**, with the `.deb`:

    sudo apt install ./vxpinball_0.1.0_amd64.deb

Then start **VXPinball** from your applications menu, or type `vxpinball`.

**Other distributions**, with the AppImage, which needs no installing:

    chmod +x VXPinball-0.1.0-x86_64.AppImage
    ./VXPinball-0.1.0-x86_64.AppImage

If it says FUSE is missing, add `--appimage-extract-and-run`.

VXPinball keeps its files in a `VXPinball` folder in your home folder, made on the first start. Put tables in `VXPinball/tables`, ROMs in `VXPinball/roms` and backglasses in `VXPinball/backglass`. Then fetch the helper scripts that many tables need (this needs `git`):

    vxpinball --get-scripts

With the AppImage, use its file name instead of `vxpinball`. Settings, the log and high scores are in `~/.local/share/VXPinball/VXPinball/`. To remove the package, run `sudo apt remove vxpinball`.

The sections on controls, playing and tables with a ROM apply to Linux too. The rest of this manual about folders, speed, memory and files is for Recalbox.

# Installing on Windows

For 64-bit Windows 10 or later. The Windows version is new: it has only been tried under Wine on Linux, not on a real Windows computer.

1. Unzip `VXPinball-0.1.0-windows-x64.zip` into a folder you can write to, such as your Documents. Not into *Program Files*.
2. Put your `.vpx` tables in the `tables` folder, ROMs in `roms` and backglasses in `backglass`.
3. Run `get-scripts.bat` once, with an internet connection, to fetch the helper scripts that many tables need.
4. Run `vxpinball.exe`. Windows may warn that the publisher is unknown, as the program is not signed: choose **More info**, then **Run anyway**, if you trust the download.

Settings, the log and high scores are in `%APPDATA%\VXPinball\VXPinball\`. To remove VXPinball, delete the folder.

The sections on controls, playing and tables with a ROM apply to Windows too.

# Installing on Recalbox

1. Download `vxpinball-0.1.0-recalbox-rpi3-armhf.tar.gz` from the [releases page](https://github.com/protoman/VisualPinball2D/releases) and unpack it:

       tar xzf vxpinball-0.1.0-recalbox-rpi3-armhf.tar.gz
       cd vxpinball-0.1.0

2. Fetch Visual Pinball's helper scripts. Many tables need them. They have their own authors' terms, so they are not in the download.

       tools/get-scripts.sh

3. Turn the Pi on, wait for the Recalbox menu, then install. Replace the file name with your own table, or give several.

       tools/install-pi.sh recalbox.local "MyTable.vpx"

   If `recalbox.local` is not found, use the Pi's IP address. Recalbox's default SSH password is `recalboxroot`. The installer connects several times and would ask for it each time. To type it only once:

       export PI_SSH="ssh -o ControlMaster=auto \
           -o ControlPath=/tmp/vx-%r@%h \
           -o ControlPersist=120 root@recalbox.local"
       tools/install-pi.sh recalbox.local "MyTable.vpx"

4. Restart EmulationStation, or the Pi. **VXPinball** appears under **Ports**.

To update VXPinball later, unpack the new download and run the installer again.

# Adding tables and other files

Recalbox shares its files over the network. Copy files into the `vxpinball` folder of the share. You do not need to reinstall.

| Folder | What goes there |
|:--|:----------|
| `vxpinball/tables` | `.vpx` tables. A `music` folder and any video clip folders a table uses go here too. |
| `vxpinball/roms` | ROM sets for tables that run a real machine's program. |
| `vxpinball/backglass` | `.directb2s` backglass files, named like their table. |
| `vxpinball/scripts` | Visual Pinball's helper scripts. |

## Tables with a ROM

Some tables run the program of the real machine under PinMAME. Put the ROM set in `vxpinball/roms`, zipped and named as PinMAME names it (for example `galaxy.zip`). Some sets also need their parent set, in its own zip. ROMs are copyrighted and you must supply your own.

Without the ROM the table can still be played, with basic rules made for VXPinball: three balls and points for what the ball hits. The score bar then says which file is missing, such as `NO ROM: galaxy.zip`. `ROM INCOMPLETE` means the set lacks some files, usually those of its parent set.

With the ROM the table behaves like the machine: wait about ten seconds for its self-test, insert a coin, then press start. The first run takes a little longer. Settings and high scores are saved.

# First run: setting up your controls

The first time, VXPinball asks which button or key does each thing.

![](setup.png){width=62%}

1. **Hold** any button or key for two seconds to start.
2. Press what you want for each action as it is named. You may mix the keyboard, buttons, d-pads, sticks and triggers of different controllers.
3. For an optional action, press your **Menu / Pause** button to skip it.

Holding a button for two seconds, or pressing `Esc`, leaves things as they were. `Delete` restores the defaults. To change them later, choose **SET UP CONTROLS** in the pause menu.

A stick or trigger is accepted only on a controller where you have already used a button.

| Needed | Optional |
|:--|:--|
| Left and right flipper | Left and right magna save |
| Plunger / select | Nudge left, right and up |
| Menu / pause | Hold to zoom |
| Start game | |
| Insert coin | |

# Playing

Choose a table from the list. Loading can take a while, especially for large tables.

## Default controls

| Action | Keyboard | Gamepad |
|:--|:--|:--|
| Flippers | Left / right `Shift` | Shoulder buttons |
| Plunger (hold, then release) | `Enter`, `Space` or `Down` | `A` or d-pad down |
| Nudge left, right, up | `Z`, `/`, `Up` | D-pad left, right, up |
| Magna save | Left / right `Ctrl` | Triggers or stick buttons |
| Insert coin | `5` | `X` |
| Start game | `1` | `Y` |
| Pause menu | `Esc` | `Start` |
| Zoom | Hold `V`, press `Up` / `Down` | Hold `Select`, d-pad up / down |

The controls you chose on the first run replace these.

Other keys: `R` restarts the table, `B` hides the backglass, `L` switches lighting, `O` shows collision outlines, `Alt+Enter` switches between window and full screen. A machine's service menu uses `7` (cancel), `8` (down), `9` (up), `0` (enter), and `End` for the coin door.

A table with its own rules runs them. Any other table gives you three balls and points for what the ball hits.

## Pause menu

| Entry | What it does |
|:--|:----------|
| Resume | Back to the game. |
| Restart table | Starts the table again. |
| Zoom | Zoomed in, the view follows the ball. |
| Full screen | On or off. |
| Sound, Music | Volume from 0 to 10. |
| Lighting | Lamp and flasher light. Turning it off can help speed. |
| Backglass | Shows or hides it, if the table has one. |
| Display | Score display on top, or at the side on wide screens. |
| Tate | For a monitor mounted on its side. |
| Table options | The table's own settings, if it has any. |
| Set up controls | Choose your buttons again. |
| Choose another table | Back to the list. |
| Quit game | Back to Recalbox. |

# Speed and memory

The Pi 3 has little memory and a modest graphics chip.

- Expect about 30 frames a second on the Pi 3. It depends on the table.
- A table that would not fit in memory is loaded with smaller pictures and lower sound quality (11 kHz). This is automatic.
- While VXPinball runs, it uses a 640 MB swap file on the card, and turns it off on exit.
- If memory runs very low, VXPinball closes the table instead of freezing the Pi. It starts again, says why, and waits for a button or key.

For more speed, turn off **Lighting** or zoom out.

# If something goes wrong

| Problem | What to try |
|:---|:----------|
| No VXPinball under Ports | Restart the Pi. After a Recalbox update, run the installer again. |
| A table does not start properly | Check that the helper scripts are in `vxpinball/scripts`. |
| No ball, or no rules, on a ROM table | Check the ROM set's name in `vxpinball/roms`, including its parent set. |
| No sound | Check Recalbox's volume, and Sound in the pause menu. Restart the Pi. |
| Wrong buttons | Choose **SET UP CONTROLS**, or delete `controls.txt` (below). |
| `NOT ENOUGH MEMORY` | The table is too big for the computer. Press a button to go back to the list. |

## Files to know

All are under `saves` in the share:

- `saves/VXPinball/VXPinball/vxpinball.log`: what happened (loading, memory, frame rate). Please attach it to bug reports.
- `saves/vxpinball-errors.txt`: error messages.
- `saves/VXPinball/VXPinball/controls.txt`: your buttons.
- `saves/VXPinball/VXPinball/settings.txt`: your settings.
- `saves/VXPinball/VXPinball/saves/`: high scores and table options.

Report problems at <https://github.com/protoman/VisualPinball2D/issues>.

# Removing VXPinball

Over SSH, delete `/overlay/vxpinball`, `/recalbox/share/vxpinball` (this includes your tables) and `/recalbox/share/roms/ports/VXPinball`. Remove the line marked `# VXPinball` from `/recalbox/share/system/custom.sh`, and the `vxpinball` entry from `/recalbox/share/system/.emulationstation/systemlist.xml` (delete that file if it has no other entry). Restart the Pi.

The installer changes no Recalbox system file. At each start it adds VXPinball to a copy of Recalbox's launcher held in memory.

# Licence

VXPinball is free software under the GNU GPL version 2 or later, with an exception that allows linking with PinMAME. It comes with no warranty. The source is at <https://github.com/protoman/VisualPinball2D>.

The download includes PinMAME (`libpinmame`), which may not be sold, and libwinevbs, under the GNU LGPL. See `THIRD-PARTY.md` in the download.
