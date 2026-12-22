"""Hoe ver ligt een plek in Hyrule hooguit van het dichtstbijzijnde reispunt (heiligdom of toren) ?
Zoveel moet de verre teleport (warp.cpp, far_jump) na een reis zelf kunnen overbruggen. Rekent plat, zonder hoogte,
over de hele kaart van 10 x 8 km, dus ook over plekken waar niemand kan komen.

Gebruik : python tools/travel_gaps.py <travel-points.txt>
"""
import math
import sys


def main(path):
    points = []
    with open(path, encoding="ascii") as f:
        for line in f:
            parts = line.split()
            if len(parts) == 5:
                points.append((float(parts[0]), float(parts[2]), parts[4]))
    found = sorted((*min((math.hypot(x - px, z - pz), name) for px, pz, name in points), x, z)
                   for x in range(-5000, 5000, 25) for z in range(-4000, 4000, 25))
    print(f"{len(points)} reispunten")
    for limit in (250, 600, 1000, 1500, 2000):
        print(f"binnen {limit} m : {100 * sum(spot[0] <= limit for spot in found) / len(found):.1f} %")
    shown = []
    for meters, name, x, z in reversed(found):
        if all(math.hypot(x - sx, z - sz) > 700 for sx, sz in shown):
            shown.append((x, z))
            print(f"{meters:.0f} m : plek ({x}, {z}), dichtstbij {name}")
            if len(shown) == 15:
                break
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 2:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1]))
