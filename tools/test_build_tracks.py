#!/usr/bin/env python3
"""Vorm van de eigen banen (build_tracks.py) : python tools/test_build_tracks.py [<uitvoermap van build_tracks.py>]
Met een map erbij worden ook de gemaakte bestanden teruggelezen."""

import itertools
import math
import os
import random
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_tracks as b  # noqa: E402
import oead  # noqa: E402


def outside(shape, corners, out):
    """Hoe ver steekt een bolle vorm boven het vlak van drie van zijn hoeken uit ?"""
    p = [shape[k] for k in corners]
    n = b.norm(b.cross(b.sub(p[1], p[0]), b.sub(p[2], p[0])))
    if b.dot(n, out) < 0:
        n = tuple(-x for x in n)
    return max(b.dot(b.sub(q, p[0]), n) for q in shape)


def check_part(track, line):
    if track["vorm"] == "kom":  # begint en eindigt op de rand van de halfpipe
        a, z, half = line[0], line[-1], track["breedte"] / 2.0
        assert math.dist(a.at(half, 5.0), z.at(-half, 5.0)) < 1e-9 and math.dist(z.at(half, 5.0), a.at(-half, 5.0)) < 1e-9
        return
    want = sum(p["lengte"] for p in track["lijn"])
    assert abs(line[-1].along - want) < 1e-6
    walked = sum(math.dist(x.pos, y.pos) for x, y in zip(line, line[1:]))
    assert abs(walked - want) < 0.01 * want, (walked, want)
    turn = sum(p.get("bocht", 0) for p in track["lijn"])
    assert abs(math.degrees(line[-1].yaw) - (track["kijk"] - turn)) < 1e-6
    planks = b.section(track)
    for x, y in zip(planks, planks[1:]):
        assert math.dist(x[1], y[0]) < 1e-9
    assert abs(planks[0][0][0] - track["breedte"] / 2) < 1e-9 and abs(planks[-1][1][0] + track["breedte"] / 2) < 1e-9
    if track["vorm"] == "halfpipe":
        assert abs(max(p[0][1] for p in planks) - track["hoogte"]) < 1e-6
    for (x0, _), (x1, _), _, _ in planks:
        assert x0 > x1
    cut = b.split(line)
    assert cut[0][0] is line[0] and cut[-1][-1] is line[-1]
    for p, q in zip(cut, cut[1:]):
        assert p[-1] is q[0]
    for piece in cut:
        assert len(piece) >= 2 and piece[-1].along - piece[0].along <= b.PIECE_M + 1e-6 and len(piece) <= b.PIECE_STEPS + 1


def check_shape(name, track):
    found = b.parts(name, track)
    before = None
    for part, line in found:
        check_part(part, line)
        if before is not None and not part.get("los") and "start" not in next(p for p in track["delen"] if p.get("lijn") is part["lijn"]):
            assert math.dist(before.pos, line[0].pos) < 1e-9  # sluit aan
        if not part.get("los"):
            before = line[-1]
    pieces = b.pieces_of(found)
    points = b.marks(found)
    assert len(pieces) <= b.MAX_PIECES and 2 <= len(points) <= b.MAX_POINTS
    worst = ridge = 0.0
    for rows in pieces:
        origin, mesh, bodies = b.build(rows)
        assert len(mesh.points) < 0x10000 and max(mesh.faces + mesh.under) < len(mesh.points)
        assert max(abs(x) for p in mesh.points for x in p[0]) < 32.0, "halve precisie wordt grof"
        assert max(abs(x) for p in mesh.points for x in p[3]) < 16.0
        for faces in (mesh.faces, mesh.under):
            for k in range(0, len(faces), 3):  # elke driehoek kijkt naar buiten
                p = [mesh.points[j] for j in faces[k:k + 3]]
                n = b.cross(b.sub(p[1][0], p[0][0]), b.sub(p[2][0], p[0][0]))
                assert b.dot(n, p[0][1]) > 0
        steps = [(part, r, s) for part, line, _, _ in rows for r, s in zip(line, line[1:])]
        assert len(steps) == len(bodies)
        for body, (part, r, s) in zip(bodies, steps):
            for shape, (_, _, na, nb) in zip(body, b.section(part)):
                out = b.add(b.add(r.turn(*na), r.turn(*nb)), b.add(s.turn(*na), s.turn(*nb)))
                flip = b.ridge(shape[:4], out)
                for tri in ((0, 1, 3), (0, 3, 2)) if flip else ((0, 1, 2), (1, 3, 2)):
                    if len({shape[t] for t in tri}) < 3:
                        continue  # het midden van de kom
                    worst = max(worst, outside(shape, tri, out))  # de bovenkant van de botsing is de bovenkant van het model
                a, c, d, e = shape[:4]
                ridge = max(ridge, abs(b.dot(b.sub(b.add(a, e), b.add(c, d)), b.norm(out))) / 2)
    assert worst < 1e-6, worst
    assert ridge < 0.12, ridge
    print(f"{name} : {len(found)} delen, {len(pieces)} stukken, {len(points)} punten, knik in een bocht hooguit {100 * ridge:.1f} cm")
    if track.get("omheining"):
        check_fence(name, track, pieces)


def planes(points):
    """De vlakken van een bolle vorm : (normaal naar buiten, afstand)."""
    out = {}
    points = list(dict.fromkeys(points))
    for p, q, r in itertools.combinations(points, 3):
        n = b.cross(b.sub(q, p), b.sub(r, p))
        if b.dot(n, n) < 1e-10:
            continue
        n = b.norm(n)
        d = [b.dot(n, b.sub(x, p)) for x in points]
        if max(d) > 1e-6 and min(d) < -1e-6:
            continue
        if max(d) > 1e-6:
            n = tuple(-x for x in n)
        out[tuple(round(x, 5) + 0.0 for x in n)] = (n, b.dot(n, p))
    return list(out.values())


def hit(shape, start, way, far):
    """Raakt een lijn deze vorm ?"""
    centre, radius, points = shape[:3]
    to = b.sub(centre, start)
    along = b.dot(to, way)
    if along < -radius or along > far + radius or b.dot(to, to) - along * along > radius * radius:
        return False
    if shape[3] is None:
        shape[3] = planes(points)
    near = 0.0
    for n, d in shape[3]:
        speed, gap = b.dot(n, way), d - b.dot(n, start)
        if abs(speed) < 1e-12:
            if gap < 0:
                return False
        elif speed < 0:
            near = max(near, gap / speed)
        else:
            far = min(far, gap / speed)
    return near <= far


def solid(points):
    centre = tuple(sum(x) / len(points) for x in zip(*points))
    return [centre, max(math.dist(centre, p) for p in points), points, None]


def within(loop, x, z):
    odd = False
    for v, w in zip(loop, loop[1:] + loop[:1]):
        if (v.z > z) != (w.z > z) and x < v.x + (z - v.z) / (w.z - v.z) * (w.x - v.x):
            odd = not odd
    return odd


def check_fence(name, track, pieces):
    """Is de omheining dicht ? Platen die precies aansluiten, geen randen naar binnen, en lijnen alle kanten op die nergens ontsnappen."""
    per, loop, walls, roofs = b.fence(track, pieces)
    want = track["omheining"]
    assert len(walls) == len(loop) and len(pieces) <= b.MAX_PIECES and max(per) < b.MAX_PIECES
    ends = {}
    for _, plate in walls:
        assert len(planes(plate)) >= 6 and min(math.dist(p, q) for p, q in itertools.combinations(plate, 2)) > 0.3
        for side in (plate[:4], plate[4:]):  # een kopse kant is die van de volgende plaat
            key = tuple(round(x, 6) for p in side for x in p)
            ends[key] = ends.get(key, 0) + 1
    assert set(ends.values()) == {2}
    edge = 0.0
    for u, v, w in zip(loop[-1:] + loop[:-1], loop, loop[1:] + loop[:1]):
        turn = math.degrees(math.atan2(v.x - u.x, v.z - u.z) - math.atan2(w.x - v.x, w.z - v.z))
        turn = (turn + 180.0) % 360.0 - 180.0  # plus : naar rechts, de lus loopt rechtsom, dus min wijst naar binnen
        if abs(turn) < 60.0:
            edge = max(edge, -turn)
    main = [(part, line) for rows in pieces for part, line, _, _ in rows if not part.get("los")]
    if "gang" not in want:
        assert edge <= 10.0, edge
        for part, line in main:
            half = part["breedte"] / 2.0
            for r in line:
                nudge = 0.3 if r is line[0] else -0.3 if r is line[-1] else 0.0  # niet precies op een hoek
                for way in (1.0, -1.0):
                    x, _, z = b.add(r.at(way * half, 0.0), r.ahead, nudge)
                    assert not within(loop, x, z), "kier tussen baan en muur"
                    x, _, z = b.add(r.at(way * (half - 0.7), 0.0), r.ahead, nudge)
                    assert within(loop, x, z), "muur te ver naar binnen"
    shapes = [solid(plate) for _, plate in walls + roofs]
    if "gang" in want:  # de onderkant is open, wie daar valt gaat terug : alleen in deze test een vloer
        shapes += [solid([(x, y - want["hoog"] - want["onder"] - b.WALL_M, z) for x, y, z in plate]) for _, plate in roofs]
    for rows in pieces:
        origin, _, bodies = b.build(rows)
        shapes += [solid([b.add(p, origin) for p in shape]) for body in bodies for shape in body]
    dice, rays, far = random.Random(7), 0, 500.0 if "gang" in want else 150.0
    spots = [(part, r) for part, line in main for r in line[:-1] if abs(r.pitch) < 0.6]
    for part, r in dice.choices(spots, k=60):
        start = b.add(r.at(dice.uniform(-0.3, 0.3) * part["breedte"], 0.0), (0.0, dice.uniform(1.0, 6.0), 0.0))
        near = [q for q in shapes if math.dist(q[0], start) < q[1] + far]
        for _ in range(40):
            way = b.norm(tuple(dice.gauss(0, 1) for _ in range(3)))
            assert any(hit(q, start, way, far) for q in near), (start, way, "ontsnapt")
            rays += 1
    print(f"  omheining : {len(walls)} muren, {len(roofs)} daken, {len(per)} acteurs, rand naar binnen hooguit {edge:.1f} graden, {rays} lijnen dicht")


def check_files(out):
    info = oead.byml.from_binary(b.load(os.path.join(out, "Actor", "ActorInfo.product.sbyml")))
    keys = [int(h) & 0xFFFFFFFF for h in info["Hashes"]]
    assert keys == sorted(keys) and len(keys) == len(set(keys)) == len(info["Actors"])
    ours = {str(a["name"]): a for a in info["Actors"] if str(a["name"]).startswith(b.PREFIX)}
    table = b.rstb.util.read_rstb(os.path.join(out, "System", "Resource", "ResourceSizeTable.product.srsizetable"), be=False)
    assert ours
    for name, entry in ours.items():
        pack = oead.Sarc(b.load(os.path.join(out, "Actor", "Pack", f"{name}.sbactorpack")))
        for f in pack.get_files():
            assert table.is_in_table(f.name) and table.get_size(f.name) > len(f.data), f.name
        text = oead.aamp.ParameterIO.from_binary(bytes(pack.get_file(f"Actor/Physics/{name}.bphysics").data)).to_text()
        assert text.count("shape_type: !str32 polytope") >= text.count("vertex_7:") > 0 and "Fixed" in text
        assert text.count("material: !str32 AirWall") == 2 * text.count("wall_code: !str32 NoDashUpAndNoClimb")
        assert text.count("use_ground_hit_type_mask: true") == text.count(b.WALL_PASSES) <= 1
        link = oead.aamp.ParameterIO.from_binary(bytes(pack.get_file(f"Actor/ActorLink/{name}.bxml").data)).to_text()
        assert link.count(name) == 3 and "MapDynamicActive" in link
        data = b.load(os.path.join(out, "Model", f"{name}.sbfres"))
        u = lambda fmt, at: struct.unpack_from("<" + fmt, data, at)  # noqa: E731
        rlt, size = u("2I", 0x18)
        assert size == len(data) < table.get_size(f"Model/{name}.bfres") and table.get_size(f"Model/{name}.Tex.bfres") > 0
        assert data[rlt:rlt + 4] == b"_RLT" and u("I", rlt + 4)[0] == rlt
        for s in range(5):  # elke verwijzing uit de tabel komt in zijn eigen gebied uit
            _, offset, length, entry_at, amount = u("Q4I", rlt + 0x10 + 0x18 * s)
            assert offset + length <= rlt
            for e in range(entry_at, entry_at + amount):
                where, rows, per_row, skip = u("IHBB", rlt + 0x10 + 5 * 0x18 + 8 * e)
                for _ in range(rows):
                    for _ in range(per_row):
                        assert offset <= u("Q", where)[0] <= offset + length, (name, s, hex(where))
                        where += 8
                    where += 8 * skip
        info_at = u("Q", 0x90)[0]
        total, start = u("I", info_at + 4)[0], u("Q", info_at + 8)[0]
        fmdl = u("Q", 0x28)[0]
        fvtx, fshp = u("2Q", fmdl + 0x28)
        count, vertex = u("I", fvtx + 0x58)[0], start + u("I", fvtx + 0x50)[0]
        mesh = u("Q", fshp + 0x20)[0]
        faces = u("I", mesh + 0x2C)[0]
        index = u(f"{faces}H", start)
        assert max(index) < count and vertex + 28 * count <= start + total and 2 * faces <= vertex - start
        low = [min(u("e", vertex + 8 * i + 2 * k)[0] for i in range(count)) for k in range(3)]
        for axis, v in zip("XYZ", low):
            assert float(entry["aabbMin"][axis]) - v < 0.02 and (count <= 4 or float(entry["aabbMin"][axis]) - v > -0.02)
    print(f"{len(ours)} acteurs teruggelezen")


def main():
    for name, track in b.tracks().items():
        check_shape(name, track)
    flat = {"start": [0, 50, 0], "kijk": 0, "beginhelling": 80, "grond": [0, 0, 0], "vorm": "vlak", "breedte": 12, "dikte": 0.6,
            "uiterlijk": "hout", "materiaal": "Wood", "lijn": [{"lengte": 30}, {"lengte": 12, "helling": 30}, {"lengte": 20, "bocht": -30}]}
    check_shape("klimwand", flat)
    for wrong in ({"lijn": [{"lengte": 12, "bocht": 90}]}, {"materiaal": "Pap"}, {"grond": [0, 500, 0]}, {"vorm": "bol"}, {"lijn": [{"lengte": 1}]}):
        try:
            b.parts("fout", {**flat, **wrong})
        except SystemExit:
            continue
        raise AssertionError(wrong)
    if len(sys.argv) > 1:
        check_files(sys.argv[1])
    import build_courses
    with open(build_courses.OUT, encoding="utf-8") as f:
        assert f.read() == build_courses.header(), "tracks.json is gewijzigd : draai build_courses.py"
    print("alles goed")


if __name__ == "__main__":
    main()
