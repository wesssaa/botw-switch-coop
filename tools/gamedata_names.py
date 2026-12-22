"""Catalogue des drapeaux GameData de BOTW, lu dans la RomFS de l'utilisateur.

Lit Pack/Bootup.pack -> GameData/gamedata.ssarc -> fichiers .bgdata (BYML) et ecrit un
tableau TSV : type, nom, hachage CRC32 (hexa, celui du jeu), puis tous les champs de l'entree et Revival :
hoe het spel een geplaatst voorwerp laat terugkomen (label uit ActorInfo, leeg als het geen voorwerp is).
La sortie reste dans build/ (fichiers derives du jeu, jamais dans git).

Usage : build\\venv\\Scripts\\python.exe -I tools\\gamedata_names.py build\\romfs-1.9.0 build\\gamedata\\flags.tsv
"""
import os
import re
import sys
import zlib
from collections import Counter

import oead


def plain(v):
    """Valeur oead -> type Python simple."""
    for t in (oead.S32, oead.U32, oead.S64, oead.U64):
        if isinstance(v, t):
            return int(v)
    if isinstance(v, oead.F32):
        return float(v)
    return v


REVIVAL = {zlib.crc32(t.encode()): t for t in ("RevivalNone", "RevivalBloodyMoon", "RevivalRandom", "RevivalRandomForDrop",
                                               "RevivalNoneForUsed", "RevivalNoneForDrop", "RevivalUnderGodTime")}
PLACED = re.compile(r"^(?:MainField|AocField|CDungeon|MainFieldDungeon)_(.+)_\d+$")


def revival_tags(romfs):
    """{actor: merk} : hoe het spel een geplaatst voorwerp laat terugkomen (labels in ActorInfo)."""
    path = os.path.join(romfs, "Actor", "ActorInfo.product.sbyml")
    if not os.path.isfile(path):
        print(f"LET OP : {path} ontbreekt, kolom Revival blijft leeg")
        return {}
    with open(path, "rb") as f:
        info = oead.byml.from_binary(oead.yaz0.decompress(f.read()))
    found = {}
    for actor in info["Actors"]:
        tags = actor.get("tags")
        for value in (tags.values() if tags else ()):
            tag = REVIVAL.get(int(value) & 0xFFFFFFFF)
            if tag:
                found[str(actor["name"])] = tag
    return found


def main(romfs, out):
    with open(os.path.join(romfs, "Pack", "Bootup.pack"), "rb") as f:
        bootup = oead.Sarc(f.read())
    gd = bootup.get_file("GameData/gamedata.ssarc")
    if gd is None:
        print("GameData/gamedata.ssarc absent de Bootup.pack")
        return 1
    gamedata = oead.Sarc(oead.yaz0.decompress(gd.data))

    rows, fields, types, mismatch = [], [], Counter(), 0
    for f in gamedata.get_files():
        root = oead.byml.from_binary(f.data)
        for kind, entries in root.items():
            for e in entries:
                e = {k: plain(v) for k, v in e.items()}
                name = e.get("DataName")
                if not isinstance(name, str):
                    continue
                crc = zlib.crc32(name.encode("ascii")) & 0xFFFFFFFF
                if "HashValue" in e and (int(e["HashValue"]) & 0xFFFFFFFF) != crc:
                    mismatch += 1
                for k in e:
                    if k not in fields and k not in ("DataName", "InitValue", "MinValue", "MaxValue"):
                        fields.append(k)
                rows.append((kind, name, crc, e))
                types[kind] += 1

    revival = revival_tags(romfs)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    with open(out, "w", encoding="utf-8", newline="\n") as w:
        w.write("\t".join(["type", "name", "crc32"] + fields + ["Revival"]) + "\n")
        for kind, name, crc, e in rows:
            placed = PLACED.match(name)
            tag = revival.get(placed.group(1), "") if placed else ""
            w.write("\t".join([kind, name, f"{crc:08x}"] + [str(e.get(k, "")) for k in fields] + [tag]) + "\n")

    print(f"{len(rows)} drapeaux -> {out}")
    print("par type :", dict(types))
    print("champs :", fields)
    print("HashValue different du CRC32 du nom :", mismatch)
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(sys.argv[1], sys.argv[2]))
