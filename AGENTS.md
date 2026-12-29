# Notes for agents working on VXPinball

A free pinball player for Visual Pinball (`.vpx`) tables: C++, SDL2, CMake,
GPL-2.0-or-later with a PinMAME linking exception (`LICENSE.exception`; put its
SPDX line on new source files). The goal is Recalbox on a Raspberry Pi 3B+. `README.md` has
the build, the controls and what works.

## How to fix things

- **Make fixes generic.** A fault seen on one table is likely on others. Find
  the cause, fix it in the engine rather than special-casing a table or an item
  name, and then check every table in `tables/` for the same fault.
- **Do not change how a table plays or is designed** to show or free something.
  Draw under covers (or make a cover see-through), never move or remove parts.
- **Stuck balls:** fix the geometry or physics that traps them. The ball search
  is a last resort and hides traps, so test with it in view: count balls that
  needed it, not only those that never came back.
- **Test thoroughly:** put balls all round, under and on top of every part, moving
  in every direction, at several speeds, with the table's script running.

## Constraints

- Develop and test on Linux. The Pi is the last step.
- Do not copy or adapt Visual Pinball's source (GPLv3+). File format facts only.
- `tables/` and `tmp/` hold the user's own files: do not change them.
- Table scripts stay sandboxed: no access to files or programs.
