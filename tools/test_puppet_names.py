"""Elke reeks die de plugin aan de pop vraagt, staat ook in zijn pakket (build_puppet.py). Leest de broncode ; geen spel nodig."""
import os
import re
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import build_puppet as b  # noqa: E402

SRC = os.path.join(HERE, "..", "plugin", "overlay", "source", "program")


def read(name):
    with open(os.path.join(SRC, name), encoding="utf-8") as f:
        return f.read()


def between(text, start, end):
    i = text.index(start)
    return text[i:text.index(end, i)]


pose, anim, actor = read("puppet_pose.hpp"), read("anim_state.cpp"), read("remote_actor.cpp")
PLAIN = ["", "Walk", "Run"]
AIMED = [""] + [m + d for m in "WR" for d in "FBLR"]
WALK = [m for m in AIMED if not m.startswith("R")]
TURN = ["TL", "TR"]
HELD = ["", "_S", "_L", "_P", "_B"]
MELEE = HELD[1:4]
RIDE = [g for g in re.findall(r'"((?:Horse|Bike)(?:Wait|G\d|Top|Move))"', between(pose, "HorseGait(", "Riding("))]

want = set(re.findall(r'return "(\w+)";', between(pose, "FixedSequence(", "constexpr Pose Choose")))
choose = between(pose, "constexpr Pose Choose", "RideCut(")
poses = between(pose, "constexpr Pose BikePose", "constexpr const char* Uphill")
want |= set(re.findall(r'"(Glide\w*|BikeBoost)"', poses))
want |= {f"Bike{k}{d}" for k in ("Drift", "Turn", "Move", "Top", "Wheelie", "Slide") for d in "LR"} | {"BikeSlide"}
want |= set(re.findall(r'"(Surf(?:Air|[LRN])?)"', choose)) | {f"Surf{a}_{act}" for a in ("", "Air") for act in ("Aim", "Shot")}
want |= {f"{g}{s}{h}" for g in ("Walk", "Run", "Dash") for s in "UD" for h in HELD}
want |= {f"Climb{j}{d}" for j in ("", "Jump") for d in ("UL", "UR", "L", "R")} | {"ClimbDL", "ClimbDR", "ClimbD", "ClimbL", "ClimbR"}
want |= {s + d for s in ("Swim", "SwimFast") for d in ("", "L", "R")} | set(re.findall(r'"(Swim(?:Back|Side\w))"', pose)) | {"Seal", "SealL", "SealR"}
want |= {s + h for s in re.findall(r'"(Sneak(?:Back|Side\w))"', choose) for h in HELD} | {"UnsteadyWalk", "UnsteadyRun", "SlideB"}
want |= {f"{g}{d}{h}" for g in ("Run", "Dash") for d in "LR" for h in HELD + ["_F"]} | {f"{g}{d}" for g in RIDE if g.startswith("Horse") and g != "HorseWait" for d in "LR"}
want |= {f"SealFast{d}" for d in ("", "L", "R")} | {"Rolling", "LandRun"} | set(re.findall(r'"((?:Face|Skin)\w+)"', read("puppet_look.hpp")))
want |= {f"CutRush{n}" for n in range(2, 6)} | {f"CutRush{n}_P" for n in range(2, 8)} | {"CutRush2_L"}
want |= set(re.findall(r'"(Roll\w?|JumpUp)"', actor))
# HeldTail : brandende fakkel.
want |= {s + "_F" for s in ("Wait", "Walk", "Run", "Dash", "WalkU", "WalkD", "RunU", "RunD", "DashU", "DashD", "SneakWait", "Sneak", "SneakRun",
                            "SneakBack", "SneakSideL", "SneakSideR")}
want |= {"Load" + l for l in AIMED} | {"BikeWheelie"}
for base, mid, legs in re.findall(r'case \w+: return \{ "(\w+)"(, \w+Tail\([^)]*\))?, (AimedLegs|TurningLegs|PlainLegs)', choose):
    mids = [""] if not mid else HELD if "HoldTail" in mid else MELEE
    want |= {base + m + l for m in mids for l in (PLAIN if legs == "PlainLegs" else WALK if base == "Charge" else AIMED + TURN if legs == "TurningLegs" else AIMED)}
want |= {"WhistleWalk", "WhistleRun", "WhistleDash", "Whistle", "Climb", "ClimbD", "ClimbL", "ClimbR", "LadderL", "LadderR",
         "AimAir", "ShotAir", "SneakAim", "SneakAimWalk", "SneakShot", "SneakWhistle", "SneakWhistleWalk"}
want |= {a + l for a in ("Aim", "Shot") for l in AIMED} | {"Aim" + l for l in TURN} | {"SneakTurnL", "SneakTurnR", "Cook", "Rest", "PhotoPose", "SitEnd", "GlideOnF"}
want |= {f"Magnesis{d}{l}" for d in "UD" for l in WALK} | {"Magnesis" + l for l in AIMED}
# BigTorch en Between.
want |= {g + t for g in ("Wait", "Walk", "Run", "Dash", "SneakWait", "Sneak", "SneakRun") for t in ("_FL", "_FP")}
want |= {k + h for k in ("RunEndL", "RunEndR", "SneakUp", "SneakDown") for h in HELD + ["_F"]}
want |= {g + h for g in ("Wait", "Walk", "Run", "Dash", "SneakWait", "Sneak", "SneakRun") for h in HELD}
want |= {g + a for g in RIDE for a in ("", "_Whistle")}
# RidePose, BikePose en RideCut : in het zadel, met en zonder wapen in de hand.
want |= {f"{g}{d}{h}" for g in RIDE for d in ("", "L", "R") for h in HELD if d == "" or not g.endswith("Wait")}
want |= {f"Bike{k}{d}{h}" for k in ("Turn", "Wheelie") for d in "LR" for h in HELD} | {f"{k}{h}" for k in ("BikeWheelie", "HorseBack") for h in HELD}
want |= {f"{r}{a}{i}" for r in ("Horse", "Bike") for a in ("Aim", "Shot") for i in range(12)}
want |= {f"{r}{a}{m}" for r in ("Horse", "Bike") for a in ("Cut", "CutLeft", "Charge", "Throw", "Toss") for m in MELEE}
want |= {f"{r}Equip{o}{h}" for r in ("Horse", "Bike") for o in ("On", "Off") for h in HELD[1:]}

# AirTail, RideCut en opladen op een scheve motor.
want |= {b_ + t for b_ in ("Jump", "JumpUp", "Fall") for t in HELD + ["_F", "_FL", "_FP", "_HR", "_HB", "_HT", "_HP"]}
want |= {k + h for k in ("Land", "LandRun", "StairUp", "Brake", "BrakeDash", "RideJump", "BikeJump") for h in HELD} | {f"Land_H{k}" for k in "RBTP"}
for mid in re.findall(r'"(Cut(?:Left)?(?:[UDB]\w)?)"', between(pose, "constexpr const char* Right[]", "const bool spear")):
    turn = re.sub("Cut(Left)?", "", mid)
    want |= {f"{r}{mid}{m}" for r in ("Horse", "Bike") for m in MELEE if (turn[:1] != "B" if m != "_P" else turn[1:] != "2")}
want |= {f"BikeCharge{d}{m}" for d in "LR" for m in MELEE} | set(re.findall(r'"(WallGrab\w*|SwimHit|SneakThaw|WallDash)"', actor)) | {"SneakFrozen"}

# Pitched : boog omhoog en omlaag.
near = [f"{p}{a}" for p in ("", "Sneak") for a in ("Aim", "Shot")] + [f"{a}Air" for a in ("Aim", "Shot")] + [f"Surf{x}_{a}" for x in ("", "Air") for a in ("Aim", "Shot")]
want |= {f"{n}_{v}" for n in near for v in ("U1", "U2", "D1", "D2")}
wide = ["SneakAimWalk"] + [f"{a}{leg}" for a in ("Aim", "Shot") for leg in AIMED if leg] + [f"{r}Aim{i}" for r in ("Horse", "Bike") for i in range(12)]
want |= {f"{n}_{v}" for n in wide for v in "UD"}

rows = re.findall(r'\{ "([#\w]+)", "(\w+)", \d+(?:, ActionKind::(\w+))? \}', between(anim, "constexpr Action Actions[]", "constexpr int ActionCount"))
cuts = re.findall(r'\{ "(\w+)", (true|false) \}', between(pose, "WeaponCuts[]", "CutTail"))
lsword = {n for n, two in cuts if two == "true"} | {"Catch"}
for _, name, kind in rows:
    if kind in ("ByState", "RideCut", "Effect"):
        continue
    if kind.startswith("Upper"):
        tails = {"Upper": [""], "UpperMelee": MELEE, "UpperHeld": HELD[1:]}[kind]
        want |= {name + t + l for t in tails for l in PLAIN}
        continue
    want.add(name)
    if name in {n for n, _ in cuts}:
        want.add(name + "_P")
    if name in lsword:
        want.add(name + "_L")
want |= {f"Lift{k}{w}" for k in ("Throw", "Put", "Up") for w in ("", "Bomb", "Barrel", "Pot")}
want |= set(re.findall(r'"((?:Damage|Down_|GetUp|Step|Ride[HJR]|Bike[HR]|ClimbJump|Brake)\w*)"', actor)) | {"Dead"}

horse = read("horse.cpp")
for rider, seq in re.findall(r'\{ "(Horse\w+)", "(\w+)" \}', between(horse, "constexpr Pair Pairs[]", "};")):
    want.add(rider)
    assert b.HORSE_CLIPS.get(seq, (None, None))[1] == rider, f"paard : {rider} -> {seq} klopt niet met HORSE_CLIPS"

missing = sorted(want - set(b.SEQUENCES))
unused = sorted(set(b.SEQUENCES) - want)
print(f"{len(want)} gevraagd, {len(b.SEQUENCES)} in het pakket, {len(rows)} acties ; ongebruikt : {', '.join(unused) or '-'}")
long_names = [n for n in b.SEQUENCES if len(n) >= 24]
assert len(rows) < 240 and len(b.SEQUENCES) < 1536  # Intern en FirstPlayed in remote_actor.cpp
# Connect moet echt in het bestand staan : oead kopieert, dus na het toewijzen verdween hij stil.
assert all(zlib.crc32(b"Connect").to_bytes(4, "little") in bytes(b.puppet_as(s)) for s in ("RunL", "Run_S", "LockWF", "Sneak"))
assert all(c in {*b.SEQUENCES.values(), *(legs for legs, _, _ in b.BLENDS.values())} for group in b.CONNECTED.values() for c in group)
if missing or long_names:
    raise SystemExit(f"ONTBREEKT in build_puppet.py : {missing} ; te lang : {long_names}")
assert b.AIM_KNOTS[b.AIM_NEAR["U1"] // 4][1] == 22 and b.AIM_KNOTS[b.AIM_NEAR["D2"] // 4][1] == -48 and b.AIM_KNOTS[b.AIM_WIDE["U"] // 4][1] == 32
# De losse pop CoopPlayerS kent onze eigen clips niet : nergens in zijn reeksen.
assert not any(c.encode() in bytes(b.puppet_as(s, plain=True)) for s in b.AIM_UPPER for c in b.AIM_CLIPS)
print("OK")
