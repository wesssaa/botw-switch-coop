"""Op wie is een vijand boos ? Test van AGGRO_RULES, Mood en aggro_choice (relay.py), zonder netwerk en zonder spel."""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from relay import AGGRO_CALM, AGGRO_KNOWN, CALM, FIGHT, SEEN, Mood, aggro_choice, aggro_kind

failed = []


def check(name, got, wanted):
    if got != wanted:
        failed.append(name)
    print(f"{'OK ' if got == wanted else 'FOUT'} {name}" + ("" if got == wanted else f" : {got}, verwacht {wanted}"))


for kind, names in {
    "rustig": "Search SearchCareFree Squat Sleep ShallowSleep Talk TalkStart ListenStart Dance DanceEnd",
    "gezien": "Notice SwimNotice Find Angry ViewTerror SmallDamage BigDamage_Demo MaterialDamageStun",
    "gevecht": "BattleWait BattleWalk BattleTurn Wait_Battle DrawWeapon Howl AttackWaitLeft",
    "aanval": "GrabAndShoot DoubleAttack DownSwingAttackStart DashAttackLswordLoop Attack_Straight AttackHandL NoWeaponAttackB BeamSmall",
    None: "Wait Run Turn QuickTurn Walk Catch Body_Wait Die None Onbekend",
}.items():
    for name in names.split():
        check(f"reeks {name}", aggro_kind(name), kind)


def mood(*steps, at, since=float("-inf")):
    m = Mood(0.0)
    for now, name in steps:
        m.note(name, now)
    return m.read(at, since)


check("nog niets gehoord : onbekend", mood(at=1), None)
check("AI vroeg nog niets : rustig", mood((0, "None"), at=1), CALM)
check("None wist niets", mood((0, "Notice"), (1, "None"), at=2), SEEN)
check("gezien", mood((0, "Search"), (1, "Notice"), at=2), SEEN)
check("gevecht", mood((0, "Notice"), (1, "BattleWait"), at=2), FIGHT)
check("Notice in een gevecht verlaagt niet", mood((0, "BattleWait"), (1, "Notice"), at=2), FIGHT)
check("even zoeken in een gevecht : nog gevecht", mood((0, "BattleWait"), (1, "Search"), at=1 + AGGRO_CALM - 0.1), FIGHT)
check("lang zoeken : rustig", mood((0, "BattleWait"), (1, "Search"), at=1 + AGGRO_CALM), CALM)
check("zoeken, dan weer vechten", mood((0, "BattleWait"), (1, "Search"), (3, "Attack"), at=10), FIGHT)
check("weer gezien na rust : niet meteen gevecht", mood((0, "BattleWait"), (1, "Search"), (9, "Notice"), at=10), SEEN)
check("lang geen teken van strijd : onbekend", mood((0, "BattleWait"), at=AGGRO_KNOWN + 1), None)
check("van voor een laadscherm : onbekend", mood((0, "BattleWait"), at=5, since=3), None)


def choice(dist, level=(None, None), hit=(), **more):
    return aggro_choice(1, dict(zip((1, 2), dist)), dict(zip((1, 2), level)), set(hit), **more)


STAY = (1, None)
# Onbekend (oudere plugin, puzzelvoorwerp) : de oude afstandsregel.
check("onbekend : even ver blijft", choice((10, 10)), STAY)
check("onbekend : 2 m marge", (choice((10, 8.1)), choice((10, 7.9))), (STAY, (2, "dichterbij")))
check("ver weg : 15 % marge", (choice((80, 70)), choice((80, 66))), (STAY, (2, "dichterbij")))
check("ver weg, geen heen en weer", (choice((80, 66))[0], choice((68, 80))[0]), (2, 1))
# Een speler sloeg.
check("ver weg geschoten door 2, vijand vecht met 1", choice((3, 35), (FIGHT, SEEN), {2}), (2, "klap"))
check("geschoten van te ver", choice((3, 45), (FIGHT, SEEN), {2}), STAY)
check("alleen 1 sloeg : blijft, ook al staat 2 ernaast", choice((15, 1), (FIGHT, FIGHT), {1}, turn_done=True), STAY)
check("1 sloeg en is gevlucht : naar 2", choice((60, 5), (FIGHT, FIGHT), {1}), (2, "dichterbij"))
# Sluipen.
check("2 sluipt dichterbij tijdens gevecht met 1", choice((10, 1), (FIGHT, CALM)), STAY)
check("2 sluipt, 1 is alleen gezien", choice((10, 1), (SEEN, CALM)), STAY)
check("2 sluipt, 1 is ver weg", choice((55, 1), (FIGHT, CALM)), (2, "dichterbij"))
check("1 sluipt ernaast, 2 is gezien", choice((2, 25), (CALM, SEEN)), (2, "gezien"))
check("allebei niet gezien : afstand", choice((10, 5), (CALM, CALM)), (2, "dichterbij"))
# Allebei in gevecht : om de beurt.
for name, more in (("allebei geslagen", {"hit": {1, 2}}), ("allebei gezien", {})):
    check(f"{name} : zijn beurt is nog niet klaar", choice((10, 2), (FIGHT, FIGHT), **more), STAY)
    check(f"{name} : na de klap naar de ander", choice((2, 15), (FIGHT, SEEN), turn_done=True, **more), (2, "om de beurt"))
check("allebei geslagen, 2 staat ver weg", choice((2, 25), (FIGHT, FIGHT), {1, 2}, turn_done=True), STAY)
check("groep : niet nog een vijand op 2", choice((5, 5), (FIGHT, FIGHT), crowd={1: 0, 2: 2}, turn_done=True), STAY)
check("groep : wel als 1 er meer heeft", choice((5, 5), (FIGHT, FIGHT), crowd={1: 2, 2: 0}, turn_done=True), (2, "om de beurt"))
# Marge in gevecht, groter bij een zware baas.
check("gevecht : 8 m marge", (choice((25, 17.5), (FIGHT, FIGHT)), choice((25, 16.5), (FIGHT, FIGHT))), (STAY, (2, "dichterbij")))
check("zware baas : ook 8 m marge", (choice((25, 17.5), (FIGHT, FIGHT), boss=True), choice((25, 16.5), (FIGHT, FIGHT), boss=True)),
      (STAY, (2, "dichterbij")))

# Geen regel mag meteen terugdraaien wat een andere net deed (anders heen en weer).
LEVELS, DIST = (None, CALM, SEEN, FIGHT), (1, 5, 8, 19, 21, 39, 41, 49, 51, 90)
flips = []
for a in DIST:
    for b in DIST:
        for la in LEVELS:
            for lb in LEVELS:
                for hit in (set(), {1}, {2}, {1, 2}):
                    for boss in (False, True):
                        dist, level = {1: a, 2: b}, {1: la, 2: lb}
                        if aggro_choice(1, dist, level, hit, boss=boss)[0] == 2 and aggro_choice(2, dist, level, hit, boss=boss)[0] == 1:
                            flips.append((a, b, la, lb, sorted(hit), boss))
check("geen heen en weer in 12800 standen", flips[:5], [])

print(f"\n{len(failed)} fout(en)" if failed else "\nalles goed")
sys.exit(1 if failed else 0)
