"""Samen een minigame (relay.py, MinigameRaces) met een echte server en 2, 3 en 4 nepspelers (neprace.py), zo'n 40 s :
python tools/test_minigame_together.py"""
import math, os, shutil, sys, tempfile, time
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import neprace
import test_relay as t

neprace.ARRIVE = 1.0
S = "1.000 0.000 0.000 -1130.250 0.000 1.000 0.000 238.500 0.000 0.000 1.000 1890.750"
fouten = 0


def ok(what, good, info=""):
    global fouten
    fouten += not good
    print("ok  " if good else "FOUT", what, "" if good else info)


class Player:
    def __init__(self, port, number):
        self.fake, self.said, self.heard = t.Fake(port), [], []
        self.pid = self.fake.pid
        self.fake.send("AUTH 0000"); self.fake.expect("WELCOME")
        for cap in ("ROST 1", "MATE 1", "POPS 1", "MBEST 1", "WRLD 1"):
            self.fake.send("CAP " + cap)
        self.fake.send(f"NICK 4{number}")
        world = next(line for line in self.heard_until("CAP WRLD") if line.startswith("CAP WRLD")).split()[3]
        self.fake.send(f"WRLD {world} 0")      # zijn save hoort bij deze wereld
        self.race = neprace.Race(self.fake.send, self.said.append, number)

    def heard_until(self, start):
        return [self.fake.expect(start)]

    def own_store(self):
        """Zoals minigame_guard.cpp : tijdens een minigame meldt de mod "geen save", en dan gaat er niets van de wereld heen of weer."""
        self.fake.send("WRLD " + "0" * 16 + " -1")

    def step(self):
        self.fake.pump(0.01)
        lines = [line.removeprefix("POP ") for line in self.fake.lines]
        self.fake.lines.clear()
        self.heard += lines
        for line in lines:
            self.race.line(line.split(), self.pid)
        self.race.step()

    def got(self, verb):
        return [line for line in self.heard if line.startswith(verb + " ")]


def run(players, seconds, until=lambda: False):
    end = time.time() + seconds
    while time.time() < end and not until():
        for p in players:
            p.step()
    return until()


def phases(players):
    return [p.race.phase for p in players]


def session(count):
    tmp = tempfile.mkdtemp(prefix="relaysamen_")
    port = t.free_port()
    server = t.start_relay(port, os.path.join(tmp, "s.json"), "--mates", "1", "--max-players", "4", "--friendly-fire", "1", output=os.path.join(tmp, "uit.txt"))
    time.sleep(0.3)
    ps = [Player(port, n + 1) for n in range(count)]
    a, rest = ps[0], ps[1:]
    try:
        for p in ps:
            p.fake.send(f"MTX {S} 0 MainField")
        run(ps, 1)
        hits(ps, True)
        for p in ps:
            p.own_store()
        run(ps, 0.3)
        hits(ps, False)
        for p in rest:
            p.race.command(["ja", "60"])
        if count == 4:
            ps[3].race.command(["nee"])
        joined = [p for p in ps if p.race.answer is not False]
        a.race.command(["vraag", "surf3", "80"])
        ok(f"{count}: iedereen die ja zei staat klaar", run(ps, 6, lambda: set(phases(joined)) <= {neprace.READY, neprace.GO}), phases(ps))
        ok(f"{count}: START pas als iedereen klaar is", run(ps, 3, lambda: all(p.got("MGO") for p in joined)), [p.got("MGO") for p in ps])
        starts = [p.race.start for p in joined]
        ok(f"{count}: zelfde startmoment", max(starts) - min(starts) < 0.15, starts)
        ok(f"{count}: over 5 s", 4 < min(starts) - time.time() <= 5)
        ok(f"{count}: iedereen rijdt", run(ps, 7, lambda: set(phases(joined)) == {neprace.PLAYING}), phases(ps))
        if count == 4:
            ok("4: wie nee zei krijgt geen START", ps[3].got("MGO") == [] and ps[3].race.phase == 0)
        if count == 3:
            # P3 valt weg : de anderen horen dat meteen en rijden door
            ps[2].fake.close() if hasattr(ps[2].fake, "close") else ps[2].fake.sock.close()
            left = ps[:2]
            ok("3: wegvallen is meteen te horen", run(left, 2, lambda: all(any(line.split()[6] == "7" for line in p.got("MGAME")) for p in left)))
            ok("3: de rest rijdt door", set(phases(left)) == {neprace.PLAYING}, phases(left))
            ps = joined = left
        rest = joined[1:]
        ok(f"{count}: iedereen binnen", run(ps, 12, lambda: set(phases(joined)) == {neprace.DONE}), phases(ps))
        ok(f"{count}: iedereen hoort de tijden van de rest", run(ps, 2, lambda: all(sum("is binnen" in s for s in p.said) == len(joined) - 1 for p in joined)),
           [p.said for p in joined])
        ok(f"{count}: snelste tijd is het record", run(ps, 2, lambda: a.got("MBEST")[-1].split()[-1] == "41"), a.got("MBEST"))
        ok(f"{count}: START een keer per ronde", all(len(p.got("MGO")) == 1 for p in joined), [p.got("MGO") for p in joined])
        rest[0].race.command(["opnieuw"])
        ok(f"{count}: nog eens, met een nieuwe START", run(ps, 14, lambda: set(phases(joined)) == {neprace.PLAYING}), phases(ps))
        ok(f"{count}: ronde 2", {p.race.round for p in joined} == {2} and all(len(p.got("MGO")) == 2 for p in joined), [p.got("MGO") for p in joined])
        rest[0].race.command(["stop"])
        others = [p for p in joined if p is not rest[0]]
        ok(f"{count}: een stopt, de rest komt gewoon binnen", run(ps, 12, lambda: set(phases(others)) == {neprace.DONE}), phases(ps))
        for p in others:
            p.race.command(["stop"])
        run(ps, 0.5)
        if count == 2:
            alone(ps)
        if count == 4:
            archery(ps[:2])
    finally:
        (server[0] if isinstance(server, tuple) else server).kill()
        time.sleep(0.5)
        shutil.rmtree(tmp, ignore_errors=True)


def hits(ps, wanted):
    """In de wereld kan P2 P1 raken, in een minigame niet ; zijn pop beweegt en springt wel."""
    a, b = ps[1], ps[0]
    b.heard.clear()
    a.fake.send(f"MTX {S} 8 MainField"); a.fake.send("ACT 252"); a.fake.send(f"PVP 1 40 {b.pid}" if len(ps) > 2 else "PVP 1 40")
    run(ps, 0.8)
    if wanted:
        ok("in de wereld: elkaar raken kan", len(b.got("PVP")) == 1, b.heard)
    else:
        ok("in een minigame: elkaar raken kan niet", b.got("PVP") == [], b.got("PVP"))
        ok("in een minigame: de pop beweegt en springt", bool(b.got("MTX")) and any(line.split()[-1] == "252" for line in b.got("ACT")), b.heard)


def alone(ps):
    """Wie alleen speelt, heeft niemand nodig en krijgt niets."""
    a, b = ps
    for p in ps:
        p.heard.clear()
    for phase in (2, 3, 3, 4, 5):
        a.fake.send(f"MGAME surf3 77 1 1 {phase} 0 0")
        run(ps, 0.6)
    ok("alleen: geen START van de server", a.got("MGO") == b.got("MGO") == [])


def archery(ps):
    """Zelfde doelen : wie het eerst raakt krijgt de punten, en iedereen hoort hetzelfde."""
    a, b = ps
    b.race.command(["ja"])
    a.race.command(["vraag", "boog1"])
    ok("boog: samen begonnen", run(ps, 16, lambda: phases(ps) == [neprace.PLAYING] * 2), phases(ps))
    for p in ps:
        p.race.shot = math.inf
        p.heard.clear()
    a.fake.send(f"MGHIT boog1 {a.race.run} 1 5"); run(ps, 0.3)
    b.fake.send(f"MGHIT boog1 {a.race.run} 1 5"); b.fake.send(f"MGHIT boog1 {a.race.run} 1 0"); run(ps, 0.6)
    ok("boog: ieder zijn eigen punten", (a.race.points, b.race.points) == (5, 2), (a.race.points, b.race.points))
    for p in ps:
        p.race.command(["stop"])


for players in (2, 3, 4):
    session(players)
print("samen spelen :", "alles goed" if not fouten else f"{fouten} fout")
sys.exit(fouten != 0)
