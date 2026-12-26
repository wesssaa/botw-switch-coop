"""Kleding die de botten van het lijf volgt (build_puppet.py --kleding-volgt, plugin bone_follow.hpp) : staat er dan nooit iets stil ?
Elke bot van elk kledingstuk die in een clip van de pop beweegt, moet ook op het lijf zitten. Gebruik : test_gear_bones.py romfs-1.9.0 ; geen
spel nodig, leest alleen modellen."""
import collections
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_puppet as b  # noqa: E402

ROMFS = sys.argv[1]
HEADER = open(os.path.join(HERE, "..", "plugin", "overlay", "source", "program", "bone_follow.hpp"), encoding="utf-8").read()
LIMIT = {k: int(re.search(rf"{k} = (\d+);", HEADER).group(1)) for k in ("MaxPairs", "MaxUnits")}


def read(kind, data, at):
    return struct.unpack_from("<" + kind, data, at)[0]


def bfres(folder):
    path = os.path.join(ROMFS, "Model", folder + ".sbfres")
    if not os.path.exists(path):
        return b.title_file(ROMFS, f"Model/{folder}.sbfres")[0]
    data = open(path, "rb").read()
    return bytes(b.oead.yaz0.decompress(data)) if data[:4] == b"Yaz0" else data


def models(folder, cache={}):
    """{model : [(bot, ouder of None)]} van een bfres van de Switch."""
    if folder not in cache:
        data, out = bfres(folder), {}
        at = data.find(b"FMDL")
        while at >= 0:
            skeleton = read("Q", data, at + 0x20)
            if 0 < skeleton < len(data) and data[skeleton:skeleton + 4] == b"FSKL":
                first, count = read("Q", data, skeleton + 0x18), read("H", data, skeleton + 0x3C)
                names = [b.bfres_text(data, read("Q", data, first + 80 * i)) for i in range(count)]
                parents = [read("h", data, first + 80 * i + 0x2A) for i in range(count)]
                out[b.bfres_text(data, read("Q", data, at + 0x10))] = [(n, names[p] if 0 <= p < count else None) for n, p in zip(names, parents)]
            at = data.find(b"FMDL", at + 1)
        cache[folder] = out
    return cache[folder]


def units(model_list):
    for data in b.oead.aamp.ParameterIO.from_binary(model_list).lists["ModelData"].lists.values():
        for unit in data.lists["Unit"].objects.values():
            yield str(data.objects["Base"].params["Folder"].v), str(unit.params["UnitName"].v)


link = b.read_sarc(os.path.join(ROMFS, "Actor", "Pack", "PauseMenuPlayer.sbactorpack")).get_file("Actor/ModelList/PauseMenuPlayer.bmodellist")
body = {bone: parent for folder, unit in units(bytes(link.data)) for bone, parent in models(folder)[unit]}
moved = set()
for resource in b.ANIM_RESOURCES + b.DEMO_RESOURCES:
    data = bfres(resource)
    at = data.find(b"FSKA")
    while at >= 0:
        moved |= set(b.bfres_bones(data, at))
        at = data.find(b"FSKA", at + 1)
assert len(body) > 100 and {"Waist", "Spine_2", "Weapon_R"} <= moved & set(body), "lijf of clips niet goed gelezen"

wrong, own, other = collections.defaultdict(set), collections.defaultdict(set), collections.defaultdict(set)
pieces, _, _ = b.model_lists(ROMFS, "Armor_")
most = most_units = shared_least = 0
for piece, (_, model_list) in pieces.items():
    parts = [models(folder)[unit] for folder, unit in units(model_list)]
    most_units = max(most_units, len(parts))
    bones = [bone for part in parts for bone in part]
    shared = sum(name in body for name, _ in bones)
    most, shared_least = max(most, shared), min(shared_least or shared, shared)
    for name, parent in bones:
        if name not in body:
            (wrong if name in moved else own)[name].add(piece)
        elif parent != body[name]:
            other[name].add(f"{piece} ({parent} in plaats van {body[name]})")
names = b.gear_follow_files()
playable = [n for n in names if n.startswith("Actor/AS/") and "Wait" in n]
print(f"{len(pieces)} stukken, lijf {len(body)} botten, {len(moved)} botten bewegen in clips ; per stuk {shared_least} tot {most} gedeeld, hoogstens {most_units} modeldelen")
print(f"beweegt in een clip maar niet op het lijf : {dict(wrong) or 'geen'}")
print(f"alleen op kleding, in geen enkele clip (die regelt het spel zelf, stof en haar) : {len(own)}")
print(f"zelfde bot, andere ouder : {({k: sorted(v)[:2] for k, v in other.items()}) or 'geen'}")
ok = not wrong and not playable and len(pieces) > 400 and most <= LIMIT["MaxPairs"] and most_units <= LIMIT["MaxUnits"] and shared_least > 0
print("OK" if ok else "FOUT")
sys.exit(not ok)
