# SPDX-License-Identifier: GPL-2.0-or-later WITH AdditionRef-PinMAME-linking-exception
# Adds the "vxpinball" emulator to a copy of Recalbox's configgen.
import sys

copy = sys.argv[1]

anchor = "def getGenerator(emulator):\n"
path = copy + "/emulatorlauncher.py"
text = open(path).read()
if text.count(anchor) != 1:
    sys.exit("vxpinball: this Recalbox's launcher is not as expected")
with open(path, "w") as f:
    f.write(text.replace(anchor, anchor + '''    if emulator == "vxpinball":
        from configgen.generators.vxpinballGenerator import VxpinballGenerator
        return VxpinballGenerator()
'''))

with open(copy + "/recalboxFiles.py", "a") as f:
    f.write("\nrecalboxBins['vxpinball'] = '/overlay/vxpinball/vxpinball'\n")

with open(copy + "/generators/vxpinballGenerator.py", "w") as f:
    f.write('''from configgen.Command import Command
from configgen.generators.Generator import Generator


class VxpinballGenerator(Generator):
    def generate(self, system, playersControllers, recalboxOptions, args):
        return Command(videomode=system.VideoMode,
                       array=["/bin/sh", "/recalbox/share/vxpinball/vxpinball.sh"])
''')
