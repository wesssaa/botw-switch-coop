#!/usr/bin/env python3
"""Minigames op onze eigen banen : start, poorten, vlaggen, bord en spelleider, uitgerekend uit tools/tracks.json.

  build_courses.py              schrijft plugin/overlay/source/program/minigame_tracks.hpp
  build_courses.py --controle   fout als dat bestand niet meer bij tracks.json past

Een baan erbij of anders : hier een regel in COURSES, en draaien. Een plek is meters langs de middenlijn van het eerste deel, of
(deel, meters, zoveel hoger), of gewoon [x, y, z].
"""

import math
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import build_tracks  # noqa: E402

OUT = os.path.join(HERE, "..", "plugin", "overlay", "source", "program", "minigame_tracks.hpp")

# id : vaste naam, ook voor de beste tijden op de server. Wordt een baan echt anders, dan een nieuwe id : oude tijden tellen dan niet meer.
# poorten : de laatste is de finish. ruim : halve breedte die telt, van de poort en van de finish, ruimer dan wat je ziet (Climb : zover eromheen, op die hoogte). rust : poort -> zover eromheen mag hij landen.
# poort, finish : acteur, en zoveel hoger dan de plek. val : zover onder de laatste en de volgende poort is gevallen. naast : zover ernaast ook.
# bord, spelleider en slot (spelleider bij de finish) : (deel, meters, zij) ; zij : plus is links. Minstens 3 m van de vier startplekken.
ARCH, GOAL, FLAG = "FldObj_CheckPointGate", "FldObj_GoalGate", "FldObj_SecretBaseFlag_A_01"  # 25 m breed, 43 m breed, en 11,5 m hoog
COURSES = [
    # De poten van de poorten staan op de randen (4,3 m hoog) en op de voetjes ernaast, dan staat er niets in de weg ; de finish staat op het vlakke remvlak.
    {"id": "surfbaan3", "naam": "Surf", "baan": "surfbaan", "soort": "Slide", "start": 3,
     "poorten": [81, 127, 217, 271, 334, 430, 490, 541, 597, 672, 718, 796, 890, 942, 988, 1037, (1, 11, 0)],
     "ruim": (11, 23), "poort": (ARCH, 4.3), "finish": (GOAL, 0),
     "val": 12, "naast": 25, "stamina": 1000, "vlaggen": (FLAG, 24), "bord": (0, 6, -5.5), "spelleider": (0, 6, 5.5), "slot": (1, 19, 6)},
    # Een zweefdoek daalt 0,31 tot 0,37 m per meter (gemeten 26-12-2026) : zo steil liggen de poorten ook onder elkaar.
    # Poort 4 hangt boven het tussenplatform en de finish boven het eindplatform : daar mag hij staan.
    {"id": "zweefbaan2", "naam": "Glide", "baan": "zweefbaan", "soort": "Fly", "start": 5,
     "poorten": [[-2895.0, 422.1, -1545.0], [-2835.0, 399.0, -1515.0], [-2785.0, 375.8, -1470.0], (1, 13, 4), [-2675.0, 327.0, -1395.0],
                 [-2610.0, 304.5, -1400.0], [-2550.0, 281.4, -1430.0], [-2495.0, 257.0, -1475.0], (2, 17, 4)],
     "ruim": (19, 28), "rust": {4: 19, 9: 25}, "poort": (ARCH, -6), "finish": (GOAL, -4), "val": 18, "naast": 45, "stamina": 3000,
     "bord": (0, 8, -5.5), "spelleider": (0, 8, 5.5), "slot": (2, 25, 6)},
    # Een vlag midden op elke richel, en op de top. De hele richel (16 m breed) telt, niet alleen vlak bij de vlag.
    {"id": "klimbaan1", "naam": "Climb", "baan": "klimbaan", "soort": "Climb", "start": 3,
     "poorten": [(2, 2, 1.5), (4, 2, 1.5), (6, 2, 1.5), (8, 2, 1.5), (10, 8, 1)], "ruim": (9, 8), "poort": (FLAG, -1.5), "finish": (FLAG, -1),
     "val": 14, "naast": 20, "stamina": 1000, "bord": (0, 6, -5.5), "spelleider": (0, 6, 6), "slot": (10, 11, 5)},
    # Start : minigame_archery::Stand. Bord en spelleider staan achter de schutters.
    {"id": "boogbaan1", "naam": "Bow", "baan": "boogbaan", "soort": "Shoot", "start": 6.5, "poorten": [], "poort": ("", 0), "finish": ("", 0),
     "val": 0, "naast": 8, "stamina": 1000, "tijd": "minigame_archery::PlayMs", "bord": (0, 2, -4.5), "spelleider": (0, 2, 4.5), "slot": (0, 2, 4.5)},
]


class Track:
    def __init__(self, name, track):
        self.parts = build_tracks.parts(name, track)

    def height(self, part, side):
        for a, b, _, _ in build_tracks.section(part):  # van links naar rechts
            if b[0] <= side <= a[0]:
                return a[1] if a[0] == b[0] else a[1] + (b[1] - a[1]) * (a[0] - side) / (a[0] - b[0])
        raise SystemExit(f"{side} m naast het midden is er geen baan")

    def on(self, number, along, side=0.0):
        """Plek op de baan zelf, ook op de kanten."""
        part, line = self.parts[number]
        for a, b in zip(line, line[1:]):
            if a.along <= along <= b.along:
                t, up = (along - a.along) / (b.along - a.along), self.height(part, side)
                return tuple(p + (q - p) * t for p, q in zip(a.at(side, up), b.at(side, up)))
        raise SystemExit(f"{along} m ligt buiten deel {number} (dat is {line[-1].along:.0f} m)")

    def gate(self, where):
        if isinstance(where, list):
            return where
        number, along, up = where if isinstance(where, tuple) else (0, where, 0)
        x, y, z = self.on(number, along)
        return x, y + up, z

    def yaw(self, along):
        return min(self.parts[0][1], key=lambda r: abs(r.along - along)).yaw


def spot(p):
    return "{ " + ", ".join(f"{v:.1f}f" for v in p) + " }"


def rows(items, per):
    return "".join("        " + ", ".join(items[i:i + per]) + ",\n" for i in range(0, len(items), per))


def course(c, track):
    name, gates, posts, edge = c["naam"] + "Track", [], [], ""
    for i, where in enumerate(c["poorten"], 1):
        rest = c.get("rust", {}).get(i)
        gates.append(f"{{ {spot(track.gate(where))}, {c['ruim'][i == len(c['poorten'])]:.1f}f{f', false, {rest:.1f}f' if rest else ''} }}")
    out = f"\n    /* {c['id']} : {c['baan']} in tracks.json */\n"
    if gates:
        out += f"    constexpr Gate {name}Gates[] = {{\n" + rows(gates, 3) + "    };\n"
    if "vlaggen" in c:  # op de randen van de baan, tot de laatste poort die daar nog op staat
        flag, step = c["vlaggen"]
        part, along = track.parts[0][0], flags(c, track)
        side = (part["breedte"] - part.get("rand", 0.0)) / 2.0
        posts = [f"{{ {spot(track.on(0, m, s))} }}" for m in along for s in (side, -side)]
        out += f"    constexpr minigame_rules::Post {name}Posts[] = {{\n" + rows(posts, 3) + "    };\n"
        edge = f'"{flag}", {side:.1f}f, {step:.1f}f, {track.height(part, side):.1f}f, {name}Posts, {len(posts)}'
    signs = ", ".join(spot(track.on(*c[who])) for who in ("bord", "spelleider", "slot"))
    out += f'    constexpr minigame_rules::Own {name}Own = {{ "{c["baan"]}", {c["finish"][1]:.1f}f, {{ {signs} }} }};\n'
    out += f'    constexpr Course {name} =\n        {{ "{c["id"]}", Way::{c["soort"]}, {spot(track.on(0, c["start"]))}, {track.yaw(c["start"]):.4f}f, '
    out += f'{name + "Gates" if gates else "nullptr"}, {len(gates)}, {c["val"]:.1f}f, {c["naast"]:.1f}f, {c.get("tijd", 360000)},\n'
    out += f'          "{c["poort"][0]}", "{c["finish"][0]}", {c["poort"][1]:.1f}f, 12, {c["stamina"]:.1f}f, {{ {edge} }}, &{name}Own }};\n'
    return out.replace("{  }", "{}")


def flags(c, track):
    """Meters langs de baan van elke rij vlaggen. De mod telt langs de rechte lijnen tussen de poorten (minigame_track_rules::Posts), de baan
    zelf buigt door : elke rij komt op hetzelfde deel van het stuk tussen twee poorten."""
    marks = [c["start"]] + [w[1] + sum(line[-1].along for _, line in track.parts[:w[0]]) if isinstance(w, tuple) else w for w in c["poorten"]]
    spots = [track.on(0, c["start"])] + [track.gate(where) for where in c["poorten"]]
    legs = [math.dist(a[::2], b[::2]) for a, b in zip(spots, spots[1:])]
    out, step = [], c["vlaggen"][1]
    for row in range(int(sum(legs) / step + 0.5)):
        at, leg = (row + 0.5) * step, 0
        while leg + 1 < len(legs) and at > legs[leg]:
            at, leg = at - legs[leg], leg + 1
        out.append(marks[leg] + (marks[leg + 1] - marks[leg]) * at / legs[leg])
    return [m for m in out if m < track.parts[0][1][-1].along]


def header():
    tracks = build_tracks.tracks()
    return """#pragma once

#include "minigame_archery_rules.hpp"
#include "minigame_rules.hpp"

/*
 * Minigames op onze eigen banen. Gemaakt door tools/build_courses.py uit tools/tracks.json : daar wijzigen, niet hier.
 */
namespace coop::minigame_courses {

    using minigame_rules::Course;
    using minigame_rules::Gate;
    using minigame_rules::Way;
""" + "".join(course(c, Track(c["baan"], tracks[c["baan"]])) for c in COURSES) + "\n}\n"


if __name__ == "__main__":
    if sys.argv[1:] == ["--controle"]:
        with open(OUT, encoding="utf-8") as f:
            if f.read() != header():
                sys.exit("minigame_tracks.hpp past niet bij tracks.json : draai build_courses.py")
        print("minigame_tracks.hpp klopt met tracks.json")
    elif len(sys.argv) == 1:
        text = header()
        with open(OUT, "w", encoding="utf-8", newline="\r\n") as f:
            f.write(text)
    else:
        sys.exit(__doc__)
