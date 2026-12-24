"""De kleur per speler staat op meer plekken : overal dezelfde ? python tools/test_player_colors.py"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FOUND = {}


def find(name, path, pattern, one):
    text = (ROOT / path).read_text(encoding="utf-8")
    FOUND[name] = [one(m) for m in re.findall(one.pattern, re.search(pattern, text, re.S).group(1))]


def hexed(m):
    return int(m, 16)


hexed.pattern = r"0x([0-9a-fA-F]{6})"


def triple(m):
    return int(m[0], 16) << 16 | int(m[1], 16) << 8 | int(m[2], 16)


triple.pattern = r"\(0x(..), 0x(..), 0x(..), 255\)"
find("mod", "plugin/overlay/source/program/players.hpp", r"Colors\[4\] = \{(.*?)\};", hexed)
find("layout", "tools/build_coop_layout.py", r"PLAYER_COLORS = \{(.*?)\}\n", triple)
if (ROOT / "tools/launcher/PlayerColors.cs").exists():
    find("launcher", "tools/launcher/PlayerColors.cs", r"Rgb = \{(.*?)\};", hexed)
for name, colors in FOUND.items():
    print(name, [f"{c:06x}" for c in colors])
sys.exit(any(colors != FOUND["mod"] or len(colors) != 4 for colors in FOUND.values()))
