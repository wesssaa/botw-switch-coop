"""Meetsprongen voor de verre teleport (warp.cpp, far_jump) in een testbouw met -DCOOP_REMOTE_PAD.

Kiest per afstand twee heiligdommen die ongeveer zo ver uit elkaar liggen, reist met het spel naar allebei (dan is
de plek waar Link staat zeker vaste grond) en springt daarna heen en weer. Een sprong is goed als Link aan het eind
binnen 5 m van het doel staat, niet meer dan 3 m lager, met evenveel leven.
De schakelaar far_jump is hier niet nodig. Alleen met een testpartij, nooit met een echte save.

Gebruik : python tools/farjump.py <travel-points.txt> [speler] [aantal] [afstand ...]
          standaard speler 1, 5 sprongen per afstand, 250 435 600 1000 m
Het bestand travel-points.txt staat in de romfs-map van de mod (botw-coop/travel-points.txt).
In het spellogboek hoort per sprong : « verre sprong (meetsprong) », « het spel laadt de grond », « losgelaten na »
en « geland ».
"""
import math
import os
import sys
import tempfile
import time

from pilot import Pilot, dist

GOTO = 1 << 50        # reis van het spel naar het reispunt bij (x, z)
HEIGHT = 1 << 49      # onthoud y
FAR = 3 << 48         # verre sprong naar (x, onthouden y, z)


def shrines(path):
    points = []
    with open(path, encoding="ascii") as f:
        for line in f:
            parts = line.split()
            if len(parts) == 5 and parts[4].startswith("StartPos_CDungeon"):
                points.append((tuple(float(v) for v in parts[:3]), parts[4]))
    return points


def pick_pair(points, wanted):
    """Het paar heiligdommen waarvan de afstand het dichtst bij `wanted` ligt."""
    pairs = ((abs(dist(a[0], b[0]) - wanted), a, b) for i, a in enumerate(points) for b in points[i + 1:])
    return min(pairs, key=lambda pair: pair[0])[1:]


def travel(p, point):
    """Reis naar het heiligdom ; geeft de plek waar Link stilstaat, of None."""
    (x, _, z), name = point
    p.log(f"reis naar {name}")
    p.pad(buttons=GOTO, lx=round(x), ly=round(z), ms=300)
    time.sleep(10)  # het laden begint pas na een paar tellen
    deadline = time.time() + 120
    while time.time() < deadline and p.alive:
        time.sleep(1)
        at = p.where()
        if at is not None and time.time() - p.pos_time < 1 and math.hypot(at[0] - x, at[2] - z) < 60:
            p.wait_still(6, 60)
            return p.where()
    p.log(f"MISLUKT : niet aangekomen bij {name}, nu {p.fmt()}")
    return None


def jump(p, target):
    """Een sprong naar `target` ; True als Link daar blijft staan met evenveel leven."""
    start, life = p.where(), dict(p.hp)
    p.pad(buttons=HEIGHT, lx=math.ceil(target[1] + 0.2), ms=1000)
    time.sleep(1.2)
    p.pad(buttons=FAR, lx=round(target[0]), ly=round(target[2]), ms=1000)
    # Vasthouden (hooguit 25 s) en bewaken (8 s), in het ergste geval drie keer.
    for wait in (35, 70):
        time.sleep(wait)
        at = p.where()
        ok = (at is not None and time.time() - p.pos_time < 5 and math.hypot(at[0] - target[0], at[2] - target[2]) < 5
              and at[1] > target[1] - 3 and p.hp == life)
        if ok:
            break
    p.log(f"{'GOED' if ok else 'FOUT'} : {dist(start, target):.0f} m, doel {p.fmt(target)}, nu {p.fmt()}, leven {life} -> {p.hp}")
    return ok


def main():
    if len(sys.argv) < 2:
        print(__doc__)
        return 2
    points = shrines(sys.argv[1])
    player = int(sys.argv[2]) if len(sys.argv) > 2 else 1
    count = int(sys.argv[3]) if len(sys.argv) > 3 else 5
    wanted = [float(v) for v in sys.argv[4:]] or [250.0, 435.0, 600.0, 1000.0]
    p = Pilot("127.0.0.1", 47800, os.path.join(tempfile.gettempdir(), "farjump.log"))
    p.target = player
    time.sleep(2)
    if p.where() is None:
        p.log("MISLUKT : geen positie, staat het spel in de wereld ?")
        return 1
    results = []
    for meters in wanted:
        a, b = pick_pair(points, meters)
        spots = [travel(p, a), travel(p, b)]
        if None in spots:
            results.append(f"{meters:.0f} m : niet gemeten")
            continue
        # Steeds naar de plek waar hij niet is ; na een mislukte sprong staat hij weer op de oude.
        good = sum(jump(p, max(spots, key=lambda spot: dist(spot, p.where()))) for _ in range(count))
        results.append(f"{meters:.0f} m (echt {dist(*spots):.0f} m) : {good} van {count} goed")
    for line in results:
        p.log(line)
    return 0


if __name__ == "__main__":
    sys.exit(main())
