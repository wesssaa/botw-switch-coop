"""Elke reeks die de plugin aan de pop vraagt, staat ook in zijn pakket (build_puppet.py). Leest de broncode ; geen spel nodig."""
import os
import re
import sys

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
HELD = ["", "_S", "_L", "_P", "_B"]
MELEE = HELD[1:4]
RIDE = [g for g in re.findall(r'"((?:Horse|Bike)(?:Wait|G\d|Top|Move))"', between(pose, "HorseGait(", "Riding("))]

want = set(re.findall(r'return "(\w+)";', between(pose, "FixedSequence(", "constexpr Pose Choose")))
choose = between(pose, "constexpr Pose Choose", "RideCut(")
for base, mid, legs in re.findall(r'case \w+: return \{ "(\w+)"(, \w+Tail\([^)]*\))?, (AimedLegs|PlainLegs)', choose):
    mids = [""] if not mid else HELD if "HoldTail" in mid else MELEE
    want |= {base + m + l for m in mids for l in (PLAIN if legs == "PlainLegs" else WALK if base == "Charge" else AIMED)}
want |= {"WhistleWalk", "WhistleRun", "WhistleDash", "Whistle", "Climb", "ClimbD", "ClimbL", "ClimbR", "LadderL", "LadderR",
         "AimAir", "ShotAir", "SneakAim", "SneakAimWalk", "SneakShot", "SneakWhistle", "SneakWhistleWalk"}
want |= {a + l for a in ("Aim", "Shot") for l in AIMED}
want |= {g + h for g in ("Wait", "Walk", "Run", "Dash", "SneakWait", "Sneak", "SneakRun") for h in HELD}
want |= {g + a for g in RIDE for a in ("", "_Aim", "_Shot", "_Whistle", "_CutS", "_CutL", "_CutP")}

rows = re.findall(r'\{ "([#\w]+)", "(\w+)", \d+(?:, ActionKind::(\w+))? \}', between(anim, "constexpr Action Actions[]", "constexpr int ActionCount"))
cuts = re.findall(r'\{ "(\w+)", (true|false) \}', between(pose, "WeaponCuts[]", "CutTail"))
lsword = {n for n, two in cuts if two == "true"} | {"Catch"}
for _, name, kind in rows:
    if kind in ("ByState", "RideCut"):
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
want |= set(re.findall(r'"((?:Damage|GetUp|Step|Ride[HJR]|Bike[HR]|ClimbJump|Brake)\w*)"', actor)) | {"Dead"}

horse = read("horse.cpp")
for rider, seq in re.findall(r'\{ "(Horse\w+)", "(\w+)" \}', between(horse, "constexpr Pair Pairs[]", "};")):
    want.add(rider)
    assert b.HORSE_CLIPS.get(seq, (None, None))[1] == rider, f"paard : {rider} -> {seq} klopt niet met HORSE_CLIPS"

missing = sorted(want - set(b.SEQUENCES))
unused = sorted(set(b.SEQUENCES) - want)
print(f"{len(want)} gevraagd, {len(b.SEQUENCES)} in het pakket, {len(rows)} acties ; ongebruikt : {', '.join(unused) or '-'}")
long_names = [n for n in b.SEQUENCES if len(n) >= 24]
assert len(rows) < 240 and len(b.SEQUENCES) < 512
if missing or long_names:
    raise SystemExit(f"ONTBREEKT in build_puppet.py : {missing} ; te lang : {long_names}")
print("OK")
