"""Acteur CoopPlayer : Link sans physique, pour montrer le joueur distant.

Methode (d'apres botw-coop, docs/reverse-engineering.md, « The Link puppet » ; reecrite ici) :
le pack du moine Sheikah (Npc_DungeonPriest001 : IA DemoWaitNpc, dont l'action racine joue la
sequence « Wait ») avec le modele et les animations de Link (PauseMenuPlayer, Player_Animation),
sans physique, attention, chimie ni effets (utilisateurs Dummy). La liste de sequences (ASList)
doit etre triee par nom : le jeu y cherche par dichotomie.

Entrees (RomFS de l'utilisateur, tools/romfs-extract) :
  Actor/Pack/Npc_DungeonPriest001.sbactorpack, Actor/Pack/PauseMenuPlayer.sbactorpack,
  Actor/ActorInfo.product.sbyml, System/Resource/ResourceSizeTable.product.srsizetable
  facultatif : Actor/Pack/Armor_*.sbactorpack (pieces d'armure portees par le partenaire)
  facultatif : Model/Armor_*.sbfres (animations de teinture : sans elles, pas de pieces teintes)
Sortie (dossier romfs du mod, hors git) :
  Actor/Pack/CoopPlayer.sbactorpack, Actor/Pack/CoopGear_<modele>.sbactorpack,
  Actor/ActorInfo.product.sbyml (entrees ajoutees), botw-coop/gear-map.bin,
  System/Resource/ResourceSizeTable.product.srsizetable (entrees ajoutees)

Usage : build\\venv\\Scripts\\python.exe -I tools\\build_puppet.py build\\romfs-1.9.0 build\\deploy\\romfs
"""
import argparse
import os
import struct
import sys
import zlib

import oead
import rstb
import rstb.util

NAME = "CoopPlayer"

# Sequences du pantin : nom de sequence -> clip de Player_Animation.sbfres (un clip chacune).
# Noms de clips d'apres botw-coop (reverse-engineering.md) ; presence verifiee dans la chaine
# de noms de Player_Animation.sbfres de la RomFS 1.9.0 de l'utilisateur (2026-11-13).
SEQUENCES = {
    "Wait": "Nml_Wait",
    "Walk": "Nml_Move_Walk",
    "Run": "Nml_Move_Run",
    "Dash": "Nml_Move_Dash",
    "Fall": "Fall",
    "Glide": "Float_Float_F",
    "Swim": "Swim_Move_Slow_F",
    "SwimWait": "Swim_Wait",
    # Clips lus dans les sequences du vrai joueur (GameROMPlayer, TitleBG.pack) : ClimbMove,
    # ClimbWait, SwimDash (2026-11-13).
    "Climb": "Climb_Wall_Move_U",
    "ClimbWait": "Climb_Wall_Wait_FootL",
    "SwimDash": "Swim_Move_Dash",
    # Attaques et sauts (NOTES 5.59) : sequences CutS1.., CutDash, CutFall, CutJumpSt, BowCharge, BowShoot,
    # Jump, GuardJust du vrai joueur ; clip a une main (epee) de chacune, present dans
    # Player_Animation.sbfres de la RomFS 1.9.0 de l'utilisateur (verifie le 2026-11-15).
    "CutS1": "Sword_Attack_S1",
    "CutS2": "Sword_Attack_S2",
    "CutS3": "Sword_Attack_S3",
    "CutSF": "Sword_Attack_SF",
    "CutDash": "Sword_Attack_Dash",
    "CutFall": "Sword_Attack_Fall",
    "CutJump": "Sword_Attack_Jump_F_St",
    "BowCharge": "Bow_Attack_Charge",
    "BowShoot": "Bow_Attack_Shoot",
    "Jump": "Nml_Move_Run_Jump_FootL",
    "GuardJust": "Shield_Guard_Just",
    # Schild omhoog (ZL) en een klap op het schild (21-12-2026) ; clips in Player_Animation.sbfres 1.9.0.
    "Guard": "Shield_Guard_Wait",
    "GuardHit": "Shield_Guard_Hit",
    # Meer aanvallen (21-12-2026) : draaiaanval, flurry rush, sprong-achterwaarts (Player CutCharge*, CutJustRush, CutNinja).
    "CutCharge": "Sword_Attack_Charge",
    "CutRush": "Sword_Attack_Just_Rush1",
    "CutNinja": "Sword_Attack_Ninja",
    # Surf : Shield_Board_Go2 (present dans Player_Animation.sbfres). Son refus en 5.28 (essais cp7, cp8)
    # venait de la taille de la liste de sequences dans la table des tailles (NOTES 5.59), corrigee.
    "Surf": "Shield_Board_Go2",
    # Geraakt worden en neergaan (20-12-2026) : clips van Player_DamageS/M/L en Player_Dead (GameROMPlayer,
    # TitleBG.pack 1.9.0), richting voor.
    "DamageS": "Nml_Damage_S_F",
    "DamageM": "Nml_Damage_M_F",
    "DamageL": "Nml_Damage_L_F",
    "Dead": "Nml_Die",
    "GetUp": "Nml_Damage_L_F_Standup",  # Player_DamageLStand
    # Per richting van de klap (21-12-2026), zoals Player_DamageS/M/L en Player_DamageLStand kiezen :
    # F voor, B achter, L links, R rechts (remote_actor.cpp DamageNames/GetUpNames).
    **{f"Damage{lvl}_{d}": f"Nml_Damage_{lvl}_{d}" for lvl in "SML" for d in "FBLR"},
    **{f"GetUp_{d}": f"Nml_Damage_L_{d}_Standup" for d in "FBLR"},
    # Rijden, sluipen, glijden, salto/zijsprong/rol (21-12-2026, speltest : "als iemand een wheelie doet moet de ander dat
    # ook zien"). Paardclips in Player_Animation.sbfres ; motorclips in Motorcycle_Animation.sbfres (TitleBG.pack 1.9.0,
    # tweede AddRes van Player.baslist, ook zonder DLC aanwezig). remote_actor.cpp kiest de reeks op de snelheid.
    "HorseWait": "Horse_Wait",
    "HorseG1": "Horse_Move_Gear_1",
    "HorseG2": "Horse_Move_Gear_2",
    "HorseG3": "Horse_Move_Gear_3",
    "HorseTop": "Horse_Move_Gear_Top",
    # Sprong te paard : Link heeft in het spel ook bij topsnelheid de Gear_3-clips (Player.baslist).
    "HorseJump3": "Horse_Jump_Gear_3",
    "HorseJump3S": "Horse_Jump_Gear_3_S",
    "HorseJumpT": "Horse_Jump_Gear_3",
    "HorseJumpTS": "Horse_Jump_Gear_3_S",
    "BikeWait": "Motorcycle_Wait_N",
    "BikeMove": "Motorcycle_Move_F",
    "BikeTop": "Motorcycle_Move_F_TopSpeed",
    "BikeWheelie": "Motorcycle_Wheelie",
    "SneakWait": "Squat_Wait_FootL",
    "Sneak": "Squat_Move_Walk",
    "Slide": "Slide_F_0",
    "BackJump": "Nml_Lockon_Jump_B_St",
    "StepL": "Nml_Lockon_Step_L_St",
    "StepR": "Nml_Lockon_Step_R_St",
    "StepB": "Nml_Lockon_Step_B_St",
    "Roll": "Squat_Step_F",
}

# (snelheid, een keer afspelen) per reeks ; ruiter en paard hebben dezelfde waarden, anders lopen ze uit elkaar
# (Player_HorseRun.bas, Horse_Link_Move_Gear*.bas en Horse_Link_Jump_Gear*.bas van 1.9.0).
CLIP_RATES = {
    "HorseG1": (0.7, False), "HorseG3": (1.4, False), "HorseTop": (1.6, False),
    "HorseJump3": (1.4, True), "HorseJump3S": (1.4, True), "HorseJumpT": (1.6, True), "HorseJumpTS": (1.6, True),
}

# Animatiebestanden van de pop (AddReses van de ASList), zoals Player.baslist van het spel.
ANIM_RESOURCES = ("Player_Animation", "Motorcycle_Animation")

PUPPET_VARIANTS = {"CoopPlayer2": 700000, "CoopPlayerS": 560000}  # nom -> tas (NOTES 5.55)
TRAVERSE_DIST = 99999.0  # ActorInfo traverseDist du pantin et de ses pieces (NOTES 5.90)
CHAMPION_FX_HEAP_EXTRA = 300000  # réserve pour ELink, vérifiée sur les pantins CoopPlayer
INST_SIZE = 700000  # tas de l'acteur ; Link du menu pause : 557256 (ActorInfo 1.9.0). 1200000 ne changeait rien a l'echec du surf (cp8)


def read_sarc(path):
    data = open(path, "rb").read()
    if data[:4] == b"Yaz0":
        data = oead.yaz0.decompress(data)
    return oead.Sarc(data)


# Overgangstijd (Morph, beelden) per reeks, zoals de .bas van Link in GameROMPlayer (21-12-2026 gelezen : Wait 6-8,
# DamageS/M/L 2, Dead 4, CutS1 0-4, Fall 30). Met 0 sprong de pop van en naar een animatie zonder overgang.
def morph_for(name):
    if name.startswith("Damage"):
        return 4.0  # het spel 2 ; bij 15 beelden/s sprong de pop dan in een beeld in de klap (gefilmd 21-12-2026)
    if name.startswith(("Cut", "Bow", "Jump")):
        return 2.0
    if name.startswith(("GetUp", "Dead")):
        return 4.0
    if name in ("GuardJust", "GuardHit"):
        return 1.0
    if name in ("BackJump", "StepL", "StepR", "StepB", "Roll"):
        return 2.0
    if name == "Guard":
        return 4.0
    if name == "Fall":
        return 10.0
    return 6.0  # Wait, lopen, rennen, zwemmen, klimmen, zweven, surfen


def frame_ctrl(el, **values):
    """Extend/FrameCtrl van een element : Rate en StartFrame zijn getallen met komma, AnmLoop een geheel getal."""
    obj = oead.aamp.ParameterObject()
    for key, v in values.items():
        obj.params[key] = oead.aamp.Parameter(oead.S32(v) if key == "AnmLoop" else float(v))
    ctrl = oead.aamp.ParameterList()
    ctrl.objects["FrameCtrl0"] = obj
    extend = oead.aamp.ParameterList()
    extend.lists["FrameCtrl"] = ctrl
    el.lists["Extend"] = extend


def one_clip_as(clip, morph=0.0, rate=None, once=False, shader=None):
    """Fichier AS a un seul element : TypeIndex 67 (clip squelettique, comme les .bas de Link).
    shader = (materiaalclip, beeld) : speelt tegelijk die kleur, stilgezet op dat beeld (TypeIndex 80 met 67 en 62,
    zoals Dm_Npc_*_HeroSoul_Kago_Gift.bas ; Rate 0 zoals Horse_Link_Mane_Collar.bas)."""
    pio = oead.aamp.ParameterIO()
    pio.type = "xml"
    params = oead.aamp.ParameterObject()
    params.params["TypeIndex"] = oead.aamp.Parameter(oead.S32(67))  # entier, comme dans les .bas du jeu (un int Python donne un flottant)
    params.params["FileName"] = oead.aamp.Parameter(oead.FixedSafeString64(clip))
    params.params["Morph"] = oead.aamp.Parameter(float(morph))
    el = oead.aamp.ParameterList()
    el.objects["Parameters"] = params
    ctrl = {}
    if rate is not None:
        ctrl["Rate"] = rate
    if once:
        ctrl["AnmLoop"] = 1
    if ctrl:
        frame_ctrl(el, **ctrl)
    elements = oead.aamp.ParameterList()
    if shader is None:
        elements.lists["Element0"] = el
    else:
        both = oead.aamp.ParameterList()
        both_params, children = oead.aamp.ParameterObject(), oead.aamp.ParameterObject()
        both_params.params["TypeIndex"] = oead.aamp.Parameter(oead.S32(80))
        children.params["Child0"] = oead.aamp.Parameter(oead.S32(1))
        children.params["Child1"] = oead.aamp.Parameter(oead.S32(2))
        both.objects["Parameters"], both.objects["Children"] = both_params, children
        color, color_params = oead.aamp.ParameterList(), oead.aamp.ParameterObject()
        color_params.params["TypeIndex"] = oead.aamp.Parameter(oead.S32(62))
        color_params.params["FileName"] = oead.aamp.Parameter(oead.FixedSafeString64(shader[0]))
        color.objects["Parameters"] = color_params
        frame_ctrl(color, StartFrame=shader[1], Rate=0.0)
        elements.lists["Element0"], elements.lists["Element1"], elements.lists["Element2"] = both, el, color
    pio.lists["Elements"] = elements
    return pio.to_binary()


def as_list():
    pio = oead.aamp.ParameterIO()
    pio.type = "xml"
    add = oead.aamp.ParameterList()
    for i, anim in enumerate(ANIM_RESOURCES):
        res = oead.aamp.ParameterObject()
        res.params["Anim"] = oead.aamp.Parameter(oead.FixedSafeString64(anim))
        add.objects[f"AddRes_{i}"] = res
    defines = oead.aamp.ParameterList()
    for i, name in enumerate(sorted(SEQUENCES)):  # tri par nom obligatoire
        d = oead.aamp.ParameterObject()
        d.params["Name"] = oead.aamp.Parameter(oead.FixedSafeString64(name))
        d.params["Filename"] = oead.aamp.Parameter(oead.FixedSafeString64(f"{NAME}_{name}"))
        defines.objects[f"ASDefine_{i}"] = d
    pio.lists["AddReses"] = add
    pio.lists["ASDefines"] = defines
    return pio.to_binary()


def aslist_size(romfs, table, ours_len):
    """
    Taille de la liste de sequences dans la table des tailles. Celle du Link du menu pause (3808 pour un
    fichier de 740 octets, 10 sequences) ne suffit plus a 22 sequences (1272 octets) : le jeu refusait
    alors de creer l'acteur (essai at1, NOTES 5.59). On garde la meme proportion, plus une marge.
    """
    base = table.get_size("Actor/ASList/PauseMenuPlayer.baslist")
    pack = open(os.path.join(romfs, "Actor", "Pack", "PauseMenuPlayer.sbactorpack"), "rb").read()
    if pack[:4] == b"Yaz0":
        pack = oead.yaz0.decompress(pack)
    pause_len = len(oead.Sarc(pack).get_file("Actor/ASList/PauseMenuPlayer.baslist").data)
    return max(base, -(-base * ours_len // pause_len) + 1024)


def actor_link(template, model_user, as_user=NAME, player_fx=False, *, slink_user="Dummy"):
    pio = oead.aamp.ParameterIO.from_binary(template)
    lt = pio.objects["LinkTarget"]
    for key in ("PhysicsUser", "AttentionUser", "ChemicalUser", "ElinkUser", "XlinkUser"):
        lt.params[key] = oead.aamp.Parameter("Dummy")  # chaine simple, type des champs de l'ActorLink du jeu
    if player_fx:
        lt.params["ElinkUser"] = oead.aamp.Parameter("Player_GameRom")
        lt.params["XlinkUser"] = oead.aamp.Parameter("Player")
    lt.params["SlinkUser"] = oead.aamp.Parameter(slink_user)
    lt.params["ModelUser"] = oead.aamp.Parameter(model_user)
    lt.params["ASUser"] = oead.aamp.Parameter(as_user)  # par defaut, les sequences du pantin (pieces d'armure)
    lt.params["ActorScale"] = oead.aamp.Parameter(1.0)
    return pio.to_binary()


def write_pack(out, actor, files):
    writer = oead.SarcWriter(oead.Endianness.Little)
    for name in sorted(files):
        writer.files[name] = files[name]
    _, pack = writer.write()
    pack = bytes(pack)
    os.makedirs(os.path.join(out, "Actor", "Pack"), exist_ok=True)
    with open(os.path.join(out, "Actor", "Pack", f"{actor}.sbactorpack"), "wb") as f:
        f.write(oead.yaz0.compress(pack))
    return pack


# Pieces d'armure portees (d'apres botw-coop, reverse-engineering.md, « Worn armor » ; reecrit ici) :
# chacune est un acteur Armor_<id>_Head / _Head_B / _Upper / _Lower pose sur Link, dont le pack
# contient une seule liste de modeles. Plusieurs pieces partagent un modele (ameliorations,
# teintures). Un acteur CoopGear_<modele> par modele : le modele de l'armure, les sequences du
# pantin (memes os que Link). Constate sur la RomFS 1.9.0 de l'utilisateur le 2026-11-13 :
# 413 pieces, 116 listes de modeles.
GEAR_NAME_LEN = 48  # octets par nom dans gear-map.bin / weapon-map.bin (zero compris)

# Armes, boucliers, arcs, carquois, fourreaux portes (d'apres botw-coop, reverse-engineering.md,
# « Weapons: binding an actor to a bone » ; reecrit ici) : acteurs Weapon_* poses sur un os de Link,
# un pack = une liste de modeles. Un acteur CoopWeapon_<modele> par modele, que le plugin attache a
# un os du pantin. Les packs a plusieurs listes de modeles sont ecartes (comptes a l'affichage).
KINDS = {
    # prefixe des packs -> (prefixe des acteurs generes, fichier de correspondance, signature)
    "Armor_": ("CoopGear_", "gear-map.bin", b"CGM1"),
    "Weapon_": ("CoopWeapon_", "weapon-map.bin", b"CWM1"),
}


# Voertuig van het spel -> model-acteur onder de pop (plugin vehicle.hpp). De Master Cycle Zero staat
# in de 1.9.0-update (Model/Motorcycle.sbfres), ook zonder DLC 2 in Ryujinx.
# De paraglider speelt zijn eigen clip (Float : doek open en wapperend).
# actor van het spel : (naam bij ons, pack met zijn modellijst, animatiebestand of None, clip)
VEHICLES = {
    "GameROMMotorcycle": ("CoopBike", "GameROMMotorcycle", None, None),
    "PlayerStole2": ("CoopGlider", "Dm_PlayerStole2", "Item_Parastole2", "Float"),
    "PlayerStole2_Vagrant": ("CoopGliderV", "PlayerStole2_Vagrant", "Item_Parastole2_Vagrant", "Float"),
}


# Paard onder de pop (plugin horse.cpp, dat dezelfde namen opbouwt) : lijf, manen, zadel en teugels zijn losse acteurs.
# Alle onderdelen spelen dezelfde clip van Horse_Link_Animation ; hun botten heten en staan als die van het lijf.
HORSE_CLIPS = {  # reeks -> clip ; snelheid volgens CLIP_RATES van de ruiterreeks
    "Wait": ("Wait", "HorseWait"),
    "G1": ("Move_Gear_1", "HorseG1"),
    "G2": ("Move_Gear_2", "HorseG2"),
    "G3": ("Move_Gear_3", "HorseG3"),
    "Top": ("Move_Gear_Top", "HorseTop"),
    "Jump3": ("Jump_Gear_3", "HorseJump3"),
    "Jump3S": ("Jump_Gear_3_S", "HorseJump3S"),
    "JumpT": ("Jump_Gear_Top", "HorseJumpT"),
    "JumpTS": ("Jump_Gear_Top_S", "HorseJumpTS"),
}
HORSE_COATS = 30  # beelden van Horse_Link_Collar_Docile en _Touchy
# Kleur van de manen : 30 beelden per aard, maar maar zes echt verschillende kleuren (Horse_Link_Mane_Animation 1.9.0),
# plus Epona en het paard van Zelda. Volgorde = kleurnummer in horse.cpp (ManeColor).
MANE_COLORS = (("Docile", 0), ("Docile", 5), ("Docile", 9), ("Docile", 15), ("Docile", 29), ("Touchy", 15),
               ("Epona", 0), ("Zelda", 0))


def horse_actors():
    """[(acteur bij ons, acteur van het spel, (materiaalclip, beeld) van het lijf, idem van de manen)]"""
    rows = [(f"CoopHorse_{nature}{k:02d}", "GameRomHorse01", (f"Horse_Link_Collar_{nature}", k), None)
            for nature in ("Docile", "Touchy") for k in range(HORSE_COATS)]
    rows += [(f"CoopHorse_{who}", f"GameRomHorse{who}", (f"Horse_Link_Collar_{who}", 0), None) for who in ("Epona", "Zelda")]
    rows += [("CoopHorse_L", "GameRomHorse00L", None, None), ("CoopHorse_S", "GameRomHorse00S", None, None),
             ("CoopHorse_Bone", "GameRomHorseBone", None, None), ("CoopHorse_Nushi", "GameRomHorseNushi", None, None)]
    for m in range(10):
        src = f"Horse_Link_Mane_{m:02d}" if m else "Horse_Link_Mane"
        rows += [(f"CoopMane_{m:02d}_C{c}", src, None, (f"Horse_Link_Mane_Collar_{kind}", k))
                 for c, (kind, k) in enumerate(MANE_COLORS)]
    rows.append(("CoopMane_00L", "Horse_Link_Mane_00L", None, None))
    for part, ids in (("Saddle", ("00", "01", "02", "03", "04", "05", "06", "10", "00L", "00S")),
                      ("Reins", ("00", "01", "02", "03", "04", "05", "06", "10", "00L"))):
        rows += [(f"Coop{part}_{i}", f"GameRomHorse{part}_{i}", None, None) for i in ids]
    return rows


def horse_as_list(actor, mane):
    pio = oead.aamp.ParameterIO()
    pio.type = "xml"
    add = oead.aamp.ParameterList()
    res = oead.aamp.ParameterObject()
    res.params["Anim"] = oead.aamp.Parameter(oead.FixedSafeString64("Horse_Link_Animation"))
    res.params["RetargetModel"] = oead.aamp.Parameter(oead.FixedSafeString64("Skeleton"))
    add.objects["AddRes_0"] = res
    if mane:
        res = oead.aamp.ParameterObject()
        res.params["Anim"] = oead.aamp.Parameter(oead.FixedSafeString64("Horse_Link_Mane_Animation"))
        add.objects["AddRes_1"] = res
    defines = oead.aamp.ParameterList()
    for i, seq in enumerate(sorted(HORSE_CLIPS)):  # gesorteerd : het spel zoekt binair
        d = oead.aamp.ParameterObject()
        d.params["Name"] = oead.aamp.Parameter(oead.FixedSafeString64(seq))
        d.params["Filename"] = oead.aamp.Parameter(oead.FixedSafeString64(f"{actor}_{seq}"))
        defines.objects[f"ASDefine_{i}"] = d
    pio.lists["AddReses"] = add
    pio.lists["ASDefines"] = defines
    return pio.to_binary()


def model_lists(romfs, prefix):
    """{acteur du jeu: (nom de la liste de modeles, contenu)} pour les packs extraits ; les ecartes ; et
    {acteur du jeu: (animation, nom du .bas, contenu, nom de l'ASList)} des armes a pose « Equiped » (bone_pose)."""
    pack_dir = os.path.join(romfs, "Actor", "Pack")
    pieces, skipped, poses = {}, [], {}
    for fn in sorted(os.listdir(pack_dir)):
        if not fn.startswith(prefix) or not fn.endswith(".sbactorpack"):
            continue
        piece = fn[: -len(".sbactorpack")]
        sarc = read_sarc(os.path.join(pack_dir, fn))
        lists = [f for f in sarc.get_files() if f.name.startswith("Actor/ModelList/")]
        if len(lists) != 1:
            if prefix == "Armor_":
                raise SystemExit(f"{piece} : {len(lists)} listes de modeles (1 attendue)")
            skipped.append((piece, len(lists)))
            continue
        model = lists[0].name[len("Actor/ModelList/"):-len(".bmodellist")]
        pieces[piece] = (model, bytes(lists[0].data))
        if prefix == "Weapon_" and not piece.startswith("Weapon_Bow_"):
            # Arcs ecartes : Weapon_Bow_027 est marque BoneWeapon mais joue l'animation commune des arcs.
            pose = bone_pose(sarc)
            if pose is not None:
                poses[piece] = pose
    return pieces, skipped, poses


# Armes faites d'un morceau d'ennemi (NOTES 5.89, constate sur la RomFS 1.9.0 de l'utilisateur le
# 2026-11-19) : Weapon_Sword_019, Weapon_Sword_020 et Weapon_Lsword_019 ont un modele a squelette et
# leur propre liste de sequences (Break, Equiped, Null). « Equiped » joue le clip Arm_L_Weapon de
# <arme>_Animation, qui replie le bras ; sans lui, le modele reste dans sa pose de repos (bras tendu a
# l'horizontale, vu flottant chez J1 en rb2 a rb5). Leur copie CoopWeapon_ recoit donc une liste de
# sequences a elle : « Wait » (la sequence que joue l'IA du moine, DemoWaitNpc) -> ce .bas « Equiped ».
def bone_pose(sarc):
    files = {f.name: bytes(f.data) for f in sarc.get_files()}
    links = [n for n in files if n.startswith("Actor/ActorLink/")]
    if len(links) != 1:
        return None
    tags = oead.aamp.ParameterIO.from_binary(files[links[0]]).objects.get("Tags")
    # Seules les armes marquees BoneWeapon (les arcs ont tous une sequence « Equiped » et sont bien montres).
    if tags is None or "BoneWeapon" not in [str(p.v) for p in tags.params.values()]:
        return None
    lists = [n for n in files if n.startswith("Actor/ASList/")]
    if len(lists) != 1:
        return None
    pio = oead.aamp.ParameterIO.from_binary(files[lists[0]])
    anims = [str(o.params["Anim"].v) for o in pio.lists["AddReses"].objects.values()]
    for d in pio.lists["ASDefines"].objects.values():
        if str(d.params["Name"].v) != "Equiped":
            continue
        bas_name = f"Actor/AS/{d.params['Filename'].v}.bas"
        if len(anims) == 1 and bas_name in files:
            return anims[0], bas_name, files[bas_name], lists[0]
    return None


def pose_as_list(anim, actor):
    """Liste de sequences d'une copie d'arme-os : son animation, une sequence « Wait »."""
    pio = oead.aamp.ParameterIO()
    pio.type = "xml"
    add = oead.aamp.ParameterList()
    res = oead.aamp.ParameterObject()
    res.params["Anim"] = oead.aamp.Parameter(oead.FixedSafeString64(anim))
    add.objects["AddRes_0"] = res
    defines = oead.aamp.ParameterList()
    d = oead.aamp.ParameterObject()
    d.params["Name"] = oead.aamp.Parameter(oead.FixedSafeString64("Wait"))
    d.params["Filename"] = oead.aamp.Parameter(oead.FixedSafeString64(f"{actor}_Wait"))
    defines.objects["ASDefine_0"] = d
    pio.lists["AddReses"] = add
    pio.lists["ASDefines"] = defines
    return pio.to_binary()


# Teintures (mesure du 2026-11-15 sur la RomFS 1.9.0 de l'utilisateur, NOTES 5.53) : les modeles
# teintables ont une animation de materiau <Emplacement>_ftp (Head, Upper, Lower ; 16 textures
# <...>_Alb.0 a .15) ; l'image k montre <...>_Alb.k pour les 66 materiaux lus. La couleur d'origine
# est l'image 0 (la texture du materiau) ; la valeur d'une armure dans l'inventaire est sa teinture
# (1 a 15, icones UI/StockItem/<piece>.01 a .15). Une piece teinte est montree par un acteur
# CoopGear_<modele>_T<kk> dont la liste de modeles joue cette animation a l'image kk.
DYES = range(1, 16)


def model_anims(romfs, folder):
    """Noms des animations de materiau (FMAA) de Model/<folder>.sbfres ; vide si le fichier manque."""
    path = os.path.join(romfs, "Model", f"{folder}.sbfres")
    if not os.path.exists(path):
        return None
    d = open(path, "rb").read()
    if d[:4] == b"Yaz0":
        d = bytes(oead.yaz0.decompress(d))
    names, p = set(), -1
    while True:
        p = d.find(b"FMAA", p + 1)
        if p < 0:
            return names
        no = struct.unpack_from("<Q", d, p + 0x10)[0]  # nom (entree de la table de chaines : u16 longueur, texte)
        if no + 2 <= len(d):
            n = struct.unpack_from("<H", d, no)[0]
            names.add(d[no + 2:no + 2 + n].decode("ascii", "replace"))


def piece_slot(piece):
    for tail, slot in (("_Head", "Head"), ("_Head_B", "Head"), ("_Upper", "Upper"), ("_Lower", "Lower")):
        if piece.endswith(tail):
            return slot
    return None


def dyed_model_list(data, mat_anim, shader_anim, frame):
    pio = oead.aamp.ParameterIO.from_binary(data)
    ci = pio.objects["ControllerInfo"]
    ci.params["VariationMatAnim"] = oead.aamp.Parameter(oead.FixedSafeString64(mat_anim))
    ci.params["VariationMatAnimFrame"] = oead.aamp.Parameter(oead.S32(frame))
    if shader_anim:
        ci.params["VariationShaderAnim"] = oead.aamp.Parameter(oead.FixedSafeString64(shader_anim))
        ci.params["VariationShaderAnimFrame"] = oead.aamp.Parameter(oead.S32(frame))
    return pio.to_binary()


def model_folder(model_list):
    pio = oead.aamp.ParameterIO.from_binary(model_list)
    return str(pio.lists["ModelData"].lists["ModelData_0"].objects["Base"].params["Folder"].v)


def insert_actor(actors, hashes, entry):
    """Insere une entree ActorInfo a sa place (tri par CRC32 du nom)."""
    name = str(entry["name"])
    if any(a["name"] == name for a in actors):
        raise SystemExit(f"{name} est deja dans ActorInfo")
    crc = zlib.crc32(name.encode())
    pos = next((i for i, h in enumerate(hashes) if (int(h) & 0xFFFFFFFF) > crc), len(hashes))
    actors.insert(pos, entry)
    hashes.insert(pos, oead.U32(crc) if crc > 0x7FFFFFFF else oead.S32(crc))
    return pos, crc


def main(romfs, out, *, experimental_player_audio=False):
    data = open(os.path.join(romfs, "Actor", "ActorInfo.product.sbyml"), "rb").read()
    info = oead.byml.from_binary(oead.yaz0.decompress(data) if data[:4] == b"Yaz0" else data)
    actors, hashes = list(info["Actors"]), list(info["Hashes"])
    by_name = {str(a["name"]): a for a in actors}
    game_player = by_name["GameROMPlayer"]
    slink_user = str(game_player["slink"]) if experimental_player_audio else "Dummy"
    audio_heap = int(game_player["instSize"]) if experimental_player_audio else 0
    monk = read_sarc(os.path.join(romfs, "Actor", "Pack", "Npc_DungeonPriest001.sbactorpack"))
    link = read_sarc(os.path.join(romfs, "Actor", "Pack", "PauseMenuPlayer.sbactorpack"))
    monk_files = {f.name: bytes(f.data) for f in monk.get_files()}
    link_files = {f.name: bytes(f.data) for f in link.get_files()}
    monk_link = monk_files["Actor/ActorLink/Npc_DungeonPriest001.bxml"]

    # Fichiers communs au pantin et aux pieces d'armure : sequences, IA du moine.
    common = {f"Actor/ASList/{NAME}.baslist": as_list()}
    for seq, clip in SEQUENCES.items():
        common[f"Actor/AS/{NAME}_{seq}.bas"] = one_clip_as(clip, morph_for(seq), *CLIP_RATES.get(seq, (None, False)))
    # IA, planning d'IA et parametres generaux du moine, sous leurs noms d'origine (references par l'ActorLink).
    for name in monk_files:
        if name.startswith(("Actor/AIProgram/", "Actor/AISchedule/", "Actor/GeneralParamList/")):
            common[name] = monk_files[name]

    files = dict(common)
    files[f"Actor/ActorLink/{NAME}.bxml"] = actor_link(monk_link, NAME, player_fx=True, slink_user=slink_user)
    files[f"Actor/ModelList/{NAME}.bmodellist"] = link_files["Actor/ModelList/PauseMenuPlayer.bmodellist"]
    pack = write_pack(out, NAME, files)
    # Copies du pantin (NOTES 5.55) : quand le jeu refuse CoopPlayer pour toute la session (etat 3
    # des la 1re image), le plugin essaie ces noms avant le PNJ. Meme contenu, liste de modeles a
    # leur nom ; CoopPlayerS avec un tas plus petit.
    variant_packs = {}
    for variant in PUPPET_VARIANTS:
        vfiles = dict(common)
        vfiles[f"Actor/ActorLink/{variant}.bxml"] = actor_link(monk_link, variant, player_fx=True, slink_user=slink_user)
        vfiles[f"Actor/ModelList/{variant}.bmodellist"] = link_files["Actor/ModelList/PauseMenuPlayer.bmodellist"]
        variant_packs[variant] = write_pack(out, variant, vfiles)

    # Pieces d'armure et armes : meme recette, un acteur par liste de modeles.
    pieces_by_kind, skipped_by_kind = {}, {}
    gear_packs = {}
    dyed_rows = []          # (nom "piece.kk", acteur teint)
    anims_cache = {}
    no_model = set()
    posed = {}              # copie d'arme-os -> (nom de l'ASList du jeu, nom du .bas du jeu), pour les tailles
    for prefix, (actor_prefix, _, _) in KINDS.items():
        pieces, skipped, poses = model_lists(romfs, prefix)
        pieces_by_kind[prefix], skipped_by_kind[prefix] = pieces, skipped
        for piece, (model, data) in sorted(pieces.items()):
            gear = f"{actor_prefix}{model}"
            variants = [(gear, data)]
            slot = piece_slot(piece) if prefix == "Armor_" else None
            if slot is not None:
                folder = model_folder(data)
                if folder not in anims_cache:
                    anims_cache[folder] = model_anims(romfs, folder)
                anims = anims_cache[folder]
                if anims is None:
                    no_model.add(folder)
                elif f"{slot}_ftp" in anims:
                    # Nom sans le suffixe de type : les listes de modeles du jeu ecrivent « Bear_Color » pour
                    # l'animation Bear_Color_ftp d'Animal_Bear.sbfres (Animal_Bear_B, image 1). Avec « Head_ftp »,
                    # rien ne changeait a l'image (essai dy2).
                    shader = slot if f"{slot}_fsp" in anims else None
                    for k in DYES:
                        dyed = f"{gear}_T{k:02d}"
                        dyed_rows.append((f"{piece}.{k:02d}", dyed))
                        variants.append((dyed, dyed_model_list(data, slot, shader, k)))
            for name, mlist in variants:
                if name in gear_packs:
                    continue
                if len(name) >= GEAR_NAME_LEN:
                    raise SystemExit(f"nom trop long : {name}")
                pose = poses.get(piece)
                if pose is not None:
                    anim, bas_name, bas, src_list = pose
                    gfiles = {k: v for k, v in common.items() if not k.startswith(("Actor/AS/", "Actor/ASList/"))}
                    gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name, as_user=name)
                    gfiles[f"Actor/ASList/{name}.baslist"] = pose_as_list(anim, name)
                    gfiles[f"Actor/AS/{name}_Wait.bas"] = bas
                    posed[name] = (src_list, bas_name)
                else:
                    gfiles = dict(common)
                    gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name)
                gfiles[f"Actor/ModelList/{name}.bmodellist"] = mlist
                gear_packs[name] = (piece, model, write_pack(out, name, gfiles))
    # Voertuigen onder de pop (motor) : alleen het model van het voertuig van het spel, zelfde recept
    # als een wapen. De plugin (vehicle.cpp) zet het elke beeld op de plek die de partner doorgeeft.
    vehicle_as = []         # voertuigen met een eigen sequentielijst, voor de groottes
    for piece, (name, src_pack, anim, clip) in VEHICLES.items():
        path = os.path.join(romfs, "Actor", "Pack", f"{src_pack}.sbactorpack")
        if not os.path.exists(path) or piece not in by_name:
            print(f"ATTENTION : {piece} absent de {romfs}, pas de {name}")
            continue
        sarc = read_sarc(path)
        lists = [f for f in sarc.get_files() if f.name.startswith("Actor/ModelList/")]
        if len(lists) != 1:
            raise SystemExit(f"{piece} : {len(lists)} listes de modeles (1 attendue)")
        model = lists[0].name[len("Actor/ModelList/"):-len(".bmodellist")]
        gfiles = dict(common)
        gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name)
        if anim is not None:
            gfiles = {k: v for k, v in common.items() if not k.startswith(("Actor/AS/", "Actor/ASList/"))}
            gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name, as_user=name)
            gfiles[f"Actor/ASList/{name}.baslist"] = pose_as_list(anim, name)
            gfiles[f"Actor/AS/{name}_Wait.bas"] = one_clip_as(clip)
            vehicle_as.append(name)
        gfiles[f"Actor/ModelList/{name}.bmodellist"] = bytes(lists[0].data)
        gear_packs[name] = (piece, model, write_pack(out, name, gfiles))
    # Paard van de partner : zelfde recept, met een eigen korte sequentielijst.
    horse_as, horse_missing = [], set()
    for name, piece, coat, mane_color in horse_actors():
        path = os.path.join(romfs, "Actor", "Pack", f"{piece}.sbactorpack")
        if not os.path.exists(path) or piece not in by_name:
            horse_missing.add(piece)
            continue
        lists = [f for f in read_sarc(path).get_files() if f.name.startswith("Actor/ModelList/")]
        if len(lists) != 1:
            raise SystemExit(f"{piece} : {len(lists)} modellijsten (1 verwacht)")
        model = lists[0].name[len("Actor/ModelList/"):-len(".bmodellist")]
        gfiles = {k: v for k, v in common.items() if not k.startswith(("Actor/AS/", "Actor/ASList/"))}
        gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name, as_user=name)
        gfiles[f"Actor/ASList/{name}.baslist"] = horse_as_list(name, mane_color is not None)
        for seq, (clip, rider) in HORSE_CLIPS.items():
            gfiles[f"Actor/AS/{name}_{seq}.bas"] = one_clip_as(clip, morph_for(rider), *CLIP_RATES.get(rider, (None, False)),
                                                              shader=mane_color)
        mlist = bytes(lists[0].data)
        if coat is not None:  # Epona en Zelda hebben geen textuurclip (_ftp), alleen shaderwaarden
            anim, frame = coat
            mlist = dyed_model_list(mlist, anim if anim.endswith(("Docile", "Touchy")) else "", anim, frame)
        gfiles[f"Actor/ModelList/{name}.bmodellist"] = mlist
        gear_packs[name] = (piece, model, write_pack(out, name, gfiles))
        horse_as.append(name)
    if horse_missing:
        print(f"LET OP : ontbreekt in {romfs}, dus niet te zien bij de partner : {sorted(horse_missing)}")
    if no_model:
        print(f"ATTENTION : modeles absents de {romfs}\\Model, pas de teintures pour : {sorted(no_model)}")

    # ActorInfo : entree du moine, avec le modele de Link et un tas plus grand ; tri par CRC32 du nom.
    monk_entry = by_name["Npc_DungeonPriest001"]
    link_entry = by_name["PauseMenuPlayer"]
    entry = oead.byml.Hash({k: v for k, v in monk_entry.items()})
    for k in ("bfres", "mainModel", "aabbMin", "aabbMax", "boundingForTraverse"):
        entry[k] = link_entry[k]
    for k in ("actorScale", "elink", "slink", "xlink", "rigidBodyCenterY"):
        if k in entry:
            del entry[k]
    entry["name"] = NAME
    entry["instSize"] = oead.S32(INST_SIZE)
    # Distance de retrait (NOTES 5.90) : l'entree du moine n'a pas de traverseDist ; le pantin cree a plus de
    # ~140 m du joueur etait detruit aussitot (essais rn5 a rn12, cq*, rb*, wa1), jamais de pres. Valeur prise
    # parmi celles du jeu (99999 : Enemy_SiteBoss_*, DgnObj_RemainsTerminalBody_A).
    entry["traverseDist"] = oead.F32(TRAVERSE_DIST)
    puppet = oead.byml.Hash({k: v for k, v in entry.items()})
    # L'ActorLink et l'ActorInfo doivent tous deux désigner l'utilisateur ELink du vrai Link.
    for k in ("elink", "xlink"):
        puppet[k] = game_player[k]
    if experimental_player_audio:
        puppet["slink"] = slink_user
    puppet["instSize"] = oead.S32(max(INST_SIZE + CHAMPION_FX_HEAP_EXTRA, audio_heap))
    pos, crc = insert_actor(actors, hashes, puppet)
    for variant, inst in PUPPET_VARIANTS.items():
        ventry = oead.byml.Hash({k: v for k, v in puppet.items()})
        ventry["name"] = variant
        ventry["instSize"] = oead.S32(max(inst + CHAMPION_FX_HEAP_EXTRA, audio_heap))
        insert_actor(actors, hashes, ventry)
    # Pieces d'armure et armes : meme entree, avec l'archive de modeles et le modele principal de la piece.
    for gear, (piece, model, _) in gear_packs.items():
        gentry = oead.byml.Hash({k: v for k, v in entry.items()})
        for k in ("bfres", "mainModel", "aabbMin", "aabbMax", "boundingForTraverse"):
            if k in by_name[piece]:
                gentry[k] = by_name[piece][k]
        gentry["name"] = gear
        insert_actor(actors, hashes, gentry)
    info["Actors"], info["Hashes"] = actors, hashes
    os.makedirs(os.path.join(out, "Actor"), exist_ok=True)
    with open(os.path.join(out, "Actor", "ActorInfo.product.sbyml"), "wb") as f:
        f.write(oead.yaz0.compress(oead.byml.to_binary(info, big_endian=False, version=2)))

    # Table des tailles : le calculateur de rstb n'estime pas les fichiers AAMP ; on prend la taille
    # du fichier modele du jeu de meme structure (en plus grand), ou le calcul pour le pack lui-meme.
    table = rstb.util.read_rstb(os.path.join(romfs, "System", "Resource", "ResourceSizeTable.product.srsizetable"), be=False)
    calc = rstb.SizeCalculator()
    sizes = {
        f"Actor/Pack/{NAME}.bactorpack": max(2 * calc.calculate_file_size_with_ext(pack, False, ".bactorpack"), 65536),
        f"Actor/ActorLink/{NAME}.bxml": table.get_size("Actor/ActorLink/Npc_DungeonPriest001.bxml"),
        f"Actor/ModelList/{NAME}.bmodellist": table.get_size("Actor/ModelList/PauseMenuPlayer.bmodellist"),
        f"Actor/ASList/{NAME}.baslist": aslist_size(romfs, table, len(common[f"Actor/ASList/{NAME}.baslist"])),
    }
    for variant, vpack in variant_packs.items():
        sizes[f"Actor/Pack/{variant}.bactorpack"] = max(2 * calc.calculate_file_size_with_ext(vpack, False, ".bactorpack"), 65536)
        sizes[f"Actor/ActorLink/{variant}.bxml"] = sizes[f"Actor/ActorLink/{NAME}.bxml"]
        sizes[f"Actor/ModelList/{variant}.bmodellist"] = sizes[f"Actor/ModelList/{NAME}.bmodellist"]
    one_as = table.get_size("Actor/AS/PauseMenuPlayer_Lift.bas")
    for seq in SEQUENCES:
        sizes[f"Actor/AS/{NAME}_{seq}.bas"] = one_as
    for gear, (piece, model, gpack) in gear_packs.items():
        sizes[f"Actor/Pack/{gear}.bactorpack"] = max(2 * calc.calculate_file_size_with_ext(gpack, False, ".bactorpack"), 65536)
        sizes[f"Actor/ActorLink/{gear}.bxml"] = sizes[f"Actor/ActorLink/{NAME}.bxml"]
        base_size = table.get_size(f"Actor/ModelList/{model}.bmodellist")
        if gear.endswith(tuple(f"_T{k:02d}" for k in DYES)):
            # Liste teinte : un peu plus longue (noms d'animation) ; on ajoute l'ecart et une marge.
            grown = len(pieces_by_kind["Armor_"][piece][1])
            mlist = oead.Sarc(gpack).get_file(f"Actor/ModelList/{gear}.bmodellist").data
            base_size += max(0, len(mlist) - grown) + 256
        sizes[f"Actor/ModelList/{gear}.bmodellist"] = base_size
    for gear, (src_list, bas_name) in posed.items():
        # Notre liste (1 sequence) est plus courte que celle de l'arme (3) : la taille de celle-ci suffit.
        ours = len(oead.Sarc(gear_packs[gear][2]).get_file(f"Actor/ASList/{gear}.baslist").data)
        src = read_sarc(os.path.join(romfs, "Actor", "Pack", f"{gear_packs[gear][0]}.sbactorpack")).get_file(src_list)
        if ours > len(src.data):
            raise SystemExit(f"{gear} : liste de sequences plus longue que celle du jeu ({ours} > {len(src.data)})")
        sizes[f"Actor/ASList/{gear}.baslist"] = table.get_size(src_list)
        sizes[f"Actor/AS/{gear}_Wait.bas"] = table.get_size(bas_name)
    for name in vehicle_as:
        # Een sequentie, korter dan de lijst van Link in het pauzemenu : zijn grootte is ruim genoeg.
        sizes[f"Actor/ASList/{name}.baslist"] = table.get_size("Actor/ASList/PauseMenuPlayer.baslist")
        sizes[f"Actor/AS/{name}_Wait.bas"] = one_as
    for name in horse_as:
        # Ruim genoeg : 9 reeksen tegen 53 in Horse_Link.baslist ; one_as is groter dan de .bas met 80 + 67 + 62 van het spel.
        sizes[f"Actor/ASList/{name}.baslist"] = table.get_size("Actor/ASList/Horse_Link.baslist")
        sizes[f"Actor/ModelList/{name}.bmodellist"] += 256  # namen van de vachtclip
        for seq in HORSE_CLIPS:
            sizes[f"Actor/AS/{name}_{seq}.bas"] = one_as
    for name, size in sizes.items():
        if size <= 0:
            raise SystemExit(f"taille inconnue pour {name}")
        table.set_size(name, size)
    os.makedirs(os.path.join(out, "System", "Resource"), exist_ok=True)
    rstb.util.write_rstb(table, os.path.join(out, "System", "Resource", "ResourceSizeTable.product.srsizetable"), be=False)

    # Correspondance piece -> acteur a montrer : signature, u32 n, n x u32 CRC32 du nom de piece (tries),
    # n x nom d'acteur sur GEAR_NAME_LEN octets. Lue par le plugin (content:/botw-coop/<fichier>).
    for prefix, (actor_prefix, map_name, magic) in KINDS.items():
        pieces = pieces_by_kind[prefix]
        if not pieces:
            continue
        rows = [(zlib.crc32(p.encode()), f"{actor_prefix}{m}") for p, (m, _) in pieces.items()]
        if prefix == "Armor_":
            # Pieces teintes : cle = CRC32 de "<piece>.<kk>" (le plugin l'envoie a la place de la piece).
            rows += [(zlib.crc32(key.encode()), actor) for key, actor in dyed_rows]
        rows.sort()
        if len({c for c, _ in rows}) != len(rows):
            raise SystemExit(f"collision de CRC32 entre deux pieces ({prefix})")
        blob = magic + struct.pack("<I", len(rows))
        blob += b"".join(struct.pack("<I", c) for c, _ in rows)
        blob += b"".join(g.encode().ljust(GEAR_NAME_LEN, b"\0") for _, g in rows)
        os.makedirs(os.path.join(out, "botw-coop"), exist_ok=True)
        with open(os.path.join(out, "botw-coop", map_name), "wb") as f:
            f.write(blob)

    print(f"{NAME} : pack de {len(files)} fichiers ({len(pack)} octets), entree ActorInfo n.{pos} (crc {crc:08x})")
    for prefix, (actor_prefix, map_name, _) in KINDS.items():
        n_actors = sum(1 for g in gear_packs if g.startswith(actor_prefix))
        print(f"{prefix}* : {len(pieces_by_kind[prefix])} acteurs du jeu, {n_actors} acteurs {actor_prefix}*, "
              f"ecartes {skipped_by_kind[prefix]}")
    print(f"teintures : {len(dyed_rows)} pieces teintes ({len(dyed_rows) // len(DYES)} pieces teintables)")
    print(f"paard : {len(horse_as)} acteurs (CoopHorse_*, CoopMane_*, CoopSaddle_*, CoopReins_*)")
    print(f"armes-os avec pose « Equiped » : {sorted(posed)}")
    print(f"{len(sizes)} tailles en tout")
    for name, size in list(sizes.items())[:len(SEQUENCES) + 7]:
        print(f"  {size:8} {name}")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Construit localement les acteurs du mod.")
    parser.add_argument("romfs")
    parser.add_argument("out")
    parser.add_argument("--experimental-player-audio", action="store_true",
                        help="assigne le SLink natif de Link aux pantins dans un profil de developpement")
    args = parser.parse_args()
    sys.exit(main(args.romfs, args.out, experimental_player_audio=args.experimental_player_audio))
