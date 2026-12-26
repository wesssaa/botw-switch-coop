"""Nepspeler die een minigame meespeelt (plugin minigame.cpp, server MinigameRaces) ; hoort bij testmaat.py en testgroep.py.
  race ja [SNELHEID]     zegt ja op elke vraag, gaat klaarstaan, start op het teken van de server en rijdt langs de poorten van
                  minigame_courses.hpp naar de finish (m/s, standaard 14 ; zweven 9, klimmen 2). "Nog eens" doet hij mee
  race nee | race uit    zegt nee op elke vraag / antwoordt helemaal niet (standaard)
  race vraag SPEL [SNELHEID]   stelt zelf een minigame voor (surfbaan3, zweefbaan2, klimbaan1, boogbaan1) en speelt mee ; surf1,
                         surf3, glide1, climb1 en boog1 zijn de oude banen
  race val               hij valt : een poort terug, daarna gewoon verder
  race stop              hij stopt met deze minigame ; de rest hoort door te spelen
  race opnieuw           na de finish : hij wil nog eens
"""
import math, os, random, re, time

SOURCE = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "plugin", "overlay", "source", "program")
INVITE, COMING, READY, GO, PLAYING, DONE, GONE, NO = range(1, 9)
PACE = {"Slide": 14.0, "Fly": 9.0, "Climb": 2.0, "Shoot": 1.0}
POSE = {"Slide": "8 12", "Fly": "6", "Climb": "1", "Shoot": "28 4"}   # Category in anim_state.hpp
ARRIVE, ASK = 8.0, 40.0            # laadscherm van een echte speler ; zo lang wacht hij op antwoord
SHOOT, POINTS = 120.0, (2, 2, 2, 3, 3, 5, 2, 4)      # minigame_archery_rules.hpp


def courses():
    """{spel: (soort, start, richting, poorten)} uit de broncode van de mod."""
    text = ""
    for name in ("minigame_tracks.hpp", "minigame_courses.hpp"):
        with open(os.path.join(SOURCE, name), encoding="utf-8") as f:
            text += f.read()
    three = r"\{ (-?[\d.]+)f, (-?[\d.]+)f, (-?[\d.]+)f \}"
    gates = {name: [tuple(map(float, g)) for g in re.findall(three, body)]
             for name, body in re.findall(r"constexpr Gate (\w+)\[\] = \{(.*?)\n    \};", text, re.S)}
    out = {game: (way, tuple(map(float, (x, y, z))), float(yaw), gates.get(name, []))
           for game, way, x, y, z, yaw, name in re.findall(r'\{ "(\w+)", Way::(\w+), ' + three + r", (-?[\d.]+)f, (\w+),", text)}
    out["boog1"] = ("Shoot", (1680.0, 140.9, 1645.0), 2.0944, [])
    return out


class Race:
    """send(regel) stuurt naar de server, say(tekst) schrijft in het logboek ; player : 2, 3 of 4 voor zijn plek bij de start."""

    def __init__(self, send, say, player=2, clock=time.time):
        self.send, self.say, self.clock, self.player = send, say, clock, player
        self.answer, self.speed, self.phase = None, None, 0
        self.refused = None
        self.course = courses()

    # ---- wat hij hoort ----

    def line(self, p, pid):
        now = self.clock()
        if p[0] == "MGO" and len(p) == 4 and self.phase in (COMING, READY) and (int(p[1]), int(p[2])) == (self.run, self.round):
            self.phase, self.start = GO, now + int(p[3]) / 1000
            self.say(f"START van de server over {p[3]} ms")
        if p[0] == "MGHIT" and len(p) == 6 and self.phase == PLAYING and int(p[3]) == self.run:
            self.taken.add(int(p[5]))
            if p[1] == str(pid) and int(p[4]) == self.round:
                self.points += POINTS[int(p[5]) % 8]
        if p[0] != "MGAME" or len(p) != 9:
            return
        who, game, run, number, _, phase, gates, ms = p[1], p[2], *map(int, p[3:])
        if phase == INVITE and not self.phase and self.answer is not None and run != self.refused and game in self.course:
            self.say(f"speler {who} vraagt : meedoen met {game}? {'ja' if self.answer else 'nee'}")
            if self.answer:
                self.begin(game, run, 0, COMING)
            else:
                self.refused = run
                self.send(f"MGAME {game} {run} {number} 0 {NO} 0 0")
        if not self.phase or run != self.run:
            return
        self.others[who] = (number, phase, now)
        if self.told.get(who) != (number, phase):
            self.told[who] = (number, phase)
            what = {COMING: "komt eraan", READY: "staat klaar", PLAYING: "is gestart", GONE: "is gestopt", NO: "doet niet mee",
                    DONE: f"is binnen, {gates} poorten of punten, {ms / 1000:.1f} s"}.get(phase)
            if what:
                self.say(f"speler {who} {what} (ronde {number})")
        if number == self.round and phase == PLAYING and self.phase == READY:      # server zonder MGO
            self.phase, self.start = GO, now
        if number > self.round and phase < GONE and self.phase == DONE:
            self.say("nog eens")
            self.round = number
            self.arrive(now - ARRIVE + 3)

    # ---- opdrachten ----

    def command(self, a):
        word = a[0] if a else ""
        if word in ("ja", "nee", "uit"):
            self.answer = {"ja": True, "nee": False, "uit": None}[word]
            self.speed = float(a[1]) if len(a) > 1 else None
        elif word == "vraag" and len(a) > 1 and a[1] in self.course and not self.phase:
            self.speed = float(a[2]) if len(a) > 2 else None
            self.begin(a[1], random.randrange(1, 2**31), 1, INVITE)
        elif word == "val" and self.phase == PLAYING:
            at = [0.0] + self.marks
            self.gone = at[max(0, self.gates - 1)]
            self.gates = max(0, self.gates - 1)
        elif word == "stop" and self.phase:
            self.leave("gestopt")
        elif word == "opnieuw" and self.phase == DONE:
            self.round += 1
            self.arrive(self.clock() - ARRIVE + 3)
        else:
            self.say("race ja|nee [SNELHEID] | uit | vraag SPEL [SNELHEID] | val | stop | opnieuw (vraag alleen als hij niet speelt)")
            return
        self.say("race " + " ".join(a))

    def begin(self, game, run, lead, phase):
        self.game, self.run, self.lead, self.round, self.others, self.told = game, run, lead, 1, {}, {}
        self.way, start, yaw, gates = self.course[game]
        side = (0.0, 1.8, -1.8, 3.6)[self.player - 1]
        self.path = [(start[0] + math.cos(yaw) * side, start[1], start[2] - math.sin(yaw) * side)] + gates
        self.yaw, self.marks, length = yaw, [], 0.0
        for a, b in zip(self.path, self.path[1:]):
            length += math.dist(a, b)
            self.marks.append(length)
        self.asked = self.clock()
        self.arrive(self.asked)
        self.phase = phase

    def arrive(self, now):
        self.phase, self.since, self.told_at = COMING, now, 0.0
        self.gone, self.gates, self.points, self.ms, self.taken, self.shot = 0.0, 0, 0, 0, set(), 0.0

    def leave(self, why):
        self.say(f"minigame {why}")
        self.tell(GONE)
        self.phase = 0

    # ---- elke tik ----

    def tell(self, phase):
        self.send(f"MGAME {self.game} {self.run} {self.round} {self.lead} {phase} {self.points if self.way == 'Shoot' else self.gates} {self.ms}")

    def step(self):
        """None als hij niet speelt of nog onderweg is, anders (plek, kijkrichting, houding) voor zijn MTX en ACT."""
        now = self.clock()
        if not self.phase:
            return None
        if self.phase == INVITE:
            phases = [phase for _, phase, _ in self.others.values()]
            if any(COMING <= phase < GONE for phase in phases):
                self.arrive(now)
            elif phases or now - self.asked > ASK:
                self.leave("afgelast : niemand doet mee")
                return None
        elif self.phase == COMING and now - self.since >= ARRIVE:
            self.phase = READY
            self.say(f"staat klaar bij de start van {self.game}")
        elif self.phase == GO and now >= self.start:
            self.phase, self.last = PLAYING, now
        elif self.phase == PLAYING:
            self.move(now)
        if now - self.told_at >= 0.5:
            self.told_at = now
            self.tell(self.phase)
        return self.place() if self.phase in (READY, GO, PLAYING, DONE) else None

    def move(self, now):
        self.ms = int((now - self.start) * 1000)
        if self.way == "Shoot":
            wave, inside = divmod(now - self.start, 15.0)
            free = [n for n in range(int(wave) * 8, int(wave) * 8 + 8) if n not in self.taken]
            if self.ms < SHOOT * 1000 and free and 3 < inside < 13 and now - self.shot > 4:
                self.shot = now
                self.send(f"MGHIT {self.game} {self.run} {self.round} {random.choice(free)}")
            finished = self.ms >= SHOOT * 1000
        else:
            self.gone += (self.speed or PACE[self.way]) * (now - self.last)
            self.last = now
            self.gates = max(self.gates, sum(self.gone >= mark for mark in self.marks))
            finished = self.gates == len(self.marks)
        if finished:
            self.phase, self.told_at = DONE, 0.0
            self.say(f"binnen : {self.points if self.way == 'Shoot' else self.gates} in {self.ms / 1000:.1f} s")

    def place(self):
        moving = self.phase == PLAYING
        if self.way == "Shoot":
            return self.path[0], self.yaw, POSE["Shoot"] if moving else "0"
        before = 0.0
        for a, b, mark in zip(self.path, self.path[1:], self.marks):
            if self.gone < mark:
                part = (self.gone - before) / (mark - before)
                yaw = math.atan2(b[0] - a[0], b[2] - a[2]) if moving else self.yaw
                return tuple(p + (q - p) * part for p, q in zip(a, b)), yaw, POSE[self.way] if moving else "0"
            before = mark
        a, b = self.path[-2:]
        return b, math.atan2(b[0] - a[0], b[2] - a[2]), "0"
