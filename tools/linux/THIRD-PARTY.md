## Third party

- **VXPinball**: GPL-2.0-or-later with a PinMAME linking exception.
  Source: https://github.com/protoman/VisualPinball2D
- **PinMAME** (`libpinmame`): its own licence (`licenses/PinMAME.txt`); it may not be sold.
  Built without source changes from https://github.com/vpinball/pinmame/tree/9821572f6c1ece729ca10cd6b4c981e482e5cfbb
- **libwinevbs** (from Wine), linked into the program: LGPL-2.1-or-later (`licenses/LGPL-2.1.txt`).
  Source: https://github.com/vpinball/libwinevbs/tree/47d6341ecb9e6e78ee0a8bdfa22b253a111a4345
  changed by `cmake/sandbox-vbs.cmake` in the VXPinball source.

The AppImage also carries SDL2 and the libraries it needs, each under the terms
in its own folder of `usr/share/doc`. No tables, ROMs or Visual Pinball scripts
are included.
