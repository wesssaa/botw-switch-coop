"""Audit des objets de carte lies aux quetes : lesquels doivent rester individuels.

Le groupe 2 de la liste blanche (build_sync_flags.py) partage l'etat des objets places : un objet pris,
detruit ou allume chez l'un est retire chez l'autre. C'est juste pour un minerai ou un ennemi. C'est un
blocage quand l'objet sert a la progression d'une quete qui, elle, n'est pas partagee : la torche de pret
d'Elimith disparaissait chez J2 quand J1 la prenait (NOTES 5.x, 2026-12-04).

Regle (au lieu d'une liste d'identifiants trouves un par un) :
  Un objet de carte reste individuel si son apparition, sa disparition ou son effet depend d'un drapeau
  nomme qui n'est pas partage entre les joueurs. Chaque joueur avance alors sa propre quete avec son
  propre exemplaire. Si le drapeau est partage (progression, Creatures divines...), l'etat reste coherent
  chez les deux et l'objet peut l'etre aussi.

Motifs lus dans les liens des cartes (LinksToObj) et le catalogue GameData :
  apparition : l'objet (ou un membre de son groupe SyncLink) est cree ou supprime par une porte logique
               LinkTag* dont la condition lit un drapeau nomme non partage. Ex. : la torche d'Elimith
               apparait avec le journal du docteur (AncientLabo_AncientDoctor001_Diary).
  effet      : un signal de l'objet aboutit, a travers les portes logiques, a une porte qui ecrit un
               drapeau nomme non partage. Ex. : le fourneau d'Elimith (Open_HatenoLabo).
  evenement  : objet a ramasser (arme, objet, fleches...) marque IsEventAssociated dans GameData et
               non porte par un ennemi : un evenement de quete le reference.
  quantite   : stock place sur le mont de la Foudre. Ruta demande des fleches electriques dans
               l'inventaire et ne reference pas tous leurs placements dans les liens de carte.

Ce qui reste partage malgre tout (sinon la regle retirerait du partage sans eviter de blocage) :
  - les drapeaux non sauvegardes ne sont pas des quetes, ni ceux du monde WM_* (heure, meteo) : le mod
    aligne l'heure sur J1, ces etats sont donc les memes chez les deux ;
  - PHASE : drapeaux poses chez chaque joueur avant de quitter le Plateau ou fixes par le mode de jeu
    (premier atterrissage, cinematique de la premiere tour, mode expert). Les terminaux des tours en
    dependent ; l'activation des tours est partagee et verifiee en jeu ;
  - SHARED_MAPS : sanctuaires (CDungeon) et Creatures divines (MainFieldDungeon). Les deux joueurs y
    resolvent la meme epreuve, dont l'issue est partagee (groupes 1 et 8) : boules de Malice, Fleaux,
    gardiens restent coherents chez les deux ;
  - SHARED_RESULT : entrees des sanctuaires caches. Leur effet (l'acces au sanctuaire) appartient a la
    progression partagee (Enter_/Open_DungeonNNN).

Sortie : un TSV (drapeau, hachage, motif, drapeau de quete en cause, carte, position) lu par
build_sync_flags.py, et l'include C++ des hachages pour le plugin (protection des anciennes listes).
Les fichiers derives du jeu restent dans build/ ; l'include ne contient que des hachages CRC32.

Usage : build\\venv\\Scripts\\python.exe -I tools\\audit_quest_objects.py build\\romfs-1.9.0 build\\romfs-aoc
            build\\gamedata\\flags.tsv build\\gamedata\\quest-local.tsv
            [plugin\\overlay\\source\\program\\quest_local_flags.inc]
"""
import csv
import glob
import os
import re
import sys
import zlib
from collections import Counter, defaultdict

import oead

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import build_sync_flags as bsf  # noqa: E402

MAP_FLAG = re.compile(r"^(MainField|AocField|CDungeon|MainFieldDungeon)_[A-Za-z][A-Za-z0-9_]*_\d+$")
# Liens qui creent ou suppriment l'objet cible.
SPAWN_LINKS = {"Create", "Delete", "MtxCopyCreate"}
# Liens qui ne portent pas de signal logique (reference, camera, LOD, physique...).
PASSIVE_LINKS = {"Reference", "PlacementLOD", "DemoMember", "PhysSystemGroup", "FixedCs", "SyncLink",
                 "ForbidAttention", "Remains", "ModelBind", "Recreate"}
# Objets a ramasser (motif « evenement »).
PICKUP = re.compile(r"^(Weapon_|Item_|Armor_|Obj_[A-Za-z]*Arrow|Obj_ArrowBundle|Obj_KorokNuts|BoarMeat|"
                    r"Mannequin_|Animal_Insect|Obj_DRStone)")
DEPTH = 4
PHASE = {"FirstTouchdown", "MapTower_07_Demo", "AoC_HardMode_Enabled"}
SHARED_MAPS = {"CDungeon", "MainFieldDungeon"}
SHARED_RESULT = re.compile(r"^DgnObj_DungeonEntranceSP(_Far)?$")


def _byml(raw):
    if raw[:4] == b"Yaz0":
        raw = oead.yaz0.decompress(raw)
    return oead.byml.from_binary(raw)


def load_maps(romfs, aoc):
    """{prefixe de carte: [(objet, source)]}. Les HashId sont uniques par type de carte."""
    units = defaultdict(list)

    def add(prefix, data, src):
        for o in data.get("Objs", []) or []:
            if o.get("HashId") is not None:
                units[prefix].append((o, src))

    for base in (romfs, aoc):
        if not base or not os.path.isdir(base):
            continue
        for path in glob.glob(os.path.join(base, "Map", "*", "**", "*.smubin"), recursive=True):
            prefix = os.path.relpath(path, os.path.join(base, "Map")).split(os.sep)[0]
            add(prefix, _byml(open(path, "rb").read()), os.path.relpath(path, base))
        for pack in glob.glob(os.path.join(base, "Pack", "*.pack")):
            if os.path.basename(pack).startswith("Bootup"):
                continue
            try:
                sarc = oead.Sarc(open(pack, "rb").read())
            except Exception:
                continue
            for f in sarc.get_files():
                parts = f.name.split("/")
                if f.name.endswith(".smubin") and len(parts) > 2 and parts[0] == "Map":
                    add(parts[1], _byml(bytes(f.data)), os.path.basename(pack) + ":" + f.name)
    return units


class Graph:
    def __init__(self, objs):
        self.obj = {}
        self.src = {}
        self.out = defaultdict(list)
        self.inc = defaultdict(list)
        for o, src in objs:
            h = int(o["HashId"])
            self.obj[h] = o
            self.src[h] = src
        for h, o in self.obj.items():
            for link in o.get("LinksToObj", []) or []:
                d = int(link["DestUnitHashId"])
                kind = str(link["DefinitionName"])
                self.out[h].append((kind, d))
                self.inc[d].append((kind, h))

    def name(self, h):
        o = self.obj.get(h)
        return str(o["UnitConfigName"]) if o is not None else ""

    def save_flag(self, h):
        o = self.obj.get(h)
        p = (o.get("!Parameters") or {}) if o is not None else {}
        return str(p.get("SaveFlag", "") or "")

    def is_tag(self, h):
        return self.name(h).startswith("LinkTag")

    def sync_group(self, h):
        """L'objet et ceux qui partagent sa porte SyncLink (ils apparaissent ensemble)."""
        group = {h}
        for kind, tag in self.out[h]:
            if kind == "SyncLink":
                group |= {s for k, s in self.inc[tag] if k == "SyncLink"}
        return group


def build_rules(rows):
    """Drapeaux nommes connus et partages (groupes de progression actifs par defaut ou non)."""
    bools = {r["name"] for r in rows if r["type"] == "bool_data" and r["IsSave"] == "True"}
    shared_rx = [rx for g, rx in bsf.RULES if g in (1, 6, 8)]

    def unshared_named(flag):
        return (flag in bools and flag not in PHASE and not flag.startswith("WM_") and not MAP_FLAG.match(flag)
                and not any(rx.match(flag) for rx in shared_rx))
    return unshared_named


def condition_flags(g, tag, unshared, depth=DEPTH, seen=None):
    """Drapeaux nommes non partages lus par une porte logique et les portes qui l'alimentent."""
    seen = seen if seen is not None else {}
    if depth < 0 or depth <= seen.get(tag, -1) or not g.is_tag(tag):
        return set()
    # Un chemin plus court laisse assez d'etapes pour visiter d'autres portes.
    seen[tag] = depth
    found = {g.save_flag(tag)} if unshared(g.save_flag(tag)) else set()
    for kind, src in g.inc[tag]:
        if kind not in PASSIVE_LINKS and g.is_tag(src):
            found |= condition_flags(g, src, unshared, depth - 1, seen)
    return found


def effect_flags(g, h, unshared, depth=DEPTH, seen=None):
    """Drapeaux nommes non partages ecrits par les portes que l'objet alimente."""
    seen = seen if seen is not None else {}
    found = set()
    for kind, dest in g.out[h]:
        if kind in PASSIVE_LINKS or depth <= seen.get(dest, -1) or not g.is_tag(dest):
            continue
        seen[dest] = depth
        if unshared(g.save_flag(dest)):
            found.add(g.save_flag(dest))
        if depth > 0:
            found |= effect_flags(g, dest, unshared, depth - 1, seen)
    return found


def audit(romfs, aoc, rows):
    return audit_units(load_maps(romfs, aoc), rows)


def is_ruta_arrow(actor, position):
    if not actor.startswith("Obj_ElectricArrow_") or position is None:
        return False
    x, y, z = map(float, position)
    # Arbres de la montee, arene du Lynel et promontoire du mont de la Foudre.
    return 3700 <= x <= 4000 and y >= 500 and -700 <= z <= -400


def audit_units(units, rows):
    """units : {prefixe de carte: [(objet BYML ou dict, source)]}. Renvoie {drapeau: (motif, ...)}."""
    by_name = {r["name"]: r for r in rows}
    unshared = build_rules(rows)
    result = {}
    for prefix, objs in units.items():
        if prefix in SHARED_MAPS:
            continue
        g = Graph(objs)
        for h, o in g.obj.items():
            actor = g.name(h)
            flag = f"{prefix}_{actor}_{h}"
            row = by_name.get(flag)
            if row is None or row["type"] != "bool_data" or row["IsSave"] != "True":
                continue
            if actor.startswith(("LinkTag", "Npc_", "TBox_", "Obj_HeartUtuwa_")) or SHARED_RESULT.match(actor):
                continue
            gates = set()
            for member in g.sync_group(h):
                for kind, src in g.inc[member]:
                    if kind in SPAWN_LINKS:
                        gates |= condition_flags(g, src, unshared)
            reason, why = None, set()
            if gates:
                reason, why = "apparition", gates
            else:
                effects = effect_flags(g, h, unshared)
                if effects:
                    reason, why = "effet", effects
                elif (row["IsEventAssociated"] == "True" and PICKUP.match(actor)
                      and str((o.get("!Parameters") or {}).get("EnemyOwnItem", "False")) != "True"
                      and not any(k == "Reference" and g.name(s).startswith("Enemy_") for k, s in g.inc[h])):
                    reason, why = "evenement", {"IsEventAssociated"}
                elif (prefix == "MainField" and unshared("Water_Relic_Step1")
                      and is_ruta_arrow(actor, o.get("Translate"))):
                    reason, why = "quantite", {"Water_Relic_Step1"}
            if reason:
                t = o.get("Translate")
                pos = ",".join(f"{float(x):.1f}" for x in t) if t is not None else ""
                result[flag] = (reason, sorted(why), g.src[h], pos)
    return result


def quest_enemy_ids(result, units):
    """Les messages d'ennemis identifient le placement par son HashId, sans carte."""
    enemies = set()
    for flag in result:
        prefix, actor_and_id = flag.split("_", 1)
        actor, placement_id = actor_and_id.rsplit("_", 1)
        if actor.startswith("Enemy_"):
            enemies.add((prefix, actor, int(placement_id)))

    ids = {placement_id for _, _, placement_id in enemies}
    for prefix, objects in units.items():
        for obj, source in objects:
            placement_id = int(obj["HashId"])
            if placement_id in ids and (prefix, str(obj["UnitConfigName"]), placement_id) not in enemies:
                raise SystemExit(f"identifiant ennemi de quete ambigu : {placement_id:08x} dans {source}")
    return sorted(ids)


def quest_steps(romfs):
    """[(quest, vlag)] : de NextFlag van elke stap, uit Quest/QuestProduct.sbquestpack in TitleBG.pack."""
    with open(os.path.join(romfs, "Pack", "TitleBG.pack"), "rb") as f:
        sarc = oead.Sarc(f.read())
    quests = _byml(bytes(sarc.get_file("Quest/QuestProduct.sbquestpack").data))
    return [(str(q["Name"]), str(s["NextFlag"])) for q in quests for s in q["Steps"] if str(s["NextFlag"])]


def main(romfs, aoc, tsv, out_tsv, out_inc=None):
    with open(tsv, encoding="utf-8") as f:
        rows = list(csv.DictReader(f, delimiter="\t"))
    units = load_maps(romfs, aoc)
    result = audit_units(units, rows)
    enemy_ids = quest_enemy_ids(result, units) if out_inc else None
    os.makedirs(os.path.dirname(os.path.abspath(out_tsv)), exist_ok=True)
    with open(out_tsv, "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n")
        w.writerow(["flag", "crc32", "reason", "quest_flags", "source", "pos"])
        for flag in sorted(result):
            reason, why, src, pos = result[flag]
            w.writerow([flag, f"{zlib.crc32(flag.encode()):08x}", reason, " ".join(why), src, pos])
    # Queststappen voor build_sync_flags.py (groep 5), naast deze lijst.
    with open(os.path.join(os.path.dirname(os.path.abspath(out_tsv)), "quest-steps.tsv"), "w", encoding="utf-8", newline="") as f:
        w = csv.writer(f, delimiter="\t", lineterminator="\n")
        w.writerow(["quest", "flag"])
        w.writerows(quest_steps(romfs))
    if out_inc:
        hashes = sorted({zlib.crc32(flag.encode()) for flag in result})
        with open(out_inc, "w", encoding="utf-8", newline="\n") as f:
            f.write("/* Genere par tools/audit_quest_objects.py : objets de carte individuels (quetes). */\n")
            for name, values in (("QuestLocalFlags", hashes), ("QuestLocalEnemyIds", enemy_ids)):
                f.write(f"constexpr std::uint32_t {name}[] = {{\n")
                for i in range(0, len(values), 6):
                    f.write("    " + ", ".join(f"0x{h:08x}" for h in values[i:i + 6]) + ",\n")
                f.write("};\n")
    reasons = Counter(v[0] for v in result.values())
    actors = Counter(re.sub(r"_\d+$", "", k) for k in result)
    print(f"{len(result)} objets individuels : " + ", ".join(f"{k} {v}" for k, v in sorted(reasons.items())))
    for actor, n in actors.most_common(25):
        print(f"  {n:4d} {actor}")


if __name__ == "__main__":
    main(*sys.argv[1:])
