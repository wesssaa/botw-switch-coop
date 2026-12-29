"""Nep-vriend voor de speltest van de gebruiker. Commando's per regel in het commandobestand:
  spawn [D]       vriend verschijnt D m (standaard 4) voor Link en blijft daar staan
  follow [D]      vriend loopt mee, D m voor Link
  spiegel DX DZ [G]   vriend doet precies wat Link doet (houding, acties, wapens, kleding, voertuig), DX DZ m ernaast,
                  G graden gedraaid ; zo zie je wat de ander van jou ziet. spiegel uit : stoppen
  filmpje EVENT [INGANG]  vriend meldt een filmpje (Demo348_1, Demo117_0, "Demo044_0 ClearRemainsWind")
  vlieg VX VY VZ       (na "at") vriend beweegt zelf door, m/s, en kijkt die kant op ; alleen "vlieg" : stil
  kijk GRADEN          vriend kijkt vast die kant op : 0 = +z, 90 = +x ; alleen "kijk" : weer naar Link
  houding N [HAND]    vriend neemt stand N aan (nummers : Category in anim_state.hpp), HAND 1 zwaard 2 tweehandig 3 speer 4 boog ;
                  houding 0 = gewoon staan
  boog OMHOOG [OPZIJ]   vriend houdt een boog in zijn hand en wijst zoveel graden omhoog (min : omlaag) en naar links ; samen met
                  houding 28 4 (te voet), 28 7 (in de lucht), 24 4 (gehurkt), 8 12 (surfend), 10 5 (paard), 11 5 (motor) ; boog uit : weg
  acties N [N ...]    vriend doet die acties (codes : volgorde van Actions in anim_state.cpp, vanaf 1), elke 2,5 s een
  kleding N [N N] [los]   vriend trekt pak N aan (hoofd, romp en benen, of drie nummers ; - is niets aan), bv. kleding 5, kleding 20,
                  kleding 1 5 - ; met los komen de stukken een halve seconde na elkaar. Pakken die er zijn : 1, 5, 9, 20, 98
  naam TEKST | N  andere naam doorgeven ; N 0..5 = Testmaat, lange naam, accenten, emoji ertussen, alleen emoji, Pools en Russisch
  move DX DZ      vaste plek verschuiven (meters)
  at X Y Z        vriend staat op een vaste plek in de wereld
  hide            geen positie meer sturen (blijft verbonden)
  rondje R V [FPS] [oud]   vriend rent een rondje met straal R (m) en V m/s om zijn plek, zoals een echt spel met FPS beelden/s dat stuurt
                  (haperingen erbij) ; oud : zonder PT, zoals V1.3 ; rondje 0 0 = stoppen
  hp A B          levens in kwarten (bv. hp 31 84 = 7¾/21)
  leave / join    verbinding verbreken / opnieuw verbinden
  give NAAM N [T] voorwerp aan Link geven (T: 0 zwaard 1 boog 2 pijl 3 schild 4 5 6 kleding 7 materiaal 8 voedsel; standaard 7)
  bundel NAAM N NAAM N ...   tot 5 materialen in een aanbod (Link zegt een keer ja)
  gerecht NAAM KWARTEN DUUR EFFECT STERKTE   gekookt gerecht geven (bv. gerecht Item_Cook_A_01 20 180 -1 0)
  leg NAAM [WAARDE VLAGGEN BONUS] [D]   vriend laat dit D m (standaard 1) voor Link op de grond vallen (bv. leg Weapon_Sword_001 1800 1 7) ;
                  twee keer dezelfde regel geeft er twee. Het ligt voor Link, dus A pakt het op : send PAD 0 1 0 0 400
  give-again      laatste GIVE nog eens sturen (zelfde nummer: mag geen tweede aanbod of dubbel voorwerp geven)
  krijg ja|nee|stil   antwoord van de vriend op voorwerpen die Link geeft (A op een voorwerp, "Aan ... geven", dan het aantal); standaard ja
  tpa hier|naar   vriend vraagt Link "kom je naar mij?" (hier) of "mag ik naar je toe?" (naar)
  tpa intrekken   vriend trekt zijn open teleportvraag in
  tpa antwoord ja|nee|stil   antwoord van de vriend op een teleportvraag van Link; standaard ja
  nacht NAAM [D]  vijand zonder kaartnummer D m (standaard 8) voor Link melden, elke seconde (bv. Enemy_Bokoblin_Bone_Junior)
                  achter D mogen zijn wapens (bv. nacht Enemy_Bokoblin_Bone_Junior 8 Weapon_Sword_044)
  nacht groep NAAM N D   N vijanden tegelijk melden in een kring van D m om Link (voor een volle lijst) ; nacht groep weg
  nacht weer      na stil (of leave) : dezelfde vijand, zelfde nummer, weer melden
  nacht lijst     de vijanden zonder kaartnummer die Link zelf meldt (nummer, naam, leven, plek, wapens)
  nacht versla    de vriend verslaat de vijand uit die lijst die het dichtst bij Link staat
  uur H           klok van de sessie vooruit naar H uur (0-24) ; is het al later, dan de volgende dag
  maan timer N    de vriend heeft bloedmaantimer N (2520 = zeven dagen) ; Link neemt de hoogste over
  maan rood|gewoon   bij de vriend is het wel of geen rode dag (de nacht erna is het bloedmaan)
  maan gehad      bij de vriend was het net bloedmaan ; Link krijgt 20 s de kans op zijn eigen, en werkt zich dan stil bij
  maan bij        de vriend heeft zichzelf stil bijgewerkt (antwoord op "MOON 2" van de server)
  maan uit        de vriend stuurt geen bloedmaan meer
  weer tabel N    de vriend meldt overal en altijd weer N (0 helder, 2 regen, 7 onweer) als weer van de sessie ; moet voor Link erin
  weer N|uit      bij de vriend is het nu weer N ; binnen 300 m doet Link mee (de vriend moet het laagste nummer hebben)
  kaart NAAM [D]  kaartvijand die alleen de vriend heeft, D m (standaard 8) voor Link (bv. Enemy_Chuchu_Junior)
  kaart weg|dood  de vriend heeft hem niet meer / heeft hem verslagen
  nacht weg|dood|stil   de laatst gemelde vijand is weg / verslagen / wordt niet meer gemeld
  park motor|paard [D]   geparkeerde motor of achtergelaten paard van de vriend, D m (standaard 5) voor Link
  park motor|paard weg   weer weg
  park schuif DX DZ      het paard elke seconde zoveel meter laten lopen (0 0 : stil)
  pijl SOORT [N] [RAAK]   vriend schiet N pijlen (1..5) tegelijk : gewoon, vuur, ijs, stroom, bom of antiek. Ze slaan 2 m naast
                  Link in de grond ; RAAK = links, rechts, voor (4 m voor Link) of ver (25 m achter Link). Laat hem eerst
                  met spawn 15 een eind weg staan. De eerste keer ligt de pijl 2 s op de boog (kopie klaarzetten)
  pijl X Y Z SOORT [N]    zelfde, naar een plek in de wereld
  pijl variant 1|2        ontploffing van de volgende bompijlen (alleen testbouw) : 1 het effect van de pijl zelf, 2 een onzichtbare
                  echte bom met het beeld van de pijl
  pijl nat | pijl nat uit   zijn bompijlen zijn te nat en ontploffen niet / wel weer
  pijl klaar SOORT [N]    vriend heeft deze pijl uitgerust (elke 5 s gemeld, zoals een echte speler) : de kopieen liggen dan al
                  klaar en pijl schiet meteen ; pijl klaar niets : stoppen
  fakkel aan [NAAM]   vriend houdt een brandende fakkel vast (of een ander wapen, bv. Weapon_Lsword_001) ; Link een gewone
                  fakkel geven : give Weapon_Sword_043 1 0. Zet de vriend dichtbij met spawn 1.2
  fakkel blauw|uit|weg   blauw vuur / dezelfde fakkel zonder vuur / niets meer in de hand
  gras X Y Z [R]  vriend maait op die plek in een kring van R m (standaard 2), ook kleine bomen ; gras voor [R] = 5 m voor Link
  brand X Y Z     het gras op die plek vat bij de vriend vlam ; brand voor = 8 m voor Link
  vuurtje [D]     vriend legt een brandend kampvuur D m (standaard 4) voor Link neer en meldt het elke seconde
  vuurtje uit|aan|weg   zijn kampvuur dooft / brandt weer / is op ; vuurtje stil : niets meer melden (hij laadt : Link neemt het over)
  tabletbom [D] [kubus]   vriend legt een bom van de tablet D m (standaard 4) voor Link neer ; tabletbom af : laten ontploffen ;
                  tabletbom weg : opbergen. Elke speler heeft zijn eigen rond en kubus
  ijspilaar [D] [PLEK]    vriend maakt met Cryonis een pilaar D m (standaard 6) voor Link, PLEK 0..2 ; ijspilaar weg [PLEK]
  vuurtje link aan|uit  de kopie van Links laatste kampvuur ging bij de vriend aan of uit (Links eigen vuur hoort te volgen)
  vlam HASH|vijand [blauw]   dit ding brandt bij de vriend (vijand = de dichtste bij Link) ; vlam uit : gedoofd, vlam stil : niets meer
  speld KLEUR [D] vriend zet een kaartspeld D m (standaard 60) voor Link ; KLEUR 0 rood 1 blauw 2 geel 3 groen 4 paars
  speld KLEUR X Y Z   zelfde, op een plek in de wereld ; speld KLEUR weg : hij haalt hem weg
  vijand          vijanden tonen die Link leidt (naam-hash, plek, afstand tot de vriend)
  vijand mee      vriend doet mee : zijn spel kent dezelfde vijanden (nodig voor de regels hieronder)
  vijand sla      vriend raakt de vijand het dichtst bij Link (haalt niets van zijn leven af)
  vijand gezien | gevecht | rustig   wat de vijanden in het spel van de vriend van hem weten
  vijand leven N  vriend raakt die vijand echt : er is nog N kwart over (0 : verslagen)
  vijand los      vriend doet niet meer mee
  magneet HASH X Y Z   vriend houdt dit voorwerp met Magnesis vast (nummer en plek uit de logregel "raadselobject")
  magneet pak     zelfde, met het voorwerp dat Link het laatst vasthield of stilzette
  magneet draai R H    rondje met straal R (m), H m hoger (standaard 1 1.5) ; 0 H = stil hangen
  magneet val     van H m hoogte recht op Links hoofd laten vallen, daarna klaar
  magneet los     loslaten
  stasis HASH X Y Z | stasis pak   vriend zet dit voorwerp stil (10 s)
  stasis klap     vriend slaat er een keer op (weg van hem)
  stasis pijl GRADEN [KRACHT] [OMHOOG]   vriend heeft er zo op geslagen : richting van de pijl (0 = van Link af, 90 = rechts),
                  kracht in stootgetallen van het spel (standaard 2000) en graden omhoog (standaard 20). Vervangt de vorige stoot
  stasis los      eerder loslaten
  klap N          de vriend raakt elke vijand die Link raakt op hetzelfde moment ook, voor N ; klap 0 : stoppen
  raak SOORT AANVAL [KEER] [geen|vuur|ijs|stroom] [ZWAARTE 0..2]   de vriend raakt Link (alleen met --friendly-fire 1) : zwaard, pijl, wapen (gegooid) of steen (ook met
                  UIT) ; AANVAL in kwarten hart voor de verdediging, KEER treffers vlak na elkaar (moet er een worden)
  samen HASH MAX [LEVEN]   de vriend vecht mee tegen een grote baas (Lynel, Hinox, Talus, Molduga, lopende Guardian) ; HASH en MAX
                  uit de logregel "eigen vijand ... (leven .. van MAX)", LEVEN = wat de zijne nog heeft (standaard MAX)
  samen sla N     de vriend slaat er N af ; samen versla : zijn laatste klap ; samen weg : hij loopt weg
  baas            de vriend geeft de baas van het Goddelijke Beest waar Link nu in is de laatste klap
  knop vast|los   de vriend gaat op de tijdschakelaar staan die Link het laatst aanzette, of gaat er weer af
  race ...        vriend speelt een minigame mee of stelt er een voor : race ja, race vraag surf3 ; alles staat bovenaan neprace.py
  send LINE       ruwe regel sturen
  quit
"""
import hashlib, math, os, random, socket, sys, threading, time
try:
    from neprace import Race
except ImportError:
    Race = None     # de launcher heeft alleen testmaat.py : dan zonder minigames

# Poort, of host:poort (echte sessie). Wachtwoord van de sessie in de omgevingsvariabele COOP_PASSWORD (niet in dit bestand).
HOST, _, PORT = sys.argv[1].rpartition(":")
HOST, PORT = HOST or "127.0.0.1", int(PORT)
PASSWORD = os.environ.get("COOP_PASSWORD", "")
CMD = sys.argv[2] if len(sys.argv) > 2 else None  # zonder commandobestand (knop "Testmaat erbij" in de launcher)
NAME = "Testmaat"
NAMES = (NAME, "Vriend met lange naam", "Zoë Müller ß ÄÖ", "\U0001F525Pro\U0001F525Gamer", "\U0001F525\U0001F451", "Łukasz Юрий")
T0 = time.time()

# Drie of vier spelers (testgroep.py start er meer naast elkaar) : COOP_TESTSPELER = 2, 3 of 4. Hij komt van een eigen adres, heeft een
# eigen naam, kleding en plek, volgt alleen de host en zegt bij elke vraag en gift aan wie. Zonder die variabele : gewoon de testmaat.
PLAYER = int(os.environ.get("COOP_TESTSPELER", "0"))
if PLAYER:
    NAME = {2: "Rood", 3: "Groen", 4: "Geel"}[PLAYER]
BODY = {"MTX", "HP", "GEAR", "WPN", "ACT", "KAGO", "VEH", "HORS", "VPRK", "HPRK", "HPR2", "BOMB", "CAMP", "ICE"}  # gaan over een speler zelf
host = None         # verbinding van P1
asked = {}          # TPQ, GIVE -> wie dat het laatst aan ons vroeg


def log(*a):
    print(f"{time.time() - T0:7.1f}s", *a, flush=True)


class Conn:
    def __init__(self):
        self.s = socket.create_connection((HOST, PORT), timeout=10, source_address=(f"127.0.0.{PLAYER}", 0) if PLAYER else None)
        self.buf = b""
        self.lines = []
        self.lock = threading.Lock()
        hello = self.readline()
        self.pid = int(hello.split()[1])
        challenge = hello.split()[3] if len(hello.split()) > 3 else ""
        self.send("VER 7")
        self.send("AUTH " + (hashlib.sha256((challenge + PASSWORD).encode("utf-8")).hexdigest() if PASSWORD else "0"))
        self.send("NICK " + NAME.encode().hex())
        self.send("CAP RSUM 1")  # de richtingspijl van Stasis
        if PLAYER:
            self.send("CAP ROST 1")
            self.send("CAP POPS 2")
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
        if PLAYER:
            text = "\n".join(addressed(line) for line in text.split("\n"))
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


class Lap(threading.Thread):
    """Partner die een rondje rent : vaste stap per spelbeeld, tijd van de pose mee (PT), netwerkdraad die elke 10 tot 16 ms kijkt."""

    def __init__(self, conn, spot, radius, speed, fps, old, stage):
        super().__init__(daemon=True)
        self.conn, self.spot, self.radius, self.speed, self.fps, self.old, self.stage = conn, spot, radius, speed, fps, old, stage
        self.on = True

    def run(self):
        rnd, step, way = random.Random(28), 1.0 / self.fps, 0.0
        if not self.old:
            self.conn.send("CAP PT 1")
        start = frame = time.perf_counter()
        while self.on and self.conn.alive:
            if rnd.random() < 0.003:
                frame += 0.1  # hapering : het spel staat stil, de volgende stap is gewoon even groot
            frame += step
            way += self.speed * step
            time.sleep(max(0.0, frame + rnd.uniform(0.0, 0.012) - time.perf_counter()))
            a = way / self.radius
            x, z = self.spot[0] + self.radius * math.sin(a), self.spot[2] + self.radius * math.cos(a)
            ux, uz = math.cos(a), -math.sin(a)
            line = f"MTX {uz:.4f} 0 {ux:.4f} {x:.3f} 0 1 0 {self.spot[1]:.3f} {-ux:.4f} 0 {uz:.4f} {z:.3f} 0 {self.stage}"
            self.conn.send(line if self.old else f"PT {int((frame - start) * 1000) + 5000 & 0xffffffff}\n{line}")


lap = None


def addressed(line):
    """Met meer spelers hoort bij een vraag, gift of treffer aan wie : antwoorden naar wie het vroeg, de rest naar de host."""
    verb = line.split(" ", 1)[0]
    if verb == "GIVD":
        return f"{line} {line.split()[2]}"
    to = asked.get({"TPR": "TPQ", "GIVR": "GIVE"}.get(verb)) or host
    return f"{line} {to}" if to and verb in ("TPQ", "TPR", "GIVE", "GIVR", "PVP", "PVPE") else line


def for_host(line):
    """Regel van de server zoals de testmaat hem kent : van iemands lijf telt alleen de host, ook als die niet onze maat is."""
    global host
    p = line.split()
    if p[:1] == ["SEAT"] and len(p) >= 3:
        if p[2] == "1":
            host = p[1]
        if p[1] == str(conn.pid):
            log("is P" + p[2])
        return None
    if p[:1] == ["POP"]:
        line, p = line[4:], p[1:]
    if p and p[0] in BODY and p[1] != host:
        return None
    if p and p[0] in ("TPQ", "GIVE"):
        asked[p[0]] = p[1]
    elif p and (p[0] in ("SAVED", "GIVF", "MPIN") or p[0] == "RCLK" and p[2] != "0"):
        log("ontvangen:", line)
    return line


conn = Conn()
log("verbonden als speler", conn.pid)
race = Race(lambda line: conn is not None and conn.send(line), log, PLAYER or 2) if Race else None
race_act = None
mtx = None
stage = "MainField"
mode = "spawn"  # staat meteen 4 m voor Link, op de grond
dist = {3: 6.0, 4: 8.0}.get(PLAYER, 4.0)
fixed = None
hp = (160, 160)  # 40 harten
DEF = 30          # wapenrusting (Soldatenset): elke treffer 30 kwart minder, minstens 4
import zlib
PARTS = ("Head", "Upper", "Lower")
gear_queue = []  # "kleding ... los" : (tijd, plek, waarde)


def gear_value(part, number):
    return "00000000" if number == "-" else f"{zlib.crc32(f'Armor_{int(number):03}_{part}'.encode()):08x}"


GEAR = " ".join(f"{zlib.crc32(f'Armor_{ {3: 1, 4: 98}.get(PLAYER, 5):03}_{part}'.encode()):08x}" for part in ("Head", "Upper", "Lower"))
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
rune = None         # [soort, HashId, plek, begintijd] : voorwerp dat de vriend met Magnesis (1) of Stasis (2) heeft
rune_swing = (1.0, 1.5)  # straal en hoogte van het rondje
rune_drop = None    # (x, z, hoogte, begintijd) : laten vallen
rune_seen = {}      # HashId -> plek, uit de RUNE-regels van Link
rune_last = None
rune_said = {}
MAGNE_ANIM = 30     # anim_state.hpp Category RuneMagnesis
SLATE = f"WPN 6 {zlib.crc32(b'Item_Conductor'):08x}"
torch = None        # [naam, vuur, tijd van laatste melding] van "fakkel"
last_give = None
night = None        # [nummer, naam, plek, tijd van laatste melding] van de gemelde nachtvijand
night_last = None   # vijand van voor "nacht stil", voor "nacht weer"
night_group = []    # [nummer, naam, plek] van "nacht groep"
night_group_at = 0
night_arms = None   # zijn wapens (EARM), of None
link_night = {}     # nummer -> [naam, leven, matrix, tijd] van de nachtvijanden die Link meldt
link_arms = {}      # nummer -> wapens daarvan
moon = None         # "maan" : [timer, rode dag, tijd van laatste melding, verbinding die CAP MOON kent]
weather = None      # "weer N" : [weer, tijd van laatste melding]
clock = None        # (tijd 0..360, dag, weer) uit het laatste TIME-bericht van Link
map_enemy = None    # [nummer, naam, plek, tijd van laatste melding] van een kaartvijand die alleen de vriend heeft
night_serial = int(time.time()) & 0xFFFFFF
bombs_done = set()  # (slot, serienummer) van bommen van Link die al ontploft zijn
if CMD:
    open(CMD, "a").close()
    with open(CMD) as f:
        f.seek(0, 2)
        pos = f.tell()


# Soorten van PVP (plugin pvp_rules.hpp) en wat Link doet als hij geraakt is (codes van anim_state.cpp).
HITS = {"zwaard": 1, "pijl": 2, "wapen": 3, "steen": 4}
ELEMENTS = {"geen": 0, "vuur": 1, "ijs": 2, "stroom": 3, "wind": 4}
ELEMENT_NAMES = {str(v): k for k, v in ELEMENTS.items()}
HIT_NAMES = {str(v): k for k, v in HITS.items()}
REACTIONS = {"11": "pareert", "12": "schrikt van een lichte klap", "13": "wankelt van een klap", "14": "gaat neer", "15": "is dood",
             "16": "staat op", "17": "vangt een klap op met zijn schild"}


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


def moon_line():
    """Een seconde van de vriend met "maan" : eerst CAP MOON (per verbinding), dan rode dag en klok, zoals de plugin."""
    if clock is None:
        log("nog geen tijd van Link gehoord ; de bloedmaan wacht")
        return
    if moon[3] is not conn:
        moon[3] = conn
        conn.send("CAP MOON 1")
    moon[2] = time.time()
    conn.send(f"MOON {moon[1]}\nTIME {clock[0]:.2f} {clock[1]} {weather[0] if weather else clock[2]} {moon[0]:.1f}")


def weather_line():
    """Een seconde van de vriend met "weer N" : zijn klok (die van Link) en zijn eigen weer."""
    now = clock or (150.0, 0, "0")
    weather[1] = time.time()
    conn.send(f"TIME {now[0]:.2f} {now[1]} {weather[0]}")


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
        elif word.isdigit():
            h = self.near_link()
            if h is None:
                log("geen vijand bekend")
                return
            conn.send(f"LIFE {h} {word}")
            log("vriend raakt vijand", h, "leven nu", word)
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


class BossFight:
    """Grote baas waar de vriend ook tegen vecht (plugin encounters.cpp : OnSoloEnemy). De server telt de schade."""

    def __init__(self):
        self.hash, self.life, self.max, self.attempt, self.sent = None, 0, 0, 0, 0.0

    def line(self, p):
        if self.hash is None or len(p) < 4 or p[2].lower() != self.hash:
            return
        if p[0] == "ENCON":
            self.attempt, self.life = int(p[3]), min(self.life, int(p[4]))
            log(f"samen met Link tegen {self.hash}, poging {self.attempt}, leven {self.life}")
        elif p[0] == "ENCOFF":
            self.attempt = 0
            log(f"niet meer samen tegen {self.hash}, leven bij de vriend {self.life}")
        elif p[0] == "ENCD":
            self.life = max(0, self.life - int(p[4]))
            log(f"J{p[1]} slaat {p[4]} : leven bij de vriend {self.life}" + (", VERSLAGEN" if self.life == 0 else ""))
            if self.life == 0:
                self.hash = None

    def command(self, a):
        if a[:1] == ["sla"] and len(a) > 1 or a[:1] == ["versla"]:
            if self.hash is None or not self.attempt:
                log("de vriend vecht nog niet samen met Link (samen HASH MAX, en Link moet hem ook raken)")
                return
            damage = self.max if a[0] == "versla" else min(int(a[1]), self.life - 1)
            conn.send(f"ENSD {self.hash} {self.attempt} {damage} {stage}")
            self.life = max(0, self.life - damage)
            log(f"vriend slaat {damage}, leven {self.life}")
            if self.life == 0:
                self.hash = None
        elif a[:1] == ["weg"]:
            if self.hash is not None:
                conn.send(f"ENS {self.hash} 0 0 {stage}")
            self.hash, self.attempt = None, 0
        elif len(a) >= 2:
            conn.send("CAP SOLO 1")
            self.hash, self.max, self.attempt, self.sent = f"{int(a[0], 16):08x}", int(a[1]), 0, 0.0
            self.life = int(a[2]) if len(a) > 2 else self.max
            log(f"vriend vecht tegen {self.hash}, leven {self.life} van {self.max}")

    def step(self):
        if self.hash is not None and time.time() - self.sent >= 1:
            self.sent = time.time()
            conn.send(f"ENS {self.hash} {self.life} {self.max} {stage}")


enemies = Enemies()
boss_fight = BossFight()
both_hit = 0       # klap N
button = None      # laatste tijdschakelaar van Link (PULSE)
button_held = False
button_at = 0.0
BOSSES = {"RemainsWind": "a005bd2a", "RemainsWater": "2e950876", "RemainsFire": "2835855b", "RemainsElectric": "dc8aa82c"}
link_pid = None  # de speler die de testmaat volgt (de eerste die zijn positie stuurt)


def rune_line(kind, h, spot):
    x, y, z = spot
    ms = int(time.time() * 1000) & 0xFFFFFFFF
    return f"RUNE {kind} {h} {ms} 1 0 0 {x:.3f} 0 1 0 {y:.3f} 0 0 1 {z:.3f} {stage}"


def rune_step(now):
    """Elke ronde (20x per s) : waar het voorwerp van de vriend nu is."""
    global rune, rune_drop
    kind, h, (x, y, z), since = rune
    if kind == 2:
        if now - since > 10:
            conn.send(rune_line(0, h, rune[2]))
            log(f"stasis op {h} voorbij")
            rune = None
        else:
            conn.send(rune_line(2, h, rune[2]))
        return
    if rune_drop is not None:
        px, pz, ground_y, top, start = rune_drop
        t = now - start
        if t < 1.5:  # eerst erheen schuiven en even hangen
            k = min(1.0, t)
            spot = (x + (px - x) * k, y + (top - y) * k, z + (pz - z) * k)
        else:
            spot = (px, max(ground_y, top - 4.9 * (t - 1.5) ** 2 * 2), pz)
        done = spot[1] <= ground_y
        conn.send(rune_line(0 if done else 1 if t < 1.5 else 3, h, spot))
        if done:
            log(f"{h} is gevallen")
            rune_seen[h] = spot
            rune = rune_drop = None
        return
    radius, up = rune_swing
    k = min(1.0, (now - since) / 2)
    turn_at = (now - since) * 1.5
    conn.send(rune_line(1, h, (x + radius * k * math.sin(turn_at), y + up * k, z + radius * k * (1 - math.cos(turn_at)))))


ARROWS = {"gewoon": 0, "vuur": 1, "ijs": 2, "stroom": 3, "bom": 4, "antiek": 5}
ARROW_NAMES = ("NormalArrow", "FireArrow", "IceArrow", "ElectricArrow", "BombArrow_A", "AncientArrow")
ARROW_V = 50.0      # m/s
arrows = []         # vluchten van de vriend : [nr, soort, van, naar, begintijd, ingeslagen]
arrow_nr = 0
arrow_wet = False   # pijl nat : bompijlen ontploffen niet (Impact met snelheid 0)
arrow_variant = 1   # pijl variant : zit in het nummer van de pijl (plugin arrows.cpp, ByBomb)
arrow_ready = {}    # soort -> tijd tot wanneer de kopieen bij Link nog klaarstaan
arrow_worn = None   # pijl klaar : [soort, aantal, laatst gemeld]
link_worn = None    # pijl en aantal die Link het laatst meldde
link_arrows = {}    # nummer -> (soort, begintijd, plek) van pijlen die Link schiet


def arrow_line(phase, kind, nr, spot, speed=(0, 0, 0)):
    return f"ARRW {phase} {kind} {nr} " + " ".join(f"{v:.2f}" for v in (*spot, *speed)) + f" {stage}"


def arrow_target(me, facing, where):
    """Plek op de grond bij Link, gezien vanuit zijn kijkrichting."""
    (x, y, z), (fx, fz) = me, facing
    side, ahead = {"links": (2, 0), "rechts": (-2, 0), "voor": (0, 4), "ver": (2, -25)}[where]
    return x + fz * side + fx * ahead, y, z - fx * side + fz * ahead


def arrow_volley(bow, target, count):
    """Doelen van een schot : naast elkaar, 1 m uit elkaar, dwars op de vlucht."""
    dx, dz = target[0] - bow[0], target[2] - bow[2]
    flat = math.hypot(dx, dz) or 1.0
    return [(target[0] + dz / flat * k, target[1], target[2] - dx / flat * k) for k in (i - (count - 1) / 2 for i in range(count))]


def arrow_step(now):
    """Regels voor deze ronde. Een vuurpijl geeft bij de inslag ook een vuurhaard, zoals fire.cpp van een echte speler."""
    lines = []
    for shot in list(arrows):
        nr, kind, a, b, start = shot
        far = math.dist(a, b) or 1.0
        way = [(q - p) / far for p, q in zip(a, b)]
        done = (now - start) * ARROW_V
        if done < 0:
            continue
        spot = b if done >= far else tuple(p + w * done for p, w in zip(a, way))
        dud = arrow_wet and kind == ARROWS["bom"] and done >= far
        lines.append(arrow_line(2 if done >= far else 1, kind, nr, spot, [0 if dud else w * ARROW_V for w in way]))
        if done >= far:
            arrows.remove(shot)
            log(f"pijl nr.{nr} van de vriend ingeslagen op", [round(v, 1) for v in b])
            if kind == 1:
                lines.append(f"FIRE 0 {b[0]:.2f} {b[1]:.2f} {b[2]:.2f} {stage}")
    return lines


def stop(why):
    """Zonder commandobestand (knop in de launcher) : stoppen met een regel die de launcher toont."""
    log("STOP: " + why)
    try:
        conn.close()
    except Exception:
        pass
    sys.exit(1)


camp = None        # kampvuur van de vriend : [nummer, staat, plek, volgende melding]
camp_nr = 0
link_camp = None   # laatste CAMP van Link : (speler, plek, nummer)
blaze = None       # wat bij de vriend brandt : [HashId, 1 of 2, volgende melding]


tablet = {}         # bommen en pilaren van de vriend : (BOMB of ICE, plek) -> [nummer, soort of staat, plek, ontploft, tot wanneer]
tablet_nr = 0
tablet_at = 0.0


def tablet_lines(now):
    """Bommen en ijspilaren, 10 keer per seconde zoals een echte speler ; weg wordt nog 2 s gemeld."""
    for (verb, slot), t in list(tablet.items()):
        if now > t[4]:
            del tablet[verb, slot]
            continue
        place = "1 0 0 {:.2f} 0 1 0 {:.2f} 0 0 1 {:.2f}".format(*t[2])
        yield f"BOMB {slot} {t[1]} {t[0]} {place} {t[3]} {stage}" if verb == "BOMB" else f"ICE {slot} {t[0]} {t[1]} {place} {stage}"


def fire_step(now):
    """Kampvuur (CAMP) elke seconde en brand (OFIR) elke 2 s, zoals een echte speler."""
    lines = []
    if camp and now >= camp[3]:
        camp[3] = now + 1
        lines.append(f"CAMP 0 {camp[0]} {camp[1]} " + " ".join(f"{v:.2f}" for v in camp[2]) + f" {stage}")
    if blaze and now >= blaze[2]:
        blaze[2] = now + 2
        lines.append(f"OFIR {blaze[0]} {blaze[1]} {stage}")
    return lines


MIRRORED = ("ACT", "WPN", "GEAR", "VEH", "HORS")  # zonder spelernummer terug te sturen
mirror = None  # (dx, dz, graden)
pose_nr = 0  # "houding"
bow_aim = None  # "boog" : (graden omhoog, graden naar links)
fly = None   # "vlieg" : snelheid in m/s
fly_at = 0.0
look = None  # "kijk" : vaste kijkrichting in graden
act_queue, act_next = [], 0.0  # "acties"
worn = {}  # plek -> laatste stand van wat Link draagt ("dragen" schrijft ze op)


def bow_line(up, left):
    """Boog in zijn linkerhand (houding van Bow_Attack_Charge, beeld 17), om zijn heup gekanteld en gedraaid."""
    rows = ((0.066, -0.698, -0.713, -0.281), (-0.121, -0.715, 0.689, 1.351 - 0.854), (-0.990, 0.041, -0.131, 0.665))
    p, y = -math.radians(up), math.radians(left)
    bent = (rows[0], [math.cos(p) * a - math.sin(p) * b for a, b in zip(rows[1], rows[2])], [math.sin(p) * a + math.cos(p) * b for a, b in zip(rows[1], rows[2])])
    out = ([math.cos(y) * a + math.sin(y) * b for a, b in zip(bent[0], bent[2])], bent[1], [math.cos(y) * b - math.sin(y) * a for a, b in zip(bent[0], bent[2])])
    out[1][3] += 0.854
    return f"WPN 1 {zlib.crc32(b'Weapon_Bow_001'):08x} " + " ".join(f"{v:.3f}" for r in out for v in r) + " 1"


def mirror_line(p):
    """Wat Link stuurt, als bericht van de vriend."""
    if p[0] in MIRRORED:
        return " ".join([p[0]] + p[2:])
    if p[0] != "MTX" or len(p) < 16:
        return None
    m = [float(v) for v in p[2:14]]
    a = math.radians(mirror[2])
    c, d = math.cos(a), math.sin(a)
    out = list(m)
    for k in range(3):
        out[k], out[8 + k] = c * m[k] + d * m[8 + k], -d * m[k] + c * m[8 + k]
    out[3], out[11] = m[3] + mirror[0], m[11] + mirror[1]
    return "MTX " + " ".join(f"{v:.4f}" for v in out) + " " + " ".join(p[14:])


steer = None


def steer_step(s):
    """stuur X,Z X,Z ... : Link rijdt zelf langs deze punten (schildbaan) ; elke 1,2 s ZL, zodat de camera achter hem staat. stuur uit : stoppen"""
    t = time.time()
    if mtx is None or t - s["at"] < 0.12:
        return
    s["at"] = t
    x, z, fx, fz = mtx[3], mtx[11], mtx[2], mtx[10]
    n, gates = s["n"], s["gates"]
    while n < len(gates):
        before = gates[n - 1] if n else (x - fx, z - fz)
        dx, dz = gates[n][0] - before[0], gates[n][1] - before[1]
        if (gates[n][0] - x) * dx + (gates[n][1] - z) * dz > 8 * (math.hypot(dx, dz) or 1):
            break
        n += 1
    if n != s["n"]:
        log(f"stuur : langs punt {n}, op ({x:.0f}, {mtx[7]:.0f}, {z:.0f})")
        s["n"] = n
    tap = t - s["tap"]
    if tap > 1.2:
        s["tap"], tap = t, 0.0
    if tap < 0.35 or s["cam"] is None:
        fl = math.hypot(fx, fz) or 1.0
        s["cam"] = (fx / fl, fz / fl)
    cx, cz = s["cam"]
    gx, gz = gates[min(n, len(gates) - 1)]
    dx, dz = gx - x, gz - z
    d = math.hypot(dx, dz) or 1.0
    conn.send(f"PAD 0 {'100' if tap < 0.35 else '0'} {int(32000 * (-dx * cz + dz * cx) / d)} {int(32000 * (dx * cx + dz * cz) / d)} 500")


while True:
    if conn is not None:
        for l in conn.drain():
            if PLAYER and (l := for_host(l)) is None:
                continue
            p = l.split()
            if not race and p and p[0] == "MGHIT":
                log("ontvangen:", l)
                continue
            if race and p and p[0] in ("MGAME", "MGO", "MGHIT"):
                race.line(p, conn.pid)
                if p[0] == "MGHIT":
                    log("ontvangen:", l)
                continue
            if p and p[0] == "WPN" and len(p) >= 16:
                worn[p[2]] = p[3:]
            if mirror and p and (echo := mirror_line(p)):
                conn.send(echo)
            if p and p[0] == "DENY":
                stop("de server weigert het wachtwoord")
            if p and p[0] == "FULL":
                stop("de server is vol")
            if p and p[0] == "REFUSE":
                stop("de server weigert deze versie")
            if p and p[0] in ("EMTX", "EOWN"):
                enemies.line(p)
            if p and p[0] in ("ENCON", "ENCOFF", "ENCD"):
                boss_fight.line(p)
            if p and p[0] == "CAMP" and len(p) >= 9:
                if link_camp != (p[1], p[2], p[3]):
                    log("kampvuur van Link :", l)
                link_camp = (p[1], p[2], p[3])
            if p and p[0] in ("OFIR", "CAMX", "TRCH", "TROF"):
                log("vuur van Link :", l)
            if p and p[0] == "RUNE" and len(p) >= 18:
                rune_seen[p[3]] = tuple(float(p[i]) for i in (8, 12, 16))
                rune_last = p[3]
                if rune_said.get(p[3]) != p[2]:
                    rune_said[p[3]] = p[2]
                    what = {"0": "is klaar met", "1": "houdt met Magnesis", "2": "zet stil", "3": "liet los"}.get(p[2], "?")
                    log(f"Link {what} {p[3]} op", rune_seen[p[3]])
                continue
            if p and p[0] == "ARRW" and len(p) >= 12:
                nr, spot = p[4], [round(float(v), 1) for v in p[5:8]]
                name = ARROW_NAMES[int(p[3])]
                if p[2] == "0":
                    if link_worn != (name, nr):
                        link_worn = (name, nr)
                        log(f"Link heeft {name} klaar, {nr} per schot")
                elif p[2] == "1" and nr not in link_arrows:
                    link_arrows[nr] = time.time()
                    log(f"Link schiet {name} nr.{nr} vanaf", spot, f"{math.hypot(*(float(v) for v in p[8:11])):.0f} m/s")
                elif p[2] in "23":
                    dud = p[2] == "2" and p[3] == "4" and not any(float(v) for v in p[8:11])
                    log(f"{name} nr.{nr} {'ingeslagen' if p[2] == '2' else 'uit het zicht'}{' zonder ontploffing' if dud else ''} op", spot,
                        f"na {time.time() - link_arrows.pop(nr, time.time()):.2f} s")
                continue
            if p and p[0] == "RSUM" and len(p) >= 10:
                fx, fy, fz = (float(v) for v in p[3:6])
                log(f"richtingspijl van Link op {p[2]}: kracht {math.sqrt(fx * fx + fy * fy + fz * fz):.0f}, richting ({fx:.0f}, {fy:.0f}, {fz:.0f}), {p[9]} klap(pen)")
                continue
            if p and p[0] == "RIMP":
                log("klap van Link op stilgezet voorwerp:", l)
                continue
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
            elif p and p[0] == "PULSE" and len(p) >= 4:
                if p[2] != button:
                    log("Link staat op tijdschakelaar", p[2])
                button = p[2]
            elif p and p[0] == "KILL":
                log("Link versloeg de baas van dit Beest:", l)
            elif p and p[0] == "LIFE" and both_hit and len(p) == 6 and int(p[4]) > int(p[3]) > 0:
                # LIFE <van> <hash> <leven> <ervoor> <gebied> : zelfde leven ervoor, dus tegelijk
                left = max(1, int(p[4]) - both_hit)
                conn.send(f"LIFE {p[2]} {left} {p[4]}")
                log(f"Link {p[4]} -> {p[3]}, vriend tegelijk {p[4]} -> {left}, samen hoort {max(1, int(p[3]) - int(p[4]) + left)} te worden")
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
            elif p and p[0] == "GIVK":
                log("gerecht van Link (kwarten, duur, prijs, effect, sterkte, ingredienten):", " ".join(p[3:]))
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
                    conn.send("ACT 84")  # reikt het aan (gesture.cpp)
            elif p and p[0] == "ESPN" and len(p) >= 6:
                if p[4] != "1":
                    log("ontvangen:", l)
                    link_night.pop(p[2], None)
                elif len(p) >= 18:
                    if p[2] not in link_night:
                        log("Link meldt een nachtvijand:", l, "wapens:", link_arms.get(p[2], "niet gemeld"))
                    link_night[p[2]] = [p[3], p[5], p[6:18], time.time()]
                if p[4] == "2":
                    night_group = [g for g in night_group if p[2] != f"{g[0]:08x}"]
                if night and p[2] == f"{night[0]:08x}" and p[4] == "2":
                    night = None
                    log("nachtvijand door Link verslagen, niet meer gemeld")
            elif p and p[0] == "EARM" and len(p) >= 8:
                link_arms[p[2]] = " ".join(p[3:8])
            elif p and p[0] == "TIME" and len(p) >= 5:
                clock = (float(p[2]), int(float(p[3])), p[4])
            elif p and p[0] == "MOON":
                log("server over de bloedmaan :", " ".join(p), "(1 rode dag, 2 je mist er een)")
            elif p and p[0] == "RUPT" and len(p) >= 2:
                log("gedeeld geld:", p[1])
            elif p and p[0] in ("SKY", "SKYN"):
                log("server over het weer :", " ".join(p)[:40])
            elif p and p[0] == "LIFE" and map_enemy and len(p) >= 4 and p[2] == map_enemy[0]:
                log("kaartvijand van de vriend, leven volgens Link:", p[3])
                if p[3] == "0":
                    map_enemy = None
            elif p and p[0] == "GIVD":
                log("gift afgerond:", l)
                if p[-1] == "1":
                    conn.send("ACT 84")  # steekt zijn hand uit (gesture.cpp)
            elif p and p[0] == "ACT" and p[-1] in ("80", "84"):
                log("Link", "groet" if p[-1] == "80" else "reikt iets aan of neemt het aan")
            elif p and p[0] == "ACT" and p[-1] in REACTIONS:
                log("Link", REACTIONS[p[-1]])
            elif p and p[0] == "PVPE" and len(p) >= 4:
                log("treffer van Link: element", ELEMENT_NAMES.get(p[2], p[2]), "zwaarte", p[3], "(0 licht, 1 middel, 2 neer)")
            elif p and p[0] == "PVP" and len(p) >= 4:
                log("treffer van Link:", HIT_NAMES.get(p[2], p[2]), "aanval", p[3])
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
            if a[0] == "nacht" and len(a) > 4 and a[1] == "groep":
                int(a[3]); float(a[4])
            elif a[0] in ("nacht", "kaart") and len(a) > 2 and a[1] != "groep":
                float(a[2])
            if a[0] == "uur":
                float(a[1])
            if a[0] == "leg" and len(a) > 5:
                float(a[5])
            if a[0] == "maan" and a[1] == "timer":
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
        elif a[0] == "dragen":
            for slot, v in sorted(worn.items()):
                if int(v[0], 16):
                    log(f"plek {slot} {v[0]} op ({v[4]}, {v[8]}, {v[12]}) assen", " ".join(v[1:4] + v[5:8] + v[9:12]))
        elif a[0] == "spiegel" and len(a) >= 2:
            mirror = None if a[1] == "uit" else (float(a[1]), float(a[2]), float(a[3]) if len(a) > 3 else 0.0)
            log("spiegel:", mirror)
        elif a[0] == "naam" and len(a) >= 2 and conn is not None:
            name = NAMES[int(a[1])] if a[1] in ("0", "1", "2", "3", "4", "5") else " ".join(a[1:])[:24].strip()
            conn.send("NICK " + name.encode().hex())
            log("naam:", ascii(name))
        elif a[0] == "houding" and len(a) >= 2:
            pose_nr = int(a[1])
            if conn is not None:
                conn.send(f"ACT {240 + (int(a[2]) if len(a) > 2 else 0)}")
            log("houding:", pose_nr)
        elif a[0] == "boog" and len(a) >= 2:
            bow_aim = None if a[1] == "uit" else (float(a[1]), float(a[2]) if len(a) > 2 else 0.0)
            if conn is not None:
                conn.send(bow_line(*bow_aim) if bow_aim else "WPN 1 0 0 0 0 0 0 0 0 0 0 0 0 0")
            log("boog:", bow_aim)
        elif a[0] == "kleding" and len(a) >= 2:
            numbers = [v for v in a[1:] if v != "los"]
            numbers = numbers if len(numbers) == 3 else numbers[:1] * 3
            gear_queue = [(time.time() + (0.5 * k if "los" in a else 0.0), k, gear_value(PARTS[k], n)) for k, n in enumerate(numbers)]
            log("kleding:", *numbers)
        elif a[0] == "acties":
            act_queue = [int(v) for v in a[1:]]
        elif a[0] == "move" and fixed is not None:
            fixed = (fixed[0] + float(a[1]), fixed[1], fixed[2] + float(a[2]))
        elif a[0] == "vlieg":
            fly = tuple(float(v) for v in a[1:4]) if len(a) >= 4 else None
            fly_at = time.time()
            log("vlieg:", fly)
        elif a[0] == "kijk":
            look = float(a[1]) if len(a) >= 2 else None
        elif a[0] == "turn" and len(a) >= 2:
            globals()["turn"] = float(a[1])
        elif a[0] == "rondje" and len(a) >= 3 and conn is not None:
            if lap is not None:
                lap.on = False
                lap.join(1)
                lap = None
            if float(a[1]) > 0 and fixed is not None:
                mode = "hide"
                lap = Lap(conn, fixed, float(a[1]), float(a[2]), float(a[3]) if len(a) > 3 else 30.0, "oud" in a, stage)
                lap.start()
            else:
                mode = "at"
        elif a[0] == "hide":
            mode = "hide"
        elif a[0] == "hp":
            hp = (int(a[1]), int(a[2]))
            last_hp = 0
        elif a[0] == "klap" and len(a) >= 2 and conn is not None:
            both_hit = int(a[1])
            conn.send("CAP LIFE 1")
        elif a[0] == "raak" and len(a) >= 3 and a[1] in HITS and conn is not None:
            for _ in range(int(a[3]) if len(a) > 3 else 1):
                if len(a) > 4:
                    conn.send(f"PVPE {ELEMENTS[a[4]]} {int(a[5]) if len(a) > 5 else 0}")
                conn.send(f"PVP {HITS[a[1]]} {int(a[2])}")
        elif a[0] == "samen" and conn is not None:
            boss_fight.command(a[1:])
        elif a[0] == "baas" and conn is not None:
            boss = BOSSES.get(stage.rpartition("/")[2])
            if boss is None:
                log("Link is niet in een Goddelijk Beest :", stage)
            else:
                conn.send(f"KILL {boss} {stage}")
                log("vriend verslaat de baas", boss)
        elif a[0] == "knop" and conn is not None:
            conn.send("CAP PULSE 1")
            button_held = len(a) >= 2 and a[1] == "vast"
            if button is None:
                log("Link stond nog op geen tijdschakelaar ; ga er een keer op en af")
            elif not button_held:
                conn.send(f"PULSE {button} 0")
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
            last_give = f"GIVE {give_nr * 64} {kind} {a[1]} {a[2]} {dur} 0 0"
            conn.send(last_give)
        elif a[0] == "leg" and conn is not None and mtx is not None and len(a) >= 2:
            laid_nr = globals().get("laid_nr", 0) + 1
            globals()["laid_nr"] = laid_nr
            life, flags, bonus = a[2:5] if len(a) > 4 else ("1000", "0", "0")
            far = float(a[5]) if len(a) > 5 else 1.0
            fl = math.hypot(mtx[2], mtx[10]) or 1.0
            conn.send(f"GDRP {0x7E0000 + laid_nr:x} {a[1]} {mtx[3] + mtx[2] / fl * far:.2f} {mtx[7] + 0.6:.2f} "
                      f"{mtx[11] + mtx[10] / fl * far:.2f} {life} {flags} {bonus}")
        elif a[0] == "bundel" and conn is not None and 3 <= len(a) <= 11 and len(a) % 2:
            # Volgnummer : bundel x 64 + plek x 8 + aantal - 1 (transfers.cpp)
            give_nr = globals().get("give_nr", 0) + 1
            globals()["give_nr"] = give_nr
            total = (len(a) - 1) // 2
            for i in range(total):
                conn.send(f"GIVE {give_nr * 64 + i * 8 + total - 1} 7 {a[1 + 2 * i]} {a[2 + 2 * i]} 0 0 0")
        elif a[0] == "gerecht" and conn is not None and len(a) == 6:
            give_nr = globals().get("give_nr", 0) + 1
            globals()["give_nr"] = give_nr
            conn.send(f"GIVK {give_nr * 64} {a[2]} {a[3]} 30 {a[4]} {a[5]} Item_Fruit_A")
            conn.send(f"GIVE {give_nr * 64} 8 {a[1]} 1 0 0 0")
        elif a[0] == "give-again" and conn is not None and last_give:
            conn.send(last_give)
            log("nog eens:", last_give)
        elif a[0] == "krijg" and len(a) >= 2 and a[1] in ("ja", "nee", "stil"):
            give_answer = a[1]
        elif a[0] == "filmpje" and len(a) >= 2 and conn is not None:
            conn.send(f"DEMO {a[1]} {a[2] if len(a) > 2 else a[1]}")
            log("vriend begint filmpje", *a[1:])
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
        elif a[0] == "kaart" and len(a) >= 2 and conn is not None:
            if a[1] in ("weg", "dood"):
                if map_enemy and a[1] == "dood":
                    conn.send(f"LIFE {map_enemy[0]} 0")
                map_enemy = None
            elif mtx is not None:
                far = float(a[2]) if len(a) > 2 else 8.0
                night_serial = night_serial % 0xFFFFFF + 1
                map_enemy = [f"{0xE0000000 | night_serial:08x}", a[1], (mtx[3] + mtx[2] * far, mtx[7], mtx[11] + mtx[10] * far), 0]
                log(f"kaartvijand {map_enemy[0]} {a[1]} op", map_enemy[2])
        elif a[0] == "uur" and conn is not None:
            if clock is None:
                log("nog geen tijd van Link gehoord ; probeer het zo nog eens")
            else:
                target = float(a[1]) % 24 * 15
                day = clock[1] + (target <= clock[0])
                conn.send(f"TIME {target:.2f} {day} {clock[2]}")
                clock = (target, day, clock[2])
                log(f"klok naar {float(a[1]) % 24:.2f} uur, dag {day}")
        elif a[0] == "weer" and len(a) >= 2 and conn is not None:
            if a[1] == "uit":
                weather = None
            elif a[1] == "tabel":
                now = clock or (150.0, 0, "0")
                conn.send(f"CAP SKY 1\nTIME {now[0]:.2f} {now[1]} 0\nSKY {now[1]} {a[2] * 360}")
                log(f"weertabel gemeld voor dag {now[1]}, overal {a[2]}")
            else:
                weather = [int(a[1]), 0]
                weather_line()
        elif a[0] == "maan" and len(a) >= 2 and conn is not None:
            if a[1] == "uit":
                moon = None
                continue
            moon = moon or [0.0, 0, 0, None]
            if a[1] == "timer":
                moon[0] = float(a[2])
            elif a[1] in ("rood", "gewoon"):
                moon[1] = int(a[1] == "rood")
            moon_line()
            if a[1] == "gehad":
                moon[:2] = 0.0, 0
                conn.send("MOON 2")
            elif a[1] == "bij":
                moon[:2] = 0.0, 0
                conn.send("MOON 3")
        elif a[0] == "nacht" and len(a) >= 2 and a[1] in ("lijst", "versla") and conn is not None:
            seen = {n: v for n, v in link_night.items() if time.time() - v[3] < 5}
            if not seen:
                log("Link meldt nu geen nachtvijand")
            elif a[1] == "lijst":
                for n, v in seen.items():
                    log(f"nachtvijand van Link {n} {v[0]} leven {v[1]} op ({v[2][3]}, {v[2][7]}, {v[2][11]}) wapens {link_arms.get(n, 'niet gemeld')}")
            else:
                def far(n):
                    m = seen[n][2]
                    return math.dist((float(m[3]), float(m[11])), (mtx[3], mtx[11])) if mtx else 0
                n = min(seen, key=far)
                conn.send(f"ESPN {n} {seen[n][0]} 2 0 {' '.join(seen[n][2])} {stage}")
                link_night.pop(n)
                log(f"vriend verslaat {n} {seen[n][0]}")
        elif a[0] == "nacht" and len(a) >= 3 and a[1] == "groep" and conn is not None and mtx is not None:
            for nr, name, at in night_group:
                conn.send(f"ESPN {nr:08x} {name} 0 0 1 0 0 {at[0]:.2f} 0 1 0 {at[1]:.2f} 0 0 1 {at[2]:.2f} {stage}")
            night_group = []
            if len(a) >= 5:
                for k in range(int(a[3])):
                    night_serial = night_serial % 0xFFFFFF + 1
                    turn = 2 * math.pi * k / int(a[3])
                    night_group.append((conn.pid << 24 | night_serial, a[2],
                                        (mtx[3] + math.sin(turn) * float(a[4]), mtx[7] + 1, mtx[11] + math.cos(turn) * float(a[4]))))
            log("groep :", [f"{g[0]:08x}" for g in night_group])
        elif a[0] == "nacht" and len(a) >= 2 and conn is not None:
            if a[1] in ("weg", "dood", "stil"):
                if night and a[1] != "stil":
                    conn.send(night_line(0 if a[1] == "weg" else 2, 0))
                night_last = night if a[1] == "stil" else None
                night = None
            elif a[1] == "weer":
                night = night or night_last
                log("nachtvijand weer gemeld:", night)
            elif mtx is not None:
                far = float(a[2]) if len(a) > 2 else 8.0
                night_serial = night_serial % 0xFFFFFF + 1
                night = [conn.pid << 24 | night_serial, a[1], (mtx[3] + mtx[2] * far, mtx[7], mtx[11] + mtx[10] * far), 0]
                night_arms = (a[3:7] + ["None"] * 4)[:4] if len(a) > 3 else None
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
        elif a[0] in ("magneet", "stasis") and len(a) >= 2 and conn is not None:
            kind = 1 if a[0] == "magneet" else 2
            if a[1] == "los":
                if rune:
                    conn.send(rune_line(0, rune[1], rune[2]))
                rune = rune_drop = None
                conn.send("WPN 6 0 0 0 0 0 0 0 0 0 0 0 0 0")  # Slate weer weg
            elif a[1] == "draai" and len(a) >= 4:
                rune_swing = (float(a[2]), float(a[3]))
            elif a[1] == "val" and rune and mtx is not None:
                rune_drop = (mtx[3], mtx[11], mtx[7], mtx[7] + 7.0, time.time())
            elif a[1] == "klap" and rune and rune[0] == 2 and mtx is not None:
                x, y, z = rune[2]
                fx, fz = (x - fixed[0], z - fixed[2]) if fixed else (mtx[2], mtx[10])
                fl = math.hypot(fx, fz) or 1.0
                conn.send(f"RIMP {rune[1]} {fx / fl * 400:.1f} 100 {fz / fl * 400:.1f} {x:.2f} {y:.2f} {z:.2f} 1 1 1 0 {stage}")
            elif a[1] == "pijl" and len(a) >= 3 and rune and rune[0] == 2 and mtx is not None:
                x, y, z = rune[2]
                force, up = float(a[3]) if len(a) > 3 else 2000.0, math.radians(float(a[4]) if len(a) > 4 else 20.0)
                away = math.atan2(x - mtx[3], z - mtx[11]) - math.radians(float(a[2]))
                push = (force * math.cos(up) * math.sin(away), force * math.sin(up), force * math.cos(up) * math.cos(away))
                conn.send(f"RSUM {rune[1]} {push[0]:.1f} {push[1]:.1f} {push[2]:.1f} {x:.2f} {y:.2f} {z:.2f} 1 {stage}")
                log("richtingspijl van de vriend: stoot", [round(v) for v in push])
            elif a[1] == "pak" and rune_last in rune_seen:
                rune = [kind, rune_last, rune_seen[rune_last], time.time()]
            elif len(a) >= 5:
                rune = [kind, f"{int(a[1], 16):08x}", tuple(float(v) for v in a[2:5]), time.time()]
            else:
                log("kan niet: geen voorwerp bekend of vast")
            log("rune van de vriend:", rune, rune_swing)
        elif a[0] == "fakkel" and len(a) >= 2 and conn is not None:
            fires = {"uit": 0, "aan": 1, "blauw": 2}
            if a[1] == "weg":
                torch = None
                conn.send("WPN 0 0 0 0 0 0 0 0 0 0 0 0 0 0")
                conn.send("ACT 240")
            elif a[1] in fires:
                held = a[2] if len(a) > 2 else torch[0] if torch else "Weapon_Sword_043"
                torch = [held, fires[a[1]], 0.0]
                conn.send(f"ACT {242 if 'Lsword' in held else 243 if 'Spear' in held else 241}")
            log("fakkel van de vriend:", torch)
        elif a[:2] == ["pijl", "klaar"]:
            arrow_worn = None
            if len(a) > 2 and a[2] in ARROWS:
                arrow_worn = [ARROWS[a[2]], min(5, max(1, int(a[3]))) if len(a) > 3 and a[3].isdigit() else 1, 0.0]
            log("pijl die de vriend klaar heeft:", ARROW_NAMES[arrow_worn[0]] if arrow_worn else "geen")
        elif a[:2] == ["pijl", "nat"]:
            arrow_wet = a[2:] != ["uit"]
            log("bompijlen van de vriend:", "te nat, geen ontploffing" if arrow_wet else "ontploffen")
        elif a[:2] == ["pijl", "variant"]:
            if len(a) > 2 and a[2] in ("1", "2"):
                arrow_variant = int(a[2])
            log("ontploffing van een bompijl: variant", arrow_variant)
        elif a[0] == "pijl" and conn is not None and mtx is not None and fixed is not None:
            try:
                spot = tuple(float(v) for v in a[1:4]) if len(a) > 4 and a[4] in ARROWS else None
                rest = a[4:] if spot else a[1:]
                kind = ARROWS[rest[0]]
                count = min(5, max(1, int(rest[1]))) if len(rest) > 1 and rest[1].isdigit() else 1
                where = rest[-1] if rest[-1] in ("links", "rechts", "voor", "ver") else "links"
            except (KeyError, IndexError, ValueError):
                log("pijl SOORT [N] [links|rechts|voor|ver] of pijl X Y Z SOORT [N], soort is een van", ", ".join(ARROWS))
                continue
            now = time.time()
            wait = 0.4 if arrow_ready.get(kind, 0) > now or (arrow_worn and arrow_worn[0] == kind) else 2.0
            arrow_ready[kind] = now + 20
            fl = math.hypot(mtx[2], mtx[10]) or 1.0
            target = spot or arrow_target((mtx[3], mtx[7], mtx[11]), (mtx[2] / fl, mtx[10] / fl), where)
            bow = (fixed[0], fixed[1] + 1.4, fixed[2])
            conn.send(arrow_line(0, kind, count, bow))
            for goal in arrow_volley(bow, target, count):
                arrow_nr = arrow_nr % 9999 + 1
                arrows.append((arrow_variant * 10000 + arrow_nr, kind, bow, goal, now + wait))
            log(f"vriend schiet over {wait} s {count}x {ARROW_NAMES[kind]} naar", [round(v, 1) for v in target])
        elif a[0] in ("tabletbom", "ijspilaar") and conn is not None and mtx is not None:
            verb = "BOMB" if a[0] == "tabletbom" else "ICE"
            if a[1:2] in (["af"], ["weg"]):
                for (kind, slot), item in tablet.items():
                    if kind != verb or verb == "ICE" and a[2:] and str(slot) != a[2]:
                        continue
                    if a[1] == "af":
                        item[3], item[4] = 1, time.time() + 4
                    else:
                        item[1], item[4] = 0, time.time() + 2
                continue
            cube = verb == "BOMB" and a[-1] == "kubus"
            words = a[1:-1] if cube else a[1:]
            try:
                far = float(words[0]) if words else 4 if verb == "BOMB" else 6
                slot = int(cube) if verb == "BOMB" else int(words[1]) if len(words) > 1 else 0
                assert 0 <= slot <= 2
            except (ValueError, AssertionError):
                log("tabletbom [D] [kubus] | af | weg ; ijspilaar [D] [0..2] | weg [0..2]")
                continue
            fl = math.hypot(mtx[2], mtx[10]) or 1.0
            tablet_nr += 1
            tablet[verb, slot] = [tablet_nr, (3 if cube else 1) if verb == "BOMB" else 1,
                                  (mtx[3] + mtx[2] / fl * far, mtx[7] + (0.5 if verb == "BOMB" else 0), mtx[11] + mtx[10] / fl * far), 0, math.inf]
        elif a[0] == "vuurtje" and conn is not None:
            word = a[1] if len(a) > 1 else "4"
            if word == "link":
                if link_camp is None or a[2:] not in (["aan"], ["uit"]):
                    log("vuurtje link aan|uit ; Link moet eerst een kampvuur hebben")
                    continue
                conn.send(f"CAMX {link_camp[0]} {link_camp[1]} {link_camp[2]} {int(a[2] == 'aan')} {stage}")
            elif word == "stil":
                camp = None
            elif word in ("uit", "aan", "weg"):
                if camp:
                    camp[1], camp[3] = {"weg": 0, "uit": 1, "aan": 2}[word], 0
            else:
                try:
                    fl, far = math.hypot(mtx[2], mtx[10]) or 1.0, float(word)
                except (TypeError, ValueError):
                    log("vuurtje [D] | uit | aan | weg | stil | link aan | link uit")
                    continue
                camp_nr += 1
                camp = [camp_nr, 2, (mtx[3] + mtx[2] / fl * far, mtx[7] + 0.3, mtx[11] + mtx[10] / fl * far), 0]
        elif a[0] == "vlam" and conn is not None and len(a) > 1:
            if a[1] in ("uit", "stil"):
                if blaze and a[1] == "uit":
                    conn.send(f"OFIR {blaze[0]} 0 {stage}")
                blaze = None
                continue
            target = enemies.near_link() if a[1] == "vijand" else a[1]
            if target is None:
                log("geen vijand bekend")
                continue
            blaze = [target, 2 if a[2:] == ["blauw"] else 1, 0]
        elif a[0] in ("gras", "brand") and conn is not None:
            try:
                if a[1] == "voor":
                    fl, far = math.hypot(mtx[2], mtx[10]) or 1.0, 5 if a[0] == "gras" else 8
                    spot, rest = (mtx[3] + mtx[2] / fl * far, mtx[7], mtx[11] + mtx[10] / fl * far), a[2:]
                else:
                    spot, rest = tuple(float(v) for v in a[1:4]), a[4:]
                x, y, z = spot
                if a[0] == "gras":
                    line = f"GRAS 1 15 {x:.2f} {y:.2f} {z:.2f} {float(rest[0]) if rest else 2.0:.2f} 10 {stage}"
                else:
                    cx, cz = math.floor(x / 1.5), math.floor(z / 1.5)
                    bits = 1 << ((cz & 7) * 8 + (cx & 7))
                    line = f"BRND {cx >> 3} {cz >> 3} {bits & 0xffffffff:x} {bits >> 32:x} {stage}"
            except (IndexError, TypeError, ValueError):
                log("gras X Y Z [R], gras voor [R], brand X Y Z of brand voor")
                continue
            conn.send(line)
            log(line)
        elif a[0] == "speld" and conn is not None:
            try:
                color = int(a[1])
                if not 0 <= color <= 4:
                    raise ValueError
                if a[2:] == ["weg"]:
                    line = f"MPIN {color} 0 0 0 0 0"
                else:
                    if len(a) >= 5:
                        x, y, z = (float(v) for v in a[2:5])
                    else:
                        fl, far = math.hypot(mtx[2], mtx[10]) or 1.0, float(a[2]) if len(a) > 2 else 60.0
                        x, y, z = mtx[3] + mtx[2] / fl * far, mtx[7], mtx[11] + mtx[10] / fl * far
                    line = f"MPIN {color} 1 {x:.2f} {y:.2f} {z:.2f} 0"
            except (IndexError, TypeError, ValueError):
                log("speld KLEUR [D], speld KLEUR X Y Z of speld KLEUR weg (KLEUR 0..4)")
                continue
            conn.send(line)
            log(line)
        elif a[0] == "vijand" and conn is not None:
            enemies.command(a[2] if a[1:2] == ["leven"] and len(a) > 2 else a[1] if len(a) > 1 else "")
        elif a[0] == "race" and race and conn is not None:
            try:
                race.command(a[1:])
            except ValueError:
                log("ongeldig commando:", c.strip())
        elif a[0] == "stuur":
            steer = None if len(a) < 3 else {"gates": [tuple(float(v) for v in g.split(",")) for g in a[1:]], "at": 0.0, "cam": None, "tap": 0.0, "n": 0}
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
            if not mirror:
                conn.send(f"GEAR {GEAR}")
            last_hp = now
        if gear_queue and now >= gear_queue[0][0]:
            pieces = GEAR.split()
            while gear_queue and now >= gear_queue[0][0]:
                _, k, value = gear_queue.pop(0)
                pieces[k] = value
            GEAR = " ".join(pieces)
            conn.send(f"GEAR {GEAR}")
        if act_queue and now >= act_next:
            log("actie", act_queue[0])
            conn.send(f"ACT {act_queue.pop(0)}")
            act_next = now + 2.5
        if night_group and now - night_group_at >= 1.0:
            night_group_at = now
            for nr, name, at in night_group:
                known = enemies.known.get(f"{nr:08x}")
                x, y, z = enemies.where(known) if known else at
                conn.send(f"ESPN {nr:08x} {name} 1 1000 1 0 0 {x:.2f} 0 1 0 {y:.2f} 0 0 1 {z:.2f} {stage}")
        if night and now - night[3] >= 1.0:
            if night_arms:
                conn.send(f"EARM {night[0]:08x} {' '.join(night_arms)} NormalArrow {stage}")
            conn.send(night_line(1, 1000))  # hoog : de kopie houdt haar eigen leven
            night[3] = now
        if arrow_worn and now - arrow_worn[2] >= 5 and fixed is not None:
            arrow_worn[2] = now
            conn.send(arrow_line(0, arrow_worn[0], arrow_worn[1], fixed))
        if tablet and now - tablet_at >= 0.1:
            tablet_at = now
            for line in tablet_lines(now):
                conn.send(line)
        for line in arrow_step(now) + fire_step(now):
            conn.send(line)
        if torch and now - torch[2] >= 0.4:  # de plugin rekent vuur na 1,5 s stilte als uit
            torch[2] = now
            conn.send(f"WPN 0 {zlib.crc32(torch[0].encode()):08x} 1 0 0 -0.3 0 1 0 1 0 0 1 0.3 2" + (f" {torch[1]}" if torch[1] else ""))
        if rune:
            holding = rune[0] == 1
            rune_step(now)
            if holding:  # Slate schuin voor zijn borst
                conn.send(f"{SLATE} 1 0 0 0.10 0 1 0 1.25 0 0 1 0.55")
        if map_enemy and now - map_enemy[3] >= 1.0:
            x, y, z = map_enemy[2]
            conn.send(f"EHAS {map_enemy[0]} {map_enemy[1]} 1000 1000 {x:.2f} {y:.2f} {z:.2f} {stage}")
            conn.send(f"EDST {map_enemy[0]} 50")  # ver weg : Link krijgt de leiding, de kopie loopt en vecht zelf
            map_enemy[3] = now
        if button_held and button and now - button_at > 0.25:
            button_at = now
            conn.send(f"PULSE {button} 1")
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
        racing = race and race.step()
        if racing:
            (px, py, pz), yaw, pose = racing
            pose, hand = (pose + " 0").split()[:2]
            if race_act != hand:
                race_act = hand
                conn.send(f"ACT {240 + int(hand)}")
            ux, uz = math.sin(yaw), math.cos(yaw)
            conn.send(f"MTX {uz:.4f} 0 {ux:.4f} {px:.2f} 0 1 0 {py:.2f} {-ux:.4f} 0 {uz:.4f} {pz:.2f} {pose} MainField")
        elif mode in ("spawn", "follow", "at"):
            x, y, z = mtx[3], mtx[7], mtx[11]
            fx, fz = mtx[2], mtx[10]
            fl = math.hypot(fx, fz) or 1.0
            fx, fz = fx / fl, fz / fl
            if mode == "follow" or (mode == "spawn" and fixed is None):
                fixed = (x + fx * dist, y, z + fz * dist)
                if mode == "spawn":
                    log("vriend staat op", fixed)
            if fly and mode == "at":
                gone, fly_at = min(time.time() - fly_at, 0.5), time.time()
                fixed = tuple(p + v * gone for p, v in zip(fixed, fly))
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
            if fly and mode == "at" and (fly[0] or fly[2]):
                ux, uz = fly[0] / math.hypot(fly[0], fly[2]), fly[2] / math.hypot(fly[0], fly[2])
            elif look is not None:
                ux, uz = math.sin(math.radians(look)), math.cos(math.radians(look))
            if not mirror:
              conn.send(f"MTX {uz:.4f} 0 {ux:.4f} {px:.2f} 0 1 0 {py:.2f} {-ux:.4f} 0 {uz:.4f} {pz:.2f} "
                      f"{MAGNE_ANIM if rune and rune[0] == 1 else pose_nr} {stage}")
        if steer:
            steer_step(steer)
        enemies.step()
        boss_fight.step()
        if moon and time.time() - moon[2] >= 1:
            moon_line()
        if weather and not moon and time.time() - weather[1] >= 1:
            weather_line()
    time.sleep(0.015 if mirror else 0.05)
