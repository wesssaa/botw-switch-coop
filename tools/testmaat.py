"""Nep-vriend voor de speltest van de gebruiker. Commando's per regel in het commandobestand:
  spawn [D]       vriend verschijnt D m (standaard 4) voor Link en blijft daar staan
  follow [D]      vriend loopt mee, D m voor Link
  move DX DZ      vaste plek verschuiven (meters)
  at X Y Z        vriend staat op een vaste plek in de wereld
  hide            geen positie meer sturen (blijft verbonden)
  hp A B          levens in kwarten (bv. hp 31 84 = 7¾/21)
  leave / join    verbinding verbreken / opnieuw verbinden
  give NAAM N [T] voorwerp aan Link geven (T: 0 zwaard 1 boog 2 pijl 3 schild 7 materiaal 8 voedsel; standaard 7)
  give-again      laatste GIVE nog eens sturen (zelfde nummer: mag geen tweede aanbod of dubbel voorwerp geven)
  krijg ja|nee|stil   antwoord van de vriend op voorwerpen die Link geeft (L+R+Y); standaard ja
  tpa hier|naar   vriend vraagt Link "kom je naar mij?" (hier) of "mag ik naar je toe?" (naar)
  tpa intrekken   vriend trekt zijn open teleportvraag in
  tpa antwoord ja|nee|stil   antwoord van de vriend op een teleportvraag van Link; standaard ja
  nacht NAAM [D]  vijand zonder kaartnummer D m (standaard 8) voor Link melden, elke seconde (bv. Enemy_Bokoblin_Bone_Junior)
  nacht weg|dood|stil   die vijand is weg / verslagen / wordt niet meer gemeld
  park motor|paard [D]   geparkeerde motor of achtergelaten paard van de vriend, D m (standaard 5) voor Link
  park motor|paard weg   weer weg
  park schuif DX DZ      het paard elke seconde zoveel meter laten lopen (0 0 : stil)
  vijand          vijanden tonen die Link leidt (naam-hash, plek, afstand tot de vriend)
  vijand mee      vriend doet mee : zijn spel kent dezelfde vijanden (nodig voor de regels hieronder)
  vijand sla      vriend raakt de vijand het dichtst bij Link (haalt niets van zijn leven af)
  vijand gezien | gevecht | rustig   wat de vijanden in het spel van de vriend van hem weten
  vijand los      vriend doet niet meer mee
  send LINE       ruwe regel sturen
  quit
"""
import hashlib, math, os, socket, sys, threading, time

# Poort, of host:poort (echte sessie). Wachtwoord van de sessie in de omgevingsvariabele COOP_PASSWORD (niet in dit bestand).
HOST, _, PORT = sys.argv[1].rpartition(":")
HOST, PORT = HOST or "127.0.0.1", int(PORT)
PASSWORD = os.environ.get("COOP_PASSWORD", "")
CMD = sys.argv[2] if len(sys.argv) > 2 else None  # zonder commandobestand (knop "Testmaat erbij" in de launcher)
NAME = "Testmaat"
T0 = time.time()


def log(*a):
    print(f"{time.time() - T0:7.1f}s", *a, flush=True)


class Conn:
    def __init__(self):
        self.s = socket.create_connection((HOST, PORT), timeout=10)
        self.buf = b""
        self.lines = []
        self.lock = threading.Lock()
        hello = self.readline()
        self.pid = int(hello.split()[1])
        challenge = hello.split()[3] if len(hello.split()) > 3 else ""
        self.send("VER 7")
        self.send("AUTH " + (hashlib.sha256((challenge + PASSWORD).encode("utf-8")).hexdigest() if PASSWORD else "0"))
        self.send("NICK " + NAME.encode().hex())
        self.s.settimeout(None)
        self.alive = True
        threading.Thread(target=self.reader, daemon=True).start()

    def readline(self):
        while b"\n" not in self.buf:
            chunk = self.s.recv(65536)
            if not chunk:
                raise EOFError
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return line.decode("utf-8", "replace")

    def reader(self):
        try:
            while True:
                line = self.readline()
                with self.lock:
                    self.lines.append(line)
        except Exception as e:
            self.alive = False
            log("verbinding weg", e)

    def send(self, text):
        self.s.sendall((text + "\n").encode("utf-8"))

    def drain(self):
        with self.lock:
            got, self.lines = self.lines, []
        return got

    def close(self):
        try:
            self.send("BYE")
            self.s.close()
        except Exception:
            pass


conn = Conn()
log("verbonden als speler", conn.pid)
mtx = None
stage = "MainField"
mode = "spawn"  # staat meteen 4 m voor Link, op de grond
dist = 4.0
fixed = None
hp = (160, 160)  # 40 harten
DEF = 30          # wapenrusting (Soldatenset): elke treffer 30 kwart minder, minstens 4
import zlib
GEAR = " ".join(f"{zlib.crc32(n.encode()):08x}" for n in ("Armor_005_Head", "Armor_005_Upper", "Armor_005_Lower"))
down_until = 0
ys = []          # (tijd, hoogte van Link) van de laatste halve seconde
ground = [None]  # geschatte grondhoogte bij de vriend
pos = 0
last_hp = 0
parked = {}         # "park" : motor, paard -> plek, of None (een keer "weg" sturen)
park_walk = (0.0, 0.0)
last_park = 0
tpa_answer = "ja"   # antwoord op TPQ van Link
give_answer = "ja"  # antwoord op GIVE van Link
tpa_open = None     # soort (1/2) van de open vraag van de vriend aan Link
last_give = None
night = None        # [nummer, naam, plek, tijd van laatste melding] van de gemelde nachtvijand
night_serial = int(time.time()) & 0xFFFFFF
bombs_done = set()  # (slot, serienummer) van bommen van Link die al ontploft zijn
if CMD:
    open(CMD, "a").close()
    with open(CMD) as f:
        f.seek(0, 2)
        pos = f.tell()


def hurt(dmg, act, why):
    """Klap voor de vriend : leven eraf, reactie zoals een echte speler (ACT 12/13/14, bij 0 leven ACT 15)."""
    global hp, down_until, last_hp
    if down_until:
        log(f"{why}: ligt al neer, geen schade")
        return
    left = hp[0] - dmg
    if left <= 0:
        log(f"{why}: {dmg} schade, neer (3 s), staat daarna weer op met vol leven")
        hp = (0, hp[1])
        down_until = time.time() + 3
        conn.send("ACT 15")  # Dead : leven 0, zoals een echte speler (anim_state.cpp)
    else:
        hp = (left, hp[1])
        log(f"{why}: {dmg} schade, nog {hp[0]}/{hp[1]}")
        if act:
            conn.send(f"ACT {act}")
            if act == 14:
                down_until = time.time() + 2  # zware klap : ligt even, staat dan op (ACT 16)
    last_hp = 0


def night_line(state, life):
    """ESPN van de gemelde nachtvijand (plugin night_enemies.hpp)."""
    known = enemies.known.get(f"{night[0]:08x}")
    x, y, z = enemies.where(known) if known else night[2]  # hij loopt : laatste plek volgens wie hem leidt
    return f"ESPN {night[0]:08x} {night[1]} {state} {life} 1 0 0 {x:.2f} 0 1 0 {y:.2f} 0 0 1 {z:.2f} {stage}"


class Enemies:
    """Vijanden in het "spel" van de vriend. Leidt hij er een, dan loopt die naar hem toe en slaat hij om de 3 s."""
    NAMES = {"rustig": "Search", "gezien": "Notice", "gevecht": "BattleWait"}

    def __init__(self):
        self.on = False
        self.mood = "rustig"
        self.known = {}  # hash -> {mtx, at, owner, sent, attack, seq}

    def line(self, p):
        if p[0] == "EMTX" and len(p) >= 16:
            e = self.known.setdefault(p[2], {"owner": None, "sent": 0, "attack": 0, "seq": None})
            e["mtx"], e["at"] = [float(v) for v in p[4:16]], time.time()
        elif p[0] == "EOWN" and len(p) >= 3 and p[2] in self.known:
            e, owner = self.known[p[2]], int(p[1])
            if e["owner"] != owner:
                e["owner"] = owner
                log(f"vijand {p[2]} is nu boos op {'DE VRIEND' if owner == conn.pid else 'LINK'}")
                e["attack"], e["seq"], e["sent"] = time.time() + 3, None, 0

    def where(self, e):
        return e["mtx"][3], e["mtx"][7], e["mtx"][11]

    def near_link(self):
        live = [h for h, e in self.known.items() if time.time() - e["at"] < 5]
        return min(live, key=lambda h: math.dist(self.where(self.known[h]), (mtx[3], mtx[7], mtx[11])), default=None) if mtx else None

    def command(self, word):
        if word in self.NAMES:
            self.mood = word
            for h in self.known if self.on else ():
                conn.send(f"EWNT {h} {self.NAMES[word]} 0 0")
        elif word in ("mee", "los"):
            self.on = word == "mee"
            for e in self.known.values():
                e["sent"] = 0
        elif word == "sla":
            h = self.near_link()
            if h is None or not self.on:
                log("geen vijand bekend, of de vriend doet nog niet mee (vijand mee)")
                return
            conn.send(f"LIFE {h} 99999")  # hoger dan zijn leven : telt als klap, maar verandert niets
            log("vriend raakt vijand", h)
        else:
            for h, e in self.known.items():
                if time.time() - e["at"] < 5:
                    far = f"{math.dist(self.where(e), fixed):.1f} m van de vriend" if fixed else "vriend is er niet"
                    log(f"vijand {h} op {[round(v, 1) for v in self.where(e)]}, {far}")

    def play(self, h, name):
        e = self.known[h]
        if e["seq"] != name:
            e["seq"] = name
            conn.send(f"EAS {h} {name} 0")

    def step(self):
        if not self.on or fixed is None or mode == "hide":
            return
        now = time.time()
        for h, e in self.known.items():
            if now - e["at"] > 5:
                continue
            x, y, z = self.where(e)
            d = math.dist((x, y, z), fixed)
            if d > 100:
                continue
            if e["owner"] != conn.pid:
                if now - e["sent"] >= 1:
                    first, e["sent"] = e["sent"] == 0, now
                    conn.send(f"EDST {h} {d:.2f}")
                    if first:
                        conn.send(f"EWNT {h} {self.NAMES[self.mood]} 0 0")
                continue
            if now - e["sent"] < 0.2:
                continue
            e["sent"] = e["at"] = now
            dx, dz = fixed[0] - x, fixed[2] - z
            flat = math.hypot(dx, dz) or 1.0
            ux, uz, go = dx / flat, dz / flat, min(0.6, max(0.0, flat - 2.0))  # 3 m/s, stopt op 2 m
            e["mtx"] = [uz, 0, ux, x + ux * go, 0, 1, 0, y + max(-0.3, min(0.3, fixed[1] - y)), -ux, 0, uz, z + uz * go]
            conn.send(f"EMTX {h} {d:.2f} " + " ".join(f"{v:.4f}" for v in e["mtx"]))
            if go > 0:
                self.play(h, "Run")
            elif now >= e["attack"] + 1.5:
                e["attack"] = now + 3
                self.play(h, "BattleWait")
            elif now >= e["attack"]:
                self.play(h, "Attack")
            else:
                self.play(h, "BattleWait")


enemies = Enemies()
link_pid = None  # de speler die de testmaat volgt (de eerste die zijn positie stuurt)


def stop(why):
    """Zonder commandobestand (knop in de launcher) : stoppen met een regel die de launcher toont."""
    log("STOP: " + why)
    try:
        conn.close()
    except Exception:
        pass
    sys.exit(1)


while True:
    if conn is not None:
        for l in conn.drain():
            p = l.split()
            if p and p[0] == "DENY":
                stop("de server weigert het wachtwoord")
            if p and p[0] == "REFUSE":
                stop("de server weigert deze versie")
            if p and p[0] in ("EMTX", "EOWN"):
                enemies.line(p)
            if p and p[0] == "MTX" and len(p) >= 14:
                # Een tweede speler naast de testmaat : dan speelt er al een echte partner mee. De plugin kent maar
                # een partner ; twee zouden de pop heen en weer laten springen (review 21-12-2026).
                if link_pid is None:
                    link_pid = p[1]
                elif p[1] != link_pid:
                    if not CMD:
                        stop("er speelt al een echte partner mee ; de testmaat is alleen voor als je alleen speelt")
                    continue
                mtx = [float(v) for v in p[2:14]]
                stage = p[15] if len(p) > 15 else stage
            elif p and p[0] == "TPQ" and len(p) >= 3:
                log("ontvangen:", l)
                kind = int(p[2])
                if tpa_answer == "stil":
                    log(f"teleportverzoek {kind} van speler {p[1]}: geen antwoord (stil)")
                    continue
                conn.send("TPR 1" if tpa_answer == "ja" else "TPR 0")
                log(f"teleportverzoek {kind} van speler {p[1]}: automatisch {tpa_answer}")
                if tpa_answer == "ja" and kind == 2 and mtx is not None:
                    fixed = (mtx[3] + mtx[2] * 3, mtx[7], mtx[11] + mtx[10] * 3)
                    mode = "at"
                    log("vriend komt naar je toe", fixed)
            elif p and p[0] == "TPR" and len(p) >= 3:
                # Antwoord van Link op de vraag van de vriend (of TPR 0 = Link trekt zijn eigen vraag in).
                if tpa_open is None:
                    log(f"TPR {p[2]} van speler {p[1]} zonder open vraag van de vriend (intrekken door Link?)")
                else:
                    log(f"Link zegt {'ja' if p[2] == '1' else 'nee'} op {'tpahere' if tpa_open == 2 else 'tpa'}")
                    if p[2] == "1" and tpa_open == 1 and mtx is not None:
                        fixed = (mtx[3] + mtx[2] * 3, mtx[7], mtx[11] + mtx[10] * 3)
                        mode = "at"
                        log("vriend teleporteert naar je toe", fixed)
                    tpa_open = None
            elif p and p[0] == "GIVE" and len(p) >= 9:
                # GIVE <van> <nr> <type> <naam> <aantal> ...
                if give_answer == "stil":
                    log(f"krijgt {p[4]} x{p[5]} van speler {p[1]}: geen antwoord (stil, aanbod vervalt na 60 s)")
                    continue
                log(f"krijgt {p[4]} x{p[5]} van speler {p[1]}: {give_answer}")
                conn.send(f"GIVR {p[1]} {p[2]} {1 if give_answer == 'ja' else 0}")
            elif p and p[0] == "GIVR" and len(p) >= 5:
                # GIVR <ontvanger> <gever> <nr> <0|1> : antwoord op ons GIVE
                ok = p[4] == "1"
                log(f"speler {p[1]} zegt {'ja' if ok else 'nee'} op gift {p[3]}")
                if ok:
                    conn.send(f"GIVD {p[3]} {p[1]} 1")
            elif p and p[0] == "ESPN" and len(p) >= 6:
                log("ontvangen:", l)
                if night and p[2] == f"{night[0]:08x}" and p[4] == "2":
                    night = None
                    log("nachtvijand door Link verslagen, niet meer gemeld")
            elif p and p[0] == "GIVD":
                log("gift afgerond:", l)
            elif p and p[0] == "PVP" and len(p) >= 4:
                # Een echte speler stuurt zijn eigen geraakt-reactie (ACT) ; de plugin van Link speelt de reactie op
                # zijn eigen treffer al zelf (remote_actor PredictHitReaction) en slaat de onze dan over.
                hurt(max(4, int(p[3]) - DEF), 0, "geraakt")
            elif p and p[0] == "BOMB" and len(p) >= 18:
                # BOMB <van> <plek> <soort> <nr> <matrix 3x4> <ontploft> <gebied> : bom van Link. Bij de vriend
                # ontploft de kopie en doet het spel de schade ; hier doet de nep-vriend dat na (zoals het spel :
                # 12 kwart, niet minder door de wapenrusting ; dichtbij gaat hij neer).
                key = (p[2], p[4])
                if p[17] == "1" and p[3] != "0" and key not in bombs_done and fixed is not None:
                    bombs_done.add(key)
                    bx, by, bz = float(p[8]), float(p[12]), float(p[16])
                    d = math.dist((bx, by, bz), (fixed[0], fixed[1] + 0.8, fixed[2]))
                    if d <= 4.0:
                        hurt(12, 14 if d <= 2.5 else 13, f"bom op {d:.1f} m")
                    else:
                        log(f"bom ontploft op {d:.1f} m: te ver")
    new = ""
    if CMD:
        with open(CMD) as f:
            f.seek(pos)
            new = f.read()
            pos = f.tell()
    for c in new.splitlines():
        a = c.strip().split()
        if not a:
            continue
        try:
            float(a[1]) if a[0] in ("at", "move") else None
            if a[0] == "at":
                float(a[2]); float(a[3])
            if a[0] == "nacht" and len(a) > 2:
                float(a[2])
        except (ValueError, IndexError):
            log("ongeldig commando:", c.strip())
            continue
        log("cmd:", c.strip())
        if a[0] in ("spawn", "follow"):
            dist = float(a[1]) if len(a) > 1 else 4.0
            mode = a[0]
            fixed = None
        elif a[0] == "at":
            fixed = (float(a[1]), float(a[2]), float(a[3]))
            mode = "at"
        elif a[0] == "move" and fixed is not None:
            fixed = (fixed[0] + float(a[1]), fixed[1], fixed[2] + float(a[2]))
        elif a[0] == "turn" and len(a) >= 2:
            globals()["turn"] = float(a[1])
        elif a[0] == "hide":
            mode = "hide"
        elif a[0] == "hp":
            hp = (int(a[1]), int(a[2]))
            last_hp = 0
        elif a[0] == "leave" and conn is not None:
            conn.close()
            conn = None
        elif a[0] == "join" and conn is None:
            conn = Conn()
            log("opnieuw verbonden als speler", conn.pid)
        elif a[0] == "give" and conn is not None and len(a) >= 3:
            give_nr = globals().get("give_nr", 0) + 1
            globals()["give_nr"] = give_nr
            kind = a[3] if len(a) > 3 else "7"
            dur = 3000 if kind in ("0", "1", "3") else 0
            last_give = f"GIVE {give_nr} {kind} {a[1]} {a[2]} {dur} 0 0"
            conn.send(last_give)
        elif a[0] == "give-again" and conn is not None and last_give:
            conn.send(last_give)
            log("nog eens:", last_give)
        elif a[0] == "krijg" and len(a) >= 2 and a[1] in ("ja", "nee", "stil"):
            give_answer = a[1]
        elif a[0] == "tpa" and len(a) >= 2 and conn is not None:
            if a[1] in ("hier", "naar"):
                tpa_open = 2 if a[1] == "hier" else 1
                conn.send(f"TPQ {tpa_open}")
                log("vriend vraagt:", "kom je naar mij?" if tpa_open == 2 else "mag ik naar je toe?")
            elif a[1] == "intrekken":
                conn.send("TPR 0")
                tpa_open = None
                log("vriend trekt zijn vraag in (TPR 0)")
            elif a[1] == "antwoord" and len(a) >= 3 and a[2] in ("ja", "nee", "stil"):
                tpa_answer = a[2]
                log("vriend antwoordt voortaan:", tpa_answer)
        elif a[0] == "nacht" and len(a) >= 2 and conn is not None:
            if a[1] in ("weg", "dood", "stil"):
                if night and a[1] != "stil":
                    conn.send(night_line(0 if a[1] == "weg" else 2, 0))
                night = None
            elif mtx is not None:
                far = float(a[2]) if len(a) > 2 else 8.0
                night_serial = night_serial % 0xFFFFFF + 1
                night = [conn.pid << 24 | night_serial, a[1], (mtx[3] + mtx[2] * far, mtx[7], mtx[11] + mtx[10] * far), 0]
                log(f"nachtvijand {night[0]:08x} {a[1]} op", night[2])
        elif a[0] == "park" and len(a) >= 4 and a[1] == "schuif":
            park_walk = (float(a[2]), float(a[3]))
        elif a[0] == "park" and len(a) >= 2 and a[1] in ("motor", "paard") and mtx is not None:
            if len(a) > 2 and a[2] == "weg":
                parked[a[1]] = None
            else:
                d = float(a[2]) if len(a) > 2 else 5.0
                parked[a[1]] = (mtx[3] + mtx[2] * d, mtx[7], mtx[11] + mtx[10] * d)
            last_park = 0
            log("geparkeerd:", parked)
        elif a[0] == "vijand" and conn is not None:
            enemies.command(a[1] if len(a) > 1 else "")
        elif a[0] == "send" and conn is not None:
            conn.send(c.strip()[5:])
        elif a[0] == "pos":
            log("link mtx", mtx, "vriend", fixed)
        elif a[0] == "quit":
            sys.exit(0)
    if conn is not None and not conn.alive:
        conn = None
        if not CMD:
            log("STOP: verbinding met de server weg")
            sys.exit(1)
    if conn is not None and mtx is not None:
        now = time.time()
        if down_until and now > down_until:
            down_until = 0
            conn.send("ACT 16")  # opstaan
            if hp[0] <= 0:
                hp = (hp[1], hp[1])  # was dood : weer vol leven
            last_hp = 0
        if now - last_hp > 1.0:
            conn.send(f"HP {hp[0]} {hp[1]}")
            conn.send(f"GEAR {GEAR}")
            last_hp = now
        if night and now - night[3] >= 1.0:
            conn.send(night_line(1, 1000))  # hoog : de kopie houdt haar eigen leven
            night[3] = now
        if now - last_park > 1.0:
            last_park = now
            if parked.get("paard"):
                hx, hy, hz = parked["paard"]
                parked["paard"] = (hx + park_walk[0], hy, hz + park_walk[1])
            for kind, line in (("motor", "VPRK {}"), ("paard", "HPRK {} 0 1 1 1")):
                if kind in parked:
                    spot = parked[kind]
                    px, py, pz = spot or (0, 0, 0)
                    one = 1 if spot else 0
                    head = line.format(one) if spot or kind == "motor" else "HPRK 0 0 0 0 0"
                    conn.send(f"{head} {one} 0 0 {px:.2f} 0 {one} 0 {py:.2f} 0 0 {one} {pz:.2f} {stage}")
                    if spot is None:
                        del parked[kind]
        if mode in ("spawn", "follow", "at"):
            x, y, z = mtx[3], mtx[7], mtx[11]
            fx, fz = mtx[2], mtx[10]
            fl = math.hypot(fx, fz) or 1.0
            fx, fz = fx / fl, fz / fl
            if mode == "follow" or (mode == "spawn" and fixed is None):
                fixed = (x + fx * dist, y, z + fz * dist)
                if mode == "spawn":
                    log("vriend staat op", fixed)
            px, py, pz = fixed
            # Grondhoogte schatten : de vriend weet niet waar de grond is. Link staat op de grond als zijn hoogte een
            # halve seconde bijna gelijk blijft (geen sprong) ; dan zakt/stijgt de vriend langzaam naar die hoogte als
            # Link dichtbij is (helling). Zo zweeft hij niet en zakt hij niet weg, en springt hij niet mee.
            ys.append((now, y))
            while ys and now - ys[0][0] > 0.5:
                ys.pop(0)
            if mode != "at" and len(ys) > 5 and max(v for _, v in ys) - min(v for _, v in ys) < 0.15 \
                    and math.hypot(x - px, z - pz) < 12:
                ground[0] = y
            if ground[0] is not None and mode != "at":
                py += max(-0.08, min(0.08, ground[0] - py))
                fixed = (px, py, pz)
            dx, dz = x - px, z - pz
            dl = math.hypot(dx, dz) or 1.0
            ux, uz = dx / dl, dz / dl  # kijkt naar Link
            if globals().get("turn", 0):  # "turn GRADEN" : extra draaiing (richting van de geraakt-reactie testen)
                a = math.radians(globals()["turn"])
                ux, uz = ux * math.cos(a) + uz * math.sin(a), -ux * math.sin(a) + uz * math.cos(a)
            conn.send(f"MTX {uz:.4f} 0 {ux:.4f} {px:.2f} 0 1 0 {py:.2f} {-ux:.4f} 0 {uz:.4f} {pz:.2f} 0 {stage}")
        enemies.step()
    time.sleep(0.05)
