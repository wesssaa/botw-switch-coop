"""Liste blanche des drapeaux partages, generee depuis le catalogue tools/gamedata_names.py.

Seuls les booleens sauvegardes sont candidats (et modifiables par le programme, sauf groupe 1). Chacun est
classe dans un groupe ; le plugin ne partage que les drapeaux du fichier, et seulement les
groupes actives (romfs/botw-coop.txt : share_groups=...).

Groupes :
  1 progression : sanctuaires trouves / ouverts / termines (Enter_, Open_, Clear_DungeonNNN),
                  Creatures divines liberees (Clear_Remains*), tours (MapTower_NN). Prefixes d'apres
                  botw-coop (README, « Shared progress »), verifies sur les noms du catalogue.
                  Ook de fonteinen (RevivalGreatFairy1-5) : het geld is gedeeld, dus een keer betalen (fountain_rules.hpp).
  2 objets de carte : un drapeau par objet place (nom termine par son HashId) dans les cartes
                  MainField, AocField, CDungeon (sanctuaires), MainFieldDungeon : objets ramasses,
                  coffres, ennemis tues, caisses, minerais... (ce que le mod partageait deja).
                  Sans les PNJ ni les portes logiques LinkTag*.
  3 portes logiques LinkTag* des cartes (etat d'enigmes et d'evenements) : classees, non actives
                  par defaut, a essayer sanctuaire par sanctuaire.
  4 coffres (TBox_*) des cartes : non actifs par defaut, chaque joueur ouvre son propre coffre et
                  en recoit le contenu (demande de l'utilisateur, 2026-11-15). share_groups=1,2,4 pour
                  qu'un coffre ouvert par l'un le soit aussi chez l'autre.
  5 queststappen (NextFlag van elke stap in Quest/QuestProduct.sbquestpack, quest-steps.tsv) : gedeeld sinds
                  nl.7.11 (wens van de gebruiker, 22-12-2026). De regels, met reden, staan bij quest_step_shared.
                  Objecten op de kaart die van een quest afhangen blijven per speler (quest-local.tsv) : zo houdt
                  ieder zijn eigen exemplaar en ontbreekt er nooit een voorwerp.
  6 Koroks (MainField_Npc_HiddenKorok*) : partages (actif par defaut), et celui qui recoit le Korok
                  trouve par l'autre recoit aussi sa graine (plugin, recompenses pour les deux,
                  2026-11-16). Ils etaient dans le groupe 1 ; ils ne sont pas retenus par la garde de
                  la paravoile.
  7 receptacles de coeur poses dans les cartes (<carte>_Obj_HeartUtuwa_*, dont les 4 des Creatures
                  divines) : non actifs par defaut, chacun ramasse le sien (sinon celui ramasse par
                  l'un disparaissait chez l'autre). share_groups=...,7 pour les partager.
  9 objets uniques poses dans les cartes, qui ne reviennent jamais (ResetType 0) : armes, boucliers et arcs
                  uniques, recipients d'endurance (Obj_StaminaUtuwa), paquets de fleches. Non actifs par
                  defaut : chacun ramasse le sien (sinon celui pris par l'un disparaissait pour toujours chez
                  l'autre ; demande de l'utilisateur, 2026-12-20). share_groups=...,9 pour les partager.
  8 enigmes des Creatures divines (Remains<Wind|Water|Fire|Electric>_*, sauvegardes : portes, volets,
                  fissures, raccourcis, premieres rotations...) : partages (actif par defaut), comme la
                  progression. Sans les petites cles (SmallKey*, chacun ramasse les siennes) ; les rotations
                  (RemainsWind_RotLeft...) ne sont pas sauvegardees par le jeu et restent hors liste.

 10 voorwerpen op de kaart die vanzelf terugkomen (fruit, paddenstoelen, planten, erts, dieren, vaten, potten,
                  winkelspullen) : gedeeld op het moment zelf, maar niet blijvend bewaard. Het spel zet hun vlag zelf
                  terug, buiten de bloedmaan om ; bewaard op de server verdwenen ze bij elk laden opnieuw en bleef
                  de wereld op den duur leeg (speelsessie van 22-12-2026).

Format de sortie (petit-boutiste) : "CSF1", u32 nombre, nombre x u32 hachage trie, nombre x u8 groupe.
Les objets de carte lies a une quete non partagee restent individuels (quest-local.tsv, produit par
tools/audit_quest_objects.py, lu par defaut a cote du catalogue).

Usage : python -I tools\\build_sync_flags.py build\\gamedata\\flags.tsv build\\deploy\\romfs\\botw-coop\\sync-flags.bin
            [build\\gamedata\\quest-local.tsv]
"""
import csv
import os
import re
import struct
import sys
from collections import Counter

MAPS = r"(MainField|AocField|CDungeon|MainFieldDungeon)"
RULES = [
    (1, re.compile(r"^(Enter|Open|Clear)_Dungeon\d{3}$")),
    (1, re.compile(r"^Clear_Remains[A-Za-z]+$")),
    (1, re.compile(r"^MapTower_\d+$")),
    (1, re.compile(r"^RevivalGreatFairy[1-5]$")),
    (6, re.compile(r"^MainField_Npc_HiddenKorok[A-Za-z]*_\d+$")),
    (3, re.compile(r"^" + MAPS + r"_LinkTag[A-Za-z]*_\d+$")),
    (4, re.compile(r"^" + MAPS + r"_TBox_[A-Za-z0-9_]*_\d+$")),
    (7, re.compile(r"^" + MAPS + r"_Obj_HeartUtuwa_[A-Za-z0-9_]*_\d+$")),
    (8, re.compile(r"^Remains(Wind|Water|Fire|Electric)_(?!SmallKey)[A-Za-z0-9_]+$")),
    (2, re.compile(r"^" + MAPS + r"_(?!Npc_)(?!LinkTag)[A-Za-z][A-Za-z0-9_]*_\d+$")),
]

# Groupe 9 : objet unique (ne revient jamais, ResetType 0) ; teste avant les regles ci-dessus.
UNIQUE = re.compile(r"^" + MAPS + r"_(?:Weapon_[A-Za-z]+_\d{3}|Obj_StaminaUtuwa[A-Za-z0-9_]*|Obj_ArrowBundle[A-Za-z0-9_]*"
                    r"|Obj_BombArrow[A-Za-z0-9_]*)_\d+$")


# Groep 10 : het spel laat het voorwerp zelf terugkomen, na een tijdje (label in ActorInfo, kolom Revival van
# gamedata_names.py), om middernacht (ResetType 3) of met de Berggod (ResetType 4).
REGROWS = ("RevivalRandom", "RevivalRandomForDrop")


def regrows(r):
    return r.get("ResetType") in ("3", "4") or (r.get("ResetType") == "0" and r.get("Revival") in REGROWS)


def group_of(r):
    if r.get("ResetType") == "0" and UNIQUE.match(r["name"]) and r["IsProgramWritable"] == "True":
        return 9
    for g, rx in RULES:
        if rx.match(r["name"]) and (g == 1 or r["IsProgramWritable"] == "True"):
            return 10 if g == 2 and regrows(r) else g
    return 0


# Jamais partages : l'epee de legende (Weapon_Sword_070) posee sur la carte. Retiree du socle chez l'un,
# elle disparaissait chez l'autre (objet de carte « pris », groupe 2), qui ne pouvait plus l'obtenir.
# Chacun la retire dans son monde (comme les receptacles, un chacun). Socle : MainField F-2, HashId
# 2427157272 (431,7 ; 250,5 ; -2111,0).
# Chaque joueur utilise son terminal d'entree, y compris ceux de fin d'epreuve,
# obtient sa rune et telecharge la carte de la Creature sur son propre terminal.
# Les quatre Fléaux des Créatures jouent leur mort locale avant la libération.
EXCLUDE = re.compile(
    r"^(?:" + MAPS + r"_Weapon_Sword_070|MainField_DgnObj_EntranceTerminal(?:_A_01|SP)"
    r"|MainField_FldObj_DownloadTerminal_A_0[12]"  # volgt zijn toren (flags.cpp, RepairTerminals)
    r"|CDungeon_DgnObj_DownloadTerminal_A_01|MainFieldDungeon_FldObj_DownloadTerminal_A_01"
    r"|MainFieldDungeon_Enemy_SiteBoss_(?:Bow|Spear|Lsword|Sword))_\d+$"
)

# Objets lies aux quetes non partagees : lus dans quest-local.tsv (tools/audit_quest_objects.py, regles
# dans son en-tete et dans NOTES). Cas deja rencontres en jeu, que l'audit doit toujours retrouver :
# la torche de pret du laboratoire d'Elimith (flamme bleue), le fourneau qu'elle allume.
KNOWN_QUEST_OBJECTS = {"MainField_Weapon_Sword_043_1046727917", "MainField_TwnObj_AncientReactorCoreOff_A_01_1862424862"}


def load_quest_local(path):
    if not os.path.isfile(path):
        raise SystemExit(f"{path} absent : lancer d'abord tools/audit_quest_objects.py")
    with open(path, encoding="utf-8") as source:
        names = {r["flag"] for r in csv.DictReader(source, delimiter="\t")}
    missing = KNOWN_QUEST_OBJECTS - names
    if missing:
        raise SystemExit(f"audit des objets de quete incomplet, manquent : {sorted(missing)}")
    return names

# Quests die per speler blijven :
# - FirstTower : heeft al een eigen regeling (flags.cpp, CompleteSharedFirstTower) ;
# - TutorialDungeon : uitleg in de eerste schrijn, elke keer opnieuw ;
# - Gaman (Eventide) en 100enemy (Proef van het Zwaard) : het spel neemt je hele tas af en geeft hem aan het eind terug ;
#   een stap die van buiten komt kan dat onderbreken ;
# - minispellen : beginnen telkens opnieuw, hun vlaggen gaan aan en uit.
QUEST_LOCAL = re.compile(r"^(?:FirstTower|TutorialDungeon|Gaman|100enemy|MiniGame.*"
                         r"|(?:ShieldofKolog|SunazarashiRace|GoronCamp|Gerudo_CarryIce)_mini)$")
# Het einde van het spel hoort bij wie Ganon zelf versloeg ; de zeehondenrace begint na opgeven opnieuw ;
# het Meesterzwaard trekt ieder zelf.
QUEST_STEP_LOCAL = {"GanonQuest_Finished", "SunazarashiRace_Activated", "Get_MasterSword_Finish"}
# Zonder het merk IsOneTrigger, maar in 1.9.0 zet alleen Demo347_3 hem aan (Naboris verslagen) en niets hem uit. Zonder deze stap blijft
# het gevecht bij de ander openstaan (relic_steps.hpp). Een V1.3 bij de ander kent hem niet en slaat hem over.
QUEST_STEP_EXTRA = {"Electric_Relic_Invasion"}


def quest_step_shared(quest, r):
    """Alleen stappen die bewaard worden en niet teruggaan. Het spel zegt dat zelf (IsOneTrigger : gaat een keer aan) ;
    zonder dat merk alleen begin en einde van de quest, geen tussenstand als « bezig », « mislukt » of « opnieuw »."""
    if QUEST_LOCAL.match(quest) or r["name"] in QUEST_STEP_LOCAL:
        return False
    if r["type"] != "bool_data" or r["IsSave"] != "True" or r.get("ResetType") != "0":
        return False
    return r["name"] in QUEST_STEP_EXTRA or r.get("IsOneTrigger") == "True" or re.search(r"_(?:Activated|Finish|Finished)$", r["name"]) is not None


def load_quest_steps(path, by_name):
    if not os.path.isfile(path):
        print(f"LET OP : {path} ontbreekt, queststappen worden niet gedeeld")
        return set()
    with open(path, encoding="utf-8") as source:
        steps = [(r["quest"], r["flag"]) for r in csv.DictReader(source, delimiter="\t")]
    return {flag for quest, flag in steps if flag in by_name and quest_step_shared(quest, by_name[flag])}


# Drapeaux lus par le plugin pour ses gardes (jamais partages eux-memes).
GUARDS = ["IsGet_PlayerStole2", "FirstTouchdown"]


def main(tsv, out, quest_local=None):
    with open(tsv, encoding="utf-8") as source:
        rows = list(csv.DictReader(source, delimiter="\t"))
    by_name = {r["name"]: r for r in rows}
    local = load_quest_local(quest_local or os.path.join(os.path.dirname(tsv), "quest-local.tsv"))
    kept_local = 0
    quest_steps = load_quest_steps(os.path.join(os.path.dirname(tsv), "quest-steps.tsv"), by_name)
    # Booleens sauvegardes. Les groupes 2 et 3 exigent aussi IsProgramWritable ; pas le groupe 1 :
    # les tours (MapTower_NN) ne sont posees que par un evenement (IsProgramWritable = False).
    cands = [r for r in rows if r["type"] == "bool_data" and r["IsSave"] == "True"]
    chosen, per_group, samples = {}, Counter(), {}
    for r in cands:
        if EXCLUDE.match(r["name"]):
            continue
        if r["name"] in local:
            kept_local += 1
            continue
        g = group_of(r) or (5 if r["name"] in quest_steps else 0)
        if g:
            h = int(r["crc32"], 16)
            if h in chosen and chosen[h] != g:
                raise SystemExit(f"collision de hachage : {r['name']}")
            chosen[h] = g
            per_group[g] += 1
            samples.setdefault(g, []).append(r["name"])
    for name in GUARDS:
        if name not in by_name:
            raise SystemExit(f"drapeau de garde absent du catalogue : {name}")

    hashes = sorted(chosen)
    os.makedirs(os.path.dirname(out) or ".", exist_ok=True)
    with open(out, "wb") as f:
        f.write(b"CSF1" + struct.pack("<I", len(hashes)))
        f.write(struct.pack(f"<{len(hashes)}I", *hashes))
        f.write(bytes(chosen[h] for h in hashes))

    print(f"{len(cands)} candidats, {len(hashes)} retenus -> {out} ({os.path.getsize(out)} octets), "
          f"{kept_local} objets de quete gardes individuels")
    for g in sorted(per_group):
        print(f"  groupe {g} : {per_group[g]}  ex. {samples[g][:3]}")
    left = Counter(re.sub(r"_\d+$", "", r["name"]).split("_")[0] for r in cands if int(r["crc32"], 16) not in chosen)
    print("non retenus (premier mot) :", left.most_common(12))
    return 0


if __name__ == "__main__":
    if len(sys.argv) not in (3, 4):
        print(__doc__)
        sys.exit(2)
    sys.exit(main(*sys.argv[1:]))
