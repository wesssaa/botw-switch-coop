"""Valeurs de combat lues dans la RomFS de l'utilisateur, pour les coups entre joueurs (pvp.cpp).

Pour chaque arme (Actor/Pack/Weapon_*.sbactorpack) : la puissance d'attaque (bgparamlist, objet
« Attack », parametre « Power ») et le genre d'arme d'apres le nom (Sword, Lsword, Spear, Bow).
Pour chaque piece d'armure (Actor/Pack/Armor_*.sbactorpack) : la defense affichee (objet « Armor »,
« DefenceAddLevel » : 3 pour la tunique hylienne, 5 puis 8 ameliore, comme dans le jeu) et la piece de
base de sa chaine d'amelioration (« NextRankName »), pour ne partager que des pieces non ameliorees.

Ecrit des nombres et des noms d'acteurs, aucun fichier du jeu n'est copie :
  W <nom> <puissance> <genre s|l|p|b>
  A <nom> <defense> <nom de la piece de base>

Usage : python -I tools/build_combat_stats.py <romfs> <sortie : dossier romfs du mod>
         -> <sortie>/botw-coop/combat-stats.txt
"""
import glob
import os
import sys
import zlib

import oead

ATTACK, POWER = zlib.crc32(b"Attack"), zlib.crc32(b"Power")
ARMOR, DEFENCE, NEXT = zlib.crc32(b"Armor"), zlib.crc32(b"DefenceAddLevel"), zlib.crc32(b"NextRankName")
KINDS = {"Sword": "s", "Lsword": "l", "Spear": "p", "Bow": "b"}


def params(path):
    data = open(path, "rb").read()
    if data[:4] == b"Yaz0":
        data = oead.yaz0.decompress(data)
    for f in oead.Sarc(data).get_files():
        if f.name.endswith(".bgparamlist"):
            pio = oead.aamp.ParameterIO.from_binary(bytes(f.data))
            return {k.hash: {p.hash: v.v for p, v in o.params.items()} for k, o in pio.objects.items()}
    return {}


def main(romfs, out):
    pack = os.path.join(romfs, "Actor", "Pack")
    weapons, armors, nxt = [], {}, {}
    for path in sorted(glob.glob(os.path.join(pack, "Weapon_*.sbactorpack"))):
        name = os.path.basename(path).split(".")[0]
        parts = name.split("_")
        kind = KINDS.get(parts[1]) if len(parts) > 2 else None
        if kind is None:
            continue
        power = params(path).get(ATTACK, {}).get(POWER)
        if power is not None and int(power) > 0:
            weapons.append((name, int(power), kind))
    for path in sorted(glob.glob(os.path.join(pack, "Armor_*.sbactorpack"))):
        name = os.path.basename(path).split(".")[0]
        a = params(path).get(ARMOR)
        if not a or DEFENCE not in a:
            continue
        armors[name] = int(a[DEFENCE])
        n = str(a.get(NEXT, ""))
        if n:
            nxt[n] = name
    if not weapons or not armors:
        raise SystemExit(f"aucune arme ou armure lue dans {pack}")

    def base(name):
        seen = 0
        while name in nxt and seen < 8:
            name, seen = nxt[name], seen + 1
        return name

    dest = os.path.join(out, "botw-coop", "combat-stats.txt")
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    with open(dest, "w", encoding="ascii", newline="\n") as f:
        for name, power, kind in weapons:
            f.write(f"W {name} {power} {kind}\n")
        for name in sorted(armors):
            f.write(f"A {name} {armors[name]} {base(name)}\n")
    print(f"{len(weapons)} armes, {len(armors)} pieces d'armure -> {dest} ({os.path.getsize(dest)} octets)")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        print(__doc__)
        sys.exit(2)
    sys.exit(main(*sys.argv[1:]))
