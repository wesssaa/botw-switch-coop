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
    # Attaques et sauts (NOTES 5.59) : sequences CutS1.., CutDash, CutFall, CutJumpSt,
    # Jump, GuardJust du vrai joueur ; clip a une main (epee) de chacune, present dans
    # Player_Animation.sbfres de la RomFS 1.9.0 de l'utilisateur (verifie le 2026-11-15).
    "CutS1": "Sword_Attack_S1",
    "CutS2": "Sword_Attack_S2",
    "CutS3": "Sword_Attack_S3",
    "CutSF": "Sword_Attack_SF",
    "CutDash": "Sword_Attack_Dash",
    "CutFall": "Sword_Attack_Fall",
    "CutJump": "Sword_Attack_Jump_F_St",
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
    "HorseBack": "Horse_Move_Back",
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
    "SneakRun": "Squat_Move_Run",
    "Slide": "Slide_F_0",
    "BackJump": "Nml_Lockon_Jump_B_St",
    "StepL": "Nml_Lockon_Step_L_St",
    "StepR": "Nml_Lockon_Step_R_St",
    "StepB": "Nml_Lockon_Step_B_St",
    "Roll": "Squat_Step_F",
    # nl.7.11 (na de eerste echte speelsessie) : de rest van wat Link kan. Clips uit de .bas van GameROMPlayer 1.9.0.
    # Schildsurfen : in de lucht, opstappen, springen, landen, afstappen, draaiaanval op het schild.
    "SurfAir": "Shield_Board_Fall_Loop",
    "SurfOn": "Shield_Board_ON",
    "SurfJump": "Shield_Board_Jump",
    "SurfLand": "Shield_Board_Land",
    "SurfOff": "Shield_Board_OFF",
    "SurfSpin": "Shield_Board_Attack",
    # Ladder, duwen, kou, hitte, uitgeput, bevroren, gehurkt met de boog.
    "LadderL": "Ladder_Up_FootL",
    "LadderR": "Ladder_Up_FootR",
    "LadderDown": "Ladder_Down",
    "LadderWait": "Ladder_Wait_FootL",
    "LadderEd": "Ladder_Up_Ed_FootL",
    "Push": "Push_Roll_Walk_ShoulderR",
    "Cold": "Nml_Cold_Wait",
    "Hot": "Nml_Hot_Wait",
    "Tired": "Nml_Tired_Wait",
    "Frozen": "Nml_Damage_Freeze",
    "SneakAim": "Squat_Bow_Wait",
    # Klimmen, zwemmen, vallen, gooien, kist, koken, fluiten.
    "ClimbJump": "Climb_Wall_Jump_U_FootL",
    "ClimbJumpL": "Climb_Wall_Jump_L_FootL",
    "ClimbJumpR": "Climb_Wall_Jump_R_FootR",
    "ClimbSlip": "Climb_Slip_FootL",
    "ClimbDown": "Climb_Wall_DownToWall",
    "WallDash": "Wall_Dash_FootL",
    "LadderLand": "Ladder_DownToWait",
    "LadderJump": "Ladder_Jump_FootL",
    "ClimbEd": "Climb_Wall_Ed_Edge_L",
    "ClimbOff": "Climb_Jump_Off_FootL",
    "SwimJump": "Swim_Jump_St",
    "SwimEd": "Swim_Ed_Edge_0cm",
    "SwimSpin": "Swim_Attack",
    "Dive": "Swim_Dive_St",
    "LandHard": "Nml_Damage_Land",
    "LandHardUp": "Nml_Damage_Land_Stand",
    "ChestKick": "Demo_Get_Kick_TreasureBox",
    "ChestOpen": "Demo_Get_Unlock_Treasurebox",
    "Get": "Nml_Get",
    "CookGood": "Demo_Get_Cooking_Good",
    "CookBad": "Demo_Get_Cooking_Bad",
    "CookGreat": "Demo_Get_Cooking_VeryGood",
    "Unfreeze": "Freeze_Break",
    "DoorPush": "Door_Push_L",
    # Tillen en gooien (steen of ton, bom), Sheikah Slate.
    "LiftUp": "Lift_Up_Rock",
    "LiftUpBomb": "Lift_Up_Bomb",
    "LiftThrow": "Lift_Throw_Rock",
    "LiftThrowBomb": "Lift_Throw_Bomb",
    "LiftPut": "Lift_Put_Rock",
    "LiftPutBomb": "Lift_Put_Bomb",
    "RuneUse": "Item_IceMaker_Start_F_HandL",
    # nl.7.11, tweede ronde ("alle animaties die bij de ander gebeuren moet ik ook zien") : praten, eten, Slate, rest.
    "Eat": "Eat_Normal",
    "Take": "Take_LR",
    "Land": "Nml_Wait_Land",
    "Stagger": "Nml_Stagger_U",
    "TiredEnd": "Nml_Tired_Wait_Ed",
    "GuardBreak": "Shield_Guard_Break",
    "Hurt": "Nml_Damage_Wait",
    "Unsteady": "Nml_Wait_Unsteady",
    "LookAround": "Nml_Lookaround",
    "Talk": "Nml_Talk",
    "TalkHello": "Nml_Talk_Hello",
    # Zitten bij het vuur, opstaan en koken : clips uit filmpjes die in TitleBG.pack zitten (ANIM_RESOURCES). Link gaat zitten en
    # blijft op het laatste beeld ; bij het koken stapt hij naar de pan en houdt zijn handen op.
    "Sit": "Demo007_1-C01-Link-A-0",
    "SitEnd": "Demo007_1-C02-Link-A-0",
    "Cook": "C01-Link-A-0",
    "TalkYes": "Nml_Talk_Yes",
    "TalkShy": "Nml_Talk_Embarrass",
    "TalkWow": "Nml_Talk_Surprise",
    "TalkGive": "Nml_Talk_HoldOut",
    "TalkLong": "Nml_Talk_Talk_L",
    "TalkShort": "Nml_Talk_Talk_S",
    "TalkSlate": "Nml_Talk_SheikPad_Show_On",
    "TalkSlateOff": "Nml_Talk_SheikPad_Show_Off",
    **{f"TalkShow_{k}": f"Nml_Talk_Weapon_Show_{w}" for k, w in (("S", "Sword"), ("L", "Lsword"), ("P", "Spear"), ("B", "Bow"))},
    "PadLook": "Demo_Common_SheikPad_LookPad",
    "PadPicture": "Demo_Common_SheikPad_LookPicture_Loop",
    "PadSet": "Demo_Common_SheikPad_Set",
    "PadSetOff": "Demo_Common_SheikPad_SetOff",
    "PadTouch": "Demo_Common_SheikPad_Touch",
    "PadTouchOff": "Demo_Common_SheikPad_TouchOff",
    "PadLoad": "Demo_Common_SheikPad_DownLoad",
    "PadOff": "Equip_Conductor_Off",
    "SelfCam": "SelfCameraPose_RaiseHandL",
    "Warp": "Demo_Warp_Nml",
    "PotPut": "Lift_Put_Pouch_L",
    "DoorSlideL": "Door_Slide_L",
    "DoorSlideR": "Door_Slide_R",
    "ClimbD": "Climb_Wall_Move_D",
    "ClimbL": "Climb_Wall_Move_L",
    "ClimbR": "Climb_Wall_Move_R",
    "WallOff": "Climb_WallOff_ToWait_FootL",
    "Waterfall": "Swim_Waterfall_Up",
    "WaterfallJump": "Swim_Waterfall_Jump",
    "SwimDead": "Swim_Die",
    "SurfStagger": "Shield_Board_Stagger_Slope_0",
    "Seal": "WakeBoard_Normal",
    "SealOn": "WakeBoard_ON",
    "HorseSoothe": "Horse_Move_Soothe",
    "HorseRodeo": "Horse_Rodeo",
    "BikeJump": "Motorcycle_Jump_St",
    # V1.1 : paraglider (stil, achteruit, opzij, open, dicht), motor (bocht, omdraaien, slip, schuin glijden, gas), bochten en
    # stilstaan op het schild, een trede op. Keuze : puppet_pose.hpp.
    **{f"Glide{k}": f"Float_Float{c}" for k, c in (("N", ""), ("B", "_B"), ("L", "_L"), ("R", "_R"))},
    "GlideOn": "Equip_Float_On",
    "GlideOff": "Equip_Float_Off",
    "GlideOnF": "Equip_Float_On_Fall",  # in een snelle val (Player_ParaEquipOn.bas : sneller dan 0,6 m per beeld)
    **{f"BikeMove{d}": f"Motorcycle_Move_{d}" for d in "LR"},
    **{f"BikeTop{d}": f"Motorcycle_Move_{d}_TopSpeed" for d in "LR"},
    **{f"Bike{k}{d}": f"Motorcycle_{k}_{d}" for k in ("Turn", "Drift", "Wheelie") for d in "LR"},
    "BikeSlide": "Motorcycle_Slide_N",
    "BikeSlideL": "Motorcycle_Slide_N_Steer_L",
    "BikeSlideR": "Motorcycle_Slide_N_Steer_R",
    "BikeBoost": "Motorcycle_DashWait",
    "SurfN": "Shield_Board_Wait",
    "SurfL": "Shield_Board_Go_Curve2_L",
    "SurfR": "Shield_Board_Go_Curve2_R",
    "StairUp": "Nml_Stair_50cm_FootL",
    # Deel 2 : schuin klimmen en springen, zwemmen, rollen, uit stand springen, achteruit glijden, flurry rush, paard aansporen,
    # boomtop, smalle rand, zandrob, Zora.
    **{f"Climb{d}": f"Climb_Wall_Move_{d}" for d in ("UL", "UR", "DL", "DR")},
    "ClimbJumpUL": "Climb_Wall_Jump_UL_FootL",
    "ClimbJumpUR": "Climb_Wall_Jump_UR_FootR",
    "SwimFast": "Swim_Move_Fast_F",
    **{f"Swim{k}{d}": f"Swim_Move_{c}_F_Curve_{d}" for k, c in (("", "Slow"), ("Fast", "Fast")) for d in "LR"},
    "SwimBack": "Swim_Lockon_Move_B",
    **{f"SwimSide{d}": f"Swim_Lockon_Move_{d}" for d in "LR"},
    **{f"Roll{d}": f"Squat_Step_{d}" for d in "BLR"},
    "SneakBack": "Squat_Lockon_Move_B",
    **{f"SneakSide{d}": f"Squat_Lockon_Move_{d}" for d in "LR"},
    "JumpUp": "Nml_Wait_Jump",
    "SlideB": "Slide_B_0",
    **{f"CutRush{n}": f"Sword_Attack_Just_Rush{n}" for n in range(2, 6)},
    **{f"CutRush{n}_P": f"Spear_Attack_Just_Rush{n}" for n in range(2, 8)},
    "CutRush2_L": "Lsword_Attack_Just_Rush2",
    **{f"HorseSpur{n}": f"Horse_Move_Gear_{n}_Go" for n in (1, 2, 3)},
    "HorseCalm": "Horse_Rodeo_Soothe",
    "TreeTop": "Climb_Tree_Top_Sharp_FootL",
    "TreeTopEd": "Climb_Tree_Ed_Sharp",
    "TreeTurn": "Climb_Tree_Turn_Sharp_R180_FootL",
    "LadderDownSt": "Ladder_Down_St",
    **{f"Unsteady{k}": f"Nml_Move_{k}_Unsterdy" for k in ("Walk", "Run")},
    **{f"Seal{d}": f"WakeBoard_Normal_{d}" for d in "LR"},
    "SealNG": "WakeBoard_NG",
    "ZoraRide": "Horse_Move_Gear_Top",
    "LookLock": "Demo_Nml_Lockon_Lookaround",
    "PadPictureOff": "Demo_Common_SheikPad_LookPicture_Off",
    # Lopen, rennen en sprinten op (U) en af (D) een helling (Player_Move.bas : clips voor 45 graden).
    **{f"{k}{d}": f"Nml_Move_{c}_{d}45" for k, c in (("Walk", "Walk_Slope"), ("Run", "Run_Slope"), ("Dash", "Dash")) for d in "UD"},
    # Op- en afstappen (nl.7.12), per kant : L links, R rechts, LF en RF schuin voor, F voor, B achter, U van boven. In die clips
    # staat de plek van Link stil op het zadel ; de heup begint ernaast (zie puppet_pose.hpp, RideOnCode).
    **{f"RideOn{k}": f"Horse_Rideon_WaitHorse_Ed_{c}" for k, c in (("L", "L90"), ("R", "R90"), ("LF", "L45"), ("RF", "R45"), ("F", "F"), ("B", "B"))},
    "RideOnU": "Horse_Rideon_WaitHorse_U",
    **{f"BikeOn{k}": f"Motorcycle_Rideon_WaitMotorcycle_{c}" for k, c in (("L", "Ed_L90"), ("R", "Ed_R90"), ("B", "Ed_B"), ("U", "U"))},
    "RideOffL": "Horse_Dismount_L90",
    "RideOffR": "Horse_Dismount_R90",
    "RideOffB": "Horse_Dismount_B",
    "BikeOffL": "Motorcycle_Dismount_L90",
    "BikeOffR": "Motorcycle_Dismount_R90",
    # Van het zadel springen (hurken, afzet), steigeren, botsen, uitglijden, dood op het paard, motor in de lucht.
    "RideReady": "Horse_Jump_Charge",
    "RideJump": "Horse_Jump_St",
    "BikeReady": "Motorcycle_Jump_Charge",
    "HorseRear": "Horse_Courbette_Gear_3",
    "HorseCrash": "Horse_Crash",
    "HorseSlip": "Horse_Move_Slip",
    "RideDead": "Nml_Die_Horse_L",
    "BikeFall": "Motorcycle_Fall_N",
    "BikeLand": "Motorcycle_Land_N",
    # Rust : gapen, uitrekken, spierballen (Player_Wait.bas) en handen afvegen (Player_SquatWait.bas).
    "IdleYawn": "Random_Nml_Wait_Nemui",
    "IdleStretch": "Random_Nml_Wait_RelaxUpper",
    "IdleFlex": "Random_Nml_Wait_Kinnikujiman",
    "SneakWipe": "Random_Squat_Wait_WipeHand_FootL",
    # Remmen, neerkomen na een zijsprong, salto of glijpartij.
    "Brake": "Nml_Move_Run_Brake_FootL",
    "BrakeDash": "Nml_Move_Dash_Brake_FootL",
    **{f"StepEd{d}": f"Nml_Lockon_Step_{d}_Ed" for d in "BLR"},
    "BackJumpEd": "Nml_Lockon_Jump_B_Ed",
    "SlideEd": "Slide_Land_F",
    # Ton, en potten of een Kokko, in plaats van de steen of de bom.
    "LiftUpBarrel": "Lift_Up_Barrel",
    "LiftThrowBarrel": "Lift_Throw_Barrel",
    "LiftPutBarrel": "Lift_Put_Barrel",
    "LiftUpPot": "Lift_Up_Pot",
    "LiftThrowPot": "Lift_Throw_Pot",
    "LiftPutPot": "Lift_Put_Pot",
    # Slagen per wapensoort : _L tweehandig, _P speer (zonder staart : zwaard). puppet_pose.hpp, WeaponCuts.
    "CutJust": "Sword_Attack_Just",
    "CutLand": "Sword_Attack_Jump_F_Ed",
    "CutFallLand": "Sword_Attack_Fall_Ed",
    "Catch": "Sword_Throw_Catch",
    "Catch_L": "Lsword_Throw_Catch",
    "CutS1_L": "Lsword_Attack_S1",
    "CutSF_L": "Lsword_Attack_SF",
    "CutDash_L": "Lsword_Attack_Dash",
    "CutFall_L": "Lsword_Attack_Jump",
    "CutJump_L": "Lsword_Attack_Jump",
    "CutLand_L": "Lsword_Attack_Jump_Land",
    "CutFallLand_L": "Lsword_Attack_Jump_Land",
    "CutCharge_L": "Lsword_Attack_Charge",
    "CutRush_L": "Lsword_Attack_Just_Rush1",
    "CutNinja_L": "Lsword_Attack_Ninja",
    "CutJust_L": "Lsword_Attack_Just",
    "CutS1_P": "Spear_Attack_S1",
    "CutS2_P": "Spear_Attack_S2",
    "CutS3_P": "Spear_Attack_S2",
    "CutSF_P": "Spear_Attack_SF",
    "CutDash_P": "Spear_Attack_Dash",
    "CutFall_P": "Spear_Attack_Fall",
    "CutJump_P": "Spear_Attack_Jump_D30",
    "CutLand_P": "Spear_Attack_Jump_F_Ed",
    "CutFallLand_P": "Spear_Attack_Fall_Ed",
    "CutCharge_P": "Spear_Attack_Charge_Rush",
    "CutRush_P": "Spear_Attack_Just_Rush1",
    "CutNinja_P": "Spear_Attack_Ninja",
    "CutJust_P": "Spear_Attack_Just",
    "Spin": "Lsword_Charge_Wait",  # tweehandig wapen : blijven ronddraaien zolang de knop vast is
    # Deel 3 : bochten (lopen en paard), van een helling rollen, neerkomen in de loop, onderaan de ladder, snelle zandrob.
    **{f"{k}{d}": f"Nml_Move_{c}{d}{n}180" for k, c, n in (("Run", "Run_Curve_", ""), ("Dash", "Dash_Curve_", "_")) for d in "LR"},
    **{f"Horse{k}{d}": f"Horse_Move_Gear_{c}_Curve_{d}" for k, c in (("G1", "1"), ("G2", "2"), ("G3", "3"), ("Top", "Top")) for d in "LR"},
    "Rolling": "Rolldown",
    "LandRun": "Nml_Move_Run_Land_ToRun_FootL",
    "LadderSt": "Ladder_Up_Ready_St",
    "LadderDownEd": "Ladder_Down_Ed_FootL",
    **{f"SealFast{d}": f"WakeBoard_Fast{'_' + d if d else ''}" for d in ("", "L", "R")},
    # Deel 4 : stoppen met de voet die voor staat, hurken en weer rechtop, op de plek draaien met de boog. "Rest" : als Wait, maar
    # dan om lijf en kleren samen op beeld 0 te laten beginnen (remote_actor.cpp).
    **{f"RunEnd{d}": f"Nml_Move_Run_Ed_{d}" for d in "LR"},
    "SneakUp": "Squat_Wait_To_Nml_Wait_FootL",
    "SneakDown": "Nml_Wait_To_Squat_Wait",
    **{f"SneakTurn{d}": f"Squat_Bow_Turn_{d}" for d in "LR"},
    "Rest": "Nml_Wait",
}
# Gezicht (sleuf 1 van het lijf ; Player_Face*.bas) : reeks -> (botten, textuur van ogen en mond, met de ogen knipperen).
# plugin puppet_look.hpp kiest.
FACES = {
    **{f"Face{k}": (f"Face_{c}", f"Face_{c}", True) for k, c in (("Normal", "Default"), ("Battle", "Battle"), ("Serious", "Serious"),
       ("Smile", "Smile"), ("Cold", "Cold"), ("Hot", "Hot"), ("Tired", "Tired"))},
    **{f"Face{k}": (f"Face_{c}", f"Face_{c}", False) for k, c in (("Pain", "Damage_S"), ("PainL", "Damage_L"), ("Panic", "Panic"),
       ("Eat", "Eat_Normal"), ("Yawn", "Random_Nml_Wait_Nemui"), ("Stretch", "Random_Nml_Wait_RelaxUpper"),
       ("Flex", "Random_Nml_Wait_Kinnikujiman"), ("Wipe", "Random_Squat_Wait_WipeHand_FootL"), ("Look", "Lookaround"),
       ("Shy", "Talk_Embarrass"), ("Unsteady", "Wait_Unsteady"))},
    "FaceDead": ("Face_Dead", "Face_Damage_S", False),
    "FaceGet": ("Face_Default", "Face_Get", False),
    "FaceWow": ("Face_Talk_Surprise", None, False),
}
# Huid (sleuf 2 ; Player_SkinColor.bas) : blauw van de kou en terug.
SKINS = {"SkinCold": "SkinColor_Cold_On", "SkinNormal": "SkinColor_Cold_Off"}
SEQUENCES.update({name: bones for name, (bones, _, _) in FACES.items()})
SEQUENCES.update(SKINS)

# Houdingen van het bovenlijf : reeks -> (clip, botgroep). Bij de echte Link lopen de benen door (de houding staat in een
# eigen sleuf) ; de pop heeft maar een sleuf voor het hele lichaam. Daarom per houding : <naam> (stil, de clip zelf) en
# <naam>Walk / <naam>Run (benen van het lopen, bovenlijf van de houding ; blended_as). anim_state.cpp StanceSequence kiest.
# Botgroepen : BoneBlender van het spel (Actor/ASSetting in Bootup.pack), zoals Player_GrabPouchUpper.bas.
STANCES = {
    "Carry": ("Lift_Up_Rock", "Lift"),
    "CarryBomb": ("Lift_Up_Bomb", "Lift"),
    "CarryItem": ("Lift_Lift_Pouch_Few", "Lift"),
    "CarryBarrel": ("Lift_Up_Barrel", "Lift"),
    "CarryPot": ("Lift_Up_Pot", "Lift"),
    "Scope": ("Item_Scope_Ready", "Upper"),
    "Whistle": ("Horse_Call", "Upper"),            # fluiten : bij Link in sleuf 1, de benen lopen door (whistle sprint)
    "Throw_S": ("Sword_Throw_Charge", "Upper"),    # wapen gooien : arm naar achteren (WeaponThrowCharge)
    "Throw_L": ("Lsword_Throw_Charge", "Upper"),
    "Throw_P": ("Spear_Throw_Charge", "Upper"),
}
STANCE_LEGS = {"Walk": "Nml_Move_Walk", "Run": "Nml_Move_Run"}
SEQUENCES.update({name: clip for name, (clip, _) in STANCES.items()})
# reeks -> (clip van de benen, clip van het bovenlijf, botgroep)
BLENDS = {name + move: (legs, clip, group) for name, (clip, group) in STANCES.items() for move, legs in STANCE_LEGS.items()}
BLENDS["WhistleDash"] = ("Nml_Move_Dash", "Horse_Call", "Upper")
BLENDS["AimAir"] = ("Fall", "Bow_Attack_Charge", "Upper")
BLENDS["ShotAir"] = ("Fall", "Bow_Attack_Shoot", "Upper")
BLENDS["SneakAimWalk"] = ("Squat_Move_Walk", "Bow_Attack_Charge", "Upper")
BLENDS["SneakWhistle"] = ("Squat_Wait_FootL", "Horse_Call_Squat", "Upper")
BLENDS["SneakWhistleWalk"] = ("Squat_Move_Walk", "Horse_Call_Squat", "Upper")
BLENDS["SneakShot"] = ("Squat_Bow_Wait", "Bow_Attack_Shoot", "Upper")
# Lichte klap terwijl hij hurkt of rijdt : alleen het bovenlijf (Player_SquatDamage.bas en Player_DamageSUpper.bas).
BLENDS.update({f"{air}_{act}": (legs, clip, "Upper") for air, legs in (("Surf", "Shield_Board_Go2"), ("SurfAir", "Shield_Board_Fall_Loop"))
               for act, clip in (("Aim", "Bow_Attack_Charge"), ("Shot", "Bow_Attack_Shoot"))})
BLENDS["ZoraCut"] = ("Horse_Move_Gear_Top", "Spear_Attack_Horse_L30_D40", "Upper")
BLENDS["SneakHit"] = ("Squat_Wait_FootL", "Nml_Damage_S_F", "Upper")
BLENDS["RideHit"] = ("Horse_Move_Gear_2", "Nml_Damage_S_F", "Upper")
BLENDS["BikeHit"] = ("Motorcycle_Move_F", "Nml_Damage_S_F", "Upper")

# Bewegingen van het bovenlijf (een keer) die Link ook lopend doet : zelfde drie vormen. Zij beginnen vooraan.
SHOTS = {
    "RuneUse": "Item_IceMaker_Start_F_HandL",
    "GuardHit": "Shield_Guard_Hit",
    "HitUp": "Nml_Damage_S_F",
    "EquipNone": "Equip_Empty_On_Natural",         # grijpt naar een wapen dat er niet is
    "SlateOn": "Equip_Item_L_On", "SlateOff": "Equip_Item_L_Off",  # Sheikah Slate van de riem en terug
    "Toss_S": "Sword_Throw_Throw", "Toss_L": "Lsword_Throw_Throw", "Toss_P": "Spear_Throw_Throw",
    **{f"EquipOn_{k}": f"Equip_{w}_On_Natural" for k, w in (("S", "Sword"), ("L", "Lsword"), ("P", "Spear"), ("B", "Bow"))},
    **{f"EquipOff_{k}": f"Equip_{w}_Off_Natural" for k, w in (("S", "Sword"), ("L", "Lsword"), ("P", "Spear"), ("B", "Bow"))},
}
SEQUENCES.update(SHOTS)
BLENDS.update({name + move: (legs, clip, "Upper") for name, clip in SHOTS.items() for move, legs in STANCE_LEGS.items()})

# Houdingen waarbij Link naar zijn doel blijft kijken (ZL, boog, schild, runes) : de benen gaan vooruit, achteruit en opzij.
# <naam> stil, <naam>W? lopend en <naam>R? rennend met ? = F, B, L of R (Player_MoveAttention.bas).
AIMED = {
    "Lock": None,
    "Lock_S": "Sword_Lockon_Wait", "Lock_L": "Lsword_Lockon_Wait", "Lock_P": "Spear_Lockon_Wait", "Lock_B": "Bow_Lockon_Wait",
    "Guard": "Shield_Guard_Wait",
    "Aim": "Bow_Attack_Charge",
    "Shot": "Bow_Attack_Shoot",
    "Load": "Bow_Attack_Load",                     # nieuwe pijl uit de koker
    "Rune": "Item_IceMaker_Ready",                 # Sheikah Slate vooruit : Stasis, Cryonis, bom laten ontploffen
    "Magnesis": "MagneCatch_Wait",
}
AIMED_LEGS = {"": "Nml_LockonBattle_Wait",
              **{f"{m}{d}": f"Nml_Lockon_{w}_{d}" for m, w in (("W", "Walk"), ("R", "Run")) for d in "FBLR"}}
# Op de plek draaien (Player_TurnAttention.bas) ; anders gleden zijn voeten rond terwijl hij richtte.
TURN_LEGS = {f"T{d}": f"Nml_LockonBattle_Turn_{d}" for d in "LR"}
TURNING = ("Lock", "Lock_S", "Lock_L", "Lock_P", "Lock_B", "Guard", "Aim", "Rune")
for name, clip in AIMED.items():
    for move, legs in {**AIMED_LEGS, **(TURN_LEGS if name in TURNING else {})}.items():
        if clip is None:
            SEQUENCES[name + move] = legs
        else:
            BLENDS[name + move] = (legs, clip, "Upper")
# Magnesis omhoog en omlaag (Player_MagneCatchWait.bas) : daar loopt Link alleen bij.
BLENDS.update({f"Magnesis{d}{move}": (legs, f"MagneCatch_Wait_{d}", "Upper") for d in "UD" for move, legs in AIMED_LEGS.items() if not move.startswith("R")})
# Zware slag opladen (CutChargeMove en CutChargeMoveLower) : eigen benen, alleen lopend.
for name, clip in (("Charge_S", "Sword_Charge_Wait"), ("Charge_L", "Lsword_Uchiwa_Charge_Wait"), ("Charge_P", "Spear_Charge_Wait")):
    BLENDS.update({name + move: (f"Charge_Move_{legs}", clip, "Upper")
                   for move, legs in (("", "N"), ("WF", "F"), ("WB", "B"), ("WL", "L"), ("WR", "R"))})

# Wapen in de hand bij gewoon staan, lopen en sluipen : armen van het wapen (Player_WaitUpper.bas en Player_MoveUpper.bas).
HELD = {"S": ("A_Pose_Sword_Wait", "ArmR"), "L": ("A_Pose_Lsword_Wait", "ArmLR"), "P": ("A_Pose_Spear_Wait", "ArmLR"),
        "B": ("A_Pose_Bow_Wait", "ArmLR")}
for base in ("Wait", "Walk", "Run", "Dash", "SneakWait", "Sneak", "SneakRun", "WalkU", "WalkD", "RunU", "RunD", "DashU", "DashD",
             "SneakBack", "SneakSideL", "SneakSideR", "RunL", "RunR", "DashL", "DashR", "RunEndL", "RunEndR",
             "SneakUp", "SneakDown"):
    BLENDS.update({f"{base}_{k}": (SEQUENCES[base], clip, group) for k, (clip, group) in HELD.items()})
    # Brandende fakkel of ander brandend wapen in een hand : omhoog (zelfde twee .bas en Player_SquatMoveUpper.bas, tak "Burn").
    BLENDS[f"{base}_F"] = (SEQUENCES[base], "A_Pose_Squat_Sword_Wait_Burn" if base.startswith("Sneak") else "A_Pose_Sword_Wait_Burn", "ArmR")
# Tweehandig wapen of speer die brandt : ook omhoog (zelfde tak). Alleen rechtuit ; in een bocht of op een helling houdt hij dit aan.
for base in ("Wait", "Walk", "Run", "Dash", "SneakWait", "Sneak", "SneakRun"):
    BLENDS.update({f"{base}_F{k}": (SEQUENCES[base], f"A_Pose_{'Squat_' if base.startswith('Sneak') else ''}{w}_Wait_Burn", "ArmLR")
                   for k, w in (("L", "Lsword"), ("P", "Spear"))})

# Te paard en op de motor : bovenlijf op de gang van het paard (horse.cpp HorseSequence leest het deel voor de _).
RIDING = {"Aim": "Bow_Attack_Charge", "Shot": "Bow_Attack_Shoot", "Whistle": "Horse_Call", "CutS": "Sword_Attack_Horse_R",
          "CutL": "Lsword_Attack_Horse_R", "CutP": "Spear_Attack_Horse_R30"}
for gait in ("HorseWait", "HorseG1", "HorseG2", "HorseG3", "HorseTop", "BikeWait", "BikeMove", "BikeTop"):
    BLENDS.update({f"{gait}_{act}": (SEQUENCES[gait], clip, "Upper") for act, clip in RIDING.items()})
    # Zware slag opladen in het zadel : wapen klaar (Player_CutChargeWaitHorseRide.bas).
    BLENDS.update({f"{gait}_Charge{k}": (SEQUENCES[gait], f"{w}_Charge_{'Horse' if gait.startswith('Horse') else 'Motorcycle'}_Wait", "Upper")
                   for k, w in (("S", "Sword"), ("L", "Lsword"), ("P", "Spear"))})
SEQUENCES.update({name: legs for name, (legs, _, _) in BLENDS.items()})
# Beeld waarop een clip begint : de tilclips worden op hun laatste beeld vastgehouden (Player_GrabWait.bas).
CLIP_STARTS = {"Lift_Up_Rock": 30.0, "Lift_Up_Bomb": 13.0, "Lift_Up_Barrel": 30.0, "Lift_Up_Pot": 13.0,
               "Item_IceMaker_Start_F_HandL": 18.0, "Lsword_Attack_S1": 9.0,
               "Equip_Float_On": 4.0, "Equip_Float_On_Fall": 4.0,
               # Zitten en opstaan : zijn heup is al onderweg als de melding komt (anim_state.cpp, EventPose).
               "Demo007_1-C01-Link-A-0": 12.0, "Demo007_1-C02-Link-A-0": 22.0,
               # Opstappen begint op beeld 10 (Player_RideonWaitHorse.bas) ; van voren 4.
               **{f"Horse_Rideon_WaitHorse_Ed_{k}": 10.0 for k in ("L90", "R90", "L45", "R45", "B")}, "Horse_Rideon_WaitHorse_Ed_F": 4.0,
               # Afstappen : de melding komt als de heup al beweegt (beeld 4 of 5), de plek loopt twee beelden achter.
               **{f"{k}_Dismount_{d}90": 2.0 for k in ("Horse", "Motorcycle") for d in "LR"}}
# Laatste beeld : daarna zet de clip Link naast het paard neer. De pop wacht daar tot zijn plek echt zakt (remote_actor.cpp).
SEQUENCE_ENDS = {name: 17.0 for name in ("RideOffL", "RideOffR", "BikeOffL", "BikeOffR")}
# Wie al loopt of rijdt terwijl de boog gespannen is, begint niet telkens opnieuw met spannen.
SEQUENCE_STARTS = {name: 17.0 for name in BLENDS if name in ("AimAir", "SneakAimWalk") or name.endswith("_Aim") or (name.startswith("Aim") and name != "Aim")}

# (snelheid, een keer afspelen) per reeks ; ruiter en paard hebben dezelfde waarden, anders lopen ze uit elkaar
# (Player_HorseRun.bas, Horse_Link_Move_Gear*.bas en Horse_Link_Jump_Gear*.bas van 1.9.0).
CLIP_RATES = {
    **{f"Horse{g}{d}": (r, False) for g, r in (("G1", 0.7), ("G3", 1.4), ("Top", 1.6)) for d in ("", "L", "R")},
    "Spin": (1.5, False), "LadderL": (0.7, False), "LadderR": (0.7, False), "Push": (0.5, False), "SwimJump": (1.5, False),
    "HorseRear": (0.9, True), "HorseCrash": (None, True), "HorseRodeo": (None, True),
    "Sit": (None, True), "SitEnd": (None, True), "Cook": (None, True),
    "HorseJump3": (1.4, True), "HorseJump3S": (1.4, True), "HorseJumpT": (1.6, True), "HorseJumpTS": (1.6, True),
}

# Snelheid van lopende benen en armen per clip, zoals in de .bas van Link (Player_Move, MoveAttention, ClimbMove, SwimMove, SquatMove) :
# op snelheid 1 deden zijn benen bij het rennen maar twee derde van de stappen.
MOVE_RATES = {
    **{f"Nml_Move_Walk{k}": 0.9 for k in ("", "_Slope_U45", "_Slope_D45", "_Unsterdy")},
    **{f"Nml_Move_Run{k}": 1.5 for k in ("", "_Slope_U45", "_Slope_D45", "_Unsterdy", "_Curve_L180", "_Curve_R180")},
    **{f"Nml_Move_Dash{k}": 1.75 for k in ("", "_U45", "_D45", "_Curve_L_180", "_Curve_R_180")},
    **{f"Nml_Lockon_Run_{d}": 1.5 for d in "FBLR"},
    **{f"Climb_Wall_Move_{d}": 0.8 for d in ("U", "D", "L", "R", "UL", "UR", "DL", "DR")},
    **{f"Swim_Move_Slow_F{k}": 0.5 for k in ("", "_Curve_L", "_Curve_R")},
    "Squat_Move_Walk": 0.8,
}
# Animatiebestanden van de pop (AddReses van de ASList), zoals Player.baslist van het spel.
ANIM_RESOURCES = ("Player_Animation", "Motorcycle_Animation")
# Alleen voor de pop en zijn kleren : zitten bij het vuur (64 kB) en koken (24 kB), allebei uit TitleBG.pack zoals de twee hierboven.
DEMO_RESOURCES = ("Demo007_1", "Demo001_0")

# Clips die op hetzelfde beeld doorgaan als de vorige uit dezelfde groep (FrameCtrl Connect met een lijst namen, zoals in Player_Move.bas,
# MoveAttention, SquatAtnMove en CutChargeMoveLower). Zonder dat begon elke bocht, helling of gangwissel weer op beeld 0 en
# sprongen zijn benen. Binnen een groep zijn alle clips even lang. Ook de eigen naam : met een wapen erbij zijn het dezelfde benen.
# Alleen de buren die echt voorkomen : elke naam telt mee in de groottetabel, voor elke reeks opnieuw (pop-laden).
GAITS = ("Walk", "Run", "Dash")
CURVES = {"Walk": {}, "Run": {"L": "_Curve_L180", "R": "_Curve_R180"}, "Dash": {"L": "_Curve_L_180", "R": "_Curve_R_180"}}
SLOPES = {"Walk": {"U": "_Slope_U45", "D": "_Slope_D45"}, "Run": {"U": "_Slope_U45", "D": "_Slope_D45"}, "Dash": {"U": "_U45", "D": "_D45"}}
CONNECTED = {}
for gait in GAITS:
    ways = {**CURVES[gait], **SLOPES[gait]}
    bases = tuple(f"Nml_Move_{g}" for g in GAITS)
    CONNECTED[f"Nml_Move_{gait}"] = bases + tuple(f"Nml_Move_{gait}{k}" for k in ways.values())
    for way, k in ways.items():
        CONNECTED[f"Nml_Move_{gait}{k}"] = (f"Nml_Move_{gait}",) + tuple(
            f"Nml_Move_{g}{t[way]}" for g in GAITS for t in (CURVES[g], SLOPES[g]) if way in t)
for gait, other in (("Walk", "Run"), ("Run", "Walk")):
    for d in "FBLR":
        CONNECTED[f"Nml_Lockon_{gait}_{d}"] = tuple(f"Nml_Lockon_{gait}_{e}" for e in "FBLR") + (f"Nml_Lockon_{other}_{d}",) + (
            ("Nml_Move_Walk", "Nml_Move_Run") if d == "F" else ())
CONNECTED.update({clip: group for group in (
    ("Squat_Move_Walk", "Squat_Move_Run", "Squat_Lockon_Move_B", "Squat_Lockon_Move_L", "Squat_Lockon_Move_R"),
    tuple(f"Charge_Move_{d}" for d in "NFBLR"),
    tuple(f"Swim_Move_{s}_F{c}" for s in ("Slow", "Fast") for c in ("", "_Curve_L", "_Curve_R")),
    tuple(f"Climb_Wall_Move_{d}" for d in ("U", "UL", "UR", "L", "R")),
    tuple(f"Climb_Wall_Move_{d}" for d in ("D", "DL", "DR")),
    tuple(f"Float_Float{d}" for d in ("", "_F", "_B", "_L", "_R")),
) for clip in group})

PUPPET_VARIANTS = {"CoopPlayer2": 700000, "CoopPlayerS": 560000}  # nom -> tas (NOTES 5.55)
PROP = "CoopProp"  # reekslijst van wapens, pijlen en de motor : die spelen alleen Wait en laden dus niet de hele lijst van Link
PLAIN = "CoopPlayerS"  # laatste redmiddel : zelfde reeksen, maar zonder gemengde houdingen (blended_as)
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
    if name.startswith(("Cut", "Bow", "Jump", "Shot")) or name.endswith("_Shot"):
        return 2.0
    if name.startswith(("GetUp", "Dead")):
        return 4.0
    if name in ("GuardJust", "GuardHit", "LadderL", "LadderR") or name.startswith(("RideOff", "BikeOff")):
        return 1.0
    if name.startswith(("Lift", "GlideO", "StairUp", "Load", "SurfJump", "SurfLand", "ClimbJump", "RuneUse", "AimAir", "Slate", "Brake", "StepEd", "BackJumpEd", "SlideEd", "RideReady", "RideJump")):
        return 3.0
    if name in ("HitUp", "SneakHit", "RideHit", "BikeHit"):
        return 2.0
    if name.startswith(("RunEnd", "SneakUp", "SneakDown")):
        return 6.0  # Player_Wait.bas
    if name in STANCES or name in BLENDS:
        return 4.0
    if name in ("BackJump", "StepL", "StepR", "StepB", "Roll", "RollB", "RollL", "RollR"):
        return 2.0
    if name == "Guard":
        return 4.0
    if name == "Fall":
        return 10.0
    return 6.0  # Wait, lopen, rennen, zwemmen, klimmen, zweven, surfen


def frame_ctrl(el, connect=(), **values):
    """Extend/FrameCtrl van een element : Rate en StartFrame zijn getallen met komma, AnmLoop een geheel getal.
    connect : clips waarvan deze het beeld overneemt (CONNECTED)."""
    obj = oead.aamp.ParameterObject()
    for key, v in values.items():
        obj.params[key] = oead.aamp.Parameter(oead.S32(v) if key == "AnmLoop" else float(v))
    if connect:  # voor het toewijzen : oead kopieert
        obj.params["Connect"] = oead.aamp.Parameter(oead.S32(1))
    ctrl = oead.aamp.ParameterList()
    ctrl.objects["FrameCtrl0"] = obj
    extend = oead.aamp.ParameterList()
    extend.lists["FrameCtrl"] = ctrl
    if connect:
        names, array = oead.aamp.ParameterObject(), oead.aamp.ParameterList()
        for i, name in enumerate(connect):
            names.params[f"Value{i}"] = oead.aamp.Parameter(oead.FixedSafeString64(name))
        array.objects["StringArray0"] = names
        extend.lists["StringArray"] = array
    el.lists["Extend"] = extend


def one_clip_as(clip, morph=0.0, rate=None, once=False, shader=None, start=None, end=None):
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
    if start is not None:
        ctrl["StartFrame"] = start
    if rate is not None:
        ctrl["Rate"] = rate
    if end is not None:
        ctrl["EndFrame"] = end
        once = True
    if once:
        ctrl["AnmLoop"] = 1
    connect = CONNECTED.get(clip, ())
    if ctrl or connect:
        frame_ctrl(el, connect, **ctrl)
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


def face_as(bones, texture, blink):
    """Gezicht : TypeIndex 80 speelt botten (67) en textuur (64) samen. blink : TypeIndex 61 speelt het gezicht en daarna een keer
    de ogen dicht, steeds opnieuw (Player_FaceSerious.bas). De hashes staan zo in dat bestand ; hun namen zijn niet bekend."""
    def el(kind, children=(), clip=None, **more):
        e, p = oead.aamp.ParameterList(), oead.aamp.ParameterObject()
        p.params["TypeIndex"] = oead.aamp.Parameter(oead.S32(kind))
        if clip is not None:
            p.params["FileName"] = oead.aamp.Parameter(oead.FixedSafeString64(clip))
        for key, v in more.items():
            p.params[key] = oead.aamp.Parameter(v)
        e.objects["Parameters"] = p
        if children:
            c = oead.aamp.ParameterObject()
            for i, n in enumerate(children):
                c.params[f"Child{i}"] = oead.aamp.Parameter(oead.S32(n))
            e.objects["Children"] = c
        return e

    def slow(e):  # de stand van het gezicht zelf : een traag, wisselend stukje, dan pas knipperen
        obj, ctrl, extend = oead.aamp.ParameterObject(), oead.aamp.ParameterList(), oead.aamp.ParameterList()
        for key, v in ((2145292295, 0.1), (3502454178, 3.0), (3321048104, 12.0)):  # Rate, en twee waarden voor de wisseling
            obj.params[oead.aamp.Name(key)] = oead.aamp.Parameter(v)
        ctrl.objects["FrameCtrl0"] = obj
        extend.lists["FrameCtrl"] = ctrl
        e.lists["Extend"] = extend
        return e

    if blink:
        loop = el(61, (1, 4), SequenceLoop=True)
        obj, values, extend = oead.aamp.ParameterObject(), oead.aamp.ParameterList(), oead.aamp.ParameterList()
        obj.params["Value0"], obj.params["Value1"] = oead.aamp.Parameter(1.0), oead.aamp.Parameter(1.0)
        values.objects[oead.aamp.Name(0x0e0ccda3)] = obj
        extend.lists[oead.aamp.Name(0xd82fe11e)] = values
        loop.lists["Extend"] = extend
        parts = [loop, el(80, (2, 3)), slow(el(67, clip=bones)), slow(el(64, clip=texture)),
                 el(80, (5, 6)), el(67, clip=f"{bones}_Blink", Morph=0.0), el(64, clip=f"{texture}_Blink")]
    elif texture is None:
        parts = [el(67, clip=bones, Morph=2.0)]
    else:
        parts = [el(80, (1, 2)), el(67, clip=bones, Morph=2.0), el(64, clip=texture)]
    return elements_as(parts)


def skin_as(clip):
    """Huidkleur : materiaalclip (62), traag en een keer, zoals Player_SkinColor.bas (daar heet die waarde 3144859779 = 2)."""
    e, p, obj, ctrl, extend = (oead.aamp.ParameterList(), oead.aamp.ParameterObject(), oead.aamp.ParameterObject(),
                               oead.aamp.ParameterList(), oead.aamp.ParameterList())
    p.params["TypeIndex"] = oead.aamp.Parameter(oead.S32(62))
    p.params["FileName"] = oead.aamp.Parameter(oead.FixedSafeString64(clip))
    obj.params["Rate"] = oead.aamp.Parameter(0.25)
    obj.params[oead.aamp.Name(3144859779)] = oead.aamp.Parameter(oead.S32(2))
    e.objects["Parameters"], ctrl.objects["FrameCtrl0"], extend.lists["FrameCtrl"] = p, obj, ctrl
    e.lists["Extend"] = extend
    return elements_as([e])


def elements_as(parts):
    elements, pio = oead.aamp.ParameterList(), oead.aamp.ParameterIO()
    for i, e in enumerate(parts):
        elements.lists[f"Element{i}"] = e
    pio.type = "xml"
    pio.lists["Elements"] = elements
    return pio.to_binary()


def blended_as(legs, clip, group, morph, rate=None, start=None):
    """Benen van legs, bovenlijf van clip (botgroep group) : TypeIndex 5 (BoneBlender), opgebouwd zoals
    Player_GrabPouchUpper.bas van GameROMPlayer 1.9.0. rate : snelheid van de benen ; start : beginbeeld van het bovenlijf."""
    def obj(**params):
        o = oead.aamp.ParameterObject()
        for key, v in params.items():
            o.params[key] = oead.aamp.Parameter(v)
        return o

    blend, bones, ranges, extend = (oead.aamp.ParameterList() for _ in range(4))
    blend.objects["Parameters"] = obj(TypeIndex=oead.S32(5), JudgeOnce=False, InputLimit=-1.0)
    blend.objects["Children"] = obj(Child0=oead.S32(1), Child1=oead.S32(2))
    for i in range(2):
        ranges.objects[f"Range{i}"] = obj(Start=0.0, End=0.0)
    bones.objects["BlenderBone0"] = obj(Value0=oead.FixedSafeString32(group))
    extend.lists["Ranges"], extend.lists["BlenderBone"] = ranges, bones
    blend.lists["Extend"] = extend
    elements = oead.aamp.ParameterList()
    elements.lists["Element0"] = blend
    for i, name in enumerate((legs, clip), 1):
        el = oead.aamp.ParameterList()
        el.objects["Parameters"] = obj(TypeIndex=oead.S32(67), FileName=oead.FixedSafeString64(name), Morph=float(morph))
        if i == 1 and (rate is not None or name in CONNECTED):
            frame_ctrl(el, CONNECTED.get(name, ()), **({} if rate is None else {"Rate": rate}))
        elif i == 2 and start is not None:
            frame_ctrl(el, StartFrame=start)
        elements.lists[f"Element{i}"] = el
    pio = oead.aamp.ParameterIO()
    pio.type = "xml"
    pio.lists["Elements"] = elements
    return pio.to_binary()


def puppet_as(seq, plain=False):
    """.bas van een reeks van de pop. plain : gemengde houdingen worden de houding zelf (benen staan dan stil)."""
    if seq in FACES:
        return face_as(*FACES[seq])
    if seq in SKINS:
        return skin_as(SKINS[seq])
    if seq in BLENDS:
        legs, clip, group = BLENDS[seq]
        if not plain:
            return blended_as(legs, clip, group, morph_for(seq), CLIP_RATES.get(seq.split("_")[0], (MOVE_RATES.get(legs), False))[0],
                              SEQUENCE_STARTS.get(seq, CLIP_STARTS.get(clip)))
    else:
        clip = SEQUENCES[seq]
    rate, once = CLIP_RATES.get(seq, (MOVE_RATES.get(clip), False))
    start = None if seq.startswith("LiftUp") else CLIP_STARTS.get(clip)  # het optillen zelf speelt de hele clip
    return one_clip_as(clip, morph_for(seq), rate, once, start=start, end=SEQUENCE_ENDS.get(seq))


def as_files(plain=False):
    """reeks -> reeks waarvan hij het bestand gebruikt. Het spel laadt per bestand (ActorParamMgr) ; gelijke inhoud staat er
    daarom een keer in, zoals ook Player.baslist van het spel bestanden deelt."""
    first = {}
    return {seq: first.setdefault(bytes(puppet_as(seq, plain)), seq) for seq in sorted(SEQUENCES)}


def as_size(data):
    """Grootte van een .bas in de groottetabel. De 639 .bas van het spel (1.9.0) met een grootte in die tabel zitten
    hier allemaal onder (hoogste : 1744 + 8,2 per byte). Eerst kreeg elke reeks 10528 (PauseMenuPlayer_Lift.bas), samen 7 MB."""
    return (1744 + 9 * len(data) + 31) // 32 * 32


def as_list(owner=NAME, files=None, resources=ANIM_RESOURCES + DEMO_RESOURCES):
    """files : reeks -> reeks waarvan hij het bestand gebruikt (as_files) ; standaard alle reeksen van de pop."""
    files = files or as_files()
    pio = oead.aamp.ParameterIO()
    pio.type = "xml"
    add = oead.aamp.ParameterList()
    for i, anim in enumerate(resources):
        res = oead.aamp.ParameterObject()
        res.params["Anim"] = oead.aamp.Parameter(oead.FixedSafeString64(anim))
        add.objects[f"AddRes_{i}"] = res
    defines = oead.aamp.ParameterList()
    for i, name in enumerate(sorted(files)):  # tri par nom obligatoire
        d = oead.aamp.ParameterObject()
        d.params["Name"] = oead.aamp.Parameter(oead.FixedSafeString64(name))
        d.params["Filename"] = oead.aamp.Parameter(oead.FixedSafeString64(f"{owner}_{files[name]}"))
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


def actor_link(template, model_user, as_user=NAME, player_fx=False, *, slink_user="Dummy", elink_user=None):
    pio = oead.aamp.ParameterIO.from_binary(template)
    lt = pio.objects["LinkTarget"]
    for key in ("PhysicsUser", "AttentionUser", "ChemicalUser", "ElinkUser", "XlinkUser"):
        lt.params[key] = oead.aamp.Parameter("Dummy")  # chaine simple, type des champs de l'ActorLink du jeu
    if player_fx:
        lt.params["ElinkUser"] = oead.aamp.Parameter("Player_GameRom")
        lt.params["XlinkUser"] = oead.aamp.Parameter("Player")
    if elink_user:
        lt.params["ElinkUser"] = oead.aamp.Parameter(elink_user)
    lt.params["SlinkUser"] = oead.aamp.Parameter(slink_user)
    lt.params["ModelUser"] = oead.aamp.Parameter(model_user)
    lt.params["ASUser"] = oead.aamp.Parameter(as_user)  # par defaut, les sequences du pantin (pieces d'armure)
    lt.params["ActorScale"] = oead.aamp.Parameter(1.0)
    return pio.to_binary()


# Materiaal (chemie, chemical_body, shape_00) van alles wat in het spel met een vlam kan branden : hout en de Vlammenzwaarden.
# Bogen niet : die doen niet mee (plugin flame_rules.hpp).
FLAME_MATERIALS = ("weapon_wood", "weapon_wood_noburnout", "weapon_wood_shield", "weapon_metal_fire")
# De vlam van de Vlammenzwaarden volgt een waarde die alleen het echte wapen heeft (ELink, Alpha) : zonder die waarde is ze
# mogelijk niet te zien. De kopie leent daarom de vlam van een houten wapen van dezelfde soort.
LENT_FLAME = {"Weapon_Sword_033": "Weapon_Sword_004", "Weapon_Lsword_033": "Weapon_Lsword_004", "Weapon_Spear_033": "WeaponSpear"}


def burns(sarc, piece):
    """Kan dit wapen branden ? De kopie krijgt dan de effecten van het echte wapen, met de vlam op de goede plek."""
    if piece.startswith("Weapon_Bow_"):
        return False
    link = sarc.get_file(f"Actor/ActorLink/{piece}.bxml")
    if link is None:
        return False
    user = oead.aamp.ParameterIO.from_binary(bytes(link.data)).objects["LinkTarget"].params["ChemicalUser"].v
    chem = sarc.get_file(f"Actor/Chemical/{user}.bchemical")
    if chem is None:
        return False
    body = oead.aamp.ParameterIO.from_binary(bytes(chem.data)).lists["chemical_root"].lists["chemical_body"]
    return "shape_00" in body.objects and str(body.objects["shape_00"].params["res_type_id"].v) in FLAME_MATERIALS


def shot_link(template, name, info):
    """ActorLink van een vliegende pijl ; info : de regel van de echte pijl in ActorInfo."""
    pio = oead.aamp.ParameterIO.from_binary(actor_link(template, name, as_user=PROP, slink_user=str(info["slink"])))
    params = pio.objects["LinkTarget"].params
    params["ElinkUser"] = oead.aamp.Parameter(str(info["elink"]))
    params["XlinkUser"] = oead.aamp.Parameter(str(info["xlink"]))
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
    "Rear": ("Courbette_Gear_3", "HorseRear"),
    "Crash": ("Crash", "HorseCrash"),
    "Slip": ("Move_Slip_F", "HorseSlip"),
    "Rodeo": ("Rodeo", "HorseRodeo"),
    "Back": ("Move_Back", "HorseBack"),
    **{f"{k}{d}": (f"Move_Gear_{c}_Curve_{d}", f"Horse{k}{d}") for k, c in (("G1", "1"), ("G2", "2"), ("G3", "3"), ("Top", "Top")) for d in "LR"},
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


# Sheikah Slate : draagt Link als een los acteur, net als een wapen, dus zelfde recept en zelfde lijst (weapon-map.bin).
SLATE = "Item_Conductor"


# Pijlen op de gespannen boog (plugin weapons.cpp, ArrowActors) : ook die staan in TitleBG.pack.
ARROWS = ("NormalArrow", "FireArrow", "IceArrow", "ElectricArrow", "BombArrow_A", "AncientArrow", "BrightArrow", "BrightArrowTP")
# Licht aan de punt (vuur, ijs, stroom, lont) : de kopie krijgt alleen de effecten van de echte pijl (ELink), geen vuur of
# stroom die iets doet (ChemicalUser blijft Dummy). weapons.cpp, ArrowGlow, start het effect.
# De gewone pijl ook : houdt de partner hem in een vuur, dan brandt hij (plugin weapons.cpp, m_Fire).
GLOWING_ARROWS = ARROWS

# Pijlen van de partner in de vlucht (plugin arrows.cpp) : zelfde kale model, maar met de effecten (ELink) en geluiden (SLink)
# van de echte pijl. Geen AI, natuurkunde of chemie van de pijl : hij raakt niets, brandt niets aan en is niet op te rapen.
# Eigen namen : weapons.cpp zoekt en ruimt CoopWeapon_* zelf op.
SHOT = "CoopShot_"
SHOT_ARROWS = ARROWS[:6]

# Boog bij de partner : de pees en bladen bewegen mee (plugin weapons.cpp, BowSequence). Clips van de eigen reeksen van het
# spel (Bow_Equiped, Bow_Draw, Bow_Shoot.bas) ; reeks -> (clip, eenmalig, snelheid).
BOW_ANIM = "Weapon_Bow_Common_Animation"
BOW_CLIPS = {
    "Draw": ("Weapon_Bow_Attack_Draw", True, None),
    "Shoot": ("Weapon_Bow_Attack_Shoot", True, None),
    "Wait": ("Weapon_Bow_Equiped", False, 0.0),
}


def title_pack(romfs, actor):
    """Acteur die niet los in Actor/Pack staat maar in Pack/TitleBG.pack (RomFS 1.9.0) : de Slate en de pijlen."""
    name = f"Actor/Pack/{actor}.sbactorpack"
    if os.path.isfile(os.path.join(romfs, *name.split("/"))):
        return read_sarc(os.path.join(romfs, *name.split("/")))
    title = os.path.join(romfs, "Pack", "TitleBG.pack")
    f = read_sarc(title).get_file(name) if os.path.isfile(title) else None
    if f is None:
        return None
    data = bytes(f.data)
    return oead.Sarc(oead.yaz0.decompress(data) if data[:4] == b"Yaz0" else data)


def model_lists(romfs, prefix):
    """{acteur du jeu: (nom de la liste de modeles, contenu)} pour les packs extraits ; les ecartes ; et
    {acteur du jeu: (animation, nom du .bas, contenu, nom de l'ASList)} des armes a pose « Equiped » (bone_pose)."""
    pack_dir = os.path.join(romfs, "Actor", "Pack")
    pieces, skipped, poses = {}, [], {}
    names = [fn for fn in sorted(os.listdir(pack_dir)) if fn.startswith(prefix) and fn.endswith(".sbactorpack")]
    if prefix == "Weapon_":
        names += [n + ".sbactorpack" for n in (SLATE, *ARROWS)]
    for fn in names:
        piece = fn[: -len(".sbactorpack")]
        slate = piece == SLATE or piece in ARROWS
        sarc = title_pack(romfs, piece) if slate else read_sarc(os.path.join(pack_dir, fn))
        if sarc is None:
            print(f"LET OP : {piece} niet gevonden, de partner houdt dat niet zichtbaar vast")
            continue
        lists = [f for f in sarc.get_files() if f.name.startswith("Actor/ModelList/")]
        if len(lists) != 1:
            if prefix == "Armor_":
                raise SystemExit(f"{piece} : {len(lists)} listes de modeles (1 attendue)")
            skipped.append((piece, len(lists)))
            continue
        model = lists[0].name[len("Actor/ModelList/"):-len(".bmodellist")]
        pieces[piece] = (model, bytes(lists[0].data))
        if prefix == "Weapon_" and not slate and not piece.startswith("Weapon_Bow_"):
            # Arcs ecartes : Weapon_Bow_027 est marque BoneWeapon mais joue l'animation commune des arcs.
            pose = bone_pose(sarc)
            if pose is not None:
                poses[piece] = pose
        if piece.startswith("Weapon_Bow_") and bow_moves(sarc):
            poses[piece] = BOW_ANIM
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


def bow_moves(sarc):
    """De boog gebruikt de gemeenschappelijke boog-animatie (op 1.9.0 alle behalve Weapon_Bow_072)."""
    for f in sarc.get_files():
        if f.name.startswith("Actor/ASList/"):
            adds = oead.aamp.ParameterIO.from_binary(bytes(f.data)).lists["AddReses"].objects.values()
            return BOW_ANIM in [str(o.params["Anim"].v) for o in adds if "Anim" in o.params]
    return False


def pose_as_list(anim, actor, names=("Wait",)):
    """Liste de sequences d'une copie d'arme-os : son animation, ses sequences (triees : le jeu cherche par dichotomie)."""
    pio = oead.aamp.ParameterIO()
    pio.type = "xml"
    add = oead.aamp.ParameterList()
    res = oead.aamp.ParameterObject()
    res.params["Anim"] = oead.aamp.Parameter(oead.FixedSafeString64(anim))
    add.objects["AddRes_0"] = res
    defines = oead.aamp.ParameterList()
    for i, name in enumerate(sorted(names)):
        d = oead.aamp.ParameterObject()
        d.params["Name"] = oead.aamp.Parameter(oead.FixedSafeString64(name))
        d.params["Filename"] = oead.aamp.Parameter(oead.FixedSafeString64(f"{actor}_{name}"))
        defines.objects[f"ASDefine_{i}"] = d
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
    shared, shared_plain = as_files(), as_files(plain=True)
    common = {f"Actor/ASList/{NAME}.baslist": as_list(files=shared)}
    for seq in set(shared.values()):
        common[f"Actor/AS/{NAME}_{seq}.bas"] = puppet_as(seq)
    # IA, planning d'IA et parametres generaux du moine, sous leurs noms d'origine (references par l'ActorLink).
    for name in monk_files:
        if name.startswith(("Actor/AIProgram/", "Actor/AISchedule/", "Actor/GeneralParamList/")):
            common[name] = monk_files[name]
    prop = {k: v for k, v in common.items() if not k.startswith(("Actor/AS/", "Actor/ASList/"))}
    prop[f"Actor/ASList/{PROP}.baslist"] = as_list(PROP, {"Wait": "Wait"}, ANIM_RESOURCES)
    prop[f"Actor/AS/{PROP}_Wait.bas"] = puppet_as("Wait")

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
        if variant == PLAIN:
            vfiles = {k: v for k, v in common.items() if not k.startswith(("Actor/AS/", "Actor/ASList/"))}
            vfiles[f"Actor/ASList/{PLAIN}.baslist"] = as_list(PLAIN, shared_plain)
            for seq in set(shared_plain.values()):
                vfiles[f"Actor/AS/{PLAIN}_{seq}.bas"] = puppet_as(seq, plain=True)
        vfiles[f"Actor/ActorLink/{variant}.bxml"] = actor_link(monk_link, variant, as_user=PLAIN if variant == PLAIN else NAME,
                                                               player_fx=True, slink_user=slink_user)
        vfiles[f"Actor/ModelList/{variant}.bmodellist"] = link_files["Actor/ModelList/PauseMenuPlayer.bmodellist"]
        variant_packs[variant] = write_pack(out, variant, vfiles)

    # Pieces d'armure et armes : meme recette, un acteur par liste de modeles.
    pieces_by_kind, skipped_by_kind = {}, {}
    gear_packs = {}
    dyed_rows = []          # (nom "piece.kk", acteur teint)
    anims_cache = {}
    no_model = set()
    bows = []               # bogen met bewegende pees
    effects = {}            # kopie -> ELink-gebruiker van het echte wapen (vlam, licht aan de punt)
    posed = {}              # copie d'arme-os -> (nom de l'ASList du jeu, nom du .bas du jeu), pour les tailles
    for prefix, (actor_prefix, _, _) in KINDS.items():
        pieces, skipped, poses = model_lists(romfs, prefix)
        pieces_by_kind[prefix], skipped_by_kind[prefix] = pieces, skipped
        burning = set()
        if prefix == "Weapon_":
            burning = {p for p in pieces if p.startswith("Weapon_")
                       and burns(read_sarc(os.path.join(romfs, "Actor", "Pack", f"{p}.sbactorpack")), p)}
            print(f"wapens die kunnen branden : {len(burning)}")
        for piece, (model, data) in sorted(pieces.items()):
            gear = f"{actor_prefix}{model}"
            variants = [(gear, data)]
            if gear not in gear_packs and (piece in GLOWING_ARROWS or piece in burning):
                effects[gear] = LENT_FLAME.get(piece) or str(by_name[piece]["elink"])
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
                if pose == BOW_ANIM:
                    gfiles = {k: v for k, v in common.items() if not k.startswith(("Actor/AS/", "Actor/ASList/"))}
                    gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name, as_user=name)
                    gfiles[f"Actor/ASList/{name}.baslist"] = pose_as_list(BOW_ANIM, name, BOW_CLIPS)
                    for seq, (clip, once, rate) in BOW_CLIPS.items():
                        gfiles[f"Actor/AS/{name}_{seq}.bas"] = one_clip_as(clip, morph=2.0, rate=rate, once=once)
                    bows.append(name)
                elif pose is not None:
                    anim, bas_name, bas, src_list = pose
                    gfiles = {k: v for k, v in common.items() if not k.startswith(("Actor/AS/", "Actor/ASList/"))}
                    gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name, as_user=name, elink_user=effects.get(name))
                    gfiles[f"Actor/ASList/{name}.baslist"] = pose_as_list(anim, name)
                    gfiles[f"Actor/AS/{name}_Wait.bas"] = bas
                    posed[name] = (src_list, bas_name)
                else:
                    # Kleding volgt de reeksen van het lijf ; een wapen doet dat niet.
                    gfiles = dict(common if prefix == "Armor_" else prop)
                    gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(
                        monk_link, name, as_user=NAME if prefix == "Armor_" else PROP, elink_user=effects.get(name))
                gfiles[f"Actor/ModelList/{name}.bmodellist"] = mlist
                gear_packs[name] = (piece, model, write_pack(out, name, gfiles))
    for piece in SHOT_ARROWS:
        if piece not in pieces_by_kind["Weapon_"]:
            print(f"LET OP : {piece} ontbreekt in {romfs}, geen vliegende pijl van die soort bij de partner")
            continue
        model, mlist = pieces_by_kind["Weapon_"][piece]
        name = SHOT + piece
        gfiles = dict(prop)
        gfiles[f"Actor/ActorLink/{name}.bxml"] = shot_link(monk_link, name, by_name[piece])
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
        gfiles = dict(prop)
        gfiles[f"Actor/ActorLink/{name}.bxml"] = actor_link(monk_link, name, as_user=PROP)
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
        # ActorLink en ActorInfo noemen dezelfde gebruikers, zoals bij de pop.
        users = ("elink", "slink", "xlink") if gear.startswith(SHOT) else ("elink",) if gear in effects else ()
        for k in users:
            gentry[k] = effects[gear] if gear in effects else by_name[piece][k]
        if users:
            gentry["instSize"] = oead.S32(INST_SIZE + CHAMPION_FX_HEAP_EXTRA)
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
    sizes[f"Actor/ASList/{PROP}.baslist"] = table.get_size("Actor/ASList/PauseMenuPlayer.baslist")
    sizes[f"Actor/ASList/{PLAIN}.baslist"] = sizes[f"Actor/ASList/{NAME}.baslist"]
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
    for name in bows:
        # Drie reeksen : minder dan de zes van Bow.baslist, maar langere namen ; de lijst van het pauzemenu is ruim genoeg.
        sizes[f"Actor/ASList/{name}.baslist"] = table.get_size("Actor/ASList/PauseMenuPlayer.baslist")
    for name in vehicle_as:
        # Een sequentie, korter dan de lijst van Link in het pauzemenu : zijn grootte is ruim genoeg.
        sizes[f"Actor/ASList/{name}.baslist"] = table.get_size("Actor/ASList/PauseMenuPlayer.baslist")
    for name in horse_as:
        # Ruim genoeg : 13 reeksen tegen 53 in Horse_Link.baslist.
        sizes[f"Actor/ASList/{name}.baslist"] = table.get_size("Actor/ASList/Horse_Link.baslist")
        sizes[f"Actor/ModelList/{name}.bmodellist"] += 256  # namen van de vachtclip
    for our_pack in (pack, *variant_packs.values(), *(p for _, _, p in gear_packs.values())):
        for f in oead.Sarc(our_pack).get_files():
            if f.name.startswith("Actor/AS/"):
                sizes.setdefault(f.name, as_size(f.data))  # posed heeft al de grootte van het spel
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
    print(f"bogen met bewegende pees : {len(bows)}")
    print(f"armes-os avec pose « Equiped » : {sorted(posed)}")
    print(f"{len(sizes)} tailles en tout")
    bas = [n for n in sizes if n.startswith(f"Actor/AS/{NAME}_")]
    print(f"reeksen : {len(SEQUENCES)} namen, {len(bas)} bestanden, samen {sum(sizes[n] for n in bas)} bytes in de groottetabel "
          f"({PLAIN} : {len(set(shared_plain.values()))} bestanden)")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="Construit localement les acteurs du mod.")
    parser.add_argument("romfs")
    parser.add_argument("out")
    parser.add_argument("--experimental-player-audio", action="store_true",
                        help="assigne le SLink natif de Link aux pantins dans un profil de developpement")
    args = parser.parse_args()
    sys.exit(main(args.romfs, args.out, experimental_player_audio=args.experimental_player_audio))
