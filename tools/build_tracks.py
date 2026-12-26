#!/usr/bin/env python3
"""Eigen banen voor de minigames : model en botsing uit een beschrijving (tracks.json).

  build_tracks.py <romfs 1.9.0> <uitvoermap van build_puppet.py>
  build_tracks.py --lijst           start, richting en middenlijn van elke baan, voor minigame_courses.hpp

Er zit niets van het spel in de mod : dit draait bij de speler, met de bestanden uit zijn eigen spel. Een baan is in stukken van
hooguit PIECE_M geknipt (een baan mag uit losse delen bestaan) ; elk stuk is een acteur CoopTrack_<baan>_<nn> met
- een model : een bfres van het spel (LOOKS) met andere punten en driehoeken. Materiaal en plaatjes blijven die van het spel ;
- een botsing : bphysics met de planken als losse vormen (polytope), zoals Actor/Physics/BossBattleRoom van het spel. Geen Havok-bestand nodig.
De acteurs staan niet op de kaart : alleen de mod zet ze neer (minigame_ramp.cpp), met botw-coop/tracks.bin als lijst.
"""

import json
import math
import os
import re
import struct
import sys
import zlib

import oead
import rstb
import rstb.util

HERE = os.path.dirname(os.path.abspath(__file__))
PREFIX = "CoopTrack_"
BASE_ACTOR = "DgnObj_Hrl_Box1x1x4Center_02_Col"  # acteur van het spel met alleen een vaste botsing uit getallen
LIFE = "Landmark01km"  # tot 1 km te zien ; het spel gebruikt dit bestand voor FldObj_CheckPointGate, hier zelf geschreven
MAGIC = b"CTK1"
ID_LEN, NAME_LEN = 16, 40  # minigame_ramp_rules.hpp
MAX_TRACKS, MAX_PIECES, MAX_POINTS = 8, 48, 64

PIECE_M, PIECE_STEPS = 56.0, 15  # een stuk is hooguit zo lang, en zoveel planken : minder acteurs laden sneller
STEP_M = 3.0     # lengte van een plank
BEND_DEG = 3.0   # in een bocht zonder veel helling mag hij langer, tot deze draai
LONG_M = 6.0     # en in een recht stuk zonder knik : minder driehoeken en naden
FLAT_M = 4.0     # breedte van een plank in een vlakke baan
ARC_DEG = 9.5    # knik tussen twee planken in de kanten, hooguit
SKIN_M = 0.04    # Havok legt zelf 5 cm schil om een vorm : zoveel dieper ligt de botsing
RIB_M, RIB_EVERY = 0.35, 4  # balken onder de baan
KOM_DEG = 15.0   # stap van de ronde achterwand
WALL_M = 3.0     # dikte van een onzichtbare muur : ook met 30 m/s en 10 beelden per seconde niet in een beeld erdoorheen
WALL_IN_M = 0.15  # zoveel binnen de rand van de baan : dan past er ook in een bocht niets tussen
WALL_STEP_M, WALL_TURN_DEG, WALL_BEND_DEG = 9.0, 8.0, 12.0  # een plaat : hooguit zo lang, zoveel draai en zoveel helling
# Onzichtbare muren zoals AirWallCreature van het spel : alleen Link, personages en dieren botsen ertegen. De lijst noemt wat er doorheen
# gaat (camera, pijlen, bommen ...). Het materiaal AirWall heeft in de tabel van het spel geen wrijving.
WALL_PASSES = "HitAll,Grudge,MovingTrolley,LineOfSight,Camera,AttackHitEnemy,Arrow,Bomb,Magnet,CameraBody,IK,AttackHitPlayer"
MATERIALS = ("Snow", "Sand", "Ice", "Grass", "Soil", "Wood", "Stone", "Metal", "Glass")

# uiterlijk -> modelbestand, model, acteur waar de modellijst uit komt, meters per plaatje (dwars, langs), vertexkleur (licht, alpha)
LOOKS = {
    "hout": ("FldObj_StableHostelWoodDeck_A", "FldObj_StableHostelWoodDeck_A_01", "FldObj_StableHostelWoodDeck_A_01", (8.0, 5.3), (255, 255)),
    "steen": ("FldObj_DLC_WaterShrineGround_A", "FldObj_DLC_WaterShrineGround_A_01", "FldObj_DLC_WaterShrineGround_A_01", (31.0, 31.0), (255, 128)),
}


# ---- Vorm ----

def add(a, b, k=1.0):
    return tuple(x + k * y for x, y in zip(a, b))


def sub(a, b):
    return tuple(x - y for x, y in zip(a, b))


def dot(a, b):
    return sum(x * y for x, y in zip(a, b))


def cross(a, b):
    return (a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0])


def norm(a):
    n = math.sqrt(dot(a, a))
    return tuple(x / n for x in a)


class Ring:
    """Plek op de middenlijn. left : links, up : van de baan af, along : meters vanaf het begin."""

    def __init__(self, pos, yaw, pitch, along):
        self.pos, self.yaw, self.pitch, self.along = pos, yaw, pitch, along
        self.ahead = (math.sin(yaw) * math.cos(pitch), math.sin(pitch), math.cos(yaw) * math.cos(pitch))
        self.left = (math.cos(yaw), 0.0, -math.sin(yaw))
        self.up = cross(self.ahead, self.left)

    def turn(self, side, height):
        return add(tuple(side * x for x in self.left), self.up, height)

    def at(self, side, height):
        return add(self.pos, self.turn(side, height))


def rings(track):
    """De middenlijn in stappen van hooguit STEP_M. De helling loopt binnen een stuk gelijkmatig naar zijn eindwaarde."""
    pos, yaw = tuple(map(float, track["start"])), math.radians(track["kijk"])
    if track["vorm"] == "kom":  # draait achter de start langs, van links naar rechts
        n = round(180.0 / KOM_DEG)
        return [Ring(pos, yaw + math.pi * i / n, 0.0, math.pi * i / n * track["breedte"] / 3.0) for i in range(n + 1)]
    pitch = math.radians(track.get("beginhelling", 0.0))
    along = 0.0
    out = [Ring(pos, yaw, pitch, along)]
    fine = 8  # tussenstapjes, dan klopt de lengte ook in een bocht
    for part in track["lijn"]:
        length, bend = float(part["lengte"]), -math.radians(part.get("bocht", 0.0))
        from_yaw, from_pitch = yaw, pitch
        rise = (math.radians(part["helling"]) if "helling" in part else pitch) - pitch
        n = max(1, math.ceil(length / part.get("stap", STEP_M) - 1e-6))
        if "stap" not in part and abs(rise) <= length / LONG_M * math.radians(1.0):
            n = max(1, math.ceil(length / LONG_M - 1e-6), min(n, math.ceil(abs(math.degrees(bend)) / BEND_DEG - 1e-6)))
        for i in range(n):
            for k in range(fine):
                t = (i + (k + 0.5) / fine) / n
                y, p = from_yaw + bend * t, from_pitch + rise * t
                pos = add(pos, (math.sin(y) * math.cos(p), math.sin(p), math.cos(y) * math.cos(p)), length / n / fine)
            t = (i + 1) / n
            along += length / n
            yaw, pitch = from_yaw + bend * t, from_pitch + rise * t
            out.append(Ring(pos, yaw, pitch, along))
    return out


def section(track):
    """De doorsnede van links naar rechts : per plank (links, rechts, normaal links, normaal rechts), elk als (zij, hoogte)."""
    half, edge = track["breedte"] / 2.0, float(track.get("rand", 0.0))
    flat = (0.0, 1.0)
    if track["vorm"] == "vlak":
        n = math.ceil(2.0 * half / FLAT_M)  # smal genoeg om ook schuin in een bocht vlak te blijven
        edges = [(half - 2.0 * half * i / n, 0.0) for i in range(n + 1)]
        return [(a, b, flat, flat) for a, b in zip(edges, edges[1:])]
    floor, height = track["bodem"] / 2.0, float(track["hoogte"])
    wide = half - edge - floor
    angle = 2.0 * math.atan2(height, wide)  # boog die vlak begint en precies op deze breedte en hoogte uitkomt
    radius = wide / math.sin(angle)
    n = math.ceil(math.degrees(angle) / ARC_DEG)
    turns = [angle * i / n for i in range(n + 1)]
    arc = [((floor + radius * math.sin(a), radius * (1.0 - math.cos(a))), (-math.sin(a), math.cos(a))) for a in turns]
    left = [((half, height), (half - edge, height), flat, flat)] if edge > 0.0 else []
    for i in range(n, 0, -1):
        left.append((arc[i][0], arc[i - 1][0], arc[i][1], arc[i - 1][1]))

    if track["vorm"] == "kom":  # alleen de linkerhelft : hij draait om het midden
        return left + [((floor, 0.0), (0.0, 0.0), flat, flat)]

    def mirror(p):
        return (-p[0], p[1])

    right = [(mirror(b), mirror(a), mirror(nb), mirror(na)) for a, b, na, nb in reversed(left)]
    return left + [((floor, 0.0), (-floor, 0.0), flat, flat)] + right


def check(name, track):
    if len(name) >= ID_LEN or not re.fullmatch(r"[a-z0-9]+", name):
        raise SystemExit(f"{name} : naam van kleine letters en cijfers, korter dan {ID_LEN}")
    if track["vorm"] not in ("halfpipe", "vlak", "kom") or track["uiterlijk"] not in LOOKS or track["materiaal"] not in MATERIALS:
        raise SystemExit(f"{name} : onbekende vorm, uiterlijk of materiaal")
    if track["vorm"] != "vlak":
        wide = track["breedte"] / 2.0 - track.get("rand", 0.0) - track["bodem"] / 2.0
        if wide <= 0.5 or not 0.2 < track["hoogte"] < wide:
            raise SystemExit(f"{name} : kanten passen niet (lager dan {wide:.1f} m bij deze breedte)")
    for part in track["lijn"]:
        bend = abs(math.radians(part.get("bocht", 0.0)))
        if part["lengte"] < STEP_M or (bend > 0.0 and part["lengte"] / bend < track["breedte"] / 2.0 + 4.0):
            raise SystemExit(f"{name} : bocht te scherp of stuk te kort ({part})")


def ring_at(line, along):
    for a, b in zip(line, line[1:]):
        if along <= b.along:
            t = (along - a.along) / (b.along - a.along)
            return Ring(add(a.pos, sub(b.pos, a.pos), t), a.yaw + (b.yaw - a.yaw) * t, a.pitch + (b.pitch - a.pitch) * t, along)
    return line[-1]


def parts(name, track):
    """De delen van een baan met hun ringen : [(deel, ringen)]. Een deel zonder eigen start gaat verder waar het vorige ophoudt."""
    common = {k: v for k, v in track.items() if k not in ("delen", "lijn")}
    out, end = [], None
    for own in track.get("delen", [{"lijn": track.get("lijn", [])}]):
        part = {"lijn": [], **common, **own}
        if "plek" in own:  # [deel, meters, zij, hoogte], gedraaid ten opzichte van dat deel
            number, along, side, up = own["plek"]
            ring = ring_at(out[number][1], along)
            part.update(start=add(ring.at(side, 0.0), (0.0, 1.0, 0.0), up), kijk=math.degrees(ring.yaw) + own.get("draai", 0.0), los=True)
            part.setdefault("beginhelling", 0.0)
        elif end is not None and "start" not in own:
            part["start"] = end.pos
            part["kijk"] = own.get("kijk", math.degrees(end.yaw))
            part["beginhelling"] = own.get("beginhelling", math.degrees(end.pitch))
        check(name, part)
        line = rings(part)
        out.append((part, line))
        if not part.get("los"):
            end = line[-1]
    far = math.dist(track["start"], track["grond"])
    if far > 200.0:
        raise SystemExit(f"{name} : de grond ligt {far:.0f} m van de start, hooguit 200")
    return out


def pieces_of(found):
    """De acteurs van een baan : elk een lijst van (deel, ringen, voorkant dicht, achterkant dicht). Een deel met "bij" zit in de acteur van
    het deel ervoor, met een nummer in de eerste acteur van dat deel, en met "plek" in de acteur waar zijn plek op ligt."""
    out, first = [], []
    for part, line in found:
        cut = split(line)
        rows = [(part, piece, i == 0, i == len(cut) - 1) for i, piece in enumerate(cut)]
        near = part.get("bij", False)
        if near == "plek":
            number, along = part["plek"][:2]
            home = next(i for i, rows_ in enumerate(out) for p, q, _, _ in rows_ if p is found[number][0] and along <= q[-1].along)
            first.append(home)
            out[home] += rows
            continue
        first.append(len(out) - 1 if near is True else first[near] if near is not False else len(out))
        if near is not False:
            out[first[-1]] += rows
        else:
            out += [[row] for row in rows]
    return out


class Vertex:
    """Hoek van de omheining. x z : binnenkant, out : buitenkant, low high : onder- en bovenkant van de muur."""

    def __init__(self, spot, low, high, owner):
        self.x, self.z, self.low, self.high, self.owner = spot[0], spot[2], low, high, owner
        self.out = None


def fence(track, pieces):
    """De onzichtbare muren : een gesloten lus om de baan met een dak erop. Geeft per acteur zijn platen (8 hoeken, in de wereld), de lus
    en de muren en daken apart (voor de test). Een lange zweefbaan krijgt acteurs met alleen muren : die nummers liggen na die van de baan."""
    want = track.get("omheining")
    if not want:
        return {}, [], [], []
    main = [(i, part, line) for i, rows in enumerate(pieces) for part, line, _, _ in rows if not part.get("los")]
    left, right, back = [], [], []

    def station(centre, side, half, y, owner):
        for row, way in ((left, 1.0), (right, -1.0)):
            spot = add(centre, side, way * half)
            if not row or math.hypot(spot[0] - row[-1].x, spot[2] - row[-1].z) > 0.01:
                row.append(Vertex(spot, y - want.get("onder", 1.0), y + want["hoog"], owner))

    def flat_way(yaw):
        return (math.sin(yaw), 0.0, math.cos(yaw)), (math.cos(yaw), 0.0, -math.sin(yaw))

    if "gang" in want:  # losse gang door de lucht, langs punten
        spots = [tuple(map(float, p)) for p in want["gang"]]
        ways = [norm((b[0] - a[0], 0.0, b[2] - a[2])) for a, b in zip(spots, spots[1:])]
        for i, spot in enumerate(spots):
            a, b = ways[max(0, i - 1)], ways[min(i, len(ways) - 1)]
            ahead = norm(add(a, b))
            side = (ahead[2], 0.0, -ahead[0])
            station(spot, side, want["breedte"] / 2.0 / dot(ahead, a), spot[1], len(pieces) + max(0, i - 1) // 2)
    elif want.get("recht"):  # een doos om alles heen
        low, high = min(r.pos[1] for _, _, line in main for r in line), max(r.pos[1] for _, _, line in main for r in line)
        first, last = main[0][2][0], main[-1][2][-1]
        ahead, side = flat_way(first.yaw)
        for ring, more in ((first, -want.get("voor", 0.0)), (last, want.get("na", 0.0))):
            station(add(ring.pos, ahead, more), side, track["breedte"] / 2.0 - WALL_IN_M, low, 0)
        for v in left + right:
            v.high = high + want["hoog"]
    else:  # langs de randen van de baan
        for owner, part, line in main:
            half, last = part["breedte"] / 2.0 - WALL_IN_M, line[0]
            station(last.pos, last.left, half, last.pos[1], owner)
            for r, after in zip(line[1:], line[2:] + [None]):
                if after is None or after.along - last.along > WALL_STEP_M or abs(after.yaw - last.yaw) > math.radians(WALL_TURN_DEG) \
                        or abs(after.pitch - last.pitch) > math.radians(WALL_BEND_DEG):
                    station(r.pos, r.left, half, r.pos[1], owner)
                    last = r
        for part, line in ((p, q) for rows in pieces for p, q, _, _ in rows if p["vorm"] == "kom"):
            for r in line[-3:0:-2]:  # van rechts achterlangs terug naar links
                back.append(Vertex(add(r.pos, r.left, part["breedte"] / 2.0 - WALL_IN_M), left[0].low, left[0].high, 0))

    loop = left + right[::-1] + back
    n = len(loop)
    walls, roofs = [], []
    for i, v in enumerate(loop):  # buitenhoek : op de deellijn, zo sluiten twee platen precies aan
        u, w = loop[i - 1], loop[(i + 1) % n]
        a, b = norm((v.x - u.x, 0.0, v.z - u.z)), norm((w.x - v.x, 0.0, w.z - v.z))
        a, b = (a[2], -a[0]), (b[2], -b[0])  # de lus loopt linksom vooruit : buiten is links
        k = WALL_M / (1.0 + a[0] * b[0] + a[1] * b[1])
        v.out = (v.x + (a[0] + b[0]) * k, v.z + (a[1] + b[1]) * k)
    for i, v in enumerate(loop):
        w = loop[(i + 1) % n]
        owner = max(v.owner, w.owner) if i < len(left) + len(right) - 1 else 0 if back else loop[0].owner
        walls.append((owner, [(x, y, z) for q in (v, w) for x, z in ((q.x, q.z), q.out) for y in (q.low, q.high + WALL_M / 2.0)]))

    def roof(owner, corners):
        roofs.append((owner, [(x, y + up, z) for up in (0.0, WALL_M) for (x, z), y in corners]))

    for a, b, c, d in zip(left, right, left[1:], right[1:]):
        if math.hypot((a.x + b.x - c.x - d.x) / 2.0, (a.z + b.z - c.z - d.z) / 2.0) > 0.01:
            roof(c.owner, [(a.out, a.high), (b.out, b.high), (c.out, c.high), (d.out, d.high)])
    if back:
        a, b = left[0], right[0]
        ahead = norm((left[1].x - a.x, 0.0, left[1].z - a.z))
        far = math.hypot(a.x - b.x, a.z - b.z) / 2.0 + WALL_M
        roof(0, [(a.out, a.high), (b.out, b.high)] + [((q.out[0] - ahead[0] * far, q.out[1] - ahead[2] * far), q.high) for q in (a, b)])
    per = {}
    for owner, plate in walls + roofs:
        per.setdefault(owner, []).append(plate)
    return per, loop, walls, roofs


def split(line):
    """Stukken van hooguit PIECE_M en PIECE_STEPS ; de rand van het ene stuk is die van het volgende."""
    pieces, first = [], 0
    for i in range(1, len(line)):
        if i + 1 == len(line) or i - first >= PIECE_STEPS or line[i + 1].along - line[first].along > PIECE_M + 1e-6:
            pieces.append(line[first:i + 1])
            first = i
    return pieces


def ridge(corners, out):
    """Vier hoeken (a b op de ene ring, c d op de volgende) liggen in een bocht niet in een vlak. Havok maakt er een bolle vorm van :
    True als de knik van a naar d loopt. Het model krijgt dezelfde knik, dan staan voeten en planken gelijk."""
    a, b, c, d = corners
    return dot(sub(add(a, d), add(b, c)), out) > 0.0


class Mesh:
    def __init__(self, origin, scale, shade):
        self.origin, self.scale, self.shade = origin, scale, shade
        self.points, self.faces, self.under = [], [], []  # under : onderkant en balken, van ver niet getekend

    def point(self, pos, normal, u_dir, uv):
        n = norm(normal)
        t = norm(add(u_dir, n, -dot(u_dir, n)))
        self.points.append((sub(pos, self.origin), n, t, (uv[0] / self.scale[0], uv[1] / self.scale[1])))
        return len(self.points) - 1

    def quad(self, corners, normals, u_dir, uvs, under=False):
        """Hoeken a b (dwars) en c d (volgende ring). De voorkant is waar de normalen heen wijzen."""
        i = [self.point(p, n, u_dir, uv) for p, n, uv in zip(corners, normals, uvs)]
        out = add(add(normals[0], normals[1]), add(normals[2], normals[3]))
        for tri in ((0, 1, 3), (0, 3, 2)) if ridge(corners, out) else ((0, 1, 2), (1, 3, 2)):
            p = [corners[k] for k in tri]
            way = dot(cross(sub(p[1], p[0]), sub(p[2], p[0])), out)
            if abs(way) < 1e-9:
                continue  # het midden van een ronde wand : punt in plaats van rand
            (self.under if under else self.faces).extend(i[k] for k in (tri if way > 0.0 else tri[::-1]))


def build(rows):
    """Model en planken van een acteur, ten opzichte van zijn midden : (midden, model, [ring : [plank : [8 hoeken]]])."""
    low, high = bounds([r.at(side * p["breedte"] / 2.0, 0.0) for p, line, _, _ in rows for r in line for side in (-1, 1)])
    origin = tuple(float(round((a + b) / 2.0)) for a, b in zip(low, high))
    mesh, bodies = Mesh(origin, *LOOKS[rows[0][0]["uiterlijk"]][3:]), []
    for row in rows:
        bodies += build_part(mesh, *row)
    return origin, mesh, [[[sub(p, origin) for p in shape] for shape in body] for body in bodies]


def build_empty(track, plates):
    """Een acteur met alleen muren. Zijn model is een plankje van 1 cm : zonder model hebben we nooit een acteur neergezet."""
    low, high = bounds([p for plate in plates for p in plate])
    origin = tuple(float(round((a + b) / 2.0)) for a, b in zip(low, high))
    mesh = Mesh(origin, *LOOKS[track["uiterlijk"]][3:])
    corners = [add(origin, (x, 0.0, z)) for z in (0.0, 0.01) for x in (0.01, 0.0)]
    mesh.quad(corners, [(0.0, 1.0, 0.0)] * 4, (1.0, 0.0, 0.0), [(0.0, 0.0)] * 4)
    return origin, mesh, []


def build_part(mesh, track, piece, first, last):
    planks, thick, scale = section(track), float(track["dikte"]), mesh.scale
    base = math.floor(piece[0].along / scale[1]) * scale[1]  # kleine getallen : het model bewaart halve precisie
    bodies = []
    across = [0.0]
    for a, b, _, _ in planks:
        across.append(across[-1] + math.dist(a, b))
    def corner(ring, spot, normal, depth):
        return add(ring.at(*spot), ring.turn(*normal), -depth)

    def flat(corners, normal, u_dir, uvs, under=False):
        mesh.quad(corners, [normal] * 4, u_dir, uvs, under)

    for r, s in zip(piece, piece[1:]):
        shapes = []
        v0, v1 = r.along - base, s.along - base
        for k, (a, b, na, nb) in enumerate(planks):
            spots = ((r, a, na), (r, b, nb), (s, a, na), (s, b, nb))
            top = [corner(q, p, n, 0.0) for q, p, n in spots]
            low = [corner(q, p, n, thick) for q, p, n in spots]
            uv = [(across[k], v0), (across[k + 1], v0), (across[k], v1), (across[k + 1], v1)]
            normals = [q.turn(*n) for q, _, n in spots]
            side = sub(top[1], top[0])
            mesh.quad(top, normals, side, uv)
            mesh.quad(low, [tuple(-x for x in n) for n in normals], side, uv, True)
            shapes.append([corner(q, p, n, SKIN_M) for q, p, n in spots] + low)
        for spot, normal, way in ((planks[0][0], planks[0][2], 1.0), (planks[-1][1], planks[-1][3], -1.0)):  # zijkanten
            c = [corner(q, spot, normal, depth) for q in (r, s) for depth in (0.0, thick)]
            flat(c, tuple(way * x for x in r.left), r.ahead, [(v0, 0.0), (v0, thick), (v1, 0.0), (v1, thick)])
        bodies.append(shapes)

    def cap(ring, way, near, far, under=False):
        for k, (a, b, na, nb) in enumerate(planks):
            c = [corner(ring, p, n, depth) for depth in (near, far) for p, n in ((a, na), (b, nb))]
            uv = [(across[k + i], depth) for depth in (near, far) for i in (0, 1)]
            flat(c, tuple(way * x for x in ring.ahead), sub(c[1], c[0]), uv, under)

    if first:
        cap(piece[0], -1.0, 0.0, thick)
    if last:
        cap(piece[-1], 1.0, 0.0, thick)
    if last and track.get("schot"):  # onder de kanten dicht : anders loopt Link vanaf het remvlak zo onder de baan
        r = piece[-1]
        s = Ring(add(r.pos, r.ahead, -0.5), r.yaw, r.pitch, r.along - 0.5)
        for a, b, _, _ in planks:
            if max(a[1], b[1]) > 0.0:
                c = [r.at(x, y) for x, y in ((a[0], a[1] - 0.05), (b[0], b[1] - 0.05), (a[0], -thick), (b[0], -thick))]
                flat(c, r.ahead, sub(c[1], c[0]), [(x, y) for x, y in ((a[0], -a[1]), (b[0], -b[1]), (a[0], thick), (b[0], thick))])
                bodies[-1].append(c + [s.at(x, y) for x, y in ((a[0], a[1] - 0.05), (b[0], b[1] - 0.05), (a[0], -thick), (b[0], -thick))])
    for r in piece[:-1:RIB_EVERY] if track["vorm"] == "halfpipe" else ():  # balken eronder, alleen om te zien
        s = Ring(add(r.pos, r.ahead, RIB_M), r.yaw, r.pitch, r.along + RIB_M)
        deep = thick + RIB_M
        cap(r, -1.0, thick, deep, True)
        cap(s, 1.0, thick, deep, True)
        for k, (a, b, na, nb) in enumerate(planks):
            c = [corner(q, p, n, deep) for q in (r, s) for p, n in ((a, na), (b, nb))]
            flat(c, tuple(-x for x in add(r.turn(*na), r.turn(*nb))), sub(c[1], c[0]),
                 [(across[k], 0.0), (across[k + 1], 0.0), (across[k], RIB_M), (across[k + 1], RIB_M)], True)
    return bodies


# ---- Model : bfres 0.5.0.3 (Switch) met nieuwe punten en driehoeken ----

FORMATS = {"_p0": 0x1505, "_n0": 0x0E02, "_t0": 0x0B02, "_b0": 0x0B02, "_c0": 0x0B01, "_u0": 0x1205}


def text(data, at):
    size = struct.unpack_from("<H", data, at)[0]
    return data[at + 2:at + 2 + size].decode()


def snorm8(v):
    return struct.pack("<4b", *(round(max(-1.0, min(1.0, x)) * 127) for x in v), 127)


def packed(name, point, shade):
    pos, n, t, uv = point
    if name == "_p0":
        return struct.pack("<4e", *pos, 1.0)
    if name == "_n0":
        return struct.pack("<I", sum((round(x * 511) & 0x3FF) << (10 * k) for k, x in enumerate(n)) | 1 << 30)
    if name == "_t0":
        return snorm8(t)
    if name == "_b0":
        return snorm8(cross(n, t))  # t x b is de normaal, zoals in de modellen van het spel
    if name == "_c0":
        return bytes((shade[0], shade[0], shade[0], shade[1]))
    return struct.pack("<2e", *uv)


def bounds(points):
    return [min(p[k] for p in points) for k in range(3)], [max(p[k] for p in points) for k in range(3)]


def rebuild(template, model, mesh):
    """Dezelfde bfres met andere punten. Alleen het buffergebied wordt anders lang ; wat erachter staat schuift mee, en de verwijzingen
    daarheen staan allemaal in de tabel _RLT van het bestand zelf."""
    def get(fmt, at):
        return struct.unpack_from("<" + fmt, template, at)

    def need(ok, what):
        if not ok:
            raise SystemExit(f"{model} : {what}, dit model van het spel is anders dan verwacht")

    need(template[:4] == b"FRES" and get("I", 8)[0] == 0x50003, "geen bfres 0.5.0.3")
    fmdl = get("Q", 0x28)[0]
    need(template[fmdl:fmdl + 4] == b"FMDL" and text(template, get("Q", fmdl + 0x10)[0]) == model, "model niet gevonden")
    fvtx, fshp = get("2Q", fmdl + 0x28)
    need(get("3H", fmdl + 0x68) == (1, 1, 1) and template[fshp + 0x66] == 0, "meer dan een vorm, of met botten")
    need(template[fvtx:fvtx + 4] == b"FVTX" and template[fshp:fshp + 4] == b"FSHP", "geen punten")

    points = mesh.points + mesh.points[-1:] * (len(mesh.points) % 2)  # even : dan is elke buffer vanzelf een veelvoud van 8
    if len(points) > 0xFFFF:
        raise SystemExit("te veel punten in een stuk")
    attrs, count, lanes = get("Q", fvtx + 0x10)[0], template[fvtx + 0x54], template[fvtx + 0x55]
    sizes, strides = get("2Q", fvtx + 0x38)
    stride = [get("I", strides + 16 * i)[0] for i in range(lanes)]
    buffers = [bytearray(s * len(points)) for s in stride]
    seen = set()
    for i in range(count):
        name_at, fmt, offset, lane = get("QIHH", attrs + 16 * i)
        name = text(template, name_at)
        need(FORMATS.get(name) == fmt, f"onbekend punt-onderdeel {name} {fmt:x}")
        seen.add(name)
        for k, point in enumerate(points):
            row = packed(name, point, mesh.shade)
            at = k * stride[lane] + offset
            buffers[lane][at:at + len(row)] = row
    need({"_p0", "_n0", "_u0"} <= seen, "zonder plek, normaal of plaatje")

    faces = mesh.faces + mesh.under
    index = struct.pack(f"<{len(faces)}H", *faces)
    index += bytes(-len(index) % 64)
    body = index + b"".join(buffers)
    body += bytes(-len(body) % 0x1000)
    info = get("Q", 0x90)[0]
    old_size, start = get("I", info + 4)[0], get("Q", info + 8)[0]
    end, grow = start + old_size, len(body) - old_size
    rlt = get("I", 0x18)[0]
    need(template[rlt:rlt + 4] == b"_RLT" and get("I", rlt + 8)[0] == 5 and rlt >= end, "andere tabel met verwijzingen")

    out, tail = bytearray(template[:start]), bytearray(template[end:])

    def put(fmt, at, *values):
        struct.pack_into("<" + fmt, out, at, *values)

    entries = rlt + 0x10 + 5 * 0x18
    for s in range(1, 5):
        at = rlt + 0x10 + s * 0x18
        _, offset, size, entry, amount = get("Q4I", at)
        if s == 1:
            need(offset == start, "ander buffergebied")
            offset, size = start, len(index)
        elif s == 2:
            offset, size = start + len(index), len(body) - len(index)
        else:
            need(offset >= end, "ander buffergebied")
            for e in range(entry, entry + amount):
                where, rows, per_row, skip = get("IHBB", entries + 8 * e)
                for _ in range(rows):
                    for _ in range(per_row):
                        need(where + 8 <= start and offset <= get("Q", where)[0] < offset + size, "vreemde verwijzing")
                        put("Q", where, get("Q", where)[0] + grow)
                        where += 8
                    where += 8 * skip
            offset += grow
        struct.pack_into("<2I", tail, at + 8 - end, offset, size)
    struct.pack_into("<I", tail, rlt + 4 - end, rlt + grow)  # de tabel noemt zijn eigen plek
    put("2I", 0x18, rlt + grow, get("I", 0x1C)[0] + grow)
    put("I", info + 4, len(body))

    put("I", fvtx + 0x50, len(index))
    put("I", fvtx + 0x58, len(points))
    put("I", fmdl + 0x70, len(points))
    for i, b in enumerate(buffers):
        put("I", sizes + 16 * i, len(b))
    low, high = bounds([p[0] for p in points])
    box = [(a + b) / 2 for a, b in zip(low, high)] + [(b - a) / 2 for a, b in zip(low, high)]
    meshes, boxes, radii = get("Q", fshp + 0x20)[0], *get("2Q", fshp + 0x40)
    reach = max(math.sqrt(dot(p[0], p[0])) for p in points)
    for lod in range(template[fshp + 0x67]):  # van ver zonder onderkant en balken
        at = meshes + 0x38 * lod
        parts, ib, shown = get("Q", at)[0], get("Q", at + 0x18)[0], len(mesh.faces if lod else faces)
        need(get("2I", at + 0x24) == (3, 1) and get("H", at + 0x34)[0] == 1, "andere driehoeken")
        put("I", at + 0x20, 0)
        put("2I", at + 0x2C, shown, 0)
        put("2I", parts, 0, shown)
        put("I", ib, 2 * shown)
        put("12f", boxes + 48 * lod, *box, *box)
        put("f", radii + 4 * lod, reach)
    return bytes(out) + body + bytes(tail), low, high


# ---- Botsing ----

def vec(v):
    return "!vec3 [" + ", ".join(f"{x:.6f}" for x in v) + "]"


def physics(rows, bodies, plates=()):
    """bphysics als tekst. Per lengte van een plank een lichaam met de hele doorsnede, en een lichaam met de onzichtbare muren."""
    kinds = [(p["materiaal"], "None" if p.get("klimbaar", True) else "NoClimb") for p, line, _, _ in rows for _ in line[1:]]
    kinds = [(m, w, "true", ["use_ground_hit_type_mask: false"]) for m, w in kinds]
    if plates:
        bodies = bodies + [plates]
        kinds.append(("AirWall", "NoDashUpAndNoClimb", "false", ["use_ground_hit_type_mask: true", f"ground_hit_type_mask: {WALL_PASSES}"]))
    out = ["!io", "version: 0", "type: xml", "param_root: !list", "  objects: {}", "  lists:", "    ParamSet: !list", "      objects:",
           "        1258832850: !obj", "          use_rigid_body_set_num: 1"]
    out += [f"          use_{k}: false" for k in ("ragdoll", "cloth", "support_bone", "character_controller", "contact_info")]
    out += ["          use_edge_rigid_body_num: 0", "          use_system_group_handler: true", "      lists:", "        RigidBodySet: !list",
            "          objects: {}", "          lists:", "            RigidBodySet_0: !list", "              objects:",
            "                4288596824: !obj", "                  set_name: !str32 Body", "                  type: !str32 from_shape_type",
            f"                  num: {len(bodies)}", "              lists:"]
    for i, (shapes, (material, wall, no_ground, passes)) in enumerate(zip(bodies, kinds, strict=True)):
        shapes = [list(dict.fromkeys(points)) for points in shapes]
        low, high = bounds([p for s in shapes for p in s])
        center, size = [(a + b) / 2 for a, b in zip(low, high)], [b - a for a, b in zip(low, high)]
        out += [f"                RigidBody_{i}: !list", "                  objects:", "                    948250248: !obj"]
        out += ["                      " + x for x in (
            f"rigid_body_name: !str64 Body{i}", "mass: 1.0", "inertia: !vec3 [1.0, 1.0, 1.0]", "linear_damping: 0.0", "angular_damping: 0.05",
            "max_impulse: -1.0", "col_impulse_scale: 1.0", "ignore_normal_for_impulse: false", f"volume: {0.5 * size[0] * size[2]:.4f}",
            "toi: true", f"center_of_mass: {vec(center)}", "max_linear_velocity: 200.0", f"bounding_center: {vec(center)}",
            f"bounding_extents: {vec(size)}", "max_angular_velocity_rad: 198.967529", "motion_type: !str32 Fixed", "bone: !str64 ''",
            "water_buoyancy_scale: 1.0", "water_flow_effective_rate: 1.0", "layer: !str32 EntityGround", f"no_hit_ground: {no_ground}",
            "no_hit_water: false", "groundhit: !str32 HitAll", *passes, "no_char_standing_on: false",
            "navmesh: !str32 NOT_USE", "navmesh_sub_material: !str32 ''", "link_matrix: ''", "magne_mass_scaling_factor: 1.0",
            "always_character_mass_scaling: false", f"shape_num: {len(shapes)}")]
        for k, points in enumerate(shapes):
            out += [f"                    ShapeParam_{k}: !obj"]
            out += ["                      " + x for x in (
                "shape_type: !str32 polytope", f"vertex_num: {len(points)}", *(f"vertex_{j}: {vec(p)}" for j, p in enumerate(points)),
                f"material: !str32 {material}", f"sub_material: !str32 {material}", f"wall_code: !str32 {wall}", "floor_code: !str32 None")]
        out += ["                  lists: {}"]
    return bytes(oead.aamp.ParameterIO.from_text("\n".join(out) + "\n").to_binary())


def life():
    return bytes(oead.aamp.ParameterIO.from_text(
        "!io\nversion: 0\ntype: xml\nparam_root: !list\n  objects:\n    DisplayDistance: !obj\n      Item: 1000.0\n"
        "    AutoDisplayDistanceAlgorithm: !obj\n      Item: Bounding.Y\n    YLimitAlgorithm: !obj\n      Item: NoLimit\n  lists: {}\n").to_binary())


# ---- Bestanden ----

def load(path):
    with open(path, "rb") as f:
        data = f.read()
    return bytes(oead.yaz0.decompress(data)) if data[:4] == b"Yaz0" else data


def replaced(data, values):
    """Een parameterbestand van het spel met andere waarden : {naam: waarde zoals in de tekst}."""
    out = oead.aamp.ParameterIO.from_binary(data).to_text()
    for key, value in values.items():
        out, n = re.subn(rf"(?m)^(\s+{key}: ).*$", lambda m, v=value: m.group(1) + v, out)
        if n != 1:
            raise SystemExit(f"{key} : {n} keer gevonden in een bestand van het spel (1 verwacht)")
    return bytes(oead.aamp.ParameterIO.from_text(out).to_binary())


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path + ".nieuw", "wb") as f:
        f.write(data)
    os.replace(path + ".nieuw", path)


def insert_actor(actors, hashes, entry):
    """Op volgorde van de CRC32 van de naam, zoals het spel ze zoekt."""
    crc = zlib.crc32(str(entry["name"]).encode())
    pos = next((i for i, h in enumerate(hashes) if (int(h) & 0xFFFFFFFF) > crc), len(hashes))
    actors.insert(pos, entry)
    hashes.insert(pos, oead.U32(crc) if crc > 0x7FFFFFFF else oead.S32(crc))


def tracks():
    with open(os.path.join(HERE, "tracks.json"), encoding="utf-8") as f:
        found = {k: v for k, v in json.load(f).items() if not k.startswith("_")}
    if len(found) > MAX_TRACKS:
        raise SystemExit(f"hooguit {MAX_TRACKS} banen")
    return found


def marks(found):
    """Punten op de middenlijn, ongeveer elke 10 m (een lange baan ruimer), en altijd het begin en het einde van elk deel."""
    lines = [line for part, line in found if not part.get("los")]
    every = max(10.0, sum(line[-1].along for line in lines) / (MAX_POINTS - 2 * len(lines) - 4))
    out = []
    for line in lines:
        if not out or math.dist(out[-1].pos, line[0].pos) > 0.01:
            out.append(line[0])
        due = every
        for r in line[1:-1]:
            if r.along >= due - STEP_M / 2 and line[-1].along - r.along > STEP_M:
                out.append(r)
                due += every
        out.append(line[-1])
    return out


def look(romfs, folder, list_actor, kept={}):
    """Sjabloon van het spel : model, plaatjes (zo laten) en modellijsten."""
    if folder not in kept:
        with open(os.path.join(romfs, "Model", f"{folder}.Tex.sbfres"), "rb") as f:
            images = f.read()
        pack = oead.Sarc(load(os.path.join(romfs, "Actor", "Pack", f"{list_actor}.sbactorpack")))
        kept[folder] = (load(os.path.join(romfs, "Model", f"{folder}.sbfres")), images,
                        [bytes(f.data) for f in pack.get_files() if f.name.startswith("Actor/ModelList/")])
    return kept[folder]


def main(romfs, out):
    info_path = os.path.join(out, "Actor", "ActorInfo.product.sbyml")
    table_path = os.path.join(out, "System", "Resource", "ResourceSizeTable.product.srsizetable")
    list_path = os.path.join(out, "botw-coop", "tracks.bin")
    if os.path.exists(list_path):
        os.remove(list_path)
    wanted = tracks()
    info = oead.byml.from_binary(load(info_path))
    kept = [(a, h) for a, h in zip(info["Actors"], info["Hashes"]) if not str(a["name"]).startswith(PREFIX)]  # nog een keer draaien mag
    actors, hashes = [a for a, _ in kept], [h for _, h in kept]
    base_entry = next(a for a in actors if str(a["name"]) == BASE_ACTOR)
    table = rstb.util.read_rstb(table_path, be=False)
    calc = rstb.SizeCalculator()
    base = {f.name: bytes(f.data) for f in oead.Sarc(load(os.path.join(romfs, "Actor", "Pack", f"{BASE_ACTOR}.sbactorpack"))).get_files()}
    link_name = f"Actor/ActorLink/{BASE_ACTOR}.bxml"
    damage = "Actor/DamageParam/Object_Default.bdmgparam"
    blob, total = MAGIC + struct.pack("<I", len(wanted)), 0

    for name, track in wanted.items():
        found = parts(name, track)
        pieces, points = pieces_of(found), marks(found)
        plates = fence(track, pieces)[0]
        pieces += [[] for _ in range(max(plates, default=-1) + 1 - len(pieces))]
        if len(pieces) > MAX_PIECES or len(points) > MAX_POINTS:
            raise SystemExit(f"{name} : te lang ({len(pieces)} stukken, {len(points)} punten)")
        blob += name.encode().ljust(ID_LEN, b"\0")
        blob += struct.pack("<8f2I", *track["start"], math.radians(track["kijk"]), *track["grond"], track["breedte"] / 2.0, len(pieces), len(points))
        for i, piece in enumerate(pieces):
            actor = f"{PREFIX}{name}_{i:02d}"
            folder, model, list_actor, _, _ = LOOKS[track["uiterlijk"]]
            template, images, lists = look(romfs, folder, list_actor)
            color = ", ".join(str(float(c)) for c in track.get("kleur", (1, 1, 1)))
            walls = plates.get(i, [])
            origin, mesh, bodies = build(piece) if piece else build_empty(track, walls)
            walls = [[sub(p, origin) for p in plate] for plate in walls]
            bfres, low, high = rebuild(template, model, mesh)
            write(os.path.join(out, "Model", f"{actor}.sbfres"), bytes(oead.yaz0.compress(bfres)))
            write(os.path.join(out, "Model", f"{actor}.Tex.sbfres"), images)
            files = {
                f"Actor/ActorLink/{actor}.bxml": replaced(base[link_name], {
                    "ActorNameJpn": actor, "ModelUser": actor, "PhysicsUser": actor, "LifeConditionUser": LIFE}),
                f"Actor/ModelList/{actor}.bmodellist": replaced(lists[0], {
                    "Folder": f"!str64 {actor}", "UnitName": f"!str64 {model}", "MulColor": f"!color [{color}, 1.0]"}),
                f"Actor/Physics/{actor}.bphysics": physics(piece, bodies, walls),
                f"Actor/LifeCondition/{LIFE}.blifecondition": life(),
                damage: base[damage],
            }
            writer = oead.SarcWriter(oead.Endianness.Little)
            for file in sorted(files):
                writer.files[file] = files[file]
            pack = bytes(writer.write()[1])
            write(os.path.join(out, "Actor", "Pack", f"{actor}.sbactorpack"), bytes(oead.yaz0.compress(pack)))

            shapes = sum(len(b) for b in bodies) + len(walls)
            if not piece:  # niet te klein om op te letten
                low, high = bounds([p for plate in walls for p in plate])
            sizes = {
                f"Model/{actor}.bfres": table.get_size(f"Model/{folder}.bfres") + max(0, len(bfres) - len(template)) + 0x1000,
                f"Model/{actor}.Tex.bfres": table.get_size(f"Model/{folder}.Tex.bfres"),
                f"Actor/Pack/{actor}.bactorpack": max(2 * calc.calculate_file_size_with_ext(pack, False, ".bactorpack"), 65536),
                f"Actor/ActorLink/{actor}.bxml": table.get_size(link_name) + 256,
                f"Actor/ModelList/{actor}.bmodellist": table.get_size(f"Actor/ModelList/{list_actor}.bmodellist") + 256,
                # Per vorm leest het spel 0x2c8 bytes en per hoekpunt 0x28 (main+0x1300238, main+0x12e1420), en per lichaam nog wat. Ruim genomen.
                f"Actor/Physics/{actor}.bphysics": 0x4000 + len(files[f"Actor/Physics/{actor}.bphysics"]) + 0x800 * (len(bodies) + 1) + 0x500 * shapes,
            }
            for file, size in sizes.items():
                if size <= 0:
                    raise SystemExit(f"grootte onbekend voor {file}")
                table.set_size(file, size)

            entry = oead.byml.Hash({k: v for k, v in base_entry.items()})
            entry["name"], entry["bfres"], entry["mainModel"] = actor, actor, model
            for key, spot in (("aabbMin", low), ("aabbMax", high)):
                entry[key] = oead.byml.Hash({axis: oead.F32(v) for axis, v in zip("XYZ", spot)})
            entry["boundingForTraverse"] = oead.F32(high[1] - low[1])
            entry["traverseDist"] = oead.F32(1000.0)
            entry["instSize"] = oead.S32(200000 + 0x400 * shapes + 0x1000 * (len(bodies) + 1))
            insert_actor(actors, hashes, entry)
            blob += actor.encode().ljust(NAME_LEN, b"\0") + struct.pack("<3f", *origin)
            total += 1
            print(f"{actor} : {len(mesh.points)} punten, {(len(mesh.faces) + len(mesh.under)) // 3} driehoeken (ver {len(mesh.faces) // 3}), "
                  f"{len(bodies)} lichamen, {shapes - len(walls)} planken, {len(walls)} muren")
        blob += b"".join(struct.pack("<3f", *p.pos) for p in points)
        print(f"{name} : {len(pieces)} stukken, {points[-1].pos[1] - points[0].pos[1]:+.1f} m")

    info["Actors"], info["Hashes"] = oead.byml.Array(actors), oead.byml.Array(hashes)
    write(info_path, bytes(oead.yaz0.compress(oead.byml.to_binary(info, big_endian=False, version=2))))
    rstb.util.write_rstb(table, table_path, be=False)
    write(list_path, blob)  # als laatste : zonder deze lijst zet de mod niets neer
    print(f"tracks.bin : {len(wanted)} banen, {total} stukken")


def show():
    for name, track in tracks().items():
        x, y, z = track["start"]
        print(f"/* {name} : start {{ {x:.1f}f, {y:.1f}f, {z:.1f}f }}, {math.radians(track['kijk']):.4f}f */")
        for i, (part, line) in enumerate(parts(name, track)):
            print(f"/* deel {i} : {part['vorm']} {part['breedte']} m breed, {line[-1].along:.0f} m{', los' if part.get('los') else ''} */")
            for r in [] if part.get("los") else marks([(part, line)]):
                print(f"    {{ {{ {r.pos[0]:.1f}f, {r.pos[1]:.1f}f, {r.pos[2]:.1f}f }}, {part['breedte'] / 2:.1f}f }},  /* {r.along:.0f} m */")


if __name__ == "__main__":
    if sys.argv[1:] == ["--lijst"]:
        show()
    elif len(sys.argv) == 3:
        main(sys.argv[1], sys.argv[2])
    else:
        sys.exit(__doc__)
