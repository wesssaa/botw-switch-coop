"""Essais automatiques du relais (tools/relay.py), sans le jeu.

Lance un relais sur un port local libre, y connecte de faux joueurs et verifie :
identifiants, retransmission des positions, memoire des drapeaux (doublons,
etat complet), horloge de session (joueur de reference, releve quand il part),
outil de pilotage hors numerotation, memoire relue apres redemarrage.

Usage : python tools/test_relay.py      (code de sortie 0 si tout passe)
"""
import atexit
import json
import os
import random
import runpy
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import types

HERE = os.path.dirname(os.path.abspath(__file__))
# De relay draait uit een eigen kopie : een git-merge of virusscan die relay.py tijdens de test even weghaalt of
# vasthoudt, gaf "arrete au demarrage (code 2)" (Python kan het bestand dan niet openen ; een bezette poort geeft code 1).
_COPY = tempfile.mkdtemp(prefix="botw-relaytest-")
atexit.register(shutil.rmtree, _COPY, ignore_errors=True)
RUN = os.path.join(_COPY, "tools")
os.mkdir(RUN)
for _script in os.listdir(HERE):
    if _script.endswith(".py"):  # ook relay_ruta.py : zonder dat bestand kent de relay --ruta-telemetry niet (ook code 2)
        shutil.copy(os.path.join(HERE, _script), RUN)


def read_versions():
    """Version du protocole cote relais et cote plugin (elles doivent etre egales)."""
    import re
    with open(os.path.join(HERE, "relay.py"), encoding="utf-8") as f:
        relay = int(re.search(r"^PROTOCOL_VERSION = (\d+)", f.read(), re.M).group(1))
    hpp = os.path.join(HERE, "..", "plugin", "overlay", "source", "program", "protocol.hpp")
    with open(hpp, encoding="utf-8") as f:
        plugin = int(re.search(r"constexpr int Version = (\d+);", f.read()).group(1))
    return relay, plugin


VERSION = read_versions()[0]


def digest(challenge, password):
    import hashlib
    return hashlib.sha256((challenge + password).encode("utf-8")).hexdigest()


class Fake:
    def __init__(self, port, version=VERSION, password=None, recvbuf=None, source=None):
        """Faux joueur ; version=None : plugin ancien qui n'annonce pas de version.
        password : repond au defi de HELLO avec ce mot de passe (None : ne repond pas)."""
        self.sock = socket.create_connection(("127.0.0.1", port), timeout=5, source_address=(source, 0) if source else None)
        if recvbuf is not None:
            self.sock.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, recvbuf)
        self.buf = b""
        self.lines = []
        self.hello = self.expect("HELLO")
        self.pid = int(self.hello.split()[1])
        self.challenge = self.hello.split()[3] if len(self.hello.split()) > 3 else ""
        if version is not None:
            self.send(f"VER {version}")
        if password is not None:
            self.send(f"AUTH {digest(self.challenge, password)}")

    def send(self, text):
        self.sock.sendall((text + "\n").encode("ascii"))

    def pump(self, seconds=0.6):
        """Lit ce qui arrive pendant `seconds`."""
        end = time.time() + seconds
        while time.time() < end:
            self.sock.settimeout(max(0.01, end - time.time()))
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                break
            if not chunk:
                break
            self.buf += chunk
            while b"\n" in self.buf:
                raw, self.buf = self.buf.split(b"\n", 1)
                self.lines.append(raw.decode("ascii"))

    def expect(self, prefix, seconds=3.0):
        end = time.time() + seconds
        while time.time() < end:
            for i, line in enumerate(self.lines):
                if line.startswith(prefix):
                    return self.lines.pop(i)
            self.pump(0.1)
        raise AssertionError(f"ligne '{prefix}...' non recue ; recu : {self.lines}")

    def take(self, prefix):
        got = [l for l in self.lines if l.startswith(prefix)]
        self.lines = [l for l in self.lines if not l.startswith(prefix)]
        return got

    def closed(self, seconds=2.0):
        """Vrai si le relais a ferme la liaison (les lignes recues restent dans self.lines)."""
        end = time.time() + seconds
        while time.time() < end:
            self.sock.settimeout(max(0.01, end - time.time()))
            try:
                chunk = self.sock.recv(65536)
            except socket.timeout:
                return False
            except OSError:
                return True
            if not chunk:
                return True
            self.buf += chunk
            while b"\n" in self.buf:
                raw, self.buf = self.buf.split(b"\n", 1)
                self.lines.append(raw.decode("ascii"))
        return False

    def close(self):
        self.sock.close()


def start_relay(port, state, *extra, limits=None, accept_error=False, shutdown_stdin=False, output=None):
    command = [sys.executable, "-u"]
    # De nepspelers sturen maar af en toe een plek. Op een volle pc zit er soms meer dan 3 s tussen, dan staat een speler voor
    # de relay in geen enkele scene en stopt de reeks. Een test die het verlopen zelf bekijkt, geeft de echte 3.0 mee.
    limits = {"SCENE_POSE_LIFETIME": 30.0, **(limits or {})}
    # Bornes reduites dans le processus d'essai seulement, sans option publique supplementaire.
    # De map van de relay hoort in het zoekpad, zoals bij gewoon starten : anders vindt hij relay_ruta.py niet.
    setup = "import os, runpy, sys\nsys.path[0] = os.path.dirname(sys.argv[1])\nns = runpy.run_path(sys.argv.pop(1))\n"
    setup += f"ns['main'].__globals__.update({limits!r})\n"
    if accept_error:
        setup += ("import socket\n"
                  "class FlakySocket(socket.socket):\n"
                  "    failed = False\n"
                  "    def accept(self):\n"
                  "        if not FlakySocket.failed:\n"
                  "            FlakySocket.failed = True\n"
                  "            raise OSError('accept simule')\n"
                  "        return super().accept()\n"
                  "socket.socket = FlakySocket\n")
    command += ["-c", setup + "sys.exit(ns['main']())"]
    command += [os.path.join(RUN, "relay.py"), "--port", str(port)]
    if state is not None:
        command += ["--state", state]
    if "--max-players" not in extra:
        command += ["--max-players", "16"]   # veel tests gebruiken drie spelers ; de grens zelf : seat_tests
    if "--mates" not in extra and "--max-players" not in extra:
        command += ["--mates", "0"]          # die kijken naar het doorgeven zelf ; wie wie ziet : mate_tests en pop_tests
    command.extend(extra)
    env = dict(os.environ, BOTW_COOP_SHUTDOWN_STDIN="1") if shutdown_stdin else None
    errors = tempfile.TemporaryFile()
    stdout = open(output, "wb") if output else subprocess.DEVNULL
    proc = subprocess.Popen(command, env=env, stdin=subprocess.PIPE if shutdown_stdin else None,
                            stdout=stdout, stderr=errors)
    if output:
        stdout.close()
    deadline = time.monotonic() + 90.0  # alleen wachten op de start ; op lage prioriteit naast het spel gemeten : tot 28 s
    while time.monotonic() < deadline:
        if proc.poll() is not None:
            errors.seek(0)
            why = errors.read()[-300:].decode("utf-8", "replace")
            raise RuntimeError(f"le relais s'est arrete au demarrage (code {proc.returncode}) : {why}")
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2) as probe:
                # Le port ecoute avant la lecture de l'etat et l'ouverture SQLite.
                # Attendre HELLO, puis la fermeture cote relais qui libere notre rang.
                probe.settimeout(max(0.1, deadline - time.monotonic()))
                with probe.makefile("rb") as stream:
                    if stream.readline(128).startswith(b"HELLO "):
                        probe.shutdown(socket.SHUT_WR)
                        if stream.read(1) == b"":
                            return proc
        except OSError:
            pass
        time.sleep(0.1)
    proc.kill()
    proc.wait()
    raise RuntimeError("le relais ne repond pas au demarrage")


def free_port():
    """Vrije poort onder het bereik (49152+) waaruit Windows zelf poorten uitdeelt : anders kan een andere verbinding
    hem nog pakken voordat de relay start."""
    while True:
        port = random.randrange(30000, 49000)
        with socket.socket() as s:
            if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
                s.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            try:
                s.bind(("127.0.0.1", port))
            except OSError:
                continue
            return port


MTX_MATRIX = "MTX 1 0 0 10 0 1 0 20 0 0 1 30"
MTX = f"{MTX_MATRIX} 0 MainField"


def rejected(port):
    """Une connexion en trop est fermee sans meme recevoir HELLO."""
    with socket.create_connection(("127.0.0.1", port), timeout=2) as sock:
        try:
            return sock.recv(1) == b""
        except socket.timeout:
            return False
        except ConnectionResetError:
            return True


def presence_tests(check):
    """EHAS : kaartvijand die maar een speler heeft (plugin enemy_presence.hpp)."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send(MTX)
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.expect(f"MTX {a.pid} ")
        line = "2f4244e6 Enemy_Chuchu_Junior 3 3 -700.5 178.0 1790.25 MainField"
        a.send(f"EHAS {line}")
        got = b.expect("EHAS")
        check("vijand van de een gemeld aan de ander", got == f"EHAS {a.pid} {line}", got)
        for bad in ("2f4244e6 Npc_Chuchu 3 3 0 0 0 MainField", "00000000 Enemy_Keese 1 1 0 0 0 MainField", "2f4244e6 Enemy_Keese 0 1 0 0 0 MainField",
                    "2f4244e6 Enemy_Keese 2 1 0 0 0 MainField", "2f4244e6 Enemy_Keese 1 1 20000 0 0 MainField", "2f4244e6 Enemy_Keese 1 1 nan 0 0 MainField",
                    "2f4244e6 Enemy_Keese 1 1 0 0 0 CDungeon/Dungeon036", "2f4244e6 Enemy_Keese 1 1 0 0 MainField"):
            a.send(f"EHAS {bad}")
        a.send("SAVED 21")
        b.expect("SAVED")
        check("ongeldige EHAS niet doorgegeven", not b.take("EHAS"), str(b.lines))
        # Verslagen door B : meldt A hem daarna toch nog levend, dan hoort A dat, en B krijgt geen kopie.
        b.send("LIFE 2f4244e6 0")
        a.expect(f"LIFE {b.pid} 2f4244e6 0 ")
        a.send(MTX)
        a.send(f"EHAS {line}")
        got = a.expect("LIFE 0 2f4244e6 ")
        check("al verslagen vijand : de afzender hoort dat hij dood is", got == "LIFE 0 2f4244e6 0 MainField", got)
        a.send("SAVED 22")
        b.expect("SAVED")
        check("... en de ander krijgt hem niet meer gemeld", not b.take("EHAS"), str(b.lines))
        # Een skelet staat weer op : leven 0 is daar geen dood.
        b.send("LIFE 0000beef 0")
        a.expect(f"LIFE {b.pid} 0000beef 0 ")
        a.send(MTX)
        a.send("EHAS 0000beef Enemy_Bokoblin_Bone_Junior_AllDay 1 1 0 0 0 MainField")
        check("skelet met leven 0 wordt gewoon weer gemeld", bool(b.expect("EHAS")) and not a.take("LIFE 0 "), str(a.lines))
        # Bloedmaan : de vijand is er weer voor allebei.
        a.send("FLAGR 1a2b3c4d 1")
        b.expect("FLAGR")
        a.send("FLAGR 1a2b3c4d 0")
        a.pump(0.3)
        a.send(MTX)
        a.send(f"EHAS {line}")
        got = b.expect("EHAS")
        check("na de bloedmaan telt de oude dood niet meer", got == f"EHAS {a.pid} {line}", got)

        # Ver weg en rustig : een paar meter verschil wisselt de leiding niet (sessie 22-12-2026 : 80 tegen 77 m).
        def poses(ax, bx):
            a.send(f"MTX 1 0 0 {ax} 0 1 0 0 0 0 1 0 0 MainField")
            b.send(f"MTX 1 0 0 {bx} 0 1 0 0 0 0 1 0 0 MainField")
            a.pump(0.05)
            b.pump(0.05)

        def report(ax, bx, seconds, enemy="cafe00a1"):
            until = time.monotonic() + seconds
            while time.monotonic() < until:
                poses(ax, bx)
                a.send(f"EMTX {enemy} {ax} 1 0 0 0 0 1 0 0 0 0 1 0")
                b.send(f"EDST {enemy} {bx}")
                a.pump(0.05)
                b.pump(0.05)

        poses(80, 90)
        a.send("EMTX cafe00a1 80 1 0 0 0 0 1 0 0 0 0 1 0")
        b.expect(f"EOWN {a.pid} cafe00a1 ")
        report(80, 74, 6.0)
        check("leiding : 6 m dichterbij op 80 m is te weinig om te wisselen", not b.take(f"EOWN {b.pid} cafe00a1 "), str(b.lines))
        report(80, 60, 0.5)
        check("leiding : duidelijk dichterbij wisselt wel", bool(b.take(f"EOWN {b.pid} cafe00a1 ")), str(b.lines))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def shared_item_tests(check):
    """Kisten blijven per speler ; kleding (ARMR) en sleutelvoorwerpen (KITM) gaan in beide richtingen naar de ander."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send(MTX)
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.expect(f"MTX {a.pid} ")
        for one, other, way in ((a, b, "host naar gast"), (b, a, "gast naar host")):
            for line in ("ARMR Armor_043_Lower", "KITM Obj_Maracas"):
                one.send(line)
                got = other.expect(line[:4])
                check(f"{line[:4]} {way}", got == f"{line[:4]} {one.pid} {line[5:]}", got)
            one.pump(0.2)
            check(f"... {way} : niet terug naar de afzender", not one.take("ARMR") and not one.take("KITM"), str(one.lines))
            # Ander gebied (de een in een shrine) : komt ook aan.
            one.send(f"{MTX_MATRIX} 0 CDungeon/Dungeon036")
            one.send("ARMR Armor_043_Upper")
            check(f"kleding {way} vanuit een shrine", other.expect("ARMR") == f"ARMR {one.pid} Armor_043_Upper", "")
            one.send(MTX)
        for bad in ("KITM Weapon_Sword_044", "KITM Item_Ore_A", "KITM Armor_043_Lower", "KITM Obj_X extra", "KITM Obj-X", "KITM", "ARMR Obj_Maracas"):
            a.send(bad)
        a.send("SAVED 23")
        b.expect("SAVED")
        check("inhoud van een kist (wapen, materiaal) gaat niet als kleding of sleutelvoorwerp mee",
              not b.take("KITM") and not b.take("ARMR"), str(b.lines))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def mail_tests(tmp, check):
    """Bevestigde bezorging : een gift, kleding of sleutelvoorwerp raakt nooit kwijt en komt nooit dubbel."""
    state = os.path.join(tmp, "mail.json")
    port = free_port()
    relay = start_relay(port, state)
    one, two, three = "1" * 32, "2" * 32, "3" * 32
    peers = []
    sword = "0 Weapon_Sword_001 1 1200 20 5"

    def join(save, cap=True, nick=None):
        p = Fake(port)
        peers.append(p)
        if nick:
            p.send(f"NICK {nick}")
        if save:
            p.send(f"PROF {save}")
        if cap:
            p.send("CAP MAIL 1")
        return p

    def agree(giver, receiver, serial, item=sword, cook=None):
        if cook:
            giver.send(f"GIVK {serial} {cook}")
            receiver.expect("GIVK")
        giver.send(f"GIVE {serial} {item}")
        receiver.expect("GIVE")
        receiver.send(f"GIVR {giver.pid} {serial} 1")
        giver.expect("GIVR")

    def mail(p):
        """(id, soort, afzender, inhoud) van het volgende bericht."""
        return p.expect("MAIL").split(" ", 4)[1:]

    def gone(p):
        p.close()
        peers.remove(p)
        time.sleep(0.3)

    try:
        a = join(one)
        check("post : eerste speler alleen, CAP MAIL 1", a.expect("CAP MAIL") == "CAP MAIL 1")
        b = join(two)
        check("... tweede erbij : allebei CAP MAIL 2", a.expect("CAP MAIL") == "CAP MAIL 2" and b.expect("CAP MAIL") == "CAP MAIL 2")

        # Gewoon geven.
        agree(a, b, 640)
        a.send("GIVO 640")
        got, taken = mail(b), mail(a)
        check("gift vastgelegd : ontvanger krijgt GIVX, gever GIVT, zelfde voorwerp",
              got[1:] == ["GIVX", str(a.pid), f"640 {sword}"] and taken[1:] == ["GIVT", str(b.pid), f"640 {sword}"], f"{got} {taken}")
        a.send("GIVO 640")
        a.pump(0.4)
        b.pump(0.1)
        check("... dezelfde gift nog eens vragen verandert niets", not a.take("MAIL") + a.take("GIVF") + b.take("MAIL") + b.take("GIVD"))
        a.send(f"MACK {taken[0]}")
        b.send(f"MACK {taken[0]}")   # niet zijn post
        time.sleep(0.2)

        # Ontvanger weg voor hij opsloeg : opnieuw, met hetzelfde nummer.
        gone(b)
        b = join(two)
        again = mail(b)
        check("ontvanger valt weg voor zijn save : dezelfde post opnieuw", again[:2] == got[:2] and again[3] == got[3], str(again))
        b.send(f"MACK {again[0]}")
        time.sleep(0.2)
        gone(b)
        b = join(two)
        b.pump(0.5)
        check("... en na MACK nooit meer", not b.take("MAIL"), str(b.lines))

        # Ontvanger valt weg na zijn ja, voor het besluit.
        agree(a, b, 704)
        gone(b)
        a.take("BYE")
        a.send("GIVO 704")
        taken = mail(a)
        b = join(two)
        got = mail(b)
        check("ontvanger weg na zijn ja : de gift wacht op hem", taken[1] == "GIVT" and got[1] == "GIVX" and got[3] == f"704 {sword}", f"{taken} {got}")
        a.send(f"MACK {taken[0]}")
        b.send(f"MACK {got[0]}")

        # Gever valt weg na het besluit, voor hij iets hoorde.
        agree(a, b, 768)
        a.send("GIVO 768")
        got = mail(b)
        gone(a)
        a = join(one)
        taken = mail(a)
        check("gever weg na het besluit : hij moet het nog steeds afgeven", taken[1] == "GIVT" and taken[3] == f"768 {sword}", str(taken))
        a.send("GIVO 768")
        a.pump(0.3)
        check("... zijn herhaalde vraag telt niet dubbel", not a.take("GIVF") + a.take("MAIL"))

        # Server valt om : post en vastgelegde gift staan in het bestand.
        relay.kill()
        relay.wait()
        for p in list(peers):
            gone(p)
        relay = start_relay(port, state)
        b, a = join(two), join(one)
        got2, taken2 = mail(b), mail(a)
        check("server omgevallen : allebei nog dezelfde post", (got2[0], taken2[0]) == (got[0], taken[0]), f"{got2} {taken2}")
        a.send("GIVO 768")
        a.pump(0.3)
        check("... en de gift is nog steeds een keer vastgelegd", not a.take("GIVF") + a.take("MAIL"))
        a.send(f"MACK {taken2[0]}")
        b.send(f"MACK {got2[0]}")

        # Wat niet door mag gaan.
        a.send("GIVO 832")
        check("gift zonder aanbod : GIVF", a.expect("GIVF") == "GIVF 832")
        a.send(f"GIVE 896 {sword}")
        b.expect("GIVE")
        a.send("GIVO 896")
        check("... zonder ja : GIVF", a.expect("GIVF") == "GIVF 896")
        b.send(f"GIVR {a.pid} 896 0")
        a.expect("GIVR")
        b.send(f"GIVR {a.pid} 896 1")
        a.expect("GIVR")
        a.send("GIVO 896")
        check("... na een nee : GIVF", a.expect("GIVF") == "GIVF 896")
        agree(a, b, 960)
        a.send("GIVD 960 0 0")
        b.expect("GIVD")
        a.send("GIVO 960")
        check("... ingetrokken : GIVF", a.expect("GIVF") == "GIVF 960")
        for bad in ("GIVO", "GIVO x", "GIVO 0", "GIVO -5", "GIVO 99999999999", "MACK", "MACK zz", "MACK 0123456789abcdef", "CAP MAIL 9"):
            a.send(bad)
        a.pump(0.3)
        b.pump(0.1)
        check("... foute regels doen niets", not a.take("GIVF") + a.take("MAIL") + b.take("MAIL") and relay.poll() is None)

        # Gekookt gerecht : ingredienten blijven erbij.
        cook = "20 300 45 3 2 Item_Fruit_A Item_Meat_01"
        agree(a, b, 1024, "8 Item_Cook_A_01 1 0 0 0", cook)
        a.send("GIVO 1024")
        got, taken = mail(b), mail(a)
        check("gekookt gerecht : hartjes, effect en ingredienten in de post", got[3] == f"1024 8 Item_Cook_A_01 1 0 0 0 {cook}" and taken[3] == got[3], str(got))
        a.send(f"MACK {taken[0]}")
        b.send(f"MACK {got[0]}")

        # Grote aantallen : het gekozen aantal staat in de vraag en in allebei de opdrachten, ook voor elke soort pijl.
        arrows = ("NormalArrow", "FireArrow", "IceArrow", "ElectricArrow", "BombArrow_A", "AncientArrow")
        piles = [f"2 {name} {n} 0 0 0" for name, n in zip(arrows, (1, 6, 200, 994, 998, 999))]
        piles += ["7 Item_Fruit_A 995 0 0 0", "8 Item_Roast_03 200 0 0 0"]
        for i, pile in enumerate(piles):
            serial = 64 * (100 + i)
            a.send(f"GIVE {serial} {pile}")
            asked = b.expect("GIVE")
            b.send(f"GIVR {a.pid} {serial} 1")
            a.expect("GIVR")
            a.send(f"GIVO {serial}")
            got, taken = mail(b), mail(a)
            check(f"precies zoveel gevraagd, afgeschreven en ontvangen : {pile}",
                  asked == f"GIVE {a.pid} {serial} {pile}" and got[1] == "GIVX" and taken[1] == "GIVT" and got[3] == taken[3] == f"{serial} {pile}",
                  f"{asked} {got} {taken}")
            a.send(f"MACK {taken[0]}")
            b.send(f"MACK {got[0]}")

        # Tas vol na het ja, en dan valt de ontvanger twee keer weg : het hele aantal blijft wachten tot het in zijn save staat.
        pile = "7 Item_Fruit_A 500 0 0 0"
        agree(a, b, 7680, pile)
        a.send("GIVO 7680")
        got, taken = mail(b), mail(a)
        a.send(f"MACK {taken[0]}")
        for _ in range(2):
            gone(b)
            b = join(two)
            again = mail(b)
            check("tas vol en wegvallen : dezelfde 500, zelfde nummer", again[0] == got[0] and again[3] == f"7680 {pile}", str(again))
        b.send(f"MACK {got[0]}")
        time.sleep(0.2)
        a.send("GIVO 7680")
        a.pump(0.3)
        b.pump(0.1)
        check("... daarna klaar, een keer afgeschreven", not a.take("MAIL") + a.take("GIVF") + b.take("MAIL"))

        # Tas al vol bij de vraag : de ontvanger zegt geen ja, de gever trekt in en houdt alles.
        a.send(f"GIVE 7744 {pile}")
        b.expect("GIVE")
        a.send("GIVO 7744")
        check("tas vol, geen ja : er gaat niets weg", a.expect("GIVF") == "GIVF 7744")
        a.send("GIVD 7744 0 0")
        b.expect("GIVD")
        b.send(f"GIVR {a.pid} 7744 1")
        a.expect("GIVR")
        a.send("GIVO 7744")
        check("... een ja na het intrekken telt niet meer", a.expect("GIVF") == "GIVF 7744" and not b.take("MAIL") + a.take("MAIL"))

        # Kleding en sleutelvoorwerpen, ook als de ander er niet is.
        a.send("ARMR Armor_043_Lower")
        got = mail(b)
        b.pump(0.3)
        check("kleding als post, niet ook nog als gewone regel", got[1:] == ["ARMR", str(a.pid), "Armor_043_Lower"] and not b.take("ARMR"), str(got))
        b.send(f"MACK {got[0]}")
        gone(b)
        for _ in range(2):
            a.send("KITM Obj_Maracas")
        time.sleep(0.3)
        gone(a)
        b = join(two)
        got = mail(b)
        b.pump(0.3)
        check("sleutelvoorwerp van toen je er niet was, precies een keer", got[1:] == ["KITM", "0", "Obj_Maracas"] and not b.take("MAIL"), str(got))
        b.send(f"MACK {got[0]}")

        # Oudere plugin naast een nieuwe : zoals vroeger.
        a = join(one)
        old = join(None, cap=False)
        a.expect("CAP MAIL")
        a.send("KITM Obj_Kologu")
        check("oudere plugin krijgt de gewone regel", old.expect("KITM") == f"KITM {a.pid} Obj_Kologu")
        b.expect("MAIL")
        agree(a, old, 1088)
        a.send("GIVO 1088")
        check("gift aan een oudere plugin : gewoon GIVD, de gever geeft het af",
              old.expect("GIVD") == f"GIVD {a.pid} 1088 {old.pid} 1" and mail(a)[1] == "GIVT")
        agree(a, old, 1152)
        gone(old)
        a.send("GIVO 1152")
        check("... is die weg, dan gaat het niet door", a.expect("GIVF") == "GIVF 1152")
        old = join(None, cap=False)
        a.take("GIVE")
        old.send(f"GIVE 5 {sword}")
        a.expect("GIVE")
        a.send(f"GIVR {old.pid} 5 1")
        old.expect("GIVR")
        old.send(f"GIVD 5 {a.pid} 1")
        check("gift van een oudere plugin : gewoon GIVD", a.expect("GIVD") == f"GIVD {old.pid} 5 {a.pid} 1")

        # Zelfde save op twee verbindingen : de nieuwste krijgt de post, de andere hoort dat.
        twin = join(one)
        check("zelfde save nog eens : oude verbinding uit", a.expect("CAP MAIL 0") == "CAP MAIL 0" and twin.expect("CAP MAIL 2") == "CAP MAIL 2")
        check("... met de open post", mail(twin)[1] == "GIVT")
        a.send("GIVO 1152")
        check("... en de oude legt niets meer vast", a.expect("GIVF") == "GIVF 1152")
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()

    # Kapot of vreemd bestand : alleen geldige post telt.
    good = ["0123456789abcdef", "KITM", "", "Obj_Maracas"]
    with open(state, "w", encoding="utf-8") as f:
        json.dump({"flags": [], "mail": {one: [good, ["x", "KITM", "", "Obj_A"], ["0123456789abcde0", "PAD", "", "1"], 5,
                                               ["0123456789abcde1", "KITM", "", "Obj_A\nHP 1 1"], ["0123456789abcde2", "KITM", "", 3]],
                                        "kort": [good], two: "niets"}, "gifts_done": [3, "x", f"{one}:7"]}, f)
    port = free_port()
    relay = start_relay(port, state, limits={"MAX_MAILS": 3, "MAIL_WINDOW": 2, "MAX_MAIL_SAVES": 2})
    peers = []
    try:
        a = join(one)
        first = mail(a)
        a.pump(0.3)
        check("kapot bestand : alleen de geldige post", first[0] == good[0] and not a.take("MAIL"), str(a.lines))
        b = join(three)
        b.expect("CAP MAIL")
        b.send("CAP MAIL 1")
        b.send("ARMR Armor_001_Head")
        b.send("ARMR Armor_002_Head")
        b.send("ARMR Armor_003_Head")
        second = mail(a)
        a.pump(0.3)
        check("hooguit een paar tegelijk onderweg", not a.take("MAIL"), str(a.lines))
        a.send(f"MACK {first[0]}")
        third = mail(a)
        check("... daarna de volgende, in volgorde", (second[3], third[3]) == ("Armor_001_Head", "Armor_002_Head"), f"{second} {third}")
        agree(b, a, 64)
        a.send(f"MACK {second[0]}")
        for name in ("Armor_004_Head", "Armor_005_Head", "Armor_006_Head"):
            b.send(f"ARMR {name}")
        time.sleep(0.2)
        b.send("GIVO 64")
        check("bus vol : de gift gaat niet door, niets kwijt", b.expect("GIVF") == "GIVF 64" and relay.poll() is None)
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def broken_state_tests(tmp, check):
    """Een half geheugenbestand (stroomuitval) : opzij, de kopie gebruiken, en zonder kopie toch starten."""
    state = os.path.join(tmp, "kapot.json")
    log = os.path.join(tmp, "kapot.log")

    def lines():
        return "".join(open(log, encoding="utf-8").readlines()) if os.path.exists(log) else ""

    def session(flag=None):
        port = free_port()
        relay = start_relay(port, state, "--log", log, limits={"STATE_SAVE_TICKS": 1, "STATE_COPY_EVERY": 0.0})
        p = Fake(port)
        try:
            if flag:
                p.send(f"FLAG {flag} 1")
            p.send("STATE")
            time.sleep(1.0)
            p.pump(0.5)
            return " ".join(p.take("FLAG"))
        finally:
            p.close()
            relay.kill()
            relay.wait()

    session("0000a001")
    session("0000a002")
    check("geheugenbestand : er is een tweede kopie", os.path.exists(state + ".bak") and "flags" in open(state + ".bak", encoding="utf-8").read())
    with open(state, "w", encoding="utf-8") as f:
        f.write('{"flags": ["0000a0')
    got = session()
    check("geheugenbestand kapot : de server start met de kopie", "0000a001" in got and os.path.exists(state + ".kapot"))
    check("geheugenbestand kapot : staat in het log", "reservekopie van het geheugenbestand is gebruikt" in lines())
    with open(state, "w", encoding="utf-8") as f:
        f.write('{"flags": ["0000a003", null, "zz", 5], "moon_flags": null, "time": 5}')
    check("geheugenbestand met verkeerde waarden : de goede regels blijven", session().count("0000a003") == 1)
    for name in (state, state + ".bak"):
        with open(name, "wb") as f:
            f.write(b"\x00" * 40)
    check("geheugenbestand en kopie kapot : de server start leeg", session() == "" and "geen bruikbare reservekopie" in lines())


def dropout_tests(tmp, check):
    """Wegvallen midden in geven, kopen, redden, teleporteren en een kist openen : niets kwijt, niets dubbel, niemand blijft wachten."""
    state = os.path.join(tmp, "wegval.json")
    port = free_port()
    relay = start_relay(port, state, limits={"STATE_SAVE_TICKS": 1})
    one, two = "a" * 32, "b" * 32
    peers = []

    def join(save, nick):
        p = Fake(port)
        peers.append(p)
        p.send(f"NICK {nick.encode().hex()}\nPROF {save}\nCAP MAIL 1")
        p.expect("CAP MAIL")
        return p

    def gone(p):
        p.close()
        peers.remove(p)
        time.sleep(0.3)

    def last_words(p, text):
        """Nog net iets sturen en dan weg. Eerst alles lezen : sluiten met ongelezen regels gooit ook het verzondene weg."""
        p.pump(0.3)
        p.send(text)
        gone(p)

    def item(i):
        return f"7 Item_Fruit_{chr(65 + i % 26)}{i} {i + 1} 0 0 0"

    def collect(p, count, seconds=15.0):
        """Post ophalen en meteen bevestigen, zoals een plugin die net opsloeg. {(soort, inhoud) : aantal keer}"""
        got, end = {}, time.time() + seconds
        while sum(got.values()) < count and time.time() < end:
            p.pump(0.1)
            mails = [l.split(" ", 4)[1:] for l in p.take("MAIL")]
            for _, kind, _, text in mails:
                got[kind, text] = got.get((kind, text), 0) + 1
            if mails:
                p.send("\n".join(f"MACK {m[0]}" for m in mails))
        return got

    try:
        a, b = join(one, "Een"), join(two, "Twee")

        # Allebei 48 cadeaus tegelijk, elk in een keer aangenomen en vastgelegd.
        serials = [64 * (i + 1) for i in range(48)]
        for p in (a, b):
            p.send("\n".join(f"GIVE {s} {item(i)}" for i, s in enumerate(serials)))
        for p, giver in ((b, a), (a, b)):
            p.expect(f"GIVE {giver.pid} {serials[-1]} ")
            p.send("\n".join(f"GIVR {giver.pid} {s} 1" for s in serials))
        for p, receiver in ((a, b), (b, a)):
            p.expect(f"GIVR {receiver.pid} {p.pid} {serials[-1]} ")
        began = time.time()
        for p in (a, b):
            p.send("\n".join(f"GIVO {s}" for s in serials * 2))   # de plugin herhaalt zijn vraag
        a.send("HP 8 16")
        b.expect(f"HP {a.pid} ", 10.0)
        busy = time.time() - began
        want = {(kind, f"{s} {item(i)}"): 1 for i, s in enumerate(serials) for kind in ("GIVX", "GIVT")}
        got = collect(a, 96), collect(b, 96)
        check("allebei 48 cadeaus tegelijk : alles precies een keer, niets geweigerd",
              got == (want, want) and not a.take("GIVF") + b.take("GIVF"), f"{len(got[0])} {len(got[1])} {a.take('GIVF')[:3]}")
        check("... en de server staat er niet stil voor", busy < 3.0, f"{busy:.1f} s")
        time.sleep(0.5)
        for save, nick in ((one, "Een"), (two, "Twee")):
            gone(a if save == one else b)
            p = join(save, nick)
            p.pump(0.4)
            check(f"... na opnieuw verbinden komt er niets meer ({nick})", not p.take("MAIL"))
            a, b = (p, b) if save == one else (a, p)

        # Gever weg na het ja, voor zijn GIVO : het aanbod hoort bij zijn save, niet bij zijn verbinding.
        a.send(f"GIVE 5000 {item(1)}")
        b.expect("GIVE")
        b.send(f"GIVR {a.pid} 5000 1")
        a.expect("GIVR")
        gone(a)
        a = join(one, "Een")
        a.send("GIVO 5000")
        got = collect(a, 1), collect(b, 1)
        check("gever weg na het ja : zijn herhaalde vraag telt nog", got == ({("GIVT", f"5000 {item(1)}"): 1}, {("GIVX", f"5000 {item(1)}"): 1}), str(got))

        # Allebei weg en de server valt om, direct nadat het eerste bericht verteld is.
        a.send(f"GIVE 5064 {item(2)}\nGIVE 5128 {item(3)}")
        b.expect(f"GIVE {a.pid} 5128")
        b.send(f"GIVR {a.pid} 5064 1\nGIVR {a.pid} 5128 1")
        a.expect(f"GIVR {b.pid} {a.pid} 5128")
        a.send("GIVO 5064\nGIVO 5128")
        b.expect("MAIL")
        relay.kill()
        relay.wait()
        for p in list(peers):
            gone(p)
        relay = start_relay(port, state, limits={"STATE_SAVE_TICKS": 1})
        a, b = join(one, "Een"), join(two, "Twee")
        got = collect(a, 2), collect(b, 2)
        check("server valt om zodra hij het vertelt : beide giften liggen vast, bij allebei",
              got == tuple({(kind, f"{s} {item(i)}"): 1 for i, s in ((2, 5064), (3, 5128))} for kind in ("GIVT", "GIVX")), str(got))

        # Aanbod dat nog open stond toen de server omviel.
        a.send("GIVO 5192")
        check("... een aanbod dat hij vergeten is : GIVF, de gever houdt het", a.expect("GIVF") == "GIVF 5192")

        # Kopen : de uitgave ging nog net de deur uit, of juist niet.
        a.send("RUPJ 500 1")
        a.expect("RUPT 500 ")
        b.send("RUPJ 500 1")
        b.expect("RUPT 500 ")
        last_words(a, "RUP -120 2")
        check("kopen en meteen wegvallen : de ander ziet de uitgave", b.expect("RUPT 380 ") == "RUPT 380 1")
        a = join(one, "Een")
        a.send("RUPJ 380 1")
        check("... en die telt niet nog eens", a.expect("RUPT") == "RUPT 380 1")
        gone(a)
        b.send("RUP -80 2")
        b.expect("RUPT 300 ")
        a = join(one, "Een")
        a.send("RUPJ 380 1")
        check("ander koopt terwijl je weg bent : dat geld komt niet terug", a.expect("RUPT") == "RUPT 300 1")
        a.send("RUP -100 2")
        b.send("RUP -100 3")
        a.pump(0.4)
        b.pump(0.1)
        check("allebei tegelijk kopen : allebei betaald", a.take("RUPT")[-1].split()[1] == b.take("RUPT")[-1].split()[1] == "100")

        # Kist open en meteen weg : de ander en wijzelf na terugkomst weten het, een keer.
        last_words(a, "FLAG 5ead9990 1")
        b.pump(0.3)
        check("kist open en meteen weg : de ander hoort het een keer", len([l for l in b.take("FLAG ") if "5ead9990" in l]) == 1)
        a = join(one, "Een")
        a.send(f"{MTX}\nSTATE")
        a.expect("STATEEND")
        check("... en na terugkomst staat hij bij de stand", len([l for l in a.take("FLAG ") if "5ead9990" in l]) == 1)
        b.send("FLAG 5ead9990 1")
        a.pump(0.3)
        check("... zelfde kist bij allebei open : niet nog eens gemeld", not [l for l in a.take("FLAG ") if "5ead9990" in l])

        # Redden : de redder valt weg, de geredde meldt het dan pas.
        a.take("RCLK")
        gone(b)
        a.send("SAVED 3")
        a.pump(0.4)
        check("redder al weg : er gaat geen klok lopen", not [l for l in a.take("RCLK") if not l.endswith(" 0")] and relay.poll() is None)
        b = join(two, "Twee")
        a.send("SAVED 3")
        clock = b.expect(f"RCLK {b.pid} ")
        while clock.endswith(" 0"):
            clock = b.expect(f"RCLK {b.pid} ")
        gone(a)
        b.pump(0.3)
        check("geredde valt weg na zijn redding : de klok van de redder blijft", int(clock.split()[2]) > 0
              and not [l for l in b.take(f"RCLK {b.pid} ") if l.endswith(" 0")], clock)

        # Teleporteren : dezelfde vraag meteen opnieuw is een nieuwe vraag als de eerste weg is.
        a = join(one, "Een")
        a.send("TPQ 1")
        b.expect("TPQ")
        a.send("TPQ 1")
        b.pump(0.3)
        check("zelfde teleportvraag twee keer : een keer doorgegeven", not b.take("TPQ"))
        a.send("TPR 0\nTPQ 1")
        b.expect("TPR")
        check("ingetrokken en meteen opnieuw gevraagd : komt aan", b.expect("TPQ") == f"TPQ {a.pid} 1")
        gone(b)
        b = join(two, "Twee")
        a.send("TPQ 1")
        check("partner viel weg en is terug : dezelfde vraag komt aan", b.expect("TPQ") == f"TPQ {a.pid} 1")
        gone(a)
        b.send("TPR 1")
        a = join(one, "Een")
        a.pump(0.3)
        check("ja op de vraag van wie net wegviel : komt niet later alsnog", not a.take("TPR"))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def terminal_tests(tmp, check):
    """Voetstukken van torens en terminals van Beesten uit een oude wereld (speelsessie van 22-12-2026) : niet bewaren en niet
    delen. 94ca077c : toren van Hateno, f12238cd en f89e7227 : Wind, 1cc64a4e : Water. Alleen de quest van Water loopt al."""
    port = free_port()
    state = os.path.join(tmp, "terminals.json")
    with open(state, "w", encoding="utf-8") as f:
        json.dump({"flags": ["94ca077c", "f12238cd", "1cc64a4e", "6327eaab"], "moon_flags": []}, f)
    relay = start_relay(port, state)
    peers = []
    try:
        for _ in range(2):
            p = Fake(port)
            p.send(MTX)
            peers.append(p)
        a, b = peers
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.send("STATE")
        b.expect("STATEEND")
        got = {x.split()[2] for x in b.lines if x.startswith("FLAG ")}
        check("oude vlaggen van torens en Beesten weggelaten bij het laden", got == {"1cc64a4e", "6327eaab"}, str(got))
        b.lines.clear()
        for h in ("94ca077c", "f12238cd", "ecd6fd3d", "f89e7227"):
            a.send(f"FLAG {h} 1")
        got = [b.expect("FLAG"), b.expect("FLAG")]
        check("Beest pas gedeeld als zijn quest loopt, voetstuk nooit",
              got == [f"FLAG {a.pid} ecd6fd3d 1", f"FLAG {a.pid} f89e7227 1"], str(got))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def korok_reset_tests(tmp, check):
    """Koroks die de gast al had, beginnen opnieuw (niet-delen.txt met "klaar") ; daarna een zaadje voor allebei."""
    port = free_port()
    state = os.path.join(tmp, "koroks.json")
    rules = os.path.join(tmp, "koroks.niet-delen.txt")
    host_id, guest_id = "a1" * 16, "b2" * 16
    old = ["0aaaaaa1", "0aaaaaa2", "0aaaaaa3"]
    peers = []

    def write_rules(*ready):
        with open(rules, "w", encoding="utf-8") as f:
            f.write("# Koroks die de gast al heeft\n" + "".join(f"{h}\n" for h in old) + "".join(f"klaar {x}\n" for x in ready))

    def enter(save=None, cap=True):
        p = Fake(port)
        peers.append(p)
        if cap:
            p.send("CAP KRST 1")
        if save:
            p.send(f"PROF {save}")
        p.send(MTX)
        return p

    def flags_of(p):
        p.take("FLAG ")
        p.send("STATE")
        p.expect("STATEEND")
        return {x.split()[2] for x in p.take("FLAG ")}

    def saved(wanted):
        end = time.monotonic() + 15
        got = None
        while time.monotonic() < end:
            try:
                with open(state, encoding="utf-8") as f:
                    got = json.load(f)["flags"]
                if got == sorted(wanted):
                    return True
            except (OSError, ValueError, KeyError):
                pass
            time.sleep(0.2)
        return got

    def restart():
        for p in peers:
            p.close()
        peers.clear()
        relay.kill()
        relay.wait()
        return start_relay(port, state)

    # Zoals de partij nu is : zonder "klaar" verandert er niets, ook niet voor een plugin die het kent.
    write_rules()
    with open(state, "w", encoding="utf-8") as f:
        json.dump({"flags": [old[0], "22220000"], "moon_flags": []}, f)
    relay = start_relay(port, state)
    try:
        a, b = enter(host_id), enter(guest_id)
        a.send(f"KRSD {old[0]}")
        a.send(f"FLAG {old[0]} 1")
        a.send("FLAG 22220001 1")
        check("Koroks zonder klaar-regel : niets delen, geen opdracht", b.expect("FLAG").split()[2] == "22220001"
              and not a.take("KRST") and not b.take("KRST") and flags_of(b) == {"22220000", "22220001"}, str(b.lines))

        got = saved(["22220000", "22220001"])
        check("... en ze staan niet meer in het geheugenbestand", got is True, str(got))
        write_rules("a1a1a1a1", "kapot", "a1a1")
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()
        with open(state, encoding="utf-8") as f:
            data = json.load(f)
        data["flags"].append(old[0])   # uit de tijd voor niet-delen.txt
        with open(state, "w", encoding="utf-8") as f:
            json.dump(data, f)
        relay = restart()
        a, b, c = enter(host_id), enter(guest_id), enter(cap=False)
        task_a, task_b = a.expect("KRST").split(), b.expect("KRST").split()
        tag = task_a[1]
        check("host staat op klaar, gast begint opnieuw", task_a[2:] == ["1", *old] and task_b[1:] == [tag, "0", *old],
              f"{task_a} {task_b}")
        check("oude Koroks uit het geheugenbestand tellen niet", flags_of(a) == {"22220000", "22220001"}, "")
        # Voor het terugzetten gaat er niets heen of terug ; ook een verkeerd kenmerk telt niet.
        b.send(f"FLAG {old[1]} 1")
        b.send("KRSD 00000001")
        b.send(f"FLAG {old[1]} 1")
        a.send(f"KRSD {tag}")
        a.send(f"FLAG {old[0]} 1")
        a.send("FLAG 22220002 1")
        check("gast nog niet teruggezet : krijgt de Korok niet", b.expect("FLAG").split()[2] == "22220002", str(b.lines))
        check("... en zijn oude Koroks gaan niet naar de host", flags_of(a) == {old[0], "22220000", "22220001", "22220002"}, "")
        check("oude plugin : zoals het was", c.expect("FLAG").split()[2] == "22220002" and not c.take("KRST")
              and old[0] not in flags_of(c), str(c.lines))
        c.send(f"KRSD {tag}")
        c.send(f"FLAG {old[2]} 1")
        b.send(f"KRSD {tag}")
        check("na het terugzetten krijgt de gast wat de host vond", flags_of(b) == {old[0], "22220000", "22220001", "22220002"}, "")
        b.send(f"FLAG {old[1]} 1")
        check("een echte vondst van de gast gaat naar de host", a.expect("FLAG") == f"FLAG {b.pid} {old[1]} 1", str(a.lines))
        a.send(f"FLAG {old[1]} 1")
        b.send(f"FLAG {old[1]} 1")
        a.send("FLAG 22220003 1")
        b.expect(f"FLAG {a.pid} 22220003")
        check("allebei tegelijk : elk een keer", not a.take("FLAG") and not b.take("FLAG"), str(a.lines + b.lines))
        everything = [old[0], old[1], "22220000", "22220001", "22220002", "22220003"]
        got = saved(everything)
        check("gevonden Koroks bewaard", got is True, str(got))
        relay = restart()
        a, b = enter(host_id), enter(guest_id)
        b.expect("KRST")
        check("nieuwe start : zonder bevestiging nog tegengehouden", old[0] not in flags_of(b), "")
        b.send(f"KRSD {tag}")
        check("nieuwe start : gevonden Koroks er nog", flags_of(b) == set(everything), "")
        b.send("PROF " + "c3" * 16)
        check("andere save op dezelfde verbinding : opnieuw vragen", b.expect("KRST").split()[2] == "0" and old[0] not in flags_of(b), "")

        # Een bezet geheugenbestand : de server houdt vol en meldt een los geval niet.
        if os.name == "nt":
            with open(state, encoding="utf-8"):
                a.send("FLAG 22220004 1")
                time.sleep(6.5)
            got = saved(everything + ["22220004"])
            check("geheugenbestand even bezet : daarna alsnog bewaard", got is True, str(got))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def leftovers_tests(tmp, check):
    """Kaartvoorwerpen uit een oude wereld (oude-resten.txt) : elke save een keer op nul, daarna gewoon gedeeld. Los van de Koroks."""
    port = free_port()
    state = os.path.join(tmp, "resten.json")
    host_id, guest_id = "a1" * 16, "b2" * 16
    old = [f"{0x0b000000 + i:08x}" for i in range(48)]
    korok = "0aaaaaa1"
    peers = []

    def enter(save, *caps):
        p = Fake(port)
        peers.append(p)
        for cap in caps:
            p.send(f"CAP {cap} 1")
        p.send(f"PROF {save}")
        p.send(MTX)
        return p

    def flags_of(p):
        for kind in ("FLAG ", "FLAGR ", "FLAGL "):
            p.take(kind)
        p.send("STATE")
        p.expect("STATEEND")
        return {x.split()[2] for kind in ("FLAG ", "FLAGR ", "FLAGL ") for x in p.take(kind)}

    def stop():
        for p in peers:
            p.close()
        peers.clear()
        relay.kill()
        relay.wait()

    with open(os.path.join(tmp, "resten.niet-delen.txt"), "w", encoding="utf-8") as f:
        f.write(f"{korok}\nklaar a1a1a1a1\n")
    with open(state, "w", encoding="utf-8") as f:
        json.dump({"flags": [*old, "22220000"], "moon_flags": []}, f)
    relay = start_relay(port, state)
    try:
        a = enter(host_id, "KRST")
        korok_task = a.expect("KRST")
        check("oude resten : zonder bestand verandert er niets", flags_of(a) == {*old, "22220000"} and not a.take("OLDF"), "")
        stop()
        with open(os.path.join(tmp, "resten.oude-resten.txt"), "w", encoding="utf-8") as f:
            f.write("# hash, voorwerp, plek\n" + "".join(f"{h}  # TwnObj_X [1, 2, 3]\n" for h in old))
        relay = start_relay(port, state)
        a, b, c = enter(host_id, "KRST", "OLDF"), enter(guest_id, "KRST", "OLDF"), enter("c3" * 16, "KRST")
        task = a.expect("OLDF")
        tag = task.split()[1]
        check("oude resten : elke save krijgt de lijst van 48, in een regel", task == f"OLDF {tag} 0 {' '.join(old)}"
              and b.expect("OLDF") == task and len(task) < 1024, task)
        check("oude resten : het kenmerk van de Koroks blijft gelijk", a.expect("KRST") == korok_task and tag != korok_task.split()[1], "")
        check("oude resten : uit de partij", flags_of(a) == {"22220000"}, "")
        for kind in ("FLAG", "FLAGL", "FLAGR"):
            b.send(f"{kind} {old[0]} 1")
        b.send("FLAG 22220001 1")
        a.expect(f"FLAG {b.pid} 22220001")
        check("oude resten : een save die nog niet zover is geeft ze niet door", not any(a.take(k) for k in ("FLAG ", "FLAGL", "FLAGR")), "")
        a.send(f"KRSD {tag}")
        a.send(f"FLAG {old[1]} 1")
        a.send(f"OLFD {tag}")
        a.send(f"FLAG {old[2]} 1")
        a.send("FLAG 22220002 1")
        b.expect(f"FLAG {a.pid} 22220002")
        check("oude resten : nieuw aangestoken lantaarn telt voor de partij", flags_of(a) == {old[2], "22220000", "22220001", "22220002"}, "")
        check("... maar wacht bij wie nog niet op nul staat", not b.take("FLAG"), str(b.lines))
        b.send(f"OLFD {tag}")
        check("... en komt daarna", old[2] in flags_of(b), "")
        b.send(f"FLAG {old[3]} 1")
        check("oude resten : terug van gast naar host", a.expect("FLAG") == f"FLAG {b.pid} {old[3]} 1", "")
        c.send(f"FLAG {old[4]} 1")
        c.send(f"OLFD {tag}")
        c.send(f"FLAG {old[4]} 1")
        check("oude resten : nl.7.14 krijgt en geeft ze niet, geen opdracht", not flags_of(c) & set(old) and not c.take("OLDF")
              and old[4] not in flags_of(a), "")
        time.sleep(6.5)
        stop()
        relay = start_relay(port, state)
        a = enter(host_id, "OLDF")
        a.expect("OLDF")
        a.send(f"OLFD {tag}")
        check("oude resten : na een nieuwe start blijft wat er sindsdien aanging",
              flags_of(a) == {old[2], old[3], "22220000", "22220001", "22220002"}, "")
    finally:
        stop()


def quest_tests(tmp, check):
    """Queststappen (FLAG) in beide richtingen, ook na opnieuw verbinden ; beloning (QRWD) hoort bij de stap."""
    port = free_port()
    state = os.path.join(tmp, "quests.json")
    with open(os.path.join(tmp, "quests.niet-delen.txt"), "w", encoding="utf-8") as f:
        f.write("0badf1a6 # niet delen\n")
    relay = start_relay(port, state)
    peers = []

    def enter():
        p = Fake(port)
        peers.append(p)
        p.send(MTX)
        return p

    try:
        a, b = enter(), enter()
        a.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.expect(f"MTX {a.pid} ")
        for one, other, flag, item, way in ((a, b, "11110001", "Item_Ore_A 7 0 3", "host naar gast"),
                                            (b, a, "11110002", "Weapon_Sword_044 0 1400 1", "gast naar host")):
            one.send(f"FLAG {flag} 1")
            check(f"queststap {way}", other.expect("FLAG") == f"FLAG {one.pid} {flag} 1", "")
            one.send(f"QRWD {flag} {item}")
            check(f"questbeloning {way}", other.expect("QRWD") == f"QRWD {one.pid} {flag} {item}", "")
        # Allebei dezelfde stap gedaan : de beloning van de tweede is dubbel. Twee keer hetzelfde ook.
        b.send("QRWD 11110001 Item_Ore_B 7 0 5")
        a.send("QRWD 11110001 Item_Ore_A 7 0 3")
        for bad in ("QRWD 0badf1a6 Item_Ore_A 7 0 1", "QRWD 0 Item_Ore_A 7 0 1", "QRWD 11110003 Armor_001_Head 4 0 1",
                    "QRWD 11110003 Item_Ore_A 7 0 0", "QRWD 11110003 Item_Ore_A 7 0 1000", "QRWD 11110003 Item_Ore_A 7 0 1_0",
                    "QRWD 11110003 Item_Ore_A 7 -5 1", "QRWD 11110003 Item-Ore 7 0 1", "QRWD 11110003 Item_Ore_A 7 0"):
            a.send(bad)
        a.send("SAVED 23")
        b.expect("SAVED")
        b.send("SAVED 24")
        a.expect("SAVED")
        check("dubbele, niet gedeelde en ongeldige questbeloning geweigerd", not a.take("QRWD") and not b.take("QRWD"),
              str(a.lines + b.lines))

        def full_state(p):
            p.send("STATE")
            p.expect("STATEEND")
            return [x for x in p.lines if x.startswith(("FLAG ", "QRWD "))]

        wanted = {"FLAG 0 11110001 1", "FLAG 0 11110002 1", "QRWD 0 11110001 Item_Ore_A 7 0 3",
                  "QRWD 0 11110002 Weapon_Sword_044 0 1400 1"}
        b.close()
        b = enter()
        got = full_state(b)
        check("na opnieuw verbinden : alle queststappen met hun beloning", set(got) == wanted, str(got))
        check("... de stap komt voor zijn beloning", max(i for i, x in enumerate(got) if x.startswith("FLAG"))
              < min(i for i, x in enumerate(got) if x.startswith("QRWD")), str(got))
        deadline = time.monotonic() + 15
        while time.monotonic() < deadline:
            try:
                with open(state, encoding="utf-8") as f:
                    if len(json.load(f).get("quest_rewards", [])) == 2:
                        break
            except (OSError, ValueError):
                pass
            time.sleep(0.2)
        for p in peers:
            p.close()
        peers.clear()
        relay.kill()
        relay.wait()
        # Een kapotte regel in het bestand mag niets breken.
        with open(state, encoding="utf-8") as f:
            data = json.load(f)
        data["quest_rewards"] += [["J1", "xx"], ["J1"], 5, ["J1", "11110009 Item_Ore_A 7 0"]]
        with open(state, "w", encoding="utf-8") as f:
            json.dump(data, f)
        relay = start_relay(port, state)
        c = enter()
        got = full_state(c)
        check("na een nieuwe start van de server : queststappen en beloningen er nog", set(got) == wanted, str(got))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def critter_tests(check):
    """ANML : klein of los rondgestrooid dier (plugin critters.hpp)."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send(MTX)
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.expect(f"MTX {a.pid} ")
        fox, spot = "Animal_Fox_A", "-1130.2 238.5 1890.7"
        mine, theirs = f"{a.pid:02x}00002a", f"{b.pid:02x}00002a"
        for name, line in (("los dier gemeld", f"ANML {mine} {fox} 1 {spot} MainField"),
                           ("los dier niet meer geladen", f"ANML {mine} {fox} 0 {spot} MainField"),
                           ("ook dat van de ander gevangen", f"ANML {theirs} {fox} 2 {spot} MainField"),
                           ("ook dat van de ander weggevlucht", f"ANML {theirs} {fox} 3 {spot} MainField"),
                           ("kaartdier gevangen", f"ANML 5ad791e0 Animal_Insect_AA 4 {spot} MainField"),
                           ("kaartdier weggevlucht", f"ANML 00000007 Animal_LittleBird_A 5 {spot} MainField")):
            a.send(line)
            got = b.expect("ANML")
            check(f"{name} : doorgegeven met afzender", got == f"ANML {a.pid} " + line[5:], got)
        for line in (f"ANML {theirs} {fox} 1 {spot} MainField", f"ANML {theirs} {fox} 0 {spot} MainField",
                     f"ANML {mine} Enemy_Keese 1 {spot} MainField", f"ANML {mine} {fox} 6 {spot} MainField",
                     f"ANML {mine} {fox} -1 {spot} MainField", f"ANML 00000000 {fox} 4 {spot} MainField",
                     f"ANML {a.pid:02x}000000 {fox} 1 {spot} MainField", f"ANML 0000002a {fox} 2 {spot} MainField",
                     f"ANML {mine} Animal_{'A' * 25} 1 {spot} MainField", f"ANML {mine} {fox} 1 nan 0 0 MainField",
                     f"ANML {mine} {fox} 1 20001 0 0 MainField", f"ANML {mine} {fox} 1 {spot}",
                     f"ANML {mine} {fox} 1 {spot} CDungeon/Dungeon036", "ANML"):
            a.send(line)
        a.send("SAVED 21")
        b.expect("SAVED")
        got = b.take("ANML")
        check("ANML met verkeerde eigenaar, naam, staat, nummer, plek of scene niet doorgegeven", not got, str(got))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def night_enemy_tests(check):
    """ESPN : vijand zonder kaartnummer (plugin night_enemies.hpp)."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send(MTX)
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.expect(f"MTX {a.pid} ")
        stal, spot = "Enemy_Bokoblin_Bone_Junior", "1 0 0 -1130.25 0 1 0 238.5 0 0 1 1890.75"
        mine, theirs = f"{a.pid:02x}00002a", f"{b.pid:02x}00002a"

        def refused(name, *lines):
            for line in lines:
                a.send(line)
            a.send("SAVED 21")
            b.expect("SAVED")
            got = b.take("ESPN")
            check(name, not got, str(got))

        def passed(name, line, scene="MainField"):
            a.send(line)
            got = b.expect("ESPN")
            check(name, got == f"ESPN {a.pid} " + line[5:], got)

        passed("nachtvijand doorgegeven met afzender en scene", f"ESPN {mine} {stal} 1 1 {spot} MainField")
        a.pump(0.2)
        check("... niet terug naar de afzender", not a.take("ESPN"), str(a.lines))
        passed("nachtvijand weg (staat 0) doorgegeven", f"ESPN {mine} {stal} 0 1 {spot} MainField")
        passed("wie hem versloeg mag dat melden, ook als hij van de ander is", f"ESPN {theirs} {stal} 2 0 {spot} MainField")
        passed("grootste leven en verste plek nog goed",
               f"ESPN {mine} {stal} 1 1000000 1 0 0 20000 0 1 0 -20000 0 0 1 20000 MainField")

        refused("ESPN met ongeldige naam niet doorgegeven", *(f"ESPN {mine} {name} 1 1 {spot} MainField" for name in (
            "Weapon_Sword_001", "enemy_bokoblin", "Npc_Kakariko003", "Enemy-Bokoblin", "Enemy_%n%s", "../Enemy_Ganon",
            "Enemy_" + "A" * 42)), f"ESPN {mine} 1 1 {spot} MainField")
        refused("ESPN met ongeldig nummer niet doorgegeven", *(f"ESPN {number} {stal} 1 1 {spot} MainField" for number in (
            "0", "00000000", "0000002a", f"{a.pid:02x}000000", f"{a.pid:x}00002a", f"0x{a.pid:x}0002a", "-100002a", "+100002a",
            f"0{mine}", "zz00002a", f"{a.pid:02x}00_02a", f"{a.pid:02x}00002A")))
        refused("ESPN met nummer van een ander, terwijl hij niet verslagen is, niet doorgegeven",
                f"ESPN {theirs} {stal} 1 1 {spot} MainField", f"ESPN {theirs} {stal} 0 0 {spot} MainField",
                f"ESPN ff00002a {stal} 1 1 {spot} MainField")
        refused("ESPN met ongeldige staat of leven niet doorgegeven",
                *(f"ESPN {mine} {stal} {state} 1 {spot} MainField" for state in ("3", "-1", "01", "+1", "1.0", "x")),
                *(f"ESPN {mine} {stal} 1 {life} {spot} MainField" for life in ("-1", "1000001", "+5", "1_0", "1.5", "nan")))
        short = " ".join(spot.split()[:11])
        refused("ESPN met ongeldige matrix, lengte of scene niet doorgegeven",
                *(f"ESPN {mine} {stal} 1 1 {short} {last} MainField" for last in ("nan", "inf", "20001", "-20001", "1e30", "x")),
                f"ESPN {mine} {stal} 1 1 11 {short} MainField", f"ESPN {mine} {stal} 1 1 {short} MainField",
                f"ESPN {mine} {stal} 1 1 {spot} 0 MainField", f"ESPN {mine} {stal} 1 1 {spot}", "ESPN",
                f"ESPN {mine} {stal} 1 1 {spot} CDungeon//Dungeon036", f"ESPN {mine} {stal} 1 1 {spot} CDungeon/Dungeon036")

        # EARM : de wapens, vlak voor de vijand zelf.
        arms = f"EARM {mine} Weapon_Sword_044 None None None NormalArrow MainField"
        a.send(arms + f"\nESPN {mine} {stal} 1 1 {spot} MainField")
        a.send("SAVED 21")
        b.expect("SAVED")
        got = [line for line in b.lines if line.startswith(("EARM", "ESPN"))]
        check("wapens van een nachtvijand doorgegeven, voor de vijand zelf",
              got == [f"EARM {a.pid} " + arms[5:], f"ESPN {a.pid} {mine} {stal} 1 1 {spot} MainField"], str(got))
        b.take("EARM")
        b.take("ESPN")
        for line in (arms.replace(mine, theirs), arms.replace("_044", "_44"), arms.replace("Weapon_Sword_044", "Enemy_Ganon"),
                     arms.replace("NormalArrow", "BrightArrow"), arms.replace(" MainField", ""), arms.replace("None", "%n", 1),
                     arms.replace(mine, f"{a.pid:02x}000000"), arms.replace("MainField", "CDungeon/Dungeon036")):
            a.send(line)
        a.send("SAVED 21")
        b.expect("SAVED")
        got = b.take("EARM")
        check("EARM met een verkeerd nummer, wapen, pijl of scene niet doorgegeven", not got, str(got))

        # Leven onder het kunstnummer (enemy_life.cpp) : gewoon LIFE, en vergeten zodra de vijand weg of verslagen is.
        for state, word in (("0", "weg"), ("2", "verslagen")):
            a.send(f"LIFE {mine} 5")
            check("leven onder een kunstnummer doorgegeven", b.expect("LIFE") == f"LIFE {a.pid} {mine} 5 MainField")
            b.send("STATE")
            b.expect("STATEEND")
            check("... en bewaard zolang hij er is", b.take("LIFE") == [f"LIFE 0 {mine} 5 MainField"], str(b.lines))
            a.send(f"ESPN {mine} {stal} {state} 0 {spot} MainField")
            b.expect("ESPN")
            b.send("STATE")
            b.expect("STATEEND")
            check(f"... en vergeten als hij {word} is", not b.take("LIFE"), str(b.lines))

        # Doelwitregels (EWNT, LIFE) en leiding werken ook met een kunstnummer ; na "verslagen" vergeet de server hem.
        near = "1 0 0 12 0 1 0 20 0 0 1 30"  # 2 m van beide spelers (MTX) : de server rekent de afstand zelf uit

        def leader(seconds, *lines):
            for line in lines:
                (b if line.startswith(("EDST", "EWNT", "LIFE")) else a).send(line)
            owners, end = [], time.monotonic() + seconds
            while time.monotonic() < end:
                a.send(f"{MTX}\nEMTX {mine} 4.0 {near}")
                b.send(f"{MTX}\nEDST {mine} 8.0")
                b.pump(0.1)
                a.pump(0.01)
                owners += [int(line.split()[1]) for line in b.take("EOWN ") if line.split()[2] == mine]
            return owners

        # Eerst een verse pose : anders geldt A na de stille tests hierboven als stilstaand.
        b.send(MTX)
        first = leader(1.0, MTX, f"ESPN {mine} {stal} 1 9 {near} MainField", f"EMTX {mine} 4.0 {near}", f"EWNT {mine} None 0 0")
        check("kunstnummer : wie hem als eerste meldt leidt", first and first[-1] == a.pid, str(first))
        second = leader(4.5, f"EAS {mine} BattleWait 0", f"LIFE {mine} 5")
        check("kunstnummer : boos op wie hem sloeg", second and second[-1] == b.pid, str(second))
        b.take("ESPN")
        a.send(f"ESPN {mine} {stal} 2 0 {spot} MainField")
        b.expect("ESPN")
        b.take("EOWN ")
        b.pump(1.5)
        check("kunstnummer : na verslagen geen leiding meer", not b.take("EOWN "), str(b.lines))
        for peer in (a, b):
            peer.lines.clear()

        # Andere scene, en weer terug.
        b.send(f"{MTX_MATRIX} 0 CDungeon/Dungeon036")
        a.expect(f"MTX {b.pid} ")
        refused("ESPN niet naar een speler in een andere scene", f"ESPN {mine} {stal} 1 1 {spot} MainField")
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        passed("... en weer wel als hij terug is", f"ESPN {mine} {stal} 1 1 {spot} MainField")
        c = Fake(port)
        peers.append(c)
        c.send(MTX + "\nSTATE")
        c.expect("STATEEND")
        check("ESPN wordt niet bewaard voor wie later komt", not c.take("ESPN"), str(c.lines))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def robustness_tests(tmp, check):
    # Huit clients muets occupent deja les huit places de leur adresse IP.
    for name, limits, count in (("par IP", None, 8), ("total", {"MAX_CLIENTS": 3}, 3)):
        port = free_port()
        relay = start_relay(port, os.path.join(tmp, "connections.json"), limits=limits, accept_error=limits is not None)
        peers = []
        try:
            time.sleep(0.3)
            peers = [Fake(port, version=None) for _ in range(count)]
            if limits is not None:
                check("OSError transitoire dans accept sans arreter le relais", relay.poll() is None)
            check(f"plafond de connexions {name}, meme avant authentification", rejected(port))
            peers.pop().close()
            time.sleep(0.2)
            peers.append(Fake(port))
            check(f"place liberee apres le plafond {name}", peers[-1].hello.startswith("HELLO ") and relay.poll() is None)
        finally:
            for peer in peers:
                peer.close()
            relay.kill()
            relay.wait()

    # Le delai court depuis accept(), pas depuis la derniere ligne recue.
    for password in ("", "secret"):
        port = free_port()
        relay = start_relay(port, os.path.join(tmp, "timeout.json"), "--password", password,
                            "--handshake-timeout", "1.2")
        peers = []
        try:
            time.sleep(0.3)
            t0 = time.monotonic()
            silent = Fake(port, version=None)
            peers.append(silent)
            cut = silent.closed(2.5)
            check(f"connexion muette fermee apres le delai (mot de passe : {bool(password)})",
                  cut and 1.0 <= time.monotonic() - t0 < 2.5)
            if password:
                partial = Fake(port)
                peers.append(partial)
                # VER seul ne suffit pas et sa repetition ne prolonge pas l'entree.
                time.sleep(0.6)
                partial.send(f"VER {VERSION}")
                check("VER sans AUTH ferme sans renouveler le delai", partial.closed(0.9))
                auth_only = Fake(port, version=None, password=password)
                peers.append(auth_only)
                auth_only.expect("WELCOME")
                check("AUTH sans VER ni PILOT ne termine pas l'entree", auth_only.closed(2.0))
            game = Fake(port, password=password or None)
            peers.append(game)
            pilot = Fake(port, version=None, password=password or None)
            peers.append(pilot)
            pilot.send("PILOT")
            check(f"jeu entre conserve apres le delai (mot de passe : {bool(password)})", not game.closed(1.5))
            check(f"PILOT entre conserve apres le delai (mot de passe : {bool(password)})", not pilot.closed(0.1))
            pilot.send(f"PAD {game.pid} 1 0 0 200")
            check("relais utilisable apres expiration des entrees incompletes", game.expect("PAD").split()[2:] == ["1", "0", "0", "200"])
        finally:
            for peer in peers:
                peer.close()
            relay.kill()
            relay.wait()

    # Un receveur cesse de lire ; l'autre doit recevoir tous les paquets, dans l'ordre.
    port = free_port()
    output_log = os.path.join(tmp, "output.log")
    relay = start_relay(port, os.path.join(tmp, "output.json"), "--log", output_log)
    peers = []
    try:
        time.sleep(0.3)
        a, b, slow = Fake(port), Fake(port), Fake(port, recvbuf=1024)
        peers = [a, b, slow]
        for peer in (b, slow):
            peer.send("STATE")
            peer.expect("STATEEND")
        a.sock.settimeout(3.0)
        # Lignes proches de MAX_LINE : assez d'octets pour saturer aussi les tampons TCP.
        matrix = "MTX " + " ".join(["1." + "0" * 26] * 12)
        batch = "".join(f"{matrix} {i} MainField\n" for i in range(256))
        expected = [f"MTX {a.pid} {matrix[4:]} {i} MainField" for i in range(256)]
        ordered = True
        dropped = False
        for i in range(256):
            a.sock.sendall((batch + f"ACT {i}\n").encode("ascii"))
            marker = b.expect("ACT", 3.0)
            received = b.take("MTX")
            ordered = ordered and marker == f"ACT {a.pid} {i}" and received == expected
            if f"BYE {slow.pid}" in b.take("BYE"):
                dropped = True
                break
        check("un client qui ne lit plus ne bloque pas l'autre joueur", ordered)
        with open(output_log, encoding="utf-8") as f:
            log = f.read()
        check("client lent deconnecte quand sa file depasse 1 Mio", dropped and "file d'envoi superieure a 1048576 octets" in log)
        a.send(MTX)
        check("relais toujours actif apres drop pendant une diffusion", b.expect("MTX") == f"MTX {a.pid} {MTX[4:]}")
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # Un fichier ecrit par une ancienne version ne doit pas contourner les bornes.
    port = free_port()
    loaded_state = os.path.join(tmp, "loaded_bound.json")
    with open(loaded_state, "w", encoding="utf-8") as f:
        json.dump({"flags": [f"{i:08x}" for i in range(12)],
                   "moon_flags": [f"{i:08x}" for i in range(12)]}, f)
    relay = start_relay(port, loaded_state, limits={"MAX_FLAGS": 8, "MAX_MOON_FLAGS": 8})
    peers = []
    try:
        time.sleep(0.3)
        b = Fake(port)
        peers = [b]
        b.send("STATE")
        end = b.expect("STATEEND")
        check("memoires relues sur disque egalement bornees", end == "STATEEND 16"
              and len(b.take("FLAG ")) == 8 and len(b.take("FLAGR")) == 8)
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # Morts des Fleaux du chateau : retransmises en direct, ni gardees ni rejouees apres un chargement (NOTES 6.90).
    port = free_port()
    session_state = os.path.join(tmp, "session_flags.json")
    with open(session_state, "w", encoding="utf-8") as f:
        json.dump({"flags": ["9f4122f3", "00000abc"], "moon_flags": []}, f)
    relay = start_relay(port, session_state)
    peers = []
    try:
        time.sleep(0.3)
        a, b = Fake(port), Fake(port)
        peers = [a, b]
        for peer in (a, b):
            peer.send("STATE")
            peer.expect("STATEEND")
            peer.take("FLAG")   # etat complet deja lu
        a.send("FLAG 2b707a3c 1")
        live = b.expect("FLAG")
        a.send("FLAG 00000def 1")
        b.expect("FLAG")
        c = Fake(port)
        peers.append(c)
        c.send("STATE")
        end = c.expect("STATEEND")
        replayed = c.take("FLAG ")
        check("mort d'un Fleau du chateau retransmise en direct", "2b707a3c" in live)
        check("mort d'un Fleau du chateau ni gardee ni rejouee au chargement",
              end == "STATEEND 2" and not any("2b707a3c" in l or "9f4122f3" in l for l in replayed)
              and any("00000def" in l for l in replayed))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # Voorwerpen die vanzelf terugkomen (FLAGL) : meteen doorgegeven, elke keer opnieuw, nooit blijvend bewaard.
    port = free_port()
    state = os.path.join(tmp, "picked.json")
    with open(state, "w", encoding="utf-8") as f:
        json.dump({"flags": ["00000def", "00000abc"], "moon_flags": []}, f)
    relay = start_relay(port, state, limits={"PICKED_LIFETIME": 3.0})
    peers = []
    try:
        time.sleep(0.3)
        a, b = Fake(port), Fake(port)
        peers = [a, b]
        for peer in peers:
            peer.send("STATE")
            peer.expect("STATEEND")
            peer.take("FLAG")
        a.send("FLAGL 00000def 1")
        first = b.expect("FLAGL")
        b.send("FLAGL 00000def 1")
        second = a.expect("FLAGL")
        check("voorwerp dat terugkomt : elke keer doorgegeven", (first, second) == (f"FLAGL {a.pid} 00000def 1", f"FLAGL {b.pid} 00000def 1"),
              f"{first} / {second}")
        a.send("FLAGL zz 1\nFLAGL 00000bad 0")
        a.send("STATE")
        a.expect("STATEEND")
        lines = a.take("FLAG")
        check("net gepakt : ook na opnieuw laden weg, en uit het blijvende geheugen", sorted(lines) == ["FLAG 0 00000abc 1", "FLAGL 0 00000def 1"], str(lines))
        time.sleep(3.2)
        a.send("STATE")
        end = a.expect("STATEEND")
        lines = a.take("FLAG")
        check("later mag het voorwerp terug zijn", lines == ["FLAG 0 00000abc 1"] and end == "STATEEND 1", f"{lines} {end}")
        check("onzin en 0 niet doorgegeven", not any("bad" in l or "zz" in l for l in b.take("FLAGL")))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # La file de --lag est soumise a la meme borne, avant que ses lignes soient exigibles.
    port = free_port()
    relay = start_relay(port, os.path.join(tmp, "lag_bound.json"), "--lag", "1000", limits={"MAX_OUTPUT": 1024})
    peers = []
    try:
        time.sleep(0.3)
        a, b = Fake(port), Fake(port)
        peers = [a, b]
        b.send("STATE")
        b.expect("STATEEND")
        a.sock.sendall(("PAD 2 1 0 0 200\n" * 100).encode("ascii"))
        check("file d'envoi retardee egalement bornee", b.closed(2.0))
        check("drop dans la file retardee annonce sans arreter le relais", a.expect("BYE", 3.0) == f"BYE {b.pid}" and relay.poll() is None)
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # Petites bornes pour verifier debordements, mises a jour et journal unique sans inondation.
    port = free_port()
    memory_log = os.path.join(tmp, "memory.log")
    relay = start_relay(port, os.path.join(tmp, "memory.json"), "--log", memory_log,
                        limits={"MAX_FLAGS": 8, "MAX_MOON_FLAGS": 8, "MAX_LIVES": 8})
    peers = []
    try:
        time.sleep(0.3)
        a, b = Fake(port), Fake(port)
        peers = [a, b]
        a.send(MTX)
        b.send(MTX)
        b.send("STATE")
        b.expect("STATEEND")
        # Boog in de hand, spannen en schieten in een pakket (nl.7.11) : alles komt aan, op volgorde.
        a.sock.sendall(b"ACT 244\nACT 8\nACT 9\nACT 1\nACT 2\n")
        check("vijf acties in een pakket komen op volgorde aan",
              [b.expect("ACT") for _ in range(5)] == [f"ACT {a.pid} {n}" for n in (244, 8, 9, 1, 2)])
        for kind in ("FLAG", "FLAGR", "LIFE"):
            a.sock.sendall("".join(f"{kind} {i:08x} 1\n" for i in range(12)).encode("ascii"))
            a.send("ACT 1")
            b.expect("ACT")
            suffix = " MainField" if kind == "LIFE" else ""
            check(f"memoire {kind} bornee, surplus non retransmis",
                  b.take(kind + " ") == [f"{kind} {a.pid} {i:08x} 1{suffix}" for i in range(8)])
        a.send("LIFE 00000000 3")
        check("vie deja connue encore modifiable a la borne", b.expect("LIFE") == f"LIFE {a.pid} 00000000 3 MainField")
        b.send("STATE")
        end = b.expect("STATEEND")
        check("etat complet respecte les trois bornes", end == "STATEEND 16" and len(b.take("FLAG ")) == 8
              and len(b.take("FLAGR")) == 8 and len(b.take("LIFE")) == 8)
        a.send("FLAGR 00000000 0")
        a.send("FLAGR 00000010 1")
        a.send("LIFE 00000010 5")
        check("place recuperable dans les drapeaux de lune de sang", b.expect("FLAGR") == f"FLAGR {a.pid} 00000010 1")
        check("vies reutilisables apres lune de sang", b.expect("LIFE") == f"LIFE {a.pid} 00000010 5 MainField")
        with open(memory_log, encoding="utf-8") as f:
            log = f.read()
        check("chaque borne de memoire journalisee une seule fois",
              all(log.count(f"borne de memoire atteinte : {name} (8)") == 1 for name in ("flags", "moon_flags", "lives")))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def relay_survival_tests(tmp, check):
    """De relay blijft draaien als een speler tijdens STATE wordt verbroken of het statebestand bezet is."""
    port = free_port()
    state = os.path.join(tmp, "survival.json")
    relay = start_relay(port, state, limits={"MAX_OUTPUT": 1500, "STATE_SAVE_TICKS": 1})
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers = [a, b]
        a.send(MTX)
        b.send(MTX)
        a.expect("MTX")
        for i in range(0, 90, 15):
            a.send("\n".join(f"LIFE {i + n + 1:08x} 5" for n in range(15)) + f"\nHP {i + 1} 99")
            b.expect(f"HP {a.pid} {i + 1} ")
        a.send(MTX)
        b.send(MTX)
        a.expect("MTX")
        # 90 levens in een keer passen niet in de verkleinde wachtrij : B wordt midden in de lijst verbroken.
        b.send("STATE")
        dropped = b.closed(3.0)
        a.expect("BYE")
        c = Fake(port)
        peers.append(c)
        c.send(MTX)
        a.expect("MTX")
        check("speler verbroken midden in STATE : de relay blijft draaien", dropped and relay.poll() is None)

        # Een map op de plaats van het tijdelijke bestand geeft dezelfde OSError als een bezet bestand.
        os.mkdir(state + ".tmp")
        a.send("FLAG 00000abc 1")
        c.expect("FLAG")
        time.sleep(1.0)
        a.send("HP 9 16")
        alive = c.expect("HP") == f"HP {a.pid} 9 16" and relay.poll() is None and not os.path.exists(state)
        os.rmdir(state + ".tmp")
        time.sleep(1.0)
        a.send("HP 8 16")
        c.expect("HP")
        with open(state, encoding="utf-8") as f:
            saved = json.load(f)["flags"]
        check("opslaan mislukt : de relay draait door en slaat het later alsnog op", alive and saved == ["00000abc"], str(saved))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # Launcher weg : niemand leest de uitvoer nog.
    port = free_port()
    relay = subprocess.Popen([sys.executable, "-u", os.path.join(RUN, "relay.py"), "--port", str(port)],
                             stdout=subprocess.PIPE, stderr=subprocess.DEVNULL)
    peers = []
    try:
        relay.stdout.readline()
        relay.stdout.close()
        a, b = Fake(port), Fake(port)
        peers = [a, b]
        a.send("HP 7 16")
        check("uitvoer gesloten : de relay draait door", b.expect("HP") == f"HP {a.pid} 7 16" and relay.poll() is None)
    except (AssertionError, OSError) as exc:
        check("uitvoer gesloten : de relay draait door", False, str(exc))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def resume_tests(tmp, check):
    port = free_port()
    relay = start_relay(port, None, limits={"STATE_BATCH": 2, "STATE_INTERVAL": 1.0})
    peers = []
    try:
        a = Fake(port)
        b = Fake(port)
        peers.extend((a, b))
        a.send(MTX + "\nFLAG 00000001 1\nFLAG 00000002 1\nFLAGR 09ac3cb2 1\nLIFE 52859ed1 8\nLIFE 52859ed2 20\nTIME 50.0 0 0")
        b.expect("TIME")  # le relais a traite tous les etats initiaux avant la coupure
        b.close()
        a.expect(f"BYE {b.pid}")
        b = Fake(port)
        peers.append(b)
        b.send(MTX + "\nSTATE")
        first = b.expect("FLAG ")  # premier lot de deux drapeaux permanents, avant FLAGR et LIFE
        a.send(MTX + "\nFLAGR 09ac3cb2 0\nLIFE 52859ed2 7\nTIME 55.0 0 0\nPOS 1 2 3")
        marker = b.expect("POS ")
        end = b.expect("STATEEND")
        check("STATE en cours a la reconnexion : la remise a zero est prise en compte",
              (first, marker, end) == ("FLAG 0 00000001 1", f"POS {a.pid} 1 2 3", "STATEEND 2")
              and not b.take("FLAGR "), str(b.lines))
        lives = b.take("LIFE ")
        check("STATE en cours : les vies effacees disparaissent et les nouvelles remplacent les anciennes",
              lives == [f"LIFE {a.pid} 52859ed2 7 MainField", "LIFE 0 52859ed2 7 MainField"], str(lives))
        times = b.take("TIME ")
        check("STATE en cours : l'horloge de session ne recule pas au dernier lot",
              times == ["TIME 0 55.0 0 0", "TIME 0 55.0 0 0"], str(times))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    state = os.path.join(tmp, "shutdown.json")
    port = free_port()
    # Aucune sauvegarde periodique pendant cet essai : seule la fermeture peut ecrire.
    relay = start_relay(port, state, limits={"STATE_SAVE_TICKS": 10**9}, shutdown_stdin=True)
    peers = []
    try:
        a = Fake(port)
        b = Fake(port)
        peers.extend((a, b))
        a.send("FLAG 5ead8888 1\nTIME 120.5 3 0")
        flag = b.expect("FLAG ")
        b.expect("TIME ")
        check("dernier drapeau diffuse avant l'arret et pas encore ecrit",
              flag == f"FLAG {a.pid} 5ead8888 1" and not os.path.exists(state), flag)
        relay.stdin.write(b"SHUTDOWN\r\n")
        relay.stdin.flush()
        check("SHUTDOWN termine le relais apres remplacement du fichier d'etat",
              relay.wait(timeout=5) == 0 and os.path.exists(state) and not os.path.exists(state + ".tmp"))
        if os.name == "nt":
            busy_state_tests(tmp, check)
    finally:
        for peer in peers:
            peer.close()
        relay.stdin.close()
        if relay.poll() is None:
            relay.kill()
            relay.wait()

    port = free_port()
    relay = start_relay(port, state)
    try:
        b = Fake(port)
        try:
            b.send("STATE")
            restored = (b.expect("FLAG "), b.expect("TIME "), b.expect("STATEEND"))
            check("dernier drapeau et heure retrouves apres l'arret coopératif",
                  restored == ("FLAG 0 5ead8888 1", "TIME 0 120.5 3 -1", "STATEEND 1"), str(restored))
        finally:
            b.close()
    finally:
        relay.kill()
        relay.wait()


def beast_angle_tests(check):
    """Laatste stand van een Goddelijk Beest (DROT) : bewaard voor STATE, weg zodra beide spelers weg zijn."""
    port = free_port()
    relay = start_relay(port, None, limits={"MAX_BEAST_ANGLES": 2})
    peers = []

    def join():
        peers.append(Fake(port))
        return peers[-1]

    def state(peer):
        peer.take("DROT ")
        peer.send("STATE")
        peer.expect("STATEEND")
        return peer.take("DROT ")

    try:
        a, b = join(), join()
        check("Goddelijk Beest : nog geen stand, niets in STATE", state(a) == [])
        a.send("DROT 79030d33 -0.28972\nDROT 79030d33 -0.39444\nDROT 516353cc 1.5708 2")
        b.expect("DROT 1 516353cc ")
        a.close()
        b.expect("BYE 1")
        a = join()
        got = state(a)
        check("Goddelijk Beest : na herstart de laatste stand per Beest, met vlaggen",
              got == ["DROT 1 516353cc 1.5708 2", "DROT 1 79030d33 -0.39444"], str(got))
        b.send("DROT 79030d33 0.00000\nDROT 516353cc nan\nDROT 0badcafe 0.5")
        a.expect("DROT 2 0badcafe ")
        got = state(a)
        check("Goddelijk Beest : de stand van de ander vervangt de oude ; ongeldig of te veel wordt niet bewaard",
              got == ["DROT 1 516353cc 1.5708 2", "DROT 2 79030d33 0.00000"], str(got))
        a.close()
        b.expect("BYE ")
        b.close()
        time.sleep(0.5)
        check("Goddelijk Beest : beide spelers weg, stand vergeten", state(c := join()) == [])
        d = join()
        c.send("DROT 661bdf64 1.57080\nDROT 49be5a89 0.78540")
        d.expect(f"DROT {c.pid} 49be5a89 ")
        got = [line.split(" ", 2)[2] for line in state(d)]
        check("Naboris : van twee etiketten op dezelfde vloer blijft alleen de nieuwste stand",
              got == ["49be5a89 0.78540"], str(got))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def lease_stop_tests(check):
    """De leider van een vijand opent een menu, laadt, gaat dood of valt weg : de ander neemt het vlot over."""
    port = free_port()
    relay = start_relay(port, None, limits={"SCENE_POSE_LIFETIME": 3.0})
    peers = []
    enemy = "EMTX cafe0071 5.0 1 0 0 0 0 1 0 0 0 0 1 0"

    def pose(x, scene="MainField"):
        return f"MTX 1 0 0 {x} 0 1 0 0 0 0 1 0 0 {scene}"

    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))

        def play(seconds, a_poses=True, a_halted=False, leader=None):
            """Beide spelers zenden ; A staat op 5 m, B op 40 m. Geeft elke wissel terug als (speler, na hoeveel s)."""
            start, changes = time.monotonic(), []
            while time.monotonic() - start < seconds:
                if a_poses:
                    a.send(pose(5))
                    a.send(enemy if leader in (None, a.pid) else "EDST cafe0071 5.0")
                b.send(pose(40))
                b.send("EDST cafe0071 40.0")
                b.pump(0.1)
                a.pump(0.01)
                a.lines.clear()
                for line in b.take("EOWN "):
                    pid = int(line.split()[1])
                    if pid != leader:
                        leader = pid
                        changes.append((pid, time.monotonic() - start))
                b.lines.clear()
            return changes, leader

        # A eerst : komt B toevallig voor A binnen, dan leidt B terecht de eerste LEASE_HOLD (1,5 s).
        a.send(pose(5))
        a.send(enemy)
        a.expect(f"EOWN {a.pid} cafe0071 ")
        b.lines.clear()
        changes, leader = play(1.0)
        # Komt B toevallig het eerst aan, dan verbetert de relay die eerste keuze meteen (LEASE_FIRST).
        check("leiding : de dichtstbijzijnde speler leidt, binnen een halve seconde na de eerste keuze",
              leader == a.pid and len(changes) <= 2 and changes[-1][1] - changes[0][1] < 0.5, str(changes))
        a.send("EHLT 1")
        changes, leader = play(2.5, leader=leader)
        check("leiding : menu open, binnen een halve seconde naar de ander en niet heen en weer",
              len(changes) == 1 and changes[0][0] == b.pid and changes[0][1] < 0.5, str(changes))
        a.send("EHLT 0")
        changes, leader = play(2.5, leader=leader)
        check("leiding : menu dicht, een keer terug naar de dichtstbijzijnde", [p for p, _ in changes] == [a.pid], str(changes))
        a.send("HP 0 16")
        changes, leader = play(1.0, leader=leader)
        check("leiding : leider dood, de ander neemt over", [p for p, _ in changes] == [b.pid], str(changes))
        a.send("HP 12 16")
        changes, leader = play(2.5, leader=leader)
        check("leiding : weer levend, een keer terug", [p for p, _ in changes] == [a.pid], str(changes))
        changes, leader = play(2.6, a_poses=False, leader=leader)
        check("leiding : leider laadt (geen pose), over binnen 1,6 s in plaats van 3 tot 4 s",
              len(changes) == 1 and changes[0][0] == b.pid and changes[0][1] < 1.6, str(changes))
        changes, leader = play(2.5, leader=leader)
        check("leiding : klaar met laden, een keer terug", [p for p, _ in changes] == [a.pid], str(changes))
        a.send("EHLT 1")
        b.send("EHLT 1")
        time.sleep(0.2)
        changes, leader = play(2.0, leader=leader)
        # A en B zenden na elkaar : hoogstens een wissel, daarna rust.
        check("leiding : allebei in een menu, geen heen en weer", len(changes) <= 1, str(changes))
        a.send("EHLT 0")
        b.send("EHLT 0")
        changes, leader = play(2.5, leader=leader)
        check("leiding : allebei weer bezig, de dichtstbijzijnde leidt", leader == a.pid, str(changes))
        a.close()
        line = b.expect(f"EOWN {b.pid} cafe0071 ", 1.0)
        check("leiding : leider valt weg, meteen naar de ander", bool(line), line)
        b.send("EHLT 2")
        b.pump(0.3)
        check("EHLT met een onbekende waarde genegeerd, relay leeft nog", relay.poll() is None)
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def steady_tests(check):
    """Midden in een gevecht blijft de leider dezelfde : niet om de paar seconden, niet door een kort menu. Met drie spelers."""
    port = free_port()
    relay = start_relay(port, None, limits={"AGGRO_STEADY": 20.0, "LEASE_PAUSE": 1.0})
    peers = []
    enemy, matrix = "cafe0086", "1 0 0 0 0 1 0 0 0 0 1 0"
    try:
        a, b, c = Fake(port), Fake(port), Fake(port)
        peers.extend((a, b, c))
        where = {a.pid: 3, b.pid: 6, c.pid: 9}
        state = {"leader": None}

        def play(seconds):
            start, changes = time.monotonic(), []
            while time.monotonic() - start < seconds:
                for peer in peers:
                    x = where[peer.pid]
                    peer.send(f"MTX 1 0 0 {x} 0 1 0 0 0 0 1 0 0 MainField")
                    peer.send(f"EMTX {enemy} {x}.0 {matrix}" if state["leader"] in (None, peer.pid) else f"EDST {enemy} {x}.0")
                b.pump(0.08)
                a.pump(0.01)
                c.pump(0.01)
                a.lines.clear()
                c.lines.clear()
                for line in b.take("EOWN "):
                    if line.split()[2] == enemy and int(line.split()[1]) != state["leader"]:
                        state["leader"] = int(line.split()[1])
                        changes.append((state["leader"], round(time.monotonic() - start, 2)))
                b.lines.clear()
            return changes

        for peer in peers:
            peer.send("CAP WANT 1")
        a.send(f"MTX 1 0 0 3 0 1 0 0 0 0 1 0 0 MainField\nEMTX {enemy} 3.0 {matrix}")
        play(0.8)
        check("rustig : A leidt", state["leader"] == a.pid, str(state))
        for peer in (a, b, c):
            peer.send(f"LIFE {enemy} 90")
        a.send(f"EAS {enemy} DownSwingAttackStart 0")
        play(0.3)
        a.send(f"EAS {enemy} BattleWait 0")
        where[a.pid] = 14
        check("rustig : alle drie slaan, B staat dichterbij, A houdt de leiding na zijn aanval", play(2.5) == [], str(state))
        a.send("EHLT 1")
        changes = play(0.6)
        a.send("EHLT 0")
        changes += play(0.5)
        check("rustig : A kiest kort een wapen, geen wissel", changes == [], str(changes))
        a.send("EHLT 1")
        changes = play(2.6)
        check("rustig : een langer menu geeft de leiding een keer door, en pas na de korte pauze",
              len(changes) == 1 and changes[0][0] != a.pid and 0.7 < changes[0][1] < 2.4, str(changes))
        a.send("EHLT 0")
        check("rustig : menu dicht, niet meteen terug", play(1.5) == [], str(state))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def aggro_tests(check):
    """Op wie is een vijand boos ? De regels zelf staan in test_aggro.py ; hier de berichten en de timing in de echte relay."""
    port = free_port()
    relay = start_relay(port, None, limits={"AGGRO_FIGHT": (1.0, 8.0), "AGGRO_STEADY": 1.0, "LEASE_HOLD": 0.5, "AGGRO_ATTACK_MAX": 0.8})
    peers = []
    matrix = "1 0 0 0 0 1 0 0 0 0 1 0"

    def pose(x):
        return f"MTX 1 0 0 {x} 0 1 0 0 0 0 1 0 0 MainField"

    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send("CAP WANT 1")
        b.send("CAP WANT 1")
        where = {a.pid: 3, b.pid: 10}
        wants = []

        def play(seconds, enemy, leader, until=None):
            """Beiden zenden zoals de plugin. Geeft de leider na afloop en na hoeveel s de eerste wissel kwam."""
            start, first = time.monotonic(), None
            while time.monotonic() - start < seconds:
                for peer in (a, b):
                    x = where[peer.pid]
                    peer.send(pose(x))
                    peer.send(f"EMTX {enemy} {x}.0 {matrix}" if leader in (None, peer.pid) else f"EDST {enemy} {x}.0")
                b.pump(0.08)
                a.pump(0.01)
                wants.extend(a.take("EWNT") + b.take("EWNT"))
                a.lines.clear()
                for line in b.take("EOWN "):
                    if line.split()[2] == enemy and int(line.split()[1]) != leader:
                        leader = int(line.split()[1])
                        first = first or time.monotonic() - start
                b.lines.clear()
                if until is not None and until == leader:
                    break
            return leader, first

        one = "cafe0081"
        leader, _ = play(0.8, one, None)
        check("boos : zonder nieuws leidt de dichtstbijzijnde", leader == a.pid, str(leader))
        a.send(f"EAS {one} BattleWait 0")
        b.send(f"LIFE {one} 50")
        leader, _ = play(2.0, one, leader)
        check("boos : alleen B sloeg hem, dus B is het doelwit, ook al staat A dichterbij", leader == b.pid, str(leader))
        a.send(f"LIFE {one} 40")
        b.send(f"EAS {one} DownSwingAttackStart 0")
        leader, _ = play(2.0, one, leader)
        check("boos : allebei geslagen, niet wisselen midden in een aanval", leader == b.pid, str(leader))
        b.send(f"EAS {one} BattleWait 0")
        leader, first = play(3.0, one, leader, until=a.pid)
        check("boos : na de aanval is de ander aan de beurt, niet binnen de combopauze",
              leader == a.pid and first is not None and first > 0.5, f"{leader} {first}")
        leader, _ = play(2.0, one, leader)
        check("boos : zonder nieuwe aanval blijft hij bij A", leader == a.pid, str(leader))
        a.send(f"EAS {one} GrabAndShoot 0")
        play(0.3, one, leader)
        a.send(f"EAS {one} BattleWait 0")
        leader, _ = play(3.0, one, leader, until=b.pid)
        check("boos : na de aanval op A weer naar B", leader == b.pid, str(leader))

        two = "cafe0082"
        where.update({a.pid: 12, b.pid: 14})
        leader, _ = play(0.8, two, None)
        a.send(f"EAS {two} BattleWait 0")
        b.send(f"EWNT {two} None 0 0")
        where[b.pid] = 2
        leader, _ = play(2.5, two, leader)
        check("boos : B sluipt dichterbij, het gevecht met A gaat door", leader == a.pid, str(leader))
        b.send(f"EWNT {two} Notice 0 0")
        a.send(f"EAS {two} DoubleAttack 0")
        play(0.3, two, leader)
        a.send(f"EAS {two} BattleWait 0")
        leader, _ = play(3.0, two, leader, until=b.pid)
        check("boos : B is gezien, na de aanval is B aan de beurt", leader == b.pid, str(leader))
        # A sluipt vlakbij, zijn vijand reageerde nog nergens op ; B staat verder weg maar is gezien.
        three = "cafe0083"
        where.update({a.pid: 3, b.pid: 15})
        leader, _ = play(0.8, three, None)
        a.send(f"EAS {three} Turn 0")
        b.send(f"EWNT {three} Notice 0 0")
        first_leader = leader
        leader, _ = play(2.5, three, leader, until=b.pid)
        check("boos : B is gezien, A leidt zonder gezien te zijn, dus B is het doelwit",
              (first_leader, leader) == (a.pid, b.pid), f"{first_leader} {leader}")
        a.send(f"EWNT {three} None 0 0")
        leader, _ = play(2.5, three, leader)
        check("boos : en hij blijft bij B zolang A niet gezien is", leader == b.pid, str(leader))

        # Een lange aanval (Plaag van het Vuur) houdt de leiding langer vast dan AGGRO_ATTACK_MAX.
        four = "cafe0084"
        leader, _ = play(0.8, four, None)
        a.send(f"EAS {four} Attack_Tornado 0")
        play(0.2, four, leader)
        b.send(f"LIFE {four} 50")
        leader, _ = play(2.5, four, leader)
        check("boos : niet wisselen midden in Attack_Tornado", leader == a.pid, str(leader))
        a.send(f"EAS {four} Wait 0")
        leader, _ = play(3.0, four, leader, until=b.pid)
        check("boos : na Attack_Tornado naar wie hem sloeg", leader == b.pid, str(leader))

        # Zes vijanden zijn tegelijk klaar met A : ze mogen niet allemaal naar B.
        group = [f"cafe009{i}" for i in range(6)]
        where.update({a.pid: 5, b.pid: 5})
        owners = dict.fromkeys(group)

        def play_group(seconds):
            start = time.monotonic()
            while time.monotonic() - start < seconds:
                for peer in (a, b):
                    lines = [pose(5)]
                    for enemy in group:
                        lines.append(f"EMTX {enemy} 5.0 {matrix}" if owners[enemy] in (None, peer.pid) else f"EDST {enemy} 5.0")
                    peer.send("\n".join(lines))
                b.pump(0.08)
                a.pump(0.01)
                a.lines.clear()
                for line in b.take("EOWN "):
                    if line.split()[2] in owners:
                        owners[line.split()[2]] = int(line.split()[1])
                b.lines.clear()

        a.send("\n".join([pose(5)] + [f"EMTX {enemy} 5.0 {matrix}" for enemy in group]))
        play_group(0.6)
        began = set(owners.values())
        a.send("\n".join(f"EAS {enemy} DownSwingAttackStart 0" for enemy in group))
        play_group(0.2)
        b.send("\n".join(f"EWNT {enemy} BattleWait 0 0" for enemy in group))
        play_group(0.2)
        a.send("\n".join(f"EAS {enemy} BattleWait 0" for enemy in group))
        play_group(1.6)
        with_b = sum(owner == b.pid for owner in owners.values())
        check("boos : een groep verdeelt zich en springt niet in een keer naar B", began == {a.pid} and 1 <= with_b <= 4, f"{began} {with_b}")

        # Oudere plugin (geen CAP WANT, geen EWNT) : zijn oude "rustig" telt niet meer zodra hij volgt.
        c = Fake(port)
        peers.append(c)
        c.send(pose(5))
        c.send(f"EMTX cafe0085 5.0 {matrix}")
        c.send("EAS cafe0085 Search 0")
        c.pump(0.1)
        b.close()
        where[c.pid] = 5
        b, where[a.pid] = c, 1
        leader, _ = play(2.5, "cafe0085", c.pid, until=a.pid)
        a.send("EAS cafe0085 BattleWait 0")
        play(0.3, "cafe0085", leader)
        where.update({a.pid: 45, c.pid: 1})
        back, _ = play(3.0, "cafe0085", leader, until=c.pid)
        check("boos : speler met een oudere plugin krijgt de vijand weer op afstand", (leader, back) == (a.pid, c.pid), f"{leader} {back}")
        where[a.pid] = 20
        a.send("EAS cafe0085 BattleWait 0")
        stay, _ = play(3.0, "cafe0085", back, until=a.pid)
        check("boos : en die springt daarna niet heen en weer", stay == c.pid, str(stay))

        b.send("EWNT zzz Notice 0 0\nEWNT cafe0082 a-b 0 0\nEWNT cafe0082\nEWNT cafe0099 Notice 0 1")
        play(0.4, two, leader)
        check("boos : EWNT wordt niet doorgegeven en foute regels storen niet", not wants and relay.poll() is None, str(wants))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def lease_first_tests(check):
    """Beide spelers zien een vijand tegelijk, maar het bericht van de verste komt het eerst aan."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send(MTX)
        b.send(MTX)
        b.expect(f"MTX {a.pid} ")
        a.expect(f"MTX {b.pid} ")
        b.send(MTX + "\nEDST cafe0091 40.0")
        a.expect(f"EOWN {b.pid} cafe0091 ")
        a.send(MTX + "\nEDST cafe0091 5.0")
        line = b.expect(f"EOWN {a.pid} cafe0091 ", 0.8)
        check("leiding : tegelijk gezien, de dichtstbijzijnde leidt meteen en niet pas na 1,5 s", bool(line), line)
        b.take("EOWN ")  # de eerste toewijzing aan B zelf
        b.send(MTX + "\nEDST cafe0091 1.0")
        b.pump(0.5)
        check("leiding : daarna geldt de gewone houdtijd", not b.take(f"EOWN {b.pid} cafe0091 "), str(b.lines))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def life_together_tests(check):
    """CAP LIFE : twee klappen tegelijk tellen allebei (plugin life_rules.hpp)."""
    port = free_port()
    relay = start_relay(port, None, limits={"LIFE_TOGETHER": 1.0})
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send(f"{MTX}\nCAP LIFE 1")
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.expect(f"MTX {a.pid} ")
        a.expect("CAP LIFE 1")

        def stored(peer, enemy):
            peer.take("LIFE ")
            peer.send("STATE")
            peer.expect("STATEEND")
            return [line.split()[3] for line in peer.take("LIFE 0 ") if line.split()[2] == enemy]

        a.send("LIFE 00000a01 80 100")
        got = b.expect("LIFE ")
        check("oudere mod krijgt het leven voor de klap niet", got == f"LIFE {a.pid} 00000a01 80 MainField", got)
        b.send("LIFE 00000a01 70")
        got = a.expect("LIFE ")
        check("klap van een oudere mod blijft zoals hij was", got == f"LIFE {b.pid} 00000a01 70 MainField", got)
        check("... en de server telt dan niets op", stored(a, "00000a01") == ["70"])

        b.send("CAP LIFE 1")
        b.expect("CAP LIFE 1")
        a.send("LIFE 00000a02 80 100")
        got = b.expect("LIFE ")
        check("nieuwe mod krijgt het leven voor de klap", got == f"LIFE {a.pid} 00000a02 80 100 MainField", got)
        b.send("LIFE 00000a02 70 100")
        a.expect("LIFE ")
        check("twee klappen tegelijk : de server telt ze allebei", stored(a, "00000a02") == ["50"])
        b.send("LIFE 00000a02 40 70")
        a.expect("LIFE ")
        check("... ook een tweede klap van dezelfde speler", stored(a, "00000a02") == ["20"])
        a.send("LIFE 00000a02 5 90")
        b.expect("LIFE ")
        check("... nooit onder 1 zonder echte dood", stored(a, "00000a02") == ["1"])
        a.send("LIFE 00000a03 80 100")
        b.expect("LIFE ")
        b.send("LIFE 00000a03 50 80")
        a.expect("LIFE ")
        check("klappen na elkaar tellen een keer", stored(a, "00000a03") == ["50"])
        a.send("LIFE 00000a03 0 50")
        b.expect("LIFE ")
        b.send("LIFE 00000a03 20 50")
        a.expect("LIFE ")
        check("een klap die nog onderweg was laat een verslagen vijand niet weer leven", stored(a, "00000a03") == ["0"])
        a.send("LIFE 00000a04 80 100")
        b.expect("LIFE ")
        time.sleep(1.2)
        b.send("LIFE 00000a04 70 100")
        a.expect("LIFE ")
        check("lang na elkaar : het laatste leven", stored(a, "00000a04") == ["70"])
        a.send("LIFE 00000a05 x 9\nLIFE 00000a05 1 2 3\nLIFE 00000a06 9 10")
        got = b.expect("LIFE ")
        check("ongeldige LIFE niet doorgegeven", got == f"LIFE {a.pid} 00000a06 9 10 MainField", got)
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def life_scene_tests(check):
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        first = f"{MTX_MATRIX} 0 CDungeon/Dungeon036"
        second = f"{MTX_MATRIX} 0 CDungeon/Dungeon061"
        a.send(first)
        b.send(second)
        a.expect(f"MTX {b.pid} ")

        a.send("LIFE 52859ed1 8\nFLAG 00123456 1")
        b.expect("FLAG ")
        check("PV directs isoles pour un meme identifiant dans deux cartes", not b.take("LIFE "))

        b.send("LIFE 52859ed1 3\nSTATE")
        flag = b.expect("FLAG ")
        b.expect("STATEEND")
        lives = b.take("LIFE ")
        check("STATE garde les PV de la carte courante et le drapeau global",
              lives == ["LIFE 0 52859ed1 3 CDungeon/Dungeon061"] and flag == "FLAG 0 00123456 1", str(lives))

        b.send(first + "\nSTATE")
        b.expect("STATEEND")
        lives = b.take("LIFE ")
        check("STATE apres changement de carte retrouve ses propres PV",
              lives == ["LIFE 0 52859ed1 8 CDungeon/Dungeon036"], str(lives))
        a.send(first + "\nLIFE 52859ed1 6\nHP 9 16")
        b.expect("HP ")
        lives = b.take("LIFE ")
        check("PV directs partages avec leur carte apres le retour",
              lives == [f"LIFE {a.pid} 52859ed1 6 CDungeon/Dungeon036"], str(lives))

        b.close()
        a.expect(f"BYE {b.pid}")
        b = Fake(port)
        peers.append(b)
        b.send("LIFE 52859ed1 1\nSTATE")
        flag = b.expect("FLAG ")
        b.expect("STATEEND")
        lives = b.take("LIFE ")
        check("reconnexion sans pose : progression globale, aucun PV", not lives and flag == "FLAG 0 00123456 1", str(lives))
        b.send(first + "\nSTATE")
        b.expect("STATEEND")
        lives = b.take("LIFE ")
        check("reconnexion dans la carte : rattrapage des PV sans annonce de la nouvelle connexion",
              lives == ["LIFE 0 52859ed1 6 CDungeon/Dungeon036"], str(lives))

        a.send(MTX)
        b.send(MTX)
        a.expect(f"MTX {b.pid} {MTX[4:]}")
        a.send("LIFE f0201e89 1000\nLIFE f0201e89 0\nLIFE 9b3e2eff 0\nHP 8 16")
        b.expect(f"HP {a.pid} ")
        lives = b.take("LIFE ")
        check("les PV des boss finaux sont transmis pendant le combat",
              lives == [f"LIFE {a.pid} {enemy} MainField" for enemy in ("f0201e89 1000", "f0201e89 0", "9b3e2eff 0")],
              str(lives))
        b.send("STATE")
        b.expect("STATEEND")
        check("la fin d'un boss ne revient pas avec STATE apres rechargement dans la meme carte", not b.take("LIFE "))

        c = Fake(port)
        peers.append(c)
        c.send(f"{MTX}\nSTATE")
        c.expect("STATEEND")
        check("un joueur arrivant apres le combat ne recoit pas ses PV ni sa mort", not c.take("LIFE "))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def world_event_tests(check):
    """Omgehakte bomen (TREE), kapotte voorwerpen (ODEL ... 1) en vuren (TRCH ... 1) : een keer door, nooit terug. Wat weg is
    blijft weg, voor allebei, bij elke STATE en na een herstart, tot de bloedmaan. Een vuur verloopt."""
    port = free_port()
    folder = tempfile.mkdtemp()
    state = os.path.join(folder, "state.json")
    limits = {"MAX_GONE": 3, "MAX_FIRES": 2, "FIRE_LIFETIME": 4.0}
    relay = start_relay(port, state, limits=limits)
    peers = []
    kinds = ("TREE", "ODEL", "TRCH", "TRNK")
    clear = ["TREE 0 0 0 0 0", "ODEL 0 0"]
    home, shrine = f"{MTX_MATRIX} 0 MainField", f"{MTX_MATRIX} 0 CDungeon/Dungeon036"

    def join(scene=home):
        peers.append(Fake(port))
        peers[-1].send(scene)
        return peers[-1]

    def world(peer):
        return [line for kind in kinds for line in peer.take(kind)]

    def stored(peer, scene=home):
        """Wat de relay in STATE teruggeeft ; eerst altijd "lijst leegmaken"."""
        peer.pump(0.2)
        world(peer)
        peer.send(scene)
        peer.send("STATE")
        peer.expect("STATEEND")
        got = world(peer)
        cleared = all(line in got for line in clear) and next(line for line in got if line.startswith("TREE")) == clear[0]
        return [line for line in got if line not in clear] if cleared else ["GEEN LEGE LIJST VOORAF"] + got

    try:
        a, b = join(), join()
        a.send("TREE 11223344 0.5 0 -0.8\nTRNK 11223344\nODEL 5e6f7a8b\nODEL 5e6f7a8c 1\nTRCH 55667788 1\nTRCH 99aabbcc\nSAVED 1")
        b.expect("SAVED")
        got = world(b)
        check("wereld : boom, stam, voorwerp en vuur precies een keer bij de ander",
              got == [f"TREE {a.pid} 11223344 0.5 0 -0.8", f"ODEL {a.pid} 5e6f7a8b", f"ODEL {a.pid} 5e6f7a8c 1",
                      f"TRCH {a.pid} 55667788 1", f"TRCH {a.pid} 99aabbcc", f"TRNK {a.pid} 11223344"], str(got))
        b.send("SAVED 2")
        a.expect("SAVED")
        got = world(a)
        check("wereld : niets terug naar de afzender", not got, str(got))

        gone = ["TREE 0 11223344 0.5 0 -0.8", "ODEL 0 5e6f7a8c 1", "TRNK 0 11223344"]
        c = join()
        got = stored(c)
        check("later aankomen : boom, kapotte stam, kapot voorwerp en houtvuur ; geen los voorwerp of raadselfakkel",
              got == gone[:2] + ["TRCH 0 55667788 1"] + gone[2:], str(got))
        got = stored(a)
        check("doodgaan of laden : ook wie zelf hakte krijgt de lijst terug", all(line in got for line in gone), str(got))
        got = stored(a)
        check("doodgaan of laden : elke keer opnieuw", all(line in got for line in gone), str(got))
        a.send("TROF 55667788\nSAVED 3")
        c.expect("SAVED")
        got = stored(c)
        check("later aankomen : een gedoofd vuur wordt vergeten", got == gone, str(got))

        a.send("TRCH b9 1\nSAVED 3")
        c.expect("SAVED")
        before = len(stored(c))
        time.sleep(4.2)
        got = stored(c)
        check("later aankomen : een vuur verloopt, een omgehakte boom niet", before == 4 and got == gone, f"{before} {got}")

        a.send("FLAGR bb000001 0\nSAVED 4")
        c.expect("SAVED")
        got = stored(c)
        check("oudere save geladen : een teruggezette vlag zonder bloedmaan vergeet niets", got == gone, str(got))

        # Doodgaan en vanaf de laatste save verder, met een oudere timer en tijd : niets komt terug, bij niemand.
        def after_death(name, *times):
            for line in times:
                a.send(line)
            a.send("SAVED 4")
            c.expect("SAVED")
            wiped = world(c)
            back, other = stored(a), stored(c)
            check(f"doodgaan : {name}, dan blijft alles bij allebei weg", not wiped and back == gone and other == gone,
                  f"{wiped} {back} {other}")
        after_death("save van even terug", "TIME 200.0 3 0 300.0", "TIME 20.0 3 0 100.0")
        after_death("save van voor de vorige bloedmaan", "TIME 200.0 3 0 2400.0", "TIME 20.0 1 0 50.0")
        a.close()
        c.expect(f"BYE {a.pid}")
        a = join()
        got = stored(a)
        check("opnieuw verbinden : de lijst komt terug", got == gone, str(got))

        # Grens : de oudste gaat eruit, opnieuw melden maakt hem weer de nieuwste.
        a.send("TREE a1 0 0 0\nTREE a2 0 0 0\nTREE 11223344 1 0 0\nTREE a3 0 0 0\nTRCH b1 1\nTRCH b2 1\nTRCH b3 1\nSAVED 5")
        c.expect("SAVED")
        got = stored(c)
        check("later aankomen : vol, dan gaat de oudste eruit",
              got == ["TREE 0 a2 0 0 0", "TREE 0 11223344 1 0 0", "TREE 0 a3 0 0 0", "ODEL 0 5e6f7a8c 1", "TRCH 0 b2 1", "TRCH 0 b3 1",
                      "TRNK 0 11223344"],
              str(got))

        for bad in ("TREE a4", "TREE a4 0 0", "TREE a4 nan 0 0", "TREE a4 1e9 0 0", "TREE 0 0 0 0", "TREE -1 0 0 0",
                    "TREE zz 0 0 0", "TREE a4 0 0 0 0", "TRNK 0", "TRNK zz", "TRNK a4 1", "ODEL 0", "ODEL 0 1", "ODEL a4 2",
                    "ODEL a4 x", "ODEL -1 1", "TRCH b4 2", "TRCH b4 x"):
            a.send(bad)
        a.send("SAVED 6")
        c.expect("SAVED")
        got = world(c)
        check("wereld : ongeldige regels niet doorgegeven", not got, str(got))
        check("wereld : ongeldige regels niet onthouden", len(stored(c)) == 7, "")

        # Schrijn : geldt zolang er iemand binnen is ; wie er alleen in komt, vindt een nieuwe zaal.
        a.send(shrine)
        a.send("ODEL d1 1\nSAVED 7")
        c.expect("SAVED")
        got = [line for line in stored(c) if line.startswith("ODEL")]
        check("schrijn : wie buiten is krijgt het niet in zijn lijst", got == ["ODEL 0 5e6f7a8c 1"], str(got))
        a.send(shrine)
        got = [line for line in stored(b, shrine) if line.startswith("ODEL")]
        check("schrijn : later binnen, dan is het ook daar kapot", got == ["ODEL 0 5e6f7a8c 1", "ODEL 0 000000d1 1"], str(got))
        a.send(home)
        b.send(home)
        a.pump(0.2)
        got = [line for line in stored(b, shrine) if line.startswith("ODEL")]
        check("schrijn : iedereen eruit en alleen weer erin, dan staat alles er weer", got == ["ODEL 0 5e6f7a8c 1"], str(got))

        # Terug wanneer het spel het zelf terugzet, maar voor allebei gelijk (FRSH, REGR). Alles van hiervoor eerst vergeten.
        def at(x, scene="MainField"):
            return f"MTX 1 0 0 {x} 0 1 0 100 0 0 1 50 0 {scene}"

        def loaded(peer, scene):
            peer.send(scene)
            peer.send("FRSH")
            return [line for line in stored(peer, scene) if not line.startswith("TRCH")]

        def told(peer, line):
            peer.pump(0.2)
            peer.take("REGR")
            world(peer)
            peer.send(line)
            peer.pump(0.4)
            return peer.take("REGR") + world(peer)

        for peer in (a, b, c):
            peer.send(at(100))
        for peer in (b, c):
            peer.close()
        a.pump(0.3)
        peers[:] = [a]
        b = join(at(200))
        b.send("SAVED 8")
        a.expect("SAVED")
        a.send("TREE e1 1 0 0\nODEL e2 1\nSAVED 8")
        b.expect("SAVED")
        both = ["TREE 0 e1 1 0 0", "ODEL 0 000000e2 1"]
        got = [line for line in loaded(a, at(100)) if line in both]
        check("terug : laden met de ander dichtbij, dan blijft het weg", got == both, str(got))
        got = [line for line in loaded(b, at(200)) if line in both]
        check("terug : daarna laadt ook de ander, het blijft weg", got == both, str(got))
        got = told(b, "REGR e1")
        check("terug : gebied opnieuw geladen terwijl de ander het weg ziet, dan gaat het weer weg", got == both[:1], str(got))
        got = told(b, "REGR e2")
        check("terug : zelfde voor een kapot voorwerp", got == both[1:], str(got))
        a.send("TRNK e1\nTRNK e9\nSAVED 8")
        b.expect("SAVED")
        got = told(b, "REGR e1")
        check("stam : kapot, dan komt dat na zijn boom mee", got == ["TREE 0 e1 1 0 0", "TRNK 0 000000e1"], str(got))
        got = [line for line in loaded(b, at(200)) if line.startswith("TRNK")]
        check("stam : ook na laden, en niet voor een boom die niet om is", "TRNK 0 000000e1" in got and "TRNK 0 000000e9" not in got,
              str(got))
        b.send(at(5000))
        a.pump(0.2)
        a.take("REGR")
        got = told(a, "REGR e1")
        b.pump(0.2)
        other = b.take("REGR")
        check("terug : de ander is ver weg, dan staat het er voor allebei weer", got == ["REGR 0 000000e1"] == other, f"{got} {other}")
        got = [line for line in loaded(a, at(100)) if line in both]
        other = b.take("REGR")
        b.pump(0.2)
        other += b.take("REGR")
        check("terug : laden terwijl niemand anders het weg ziet, dan is het vergeten", got == [] and "REGR 0 000000e2" in other,
              f"{got} {other}")
        got = told(a, "REGR e2")
        check("terug : iets dat niet in de lijst staat mag altijd", got == ["REGR 0 000000e2"], str(got))
        a.send("TREE e3 1 0 0")
        a.pump(0.2)
        a.close()
        b.expect(f"BYE {a.pid}")
        got = [line for line in loaded(b, at(150)) if "e3" in line]
        check("terug : wie net wegviel telt nog even mee", got == ["TREE 0 e3 1 0 0"], str(got))
        # Speler alleen, spel opnieuw gestart : zijn eigen vorige verbinding telt niet als een ander.
        b.send(f"NICK {'Een'.encode().hex()}")
        b.send("TREE e4 1 0 0")
        b.pump(0.3)
        b.close()
        time.sleep(0.3)
        b = join(at(150))
        b.send(f"NICK {'Een'.encode().hex()}")
        got = [line for line in loaded(b, at(150)) if "e4" in line]
        check("terug : alleen, en zelf net opnieuw gestart, dan staat het er weer", got == [], str(got))
        for bad in ("REGR", "REGR zz", "REGR 1 2", "FRSH 1"):
            got = told(b, bad)
            check(f"terug : ongeldige regel {bad!r} doet niets", not got, str(got))
        b.send("TREE e1 0 0 1")
        b.pump(0.2)
        a = join(at(100))
        got = [line for line in stored(a, at(100)) if line.startswith(("TREE", "TRNK"))]
        check("stam : opnieuw gegroeid en weer omgehakt, dan ligt er een nieuwe stam", "TREE 0 e1 0 0 1" in got and "TRNK 0 000000e1" not in got, str(got))
        b.send("TREE a2 0 0 0\nTREE 11223344 1 0 0\nTREE a3 0 0 0\nODEL 5e6f7a8c 1\nTRNK a3")
        b.pump(0.2)

        # Herstart van de relay : de open wereld blijft bewaard.
        time.sleep(6.0)
        for peer in peers:
            peer.close()
        peers.clear()
        relay.kill()
        relay.wait()
        with open(state, encoding="utf-8") as f:
            saved = json.load(f)
        saved["felled"] += ["zz 0 0 0", "a9 0 0", 7]
        saved["broken"] += ["nee", None]
        saved["no_trunk"] += ["nee", None, "a8"]
        with open(state, "w", encoding="utf-8") as f:
            json.dump(saved, f)
        relay = start_relay(port, state, limits=dict(limits, MAX_GONE=10))
        a, c = join(), join()
        got = stored(c)
        check("herstart : bomen en kapotte voorwerpen teruggelezen, onzin overgeslagen",
              got == ["TREE 0 a2 0 0 0", "TREE 0 11223344 1 0 0", "TREE 0 a3 0 0 0", "ODEL 0 5e6f7a8c 1", "TRNK 0 000000a3"], str(got))

        # Bloedmaan : alles groeit weer aan, ook bij wie hem zelf nog niet had.
        a.send("TIME 10.0 5 0 2500.0\nTIME 11.0 5 0 1.0\nSAVED 8")
        c.expect("SAVED")
        a.pump(0.3)
        got = world(c)
        check("bloedmaan : beide spelers maken hun lijst leeg", got == clear and world(a) == clear, str(got))
        got = stored(c)
        check("bloedmaan : daarna is alles vergeten", not got, str(got))
        c.send("TIME 10.5 5 0 2500.0\nSAVED 9")
        a.expect("SAVED")
        a.send(home)
        a.send("TREE c1 0 0 0\nODEL c3 1\nTRCH c2 1\nSAVED 9")
        c.expect("SAVED")
        check("bloedmaan : daarna wordt weer onthouden", len(stored(c)) == 3, "")
        c.send("TIME 12.0 5 0 2.0\nSAVED 10")
        a.expect("SAVED")
        got = stored(a)
        check("bloedmaan : die van de tweede speler wist niet nog eens", len(got) == 3, str(got))

        # c valt weg voor zijn eigen bloedmaan en komt pas dagen later terug : wat intussen omging blijft om.
        c.send("TIME 13.0 5 0 2500.0\nSAVED 11")
        a.expect("SAVED")
        c.close()
        a.expect(f"BYE {c.pid}")
        a.send("TIME 14.0 12 0 2500.0\nTIME 15.0 12 0 1.0\nSAVED 11")
        a.pump(0.3)
        a.send(home)
        a.send("TREE d1 0 0 0\nODEL d3 1\nTIME 20.0 15 0 1100.0\nSAVED 11")
        a.pump(0.3)
        c = join()
        got = stored(c)
        check("bloedmaan : na een nieuwe wordt weer onthouden", got == ["TREE 0 d1 0 0 0", "ODEL 0 000000d3 1"], str(got))
        c.send("TIME 21.0 15 0 2500.0\nTIME 22.0 15 0 1.0\nSAVED 12")
        a.expect("SAVED")
        got = stored(a)
        check("bloedmaan : wie dagen weg was wist met zijn late bloedmaan niets", got == ["TREE 0 d1 0 0 0", "ODEL 0 000000d3 1"], str(got))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()
        shutil.rmtree(folder, ignore_errors=True)


def campfire_tests(check):
    """Zelfgelegd kampvuur (CAMP) : alleen naar wie in dezelfde scene is, nooit terug, ongeldige regels geweigerd."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b, c = Fake(port), Fake(port), Fake(port)
        peers.extend((a, b, c))
        home = f"{MTX_MATRIX} 0 MainField"
        a.send(home)
        b.send(home)
        c.send(f"{MTX_MATRIX} 0 CDungeon/Dungeon036")
        for peer in peers:
            peer.pump(0.3)
        a.send("CAMP 0 1 1 833.5 133 185 MainField\nCAMP 0 1 2 833.5 133 185 MainField\nCAMP 0 1 0 833.5 133 185 MainField\nSAVED 1")
        b.expect("SAVED")
        c.expect("SAVED")
        got = b.take("CAMP")
        check("kampvuur : ligt, brandt en weg komen in volgorde bij de ander",
              got == [f"CAMP {a.pid} 0 1 {state} 833.5 133 185 MainField" for state in (1, 2, 0)], str(got))
        check("kampvuur : niet naar een andere scene", not c.take("CAMP"), str(c.lines))
        for bad in ("8 1 1 0 0 0", "-1 1 1 0 0 0", "0 0 1 0 0 0", "0 -1 1 0 0 0", "0 4294967296 1 0 0 0", "0 1 3 0 0 0",
                    "0 1 1 nan 0 0", "0 1 1 20001 0 0", "0 1 1 0 0", "0 1 1 0 0 0 0"):
            a.send(f"CAMP {bad} MainField")
        a.send("CAMP 0 1 1 0 0 0 CDungeon/Dungeon036\nSAVED 2")
        b.expect("SAVED")
        got = b.take("CAMP") + a.take("CAMP")
        check("kampvuur : ongeldige regels en een verkeerde scene geweigerd, niets terug", not got, str(got))

        # CAMX : de vraag om aan of uit gaat alleen naar de maker.
        c.send(home)
        c.pump(0.3)
        b.send(f"CAMX {a.pid} 0 1 1 MainField\nCAMX {a.pid} 0 1 0 MainField")
        for bad in (f"{b.pid} 0 1 1", f"{a.pid} 8 1 1", f"{a.pid} 0 0 1", f"{a.pid} 0 1 2", f"{a.pid} 0 1"):
            b.send(f"CAMX {bad} MainField")
        b.send("SAVED 3")
        a.expect("SAVED")
        c.expect("SAVED")
        got = a.take("CAMX")
        check("kampvuur : aan en uit gevraagd aan de maker", got == [f"CAMX {b.pid} {a.pid} 0 1 {lit} MainField" for lit in (1, 0)], str(got))
        check("kampvuur : de vraag gaat niet naar een ander", not c.take("CAMX"), str(c.lines))

        # OFIR : wat bij een speler brandt.
        a.send("OFIR 00ab12cd 1 MainField\nOFIR 00ab12cd 2 MainField\nOFIR 00ab12cd 0 MainField")
        for bad in ("0 1 MainField", "00ab12cd 3 MainField", "00ab12cd -1 MainField", "zz 1 MainField", "00ab12cd 1",
                    "00ab12cd 1 CDungeon/Dungeon036"):
            a.send(f"OFIR {bad}")
        a.send("SAVED 4")
        b.expect("SAVED")
        got = b.take("OFIR")
        check("brand : aan, blauw en uit in volgorde, ongeldig geweigerd",
              got == [f"OFIR {a.pid} 00ab12cd {fire} MainField" for fire in (1, 2, 0)], str(got))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def grass_tests(check):
    """Gemaaid gras (GRAS) en brandend gras (BRND) : alleen naar dezelfde scene, nooit terug, ongeldige regels geweigerd."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b, c = Fake(port), Fake(port), Fake(port)
        peers.extend((a, b, c))
        a.send(f"{MTX_MATRIX} 0 MainField")
        b.send(f"{MTX_MATRIX} 0 MainField")
        c.send(f"{MTX_MATRIX} 0 CDungeon/Dungeon036")
        for peer in peers:
            peer.pump(0.3)
        cut, burn = "1 15 833.50 133.00 -185.25 2.00 10.00 MainField", "-12 69 80000001 ff MainField"
        a.send(f"GRAS {cut}\nBRND {burn}\nSAVED 1")
        b.expect("SAVED")
        c.expect("SAVED")
        got = b.take("GRAS") + b.take("BRND")
        check("gras : maaien en brand komen bij de ander", got == [f"GRAS {a.pid} {cut}", f"BRND {a.pid} {burn}"], str(got))
        check("gras : niet naar een andere scene", not c.take("GRAS") + c.take("BRND"), str(c.lines))
        for bad in ("GRAS 4 15 0 0 0 2 10", "GRAS 1 16 0 0 0 2 10", "GRAS 1 -1 0 0 0 2 10", "GRAS 1 1 nan 0 0 2 10",
                    "GRAS 1 1 20001 0 0 2 10", "GRAS 1 1 0 0 0 0 10", "GRAS 1 1 0 0 0 61 10", "GRAS 1 1 0 0 0 2 0",
                    "GRAS 1 1 0 0 0 2 101", "GRAS 1 1 0 0 0 2", "BRND 2001 0 1 0", "BRND 0 -2001 1 0", "BRND 0 0 100000000 0",
                    "BRND 0 0 1", "BRND 0 0 zz 0"):
            a.send(f"{bad} MainField")
        a.send("GRAS 1 1 0 0 0 2 10 CDungeon/Dungeon036\nSAVED 2")
        b.expect("SAVED")
        got = b.take("GRAS") + b.take("BRND") + a.take("GRAS") + a.take("BRND")
        check("gras : ongeldige regels en een verkeerde scene geweigerd, niets terug", not got, str(got))
        # Een vloed aan berichten : hoogstens 100 per soort per seconde (het versturen kan net over een seconde heen gaan).
        time.sleep(1.1)
        for _ in range(10):
            a.sock.sendall(f"GRAS {cut}\nBRND {burn}\n".encode() * 100)
        a.send("SAVED 3")
        b.expect("SAVED", seconds=20.0)
        got = len(b.take("GRAS")), len(b.take("BRND"))
        check("gras : een vloed aan berichten wordt afgeknepen", all(100 <= n < 1000 for n in got), str(got))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def endurance_tests(check):
    """Session longue et coupure brutale : etat coherent, cartes respectees, relais toujours reactif."""
    import struct
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        home = "CDungeon/Dungeon036"
        b.send(f"{MTX_MATRIX} 0 {home}")
        maps = ["MainField", home, "CDungeon/Dungeon061", "CDungeon/Dungeon073", home]
        flags = [f"{0x00100000 + i:08x}" for i in range(20)]
        received_life = []
        sent = 0
        for i in range(3000):
            here = maps[(i // 100) % len(maps)]
            lines = [f"{MTX_MATRIX} 0 {here}", f"LIFE {0x52800000 + i % 50:08x} {1 + i % 30}"]
            if i % 7 == 0:
                lines.append(f"FLAG {flags[i % len(flags)]} 1")
            a.send("\n".join(lines))
            sent += len(lines)
            if i % 100 == 99:
                b.pump(0.05)
                received_life += b.take("LIFE ")
                b.lines.clear()
        b.pump(0.5)
        received_life += b.take("LIFE ")
        wrong = [l for l in received_life if l.split()[-1] != home]
        check("session longue : aucune annonce LIFE d'une autre carte livree au joueur reste en place",
              not wrong and len(received_life) > 0, f"{len(received_life)} recues, {len(wrong)} hors carte")
        b.lines.clear()
        t0 = time.time()
        b.send("STATE")
        b.expect("STATEEND", seconds=5.0)
        delay = time.time() - t0
        got_flags = {l.split()[2] for l in b.take("FLAG ")}
        lives = b.take("LIFE ")
        check("session longue : STATE repond vite apres plus de 7000 lignes", delay < 2.0, f"{delay:.2f} s, {sent} lignes")
        check("session longue : STATE rend exactement les 20 drapeaux globaux",
              got_flags == set(flags), f"{len(got_flags)} drapeaux")
        check("session longue : STATE ne rend que les PV de la carte courante, au plus un par ennemi",
              all(l.split()[-1] == home for l in lives) and len(lives) == len({l.split()[2] for l in lives}) <= 50,
              f"{len(lives)} PV")

        # Coupure brutale au milieu d'une ligne (RST), puis reconnexion.
        a.sock.sendall(b"LIFE 52859e")
        a.sock.setsockopt(socket.SOL_SOCKET, socket.SO_LINGER, struct.pack("ii", 1, 0))
        old = a.pid
        a.close()
        b.expect(f"BYE {old}")
        b.pump(0.3)
        check("coupure en pleine ligne : la ligne incomplete n'est pas relayee",
              not [l for l in b.lines if "52859e" in l.split()[2:3]], str(b.lines[-3:]))
        a = Fake(port)
        peers.append(a)
        a.send(f"{MTX_MATRIX} 0 {home}\nSTATE")
        a.expect("STATEEND")
        again = {l.split()[2] for l in a.take("FLAG ")}
        check("coupure en pleine ligne : la reconnexion retrouve la progression globale", again == set(flags), str(len(again)))
        check("coupure en pleine ligne : le relais reste en vie", relay.poll() is None)
    finally:
        for peer in peers:
            try:
                peer.close()
            except OSError:
                pass
        relay.kill()
        relay.wait()


def ruta_telemetry_tests(check):
    port = free_port()
    relay = start_relay(port, None, "--ruta-telemetry")
    peers = []
    try:
        game, other, pilot = (Fake(port) for _ in range(3))
        peers.extend((game, other, pilot))
        pilot.send(f"PILOT\nRUTASUB {game.pid}")
        start = game.expect("RUTASTART", seconds=1)
        observation = "1000000 5 1 " + "1234567890 " * 56 + "0"
        game.send(f"RUTA {observation}")
        got = pilot.expect("RUTA ", seconds=1)
        game.send("HP 12 16")
        other.expect("HP ")
        check("seul le pilote abonne recoit une observation Ruta", start == "RUTASTART"
              and got == f"RUTA {game.pid} {observation}" and not other.take("RUTA "))
        pilot.send("RUTA 1000001 5 1\nPAD 0 1 0 0 240")
        game.expect("PAD ")
        check("les pilotes ne publient pas d'observations Ruta", not game.take("RUTA "))
        pilot.close()
        check("arret des observations au depart du dernier abonne", game.expect("RUTASTOP", seconds=1) == "RUTASTOP")
        pilot = Fake(port)
        peers.append(pilot)
        pilot.send(f"PILOT\nRUTASUB {game.pid}")
        game.expect("RUTASTART", seconds=1)
        game.close()
        other.expect(f"BYE {game.pid}")
        replacement = Fake(port)
        peers.append(replacement)
        replacement.send(f"RUTA {observation}\nHP 12 16")
        other.expect("HP ")
        replacement.pump(0.1)
        pilot.pump(0.1)
        check("un abonnement Ruta ne survit pas a la reutilisation d'un identifiant",
              replacement.pid == game.pid and not replacement.take("RUTASTART") and not pilot.take("RUTA "))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def ruta_release_tests(tmp, check):
    # La distribution copie relay.py sans les outils de développement.
    with tempfile.TemporaryDirectory(dir=tmp) as release:
        with open(os.path.join(HERE, "relay.py"), "rb") as source:
            path = os.path.join(release, "relay.py")
            with open(path, "wb") as relay:
                relay.write(source.read())
        result = subprocess.run([sys.executable, path, "--ruta-telemetry"],
                                stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=20)  # drukke laptop
        check("le relais distribue refuse l'option de telemetrie Ruta",
              result.returncode == 2 and b"--ruta-telemetry" in result.stderr)


def mod_version_tests(tmp, check):
    # Zoals de launcher de mod neerlegt : VERSION in de map, relay.py in scripts.
    with tempfile.TemporaryDirectory(dir=tmp) as mod:
        scripts = os.path.join(mod, "scripts")
        os.mkdir(scripts)
        with open(os.path.join(HERE, "relay.py"), "rb") as source, open(os.path.join(scripts, "relay.py"), "wb") as target:
            target.write(source.read())
        for text, expected in (("v1.0.0-rc.5-nl.7.9\n", "v1.0.0-rc.5-nl.7.9"), ("met spatie", "-")):
            with open(os.path.join(mod, "VERSION"), "w", encoding="utf-8") as f:
                f.write(text)
            port, log = free_port(), os.path.join(mod, "relais.log")
            relay = subprocess.Popen([sys.executable, "-u", os.path.join(scripts, "relay.py"), "--port", str(port),
                                      "--password", "geheim", "--log", log], stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
            try:
                deadline = time.monotonic() + 20
                while True:
                    try:
                        launcher = Fake(port, version=None)
                        break
                    except OSError:
                        if time.monotonic() > deadline:
                            raise
                        time.sleep(0.1)
                check(f"HELLO noemt de modversie ({expected})", launcher.hello.split()[4:] == [expected], launcher.hello)
                launcher.send("MOD v1.0.0-rc.5-nl.7.8")
                launcher.send("MOD v9")
                launcher.send("MOD <raar>")
                launcher.pump()
                check("MOD voor het wachtwoord wordt niet geweigerd", not any(l.startswith(("DENY", "REFUSE")) for l in launcher.lines))
                launcher.sock.close()
                player = Fake(port, password="geheim")
                check("... en een speler komt daarna gewoon binnen", player.expect("WELCOME") == "WELCOME")
                player.sock.close()
            finally:
                relay.kill()
                relay.wait()
            with open(log, encoding="utf-8") as f:
                found = [l.split()[1:] for l in f if "MODVERSION" in l]
            check("een MODVERSION per verbinding in het logboek", found == [["MODVERSION", "v1.0.0-rc.5-nl.7.8"]], str(found))
            os.remove(log)


def nickname_tests(check):
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        giver, receiver = Fake(port, password=""), Fake(port, password="")
        peers.extend((giver, receiver))
        giver.expect("WELCOME")
        receiver.expect("WELCOME")
        token = "Éclat d’eau".encode("utf-8").hex()
        giver.send(f"NICK {token.upper()}")
        expected = f"NICK {giver.pid} {token}"
        check("pseudonyme UTF-8 transmis avec le protocole v7", receiver.expect("NICK ") == expected)

        receiver.close()
        giver.expect("BYE ")
        receiver = Fake(port, password="")
        peers.append(receiver)
        receiver.expect("WELCOME")
        check("pseudonyme transmis après l'arrivée tardive", receiver.expect("NICK ") == expected)

        next_token = "Nayru".encode().hex()
        giver.send(f"NICK ff\nNICK 410a42\nNICK {'61' * 25}\nNICK {next_token}")
        check("pseudonymes UTF-8 invalides, contrôles et noms trop longs rejetés",
              receiver.expect("NICK ") == f"NICK {giver.pid} {next_token}")

        giver.close()
        receiver.expect("BYE ")
        replacement = Fake(port, password="")
        peers.append(replacement)
        replacement.expect("WELCOME")
        receiver.pump(0.3)
        check("pseudonyme effacé quand son identifiant de session est réutilisé",
              replacement.pid == giver.pid and not receiver.take("NICK "))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def encounter_tests(check):
    """Rencontres communes : ouverture à deux présents, dégâts par tentative, fermeture au départ, rien pour un absent."""
    port = free_port()
    relay = start_relay(port, None)
    boss = "067c1183"
    try:
        g, h, x = Fake(port), Fake(port), Fake(port)
        for c in (g, h):
            c.send(MTX)
        x.send(f"{MTX_MATRIX} 0 Dungeon/Remains")  # même ennemi annoncé, mais dans une autre carte
        time.sleep(0.2)
        g.send(f"ENC {boss} 8000 8000")
        x.send(f"ENC {boss} 8000 8000")
        g.pump(0.4)
        check("rencontre : un seul joueur présent dans la carte, rien n'est ouvert", not g.take("ENCON"), str(g.lines))
        h.send(f"ENC {boss} 7500 8000")
        on_g, on_h = g.expect("ENCON"), h.expect("ENCON")
        attempt = on_g.split()[3]
        check("rencontre : deux présents -> même tentative, vie de départ commune (minimum)",
              on_g == on_h and on_g.split()[4] == "7500" and on_g.endswith("MainField"), f"{on_g} / {on_h}")
        x.pump(0.3)
        check("rencontre : le joueur d'une autre carte n'y entre pas", not x.take("ENCON"), str(x.lines))
        g.send(f"ENCD {boss} {attempt} 300")
        h.send(f"ENCD {boss} {attempt} 200")
        d_h, d_g = h.expect("ENCD"), g.expect("ENCD")
        check("rencontre : coups simultanés, chacun reçoit les dégâts de l'autre",
              d_h.split()[2:5] == [boss, attempt, "300"] and d_g.split()[2:5] == [boss, attempt, "200"], f"{d_h} / {d_g}")
        g.send(f"ENCD {boss} {int(attempt) - 1} 999")
        h.pump(0.3)
        check("rencontre : dégâts d'une autre tentative refusés", not h.take("ENCD"), str(h.lines))
        x.pump(0.2)
        check("rencontre : aucun dégât transmis au joueur absent", not x.take("ENCD"), str(x.lines))
        # h meurt ou part : il n'annonce plus sa présence ; g reste et continue d'annoncer.
        h.close()
        off = g.expect("ENCOFF", seconds=5.0)
        check("rencontre : départ du partenaire -> fermeture chez celui qui reste", off.split()[2:4] == [boss, attempt], off)
        h2 = Fake(port)
        h2.send(MTX)
        time.sleep(0.2)
        g.send(f"ENC {boss} 7000 8000")
        h2.send(f"ENC {boss} 8000 8000")
        again = g.expect("ENCON")
        check("rencontre : retour du partenaire -> nouvelle tentative, sans reprise de l'ancienne",
              int(again.split()[3]) > int(attempt) and again.split()[4] == "7000", again)
        again_h = h2.expect("ENCON")
        check("rencontre : le joueur reconnecté reçoit la même tentative", again == again_h, again_h)
        new_attempt = again.split()[3]
        g.send(f"ENCD {boss} {attempt} 350\nENCD {boss} {new_attempt} 125")
        first = h2.expect("ENCD")
        check("rencontre : seuls les dégâts de la nouvelle tentative atteignent le joueur reconnecté",
              first.split()[2:5] == [boss, new_attempt, "125"], first)
        for c in (g, h2, x):
            c.close()
    finally:
        relay.kill()
        relay.wait()


def beast_kill_tests(check):
    """KILL : de laatste klap op een baas in een Goddelijk Beest telt voor allebei (plugin encounters.cpp)."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    fire, scene = "2835855b", "MainFieldDungeon/RemainsFire"
    inside = f"{MTX_MATRIX} 0 {scene}"
    try:
        a, b, old = Fake(port), Fake(port), Fake(port)
        peers.extend((a, b, old))
        for c in (a, b):
            c.send(f"{inside}\nCAP KILL 1")
            c.expect("CAP KILL 1")
        old.send(inside)
        b.expect(f"MTX {a.pid} ")
        b.expect(f"MTX {old.pid} ")
        a.send(f"KILL {fire} MainField\nKILL 067c1183 {scene}\nKILL {fire} {scene}")
        got = b.expect("KILL ")
        check("Beestbaas verslagen : meteen naar de ander in dat Beest", got == f"KILL {a.pid} {fire} {scene}", got)
        b.send(f"ENC {fire} 300 8000")
        got = b.expect("KILL ")
        check("... en opnieuw zolang de baas daar nog leeft", got == f"KILL {a.pid} {fire} {scene}", got)
        old.send(f"ENC {fire} 300 8000")
        old.pump(0.4)
        check("... een oudere mod krijgt het niet", not old.take("KILL"), str(old.lines))
        # Wie er later in komt, of net weer geladen heeft, hoort het zodra de baas bij hem leeft.
        b.send(f"{MTX_MATRIX} 0 MainField\nENC {fire} 300 8000")
        b.pump(0.4)
        check("... buiten het Beest niets", not b.take("KILL"), str(b.lines))
        b.send(f"{inside}\nENC {fire} 8000 8000")
        check("... en weer wel zodra hij er staat", bool(b.expect("KILL ")))
        # B's eigen kopie sterft daarna : dat verandert niets aan wie de eerste was.
        b.send(f"KILL {fire} {scene}")
        a.pump(0.3)
        check("de dood bij de ander komt niet terug", not a.take("KILL"), str(a.lines))
        a.send(f"ENC {fire} 8000 8000")
        time.sleep(0.3)
        b.send(f"ENC {fire} 8000 8000")
        b.expect("ENCON")
        b.pump(0.3)
        a.pump(0.1)
        check("wie hem versloeg en een oudere save laadt, begint voor allebei opnieuw", not b.take("KILL") and not a.take("KILL"),
              f"{a.lines} / {b.lines}")
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def boss_fight_tests(check):
    """ENS / ENSD : samen tegen een grote baas, twee tot vier spelers (plugin solo_rules.hpp)."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    lynel = "c8f83eea"
    try:
        a, b, c, d = (Fake(port) for _ in range(4))
        peers.extend((a, b, c, d))
        for p in (a, b, c):
            p.send(f"{MTX}\nCAP SOLO 1\nSTATE")
            p.expect("CAP SOLO 1")
            p.expect("STATEEND")
        d.send(f"{MTX}\nSTATE")  # oudere mod : kent dit niet
        d.expect("STATEEND")

        def on(p):
            return p.expect(f"ENCON 0 {lynel} ").split()[3:5]

        def damage(p):
            return [int(line.split()[4]) for line in p.take("ENCD")]

        a.send(f"ENS {lynel} 4000 5000")
        a.pump(0.3)
        check("grote baas : alleen vechten deelt niets", not a.take("ENC"), str(a.lines))
        b.send(f"ENS {lynel} 5000 5000")
        (first, life), (other, life_b) = on(a), on(b)
        check("grote baas : samen, met het laagste leven", first == other and life == life_b == "4000", f"{life} {life_b}")
        a.send(f"ENSD {lynel} {first} 300")
        b.send(f"ENSD {lynel} {first} 200")
        a.pump(0.3)
        b.pump(0.3)
        got = damage(a), damage(b)
        check("... schade gaat een keer naar de ander en niet terug", got == ([200], [300]), str(got))

        c.send(f"ENS {lynel} 5000 5000")
        second, life = on(c)
        check("... een derde krijgt het leven van dat moment", life == "3500" and on(a) == on(b) == [second, "3500"], life)
        check("... zonder dat het gevecht eerst ophoudt", not a.take("ENCOFF") and not b.take("ENCOFF"))
        a.send(f"ENSD {lynel} {first} 100")
        b.pump(0.3)
        c.pump(0.3)
        got = damage(b), damage(c)
        check("... een klap die nog onderweg was telt bij allebei", got == ([100], [100]), str(got))
        c.send(f"ENSD {lynel} {first} 100")
        a.pump(0.3)
        check("... maar niet van wie toen nog niet meedeed", not damage(a))
        a.send(f"ENS {lynel} 4900 5000")  # een oude melding die later aankomt

        b.send(f"ENS {lynel} 0 0")
        b.expect(f"ENCOFF 0 {lynel} ")
        third, life = on(a)
        check("... een speler loopt weg : de rest gaat door, nooit omhoog", on(c) == [third, "3400"] and life == "3400", life)
        check("... wie wegliep hoort niets meer", not b.take("ENCD"))

        c.send(f"ENS {lynel} 3400 4999")  # andere rang bij hem
        a.expect(f"ENCOFF 0 {lynel} ")
        c.expect(f"ENCOFF 0 {lynel} ")
        c.send(f"ENS {lynel} 3400 5000")
        fourth, _ = on(a)
        check("... een ander maximum deelt niet, hetzelfde weer wel", on(c)[0] == fourth)
        b.send(f"ENS {lynel} 3400 5000")
        fifth, _ = on(b)
        a.send(f"ENSD {lynel} {fourth} 5000")
        got = [p.expect("ENCD").split()[4] for p in (b, c)]
        check("... de laatste klap telt voor iedereen die meevecht", got == ["5000", "5000"], str(got))
        b.expect(f"ENCOFF 0 {lynel} ")
        c.expect(f"ENCOFF 0 {lynel} ")
        d.pump(0.3)
        check("... een oudere mod krijgt er niets van", not d.take("ENC"), str(d.lines))

        # Verbinding weg midden in het gevecht, en andere kaart.
        a.lines, c.lines = [], []
        a.send(f"ENS {lynel} 900 5000")
        c.send(f"ENS {lynel} 800 5000")
        on(a), on(c)
        c.close()
        check("... valt de ander weg, dan is hij weer van ons alleen", bool(a.expect(f"ENCOFF 0 {lynel} ")))
        b.lines = []
        b.send(f"ENS {lynel} 700 5000")
        on(a), on(b)
        b.send(f"{MTX_MATRIX} 0 Dungeon001")
        check("... net als bij een andere kaart", bool(a.expect(f"ENCOFF 0 {lynel} ")))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def encounter_progress_tests(check):
    """Un retour hors phase reste individuel et la nouvelle tentative ne rejoue rien."""
    port = free_port()
    relay = start_relay(port, None)
    a = b = None
    ganon, beast = "067c1183", "9b3e2eff"
    try:
        a, b = Fake(port), Fake(port)
        for c in (a, b):
            c.send(f"{MTX}\nSTATE")
            c.expect("STATEEND")
        a.send(f"ENC {ganon} 116 8000\nENC {beast} 6 8")
        b.send(f"ENC {ganon} 4000 8000\nENC {beast} 6 8")
        old_g = a.expect(f"ENCON 0 {ganon} ").split()[3]
        old_b = a.expect(f"ENCON 0 {beast} ").split()[3]
        b.expect(f"ENCON 0 {ganon} ")
        b.expect(f"ENCON 0 {beast} ")
        departed = b.pid
        b.close()
        check("reconnexion boss : départ clôt les deux tentatives",
              a.expect(f"ENCOFF 0 {ganon} ").split()[3] == old_g and a.expect(f"ENCOFF 0 {beast} ").split()[3] == old_b)

        a.expect(f"BYE {departed}")
        b = Fake(port)
        b.send(f"{MTX}\nSTATE")
        b.expect("STATEEND")
        a.send(f"ENC {ganon} 116 8000\nENC {beast} 6 8")
        b.send(f"ENC {ganon} 8000 8000\nENC {beast} 8 8\nHP 8 16")
        a.expect(f"HP {b.pid} ")
        a.send(f"ENCD {ganon} {old_g} 115\nENCD {beast} {old_b} 5\nHP 8 16")
        b.expect(f"HP {a.pid} ")
        check("reconnexion boss : 8000 contre 116 et 8 contre 6 restent individuels",
              not any(c.take("ENCON ") or c.take("ENCD ") for c in (a, b)))

        b.send(f"ENC {ganon} 4000 8000\nENC {beast} 6 8")
        new_g = a.expect(f"ENCON 0 {ganon} ").split()[3]
        new_b = a.expect(f"ENCON 0 {beast} ").split()[3]
        b.expect(f"ENCON 0 {ganon} ")
        b.expect(f"ENCON 0 {beast} ")
        check("reconnexion boss : la progression locale ouvre de nouvelles tentatives",
              int(new_g) > int(old_g) and int(new_b) > int(old_b))

        a.send(f"ENC {beast} 5 8\nENCD {beast} {old_b} 5\nENCD {beast} {new_b} 1")
        damage = b.expect("ENCD ")
        check("reconnexion boss : le décalage d'une annonce garde le nouveau coup et écarte l'ancien",
              damage.split()[2:5] == [beast, new_b, "1"] and not b.take("ENCOFF "))
    finally:
        if a is not None:
            a.close()
        if b is not None:
            b.close()
        relay.kill()
        relay.wait()


def beast_eye_tests(check):
    port = free_port()
    relay = start_relay(port, None)
    a = b = None
    h = "9b3e2eff"
    try:
        a, b = Fake(port), Fake(port)
        a.send(f"CAP BEAST 1\n{MTX}\nSTATE")
        check("yeux : le relais confirme l'extension facultative du protocole v7",
              a.expect("CAP BEAST ") == "CAP BEAST 1")
        a.expect("STATEEND")
        b.send(f"{MTX}\nSTATE")
        b.expect("STATEEND")
        a.send(f"ENB {h} 8 8 23fff MainField")
        b.send(f"ENC {h} 8 8 MainField\nHP 8 16")
        a.expect(f"HP {b.pid} ")
        check("yeux : un module historique ne rejoint pas la tentative indexee", not a.take("ENCON "))
        check("yeux : le mode incompatible est annonce au client compatible",
              a.expect("BEASTMIX") == "BEASTMIX" and not b.take("BEASTMIX"))

        b.send(f"ENB {h} 8 8 23fff MainField")
        attempt = a.expect("ENCON ").split()[3]
        b.expect("ENCON ")
        a.send(f"ENCD {h} {attempt} 5\nENEYE {h} {attempt} 17 MainField\nENEYE {h} {attempt} 0 MainField")
        hit = b.expect("ENEYE ")
        check("yeux : un index valide est transmis, les degats bruts et l'oeil final sont ignores",
              hit.split()[2:5] == [h, attempt, "0"] and not b.take("ENCD "))

        b.send(f"ENEYE {h} {attempt} 0 MainField\nENEYE {h} {attempt} 3 MainField\nHP 8 16")
        second = a.expect("ENEYE ")
        a.expect(f"HP {b.pid} ")
        check("yeux : deux coups sur le meme oeil comptent une fois et un autre oeil est conserve",
              second.split()[2:5] == [h, attempt, "3"] and not a.take("ENEYE "))

        departed = b.pid
        b.close()
        a.expect("ENCOFF ")
        a.expect(f"BYE {departed}")
        b = Fake(port)
        b.send(f"{MTX}\nSTATE")
        b.expect("STATEEND")
        a.send(f"ENB {h} 6 8 23ff6 MainField")
        b.send(f"ENB {h} 6 8 23ff5 MainField\nHP 8 16")
        a.expect(f"HP {b.pid} ")
        check("yeux : la meme vie avec des yeux differents laisse deux combats individuels", not a.take("ENCON "))
        b.send(f"ENB {h} 6 8 23ff6 MainField")
        new = a.expect("ENCON ").split()[3]
        b.expect("ENCON ")
        b.send(f"ENEYE {h} {attempt} 5 MainField\nENEYE {h} {new} 3 MainField\nENEYE {h} {new} 4 MainField")
        hit = a.expect("ENEYE ")
        check("yeux : nouvelle tentative, ni ancien impact ni oeil deja retire ne sont rejoues",
              int(new) > int(attempt) and hit.split()[2:5] == [h, new, "4"])
    finally:
        if a is not None:
            a.close()
        if b is not None:
            b.close()
        relay.kill()
        relay.wait()


def beast_eye_delay_tests(check):
    port = free_port()
    relay = start_relay(port, None, "--lag", "250")
    a = b = None
    h = "9b3e2eff"
    presence = f"ENB {h} 8 8 23fff MainField"
    try:
        a, b = Fake(port), Fake(port)
        for peer in (a, b):
            peer.send(f"CAP BEAST 1\n{MTX}\n{presence}")
        first = b.expect("ENCON ").split()[3]
        a.expect("ENCON ")

        # Le coup et le départ entrent dans le même lot TCP. Aucun changement de carte.
        a.send(f"ENEYE {h} {first} 0 MainField\nENC {h} 0 0 MainField\n{presence}")
        off = b.expect("ENCOFF ")
        second = b.expect("ENCON ").split()[3]
        check("yeux : un impact en file expire si sa tentative se ferme sur la meme carte",
              off.split()[3] == first and int(second) > int(first) and not b.take("ENEYE "))

        a.send(f"ENEYE {h} {second} 4 MainField")
        check("yeux : le premier impact de la nouvelle tentative reste livrable avec latence",
              b.expect("ENEYE ").split()[2:5] == [h, second, "4"])
    finally:
        if a is not None:
            a.close()
        if b is not None:
            b.close()
        relay.kill()
        relay.wait()


def dialogue_line_tests(check):
    port = free_port()
    relay = start_relay(port, None, "--lag", "140")
    players = []
    bank = "RitoUmayadoMini_HotRecipe"
    try:
        a, b, away = [Fake(port) for _ in range(3)]
        players.extend((a, b, away))
        a.send(f"{MTX}\nSTATE")
        b.send(f"{MTX}\nSTATE")
        away.send(f"{MTX_MATRIX} 0 CDungeon/Dungeon061\nSTATE")
        for player in players:
            player.expect("STATEEND")

        a.send(f"TLINE 17 1 {bank} Near00 MainField\nTLINE 17 1 {bank} talk03 MainField")
        check("réplique : premier identifiant livré au partenaire, sans bulle Near",
              b.expect("TLINE ") == f"TLINE {a.pid} 17 1 {bank} talk03 MainField")
        away.send("STATE")
        away.expect("STATEEND")
        check("réplique : aucune livraison dans une autre scène ni inclusion dans STATE", not away.take("TLINE "))

        a.send(f"TLINE 17 2 {bank} talk00 MainField\nTLINE 17 1 {bank} talk03 MainField\nTLINE 17 3 - - MainField")
        page = b.expect("TLINE ")
        end = b.expect("TLINE ")
        check("réplique : page suivante, réplique périmée écartée, fermeture explicite",
              page == f"TLINE {a.pid} 17 2 {bank} talk00 MainField" and end == f"TLINE {a.pid} 17 3 - - MainField")

        a.send(f"TLINE 18 1 {bank} talk03 MainField\n{MTX_MATRIX} 0 CDungeon/Dungeon061")
        b.send("STATE")
        b.expect("STATEEND")
        check("réplique : la sortie de carte annule une ligne en attente", not b.take("TLINE "))
    finally:
        for player in players:
            player.close()
        relay.kill()
        relay.wait()



def stasis_arrow_tests(check):
    """RSUM : de opgetelde stoot op een voorwerp in Stasis, alleen van wie het stilzette (plugin rune_share.hpp)."""
    port = free_port()
    relay = start_relay(port, None)
    peers = []
    try:
        a, b = Fake(port), Fake(port)
        peers.extend((a, b))
        a.send(MTX)
        b.send(MTX)
        a.expect(f"MTX {b.pid} ")
        b.expect(f"MTX {a.pid} ")
        held = MTX_MATRIX[4:]

        def sums(line):
            a.send(line)
            a.send("SAVED 14")
            b.expect("SAVED")
            return b.take("RSUM")

        total = "RSUM 0badf00d 800.0 200.0 0.0 10.0 20.0 30.0 2 MainField"
        a.send(f"RUNE 2 0badf00d 20 {held} MainField")
        b.expect("RUNE")
        check("richtingspijl : een oudere mod krijgt RSUM niet", not sums(total), str(b.lines))
        b.send("CAP RSUM 1")
        b.expect("CAP RSUM 1")
        a.send(total)
        got = b.expect("RSUM")
        check("richtingspijl doorgegeven", got == f"RSUM {a.pid} " + total[5:], got)
        for bad in (total.replace("800.0", "nan"), total.replace("800.0", "2000000"), total.replace("0badf00d", "0badf00e"),
                    total.replace("30.0", "20001"), total.replace(" 2 M", " 256 M"), total.replace(" 2 M", " -1 M"), total.replace(" 2 M", " M")):
            a.send(bad)
        check("ongeldige richtingspijl of een ander voorwerp niet doorgegeven", not sums("RSUM"), str(b.lines))
        a.send(f"RUNE 0 0badf00d 21 {held} MainField")
        b.expect("RUNE")
        check("geen richtingspijl meer na het einde van Stasis", not sums(total), str(b.lines))
    finally:
        for peer in peers:
            peer.sock.close()
        relay.kill()
        relay.wait()


def missing_anim_tests(check):
    """ANIM : animatie die de pop niet kan tonen, alleen voor modules met CAP ANIM 1."""
    port = free_port()
    relay = start_relay(port, None)
    players = []
    try:
        a, b, legacy = [Fake(port) for _ in range(3)]
        players.extend((a, b, legacy))
        a.send("ANIM TeVroeg")
        for player in (a, b):
            player.send("CAP ANIM 1")
            player.expect("CAP ANIM 1")
        a.send("ANIM Stair\nANIM Stair\nANIM Demo007-1\nANIM\nANIM twee namen\nANIM " + "x" * 48 + "\nANIM ClimbNG")
        got = [b.expect("ANIM "), b.expect("ANIM ")]
        check("animatie zonder pop : een keer per naam naar de ander, met zijn nummer ; ongeldige namen vallen weg",
              got == [f"ANIM {a.pid} Stair", f"ANIM {a.pid} ClimbNG"], repr(got))
        for player in (b, legacy):
            player.send("STATE")
            player.expect("STATEEND")
        check("... niets dubbel, en niets naar een oudere module", not b.take("ANIM ") and not legacy.take("ANIM "))
        a.send("\n".join(f"ANIM N{i}" for i in range(500)) + "\nSTATE")
        a.expect("STATEEND")
        b.send("STATE")
        b.expect("STATEEND")
        check("... hoogstens 400 namen per speler", len(b.take("ANIM ")) == 398)
    finally:
        for player in players:
            player.close()
        relay.kill()
        relay.wait()


def dialogue_read_tests(check):
    port = free_port()
    relay = start_relay(port, None, "--lag", "140")
    players = []
    scene = "MainField"
    bank = "RitoUmayadoMini_HotRecipe"
    try:
        a, b, legacy = [Fake(port) for _ in range(3)]
        players.extend((a, b, legacy))
        for player in players:
            player.send(f"{MTX}\nSTATE")
            player.expect("STATEEND")
        for player in (a, b):
            player.send("CAP TREAD 1")
            player.expect("CAP TREAD 1")

        line = f"TLINE {a.pid} 17 1 {bank} talk00 {scene}"
        a.send(f"TLINE 17 1 {bank} talk00 {scene}\nTREAD 17 1 300 {scene}")
        check("lecture : progression rattachee a la replique et a son initiateur",
              b.expect("TLINE ") == line and b.expect("TREAD ") == f"TREAD {a.pid} 17 1 300 {scene}")
        legacy.send("STATE")
        legacy.expect("STATEEND")
        check("lecture : le client historique conserve uniquement la replique",
              legacy.take("TLINE ") == [line] and not legacy.take("TREAD "))

        a.send(f"TREAD 17 1 100 {scene}\nTREAD 17 1 1001 {scene}\nTREAD 17 2 700 {scene}\nTREAD 17 1 999 {scene}")
        check("lecture : rejette les reculs, les valeurs hors limites et les autres pages",
              b.expect("TREAD ") == f"TREAD {a.pid} 17 1 999 {scene}")

        a.send(f"TLINE 17 2 - - {scene}\nTREAD 17 2 500 {scene}\nTREAD 17 1 1000 {scene}")
        check("lecture : la fermeture arrete la progression",
              b.expect("TLINE ") == f"TLINE {a.pid} 17 2 - - {scene}" and not b.take("TREAD "))

        a.send(f"TLINE 18 1 {bank} talk03 {scene}\nTREAD 18 1 100 {scene}\n{MTX_MATRIX} 0 CDungeon/Dungeon061")
        b.send("STATE")
        b.expect("STATEEND")
        check("lecture : sortie de carte, progression en file ecartee", not b.take("TREAD "))
    finally:
        for player in players:
            player.close()
        relay.kill()
        relay.wait()



def dialogue_resume_tests(check):
    port = free_port()
    relay = start_relay(port, None, "--lag", "140")
    players = []
    scene = "MainField"
    bank = "RitoUmayadoMini_HotRecipe"

    def join(player):
        player.send(f"{MTX}\nCAP TREAD 1\nSTATE")
        player.expect("CAP TREAD 1")
        player.expect("STATEEND")

    try:
        a, b = [Fake(port) for _ in range(2)]
        players.extend((a, b))
        join(a)
        join(b)
        page_a = f"TLINE 17 2 {bank} talk00 {scene}"
        read_a = f"TREAD 17 2 650 {scene}"
        a.send(f"{page_a}\n{read_a}")
        b.send(f"TLINE 17 2 {bank} talk05 {scene}\nTREAD 17 2 150 {scene}")
        check("lecture : deux conversations simultanees gardent leur propre initiateur",
              a.expect("TLINE ") == f"TLINE {b.pid} 17 2 {bank} talk05 {scene}"
              and b.expect("TLINE ") == f"TLINE {a.pid} 17 2 {bank} talk00 {scene}"
              and a.expect("TREAD ") == f"TREAD {b.pid} 17 2 150 {scene}"
              and b.expect("TREAD ") == f"TREAD {a.pid} 17 2 650 {scene}")

        next_heartbeat = time.monotonic() + .46
        b.close()
        a.expect(f"BYE {b.pid}")
        returning = Fake(port)
        players.append(returning)
        join(returning)
        check("lecture : STATE ne rejoue aucune replique apres la reconnexion",
              not returning.take("TLINE ") and not returning.take("TREAD "))
        time.sleep(max(0, next_heartbeat - time.monotonic()))
        a.send(f"{page_a}\n{read_a}")
        check("lecture : la replique active et son curseur reviennent au rafraichissement",
              returning.expect("TLINE ") == f"TLINE {a.pid} 17 2 {bank} talk00 {scene}"
              and returning.expect("TREAD ") == f"TREAD {a.pid} 17 2 650 {scene}")
    finally:
        for player in players:
            player.close()
        relay.kill()
        relay.wait()


def encounter_visit_tests(check):
    """Les dégâts en file et les tentatives suivent la visite de chaque participant."""
    port = free_port()
    relay = start_relay(port, None, "--lag", "220", "--jitter", "20")
    peers = []
    boss = "88983cc1"
    away = f"{MTX_MATRIX} 0 CDungeon/Dungeon061"
    try:
        j1, j2, j3 = [Fake(port) for _ in range(3)]
        peers.extend((j1, j2, j3))
        j1.send(f"{MTX}\nENC {boss} 2000 2000 MainField")
        j2.send(f"{MTX}\nENC {boss} 2000 2000 CDungeon/Dungeon061")
        j2.send("HP 15 16")
        j1.expect(f"HP {j2.pid} 15 16")
        check("rencontre : une présence portant une autre carte est ignorée", not j1.take("ENCON"))
        j2.send(f"ENC {boss} 2000 2000 MainField")
        first = j1.expect("ENCON").split()[3]
        j2.expect("ENCON")

        j1.send(f"ENCD {boss} {first} 30 MainField")
        time.sleep(0.06)  # la file est alimentée, sa première écriture est encore différée
        j2.send(f"{away}\n{MTX}\nENC {boss} 2000 2000 MainField")
        off = j1.expect("ENCOFF")
        second = j1.expect("ENCON").split()[3]
        j2.expect("ENCON")
        check("rencontre : aller-retour du destinataire, dégâts en file écartés",
              not j2.take("ENCD") and off.split()[3] == first and int(second) > int(first))

        j1.send(f"ENCD {boss} {second} 40 MainField\n{away}\n{MTX}\nENC {boss} 2000 2000 MainField")
        j2.expect("ENCOFF")
        third = j2.expect("ENCON").split()[3]
        j1.expect("ENCON")
        check("rencontre : aller-retour de la source, dégâts en file écartés",
              not j2.take("ENCD") and int(third) > int(second))

        j3.send(f"{MTX}\nENC {boss} 2000 2000 MainField")
        j1.expect("ENCOFF")
        fourth = j1.expect("ENCON").split()[3]
        j2.expect("ENCOFF")
        j2.expect("ENCON")
        check("rencontre : arrivée d'un troisième joueur, tentative commune neuve",
              j3.expect("ENCON").split()[3] == fourth and int(fourth) > int(third))

        j1.send(f"ENCD {boss} {third} 90 MainField\nENCD {boss} {fourth} 7 MainField")
        for other in (j2, j3):
            check(f"rencontre : J{other.pid} ne reçoit que le dégât de la tentative active",
                  other.expect("ENCD").split()[3:5] == [fourth, "7"])

        j1.send(f"ENC {boss} 0 0 MainField")
        stopped = j2.expect("ENCOFF")
        fifth = j2.expect("ENCON").split()[3]
        check("rencontre : retrait explicite, les joueurs restants changent de tentative",
              stopped.split()[3] == fourth and int(fifth) > int(fourth))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def ledger_tests(tmp, check, giver_first):
    """Journal des transferts (--ledger) : négociation, dépôt, attribution unique, redémarrage, réconciliation."""
    pa, pb, pc = "a" * 32, "b" * 32, "c" * 32
    tid, tid2 = "1" * 32, "2" * 32
    path = os.path.join(tmp, f"ledger{int(giver_first)}.sqlite3")
    port = free_port()
    relay = start_relay(port, None, "--ledger", path)
    try:
        g, h = Fake(port), Fake(port)
        g.send(f"PROF {pa}")
        cap = g.expect("CAP")
        session = cap.split()[3]
        check("journal : PROF -> CAP TXN 1 <partie>", cap.split()[:3] == ["CAP", "TXN", "1"] and len(session) == 32, cap)
        h.send(f"PROF {pb}")
        h.expect("CAP")
        peer_g = g.expect("TXPEER")
        peer_h = h.expect("TXPEER")
        check("journal : chacun apprend la capacité de l'autre",
              peer_g == f"TXPEER {h.pid} 1" and peer_h == f"TXPEER {g.pid} 1", f"{peer_g} / {peer_h}")
        g.send(f"TXO {tid} Weapon_Sword_001 1 2200 0 0")
        check("journal : intention acceptée", g.expect("TXA") == f"TXA {tid} INTENT")
        h.send(f"TXC {tid}")
        check("journal : rien n'est réclamable avant le débit sauvegardé", h.expect("TXF") == f"TXF {tid} pas_en_depot")
        h.pump(0.3)
        check("journal : l'intention seule n'est pas annoncée au partenaire", not h.take("TXV"), str(h.lines))
        g.send(f"TXD {tid} 10")
        check("journal : débit -> dépôt", g.expect("TXA") == f"TXA {tid} ESCROW")
        offer = h.expect("TXV")
        check("journal : le partenaire voit l'objet en dépôt",
              offer == f"TXV {tid} {g.pid} Weapon_Sword_001 1 2200 0 0 {pa}", offer)
        # Les deux réclament presque en même temps : une seule attribution. Wie wint hangt anders van het toeval af, en de
        # rest van deze reeks verschilt per winnaar : beide volgordes komen aan de beurt.
        first, second = (g, h) if giver_first else (h, g)
        first.send(f"TXC {tid}")
        time.sleep(0.15)
        second.send(f"TXC {tid}")
        g.pump(0.4)
        h.pump(0.1)
        replies = g.take("TXA") + g.take("TXF") + h.take("TXA") + h.take("TXF")
        accepted = [r for r in replies if r.startswith("TXA")]
        check("journal : deux réclamations simultanées, une seule acceptée",
              len(accepted) == 1 and any(r.endswith("deja_attribue") for r in replies), str(replies))
        h_won = any(r == f"TXA {tid} ASSIGNED" for r in accepted) and f"TXT {tid} {h.pid}" in g.lines
        check("journal : wie het eerst vraagt, krijgt het", h_won != giver_first, str(replies))
        winner, loser = (h, g) if h_won else (g, h)
        g.take("TXT")
        h.take("TXT")
        loser.send(f"TXK {tid} 3")
        check("journal : le perdant ne peut pas confirmer de crédit", loser.expect("TXF").endswith("pas_le_receveur"))
        h.send(f"TXO {tid2} Weapon_Bow_001 1 50 0 0")
        h.expect("TXA")
        h.send(f"TXD {tid2} 4")
        h.expect("TXA")
        g.expect("TXV")
        # Chemin du jeu : débit confirmé par la réconciliation d'un point engagé (TXL/TXM/TXE), pas par TXD.
        tid3 = "3" * 32
        y = Fake(port)
        y.send(f"PROF {'d' * 32}")
        y.expect("CAP")
        y.send(f"TXO {tid3} Item_Fruit_A 1 0 0 0")
        y.expect("TXA")
        y.send("TXL 11")
        y.send(f"TXM D {tid3}")
        y.send("TXE")
        check("journal : point engagé avec le débit -> dépôt annoncé au partenaire",
              y.expect("TXR") == f"TXR {tid3} debit_confirme" and tid3 in [l.split()[1] for l in h.take("TXV") + [h.expect("TXV")]])
        y.send(f"TXC {tid3}")  # repris par son donneur : il sort du dépôt pour la suite de l'essai
        y.expect(f"TXA {tid3}")
        y.close()
        refused = "e" * 32
        g.send(f"TXO {refused} Item_Fruit_A 1 0 0 0\nTXD {refused} 12")
        g.expect(f"TXA {refused} INTENT")
        g.expect(f"TXA {refused} ESCROW")
        expected = f"TXV {refused} {g.pid} Item_Fruit_A 1 0 0 0 {pa}"
        check("journal : le donneur et le receveur voient le dépôt",
              g.expect(f"TXV {refused} ") == expected and h.expect(f"TXV {refused} ") == expected)
        h.send(f"TXN {refused}")
        check("journal : le refus est signalé au donneur", g.expect(f"TXN {refused}") == f"TXN {refused} {h.pid}")
        g.send(f"TXC {refused}")
        check("journal : le donneur peut reprendre le dépôt refusé", g.expect(f"TXA {refused} ").endswith("ASSIGNED"))
        h.send(f"TXC {refused}")
        check("journal : une reprise ne crée pas de deuxième attribution", h.expect(f"TXF {refused}").endswith("deja_attribue"))
        g.send(f"TXK {refused} 13")
        check("journal : une reprise attend le crédit sauvegardé", g.expect(f"TXA {refused}").endswith("DELIVERED"))
        g.close()
        h.close()
    finally:
        relay.kill()
        relay.wait()

    # Arrêt brutal puis redémarrage : la partie, l'attribution et le dépôt restent.
    relay = start_relay(port, None, "--ledger", path)
    try:
        w = Fake(port)
        w.send(f"PROF {pb if h_won else pa}")
        cap = w.expect("CAP")
        check("journal : identité de la partie conservée après un arrêt brutal", cap.split()[3] == session, cap)
        # Rattrapage à PROF : dépôt réclamable, attribution en cours à ce profil, transferts ouverts.
        w.pump(0.4)
        catch_offers = sorted(l.split()[1] for l in w.take("TXV"))
        catch_pending = w.take("TXP")
        role = "R" if h_won else "G"
        check("journal : PROF renvoie dépôts et attribution en cours (reprise sans rapport périmé)",
              catch_offers == sorted([tid, tid2]) and f"TXP {tid} ASSIGNED {role}" in catch_pending, f"{catch_offers} {catch_pending}")
        # Le gagnant s'est déconnecté sans sauvegarder le crédit : son point n'a pas le marqueur.
        w.send("TXL 2")
        if not h_won:
            w.send(f"TXM D {tid}")  # reprise par le donneur : le point contient son débit
        w.send(f"TXM D {tid2}")  # débit de tid2 présent si w en est le donneur, sinon marqueur sans effet
        w.send("TXE")
        rec = w.expect("TXR")
        end = w.expect("TXRE")
        # Is dit de gever, dan is zijn punt ook ouder dan zijn teruggenomen cadeau : dat voorwerp zit nog in die save (een
        # exemplaar), dus de overdracht vervalt en niemand kan het nog eens pakken.
        back = [f"TXR {refused} rendu_au_donneur"] if not h_won else []
        check("journal : crédit non sauvegardé -> objet remis en dépôt", rec == f"TXR {tid} remis_en_depot"
              and end == f"TXRE {1 + len(back)}" and [l for l in w.lines if l.startswith("TXR ")] == back, f"{rec} {end} {w.lines}")
        w.take("TXR")
        w.send(f"TXC {refused}")
        check("journal : een afgesloten cadeau is niet nog eens te pakken", w.expect(f"TXF {refused}").startswith("TXF"))
        w.pump(0.3)
        offers = sorted(l.split()[1] for l in w.take("TXV"))
        check("journal : la réconciliation liste les objets en dépôt", offers == sorted([tid, tid2]), str(offers))
        # Un nouveau profil reçoit un identifiant réseau libéré : il n'hérite d'aucun droit.
        x = Fake(port)
        x.send(f"PROF {pc}")
        x.expect("CAP")
        x.send(f"TXK {tid} 1")
        check("journal : identifiant réseau réutilisé, aucun droit sur le transfert", x.expect("TXF").endswith("pas_le_receveur"))
        x.send(f"TXC {tid}")
        check("journal : un objet remis en dépôt est de nouveau réclamable", x.expect("TXA") == f"TXA {tid} ASSIGNED")
        x.send(f"TXK {tid} 1")
        x.send(f"TXK {tid} 1")
        check("journal : confirmation de crédit idempotente",
              x.expect("TXA") == f"TXA {tid} DELIVERED" and x.expect("TXA") == f"TXA {tid} DELIVERED")
        # Solde : marqueur de crédit présent dans tous les points de x -> TXZ, puis renvoyé si un point le reporte.
        x.send(f"TXS C {tid}")
        check("journal : marqueur soldé (TXS -> TXZ)", x.expect("TXZ") == f"TXZ {tid} C")
        x.send("TXL 30")
        x.send(f"TXM C {tid}")
        x.send("TXE")
        x.expect("TXRE")
        check("journal : marqueur soldé revenu avec un point -> TXZ renvoyé", x.expect("TXZ") == f"TXZ {tid} C")
        x.send("TXO zz Weapon 1 1 0 0")
        check("journal : ligne mal formée refusée sans effet", x.expect("TXF").startswith("TXF zz"))
        x.send("TXU 4")
        x.expect("TXRE")
        x.send(f"TXO {'4' * 32} Weapon_Sword_001 1 10 0 0")
        check("journal : point de provenance inconnue, dons suspendus",
              x.expect("TXF") == f"TXF {'4' * 32} point_indetermine")
        sans = Fake(port)
        sans.send(f"TXC {tid2}")
        check("journal : sans profil, aucune opération", sans.expect("TXF") == f"TXF {tid2} sans_profil")
        donor = Fake(port) if h_won else w
        if h_won:
            donor.send(f"PROF {pa}")
            donor.expect("CAP")
        donor.send("TXL 1\nTXE")  # avant le débit d'un objet livré à x
        divergence = f"TXR {tid} divergence"
        check("journal : rechargement antérieur signalé au donneur et au receveur",
              donor.expect(divergence) == divergence and x.expect(divergence) == divergence)
        x.send(f"TXL 2\nTXM C {tid}\nTXE")
        check("journal : le point chargé retrouve la divergence ouverte", x.expect(divergence) == divergence)
        for c in {w, x, sans, donor}:
            c.close()
    finally:
        relay.kill()
        relay.wait()

    # Sans --ledger, PROF est ignoré : le plugin reste sur l'ancien chemin.
    port2 = free_port()
    relay = start_relay(port2, None)
    try:
        g = Fake(port2)
        g.send(f"PROF {pa}")
        g.pump(0.5)
        check("sans journal : aucune capacité annoncée", not g.take("CAP"), str(g.lines))
        g.close()
    finally:
        relay.kill()
        relay.wait()


def ledger_locked_tests(tmp, check):
    """Database door een ander programma vergrendeld : de relay loopt door en werkt daarna weer."""
    import sqlite3
    path = os.path.join(tmp, "locked.sqlite3")
    port = free_port()
    relay = start_relay(port, None, "--ledger", path)
    peers, other = [], None
    try:
        a, b = Fake(port), Fake(port)
        peers = [a, b]
        other = sqlite3.connect(path, isolation_level=None)
        other.execute("BEGIN IMMEDIATE")
        a.send(f"PROF {'a' * 32}")
        b.send("HP 9 16")
        ok = a.expect("HP", 4.0) == f"HP {b.pid} 9 16" and relay.poll() is None
        check("journaal vergrendeld : de relay loopt door", ok and a.expect("TXF") == "TXF - journal")
        other.execute("ROLLBACK")
        a.send(f"PROF {'a' * 32}")
        check("journaal weer vrij : PROF werkt", a.expect("CAP").startswith("CAP TXN 1 "))
    finally:
        if other is not None:
            other.close()
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def blood_moon_tests(check):
    """Bloedmaan bij A terwijl B in een schrijn zit : oude vlaggen en timer van B draaien niets terug."""
    port = free_port()
    relay = start_relay(port, None, limits={"MOON_WINDOW_S": 1.0})
    peers = []

    def join():
        peers.append(Fake(port))
        return peers[-1]

    def moon_flags(peer):
        """Alles wat tot nu toe is doorgegeven, plus wat de relay in STATE geeft."""
        peer.pump(0.3)
        live = [line for line in peer.take("FLAGR") if not line.startswith("FLAGR 0 ")]
        peer.send("STATE")
        peer.expect("STATEEND")
        return live, [line.split()[2] for line in peer.take("FLAGR 0 ")]

    try:
        a, b = join(), join()
        a.send("TIME 10.0 5 0 2500.0")
        b.expect("TIME")
        b.send("TIME 11.0 5 0 2510.0")
        a.expect("TIME")
        a.send("FLAGR bb000001 1")
        b.expect("FLAGR")
        b.send("FLAGR bb000002 1")
        a.expect("FLAGR")

        # Onmogelijke timer, weer of klimaat : hele regel genegeerd, ook niet bewaard.
        b.send("TIME 11.5 5 0 1e300\nTIME 11.5 5 0 100000\nTIME 11.5 5 " + "9" * 200 + " 2510.0\nTIME 11.5 5 0 2510.0 5000\nHP 9 16")
        a.expect("HP")
        got = a.take("TIME")
        check("TIME met onmogelijke timer, weer of klimaat genegeerd", not got, str(got))

        # Bloedmaan bij A ; B hersynchroniseert zijn oude vlaggen (zelf gemeld en van A gekregen).
        a.send("FLAGR bb000001 0\nFLAGR bb000002 0\nTIME 12.0 5 0 1.0")
        line = b.expect("TIME")
        check("bloedmaan : B krijgt de lage timer", line.split()[5] == "1.0", line)
        a.take("TIME")
        b.send("FLAGR bb000001 1\nFLAGR bb000002 1\nFLAGR bb000003 1")
        got = a.expect("FLAGR")
        rest = moon_flags(a)
        check("bloedmaan : oude vlaggen van B genegeerd, een nieuwe kill wel gedeeld",
              got == f"FLAGR {b.pid} bb000003 1" and rest == ([], ["bb000003"]), f"{got} {rest}")

        # Timer : de oude hoge stand van B komt niet terug bij A, ook niet via STATE of als B de klok leidt.
        a.take("TIME")
        b.send("TIME 13.0 5 0 2512.0")
        line = a.expect("TIME")
        check("bloedmaan : oude hoge timer van B niet gedeeld", line.split()[5] == "1.0", line)

        # Ook na opnieuw verbinden blijft het oud (de plugin stuurt dan alles opnieuw).
        time.sleep(1.2)
        b.close()
        a.expect("BYE")
        b = join()
        b.send("TIME 14.0 5 0 2513.0")
        line = a.expect("TIME")
        b.send("FLAGR bb000001 1")
        rest = moon_flags(a)
        check("bloedmaan : B verbindt opnieuw, oude timer en vlaggen blijven genegeerd",
              line.split()[5] == "1.0" and rest == ([], ["bb000003"]), f"{line} {rest}")

        # A verbindt opnieuw : zolang A nog geen timer stuurde, krijgt A ook niet die van B.
        a.close()
        b.expect("BYE")
        a = join()
        b.send("TIME 15.0 5 0 2514.0")
        line = a.expect("TIME")
        check("bloedmaan : A verbindt opnieuw en krijgt de oude timer niet", line.split()[5] == "-1.0", line)
        a.send("TIME 15.5 5 0 5.0")
        b.expect("TIME")

        # Bloedmaan bij B : daarna telt B weer helemaal mee.
        b.send("FLAGR bb000001 0\nFLAGR bb000001 1")
        got = a.expect("FLAGR")
        check("bloedmaan : na een eigen FLAGR 0 wordt dezelfde vlag weer gedeeld", got == f"FLAGR {b.pid} bb000001 1", got)
        a.take("TIME")
        b.send("TIME 16.0 5 0 2.0\nFLAGR bb000002 1")
        line, got = a.expect("TIME"), a.expect("FLAGR")
        check("bloedmaan : na een eigen gedaalde timer is niets van B meer geblokkeerd",
              line.split()[5] == "5.0" and got == f"FLAGR {b.pid} bb000002 1", f"{line} {got}")
        b.send("TIME 17.0 5 0 40.0")
        line = a.expect("TIME")
        check("bloedmaan : de timer van B telt weer mee", line.split()[5] == "40.0", line)

        # A laadt een oudere save : FLAGR 0 zonder bloedmaan blokkeert B niet blijvend.
        a.send("FLAGR bb000002 0\nTIME 18.0 5 0 30.0")
        time.sleep(1.3)
        a.take("FLAGR")
        b.send("FLAGR bb000002 1")
        got = a.expect("FLAGR")
        check("geladen save : B deelt zijn vlag daarna gewoon opnieuw", got == f"FLAGR {b.pid} bb000002 1", got)
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def late_wipe_tests(check):
    """Het spel wist de vlaggen pas lang na de teruggevallen timer (sessie 23-12-2026 : 4 en 42 minuten later). Daarna
    kwamen alle 179 verslagen vijanden terug bij wie al gewist had."""
    port = free_port()
    relay = start_relay(port, None, limits={"MOON_WINDOW_S": 0.6})
    peers = []
    old = [f"bb0000{i:02x}" for i in range(20)]

    def flags(peer):
        peer.pump(0.2)
        peer.take("FLAGR")
        peer.send("STATE")
        peer.expect("STATEEND")
        return [line.split()[2] for line in peer.take("FLAGR 0 ")]

    def send(peer, names, value):
        peer.send("\n".join(f"FLAGR {h} {value}" for h in names))

    try:
        a, b = Fake(port), Fake(port)
        peers += [a, b]
        a.send("TIME 10.0 5 0 2800.0")
        b.expect("TIME")
        b.send("TIME 11.0 5 0 2800.0")
        a.expect("TIME")
        send(a, old, 1)
        check("late wisbeurt : voor de bloedmaan heeft B alles", flags(b) == old, "")
        a.send("TIME 12.0 6 0 0.0")
        b.expect("TIME")
        b.send("TIME 12.5 6 0 0.0")
        a.expect("TIME")
        time.sleep(0.8)   # langer dan het venster : zo ging het mis
        send(a, old, 0)
        time.sleep(0.8)
        send(b, old, 1)   # B hersynchroniseert, zijn spel wiste nog niet
        got = flags(a)
        check("late wisbeurt : oude vlaggen van B komen niet terug bij A", got == [], str(got))
        send(a, ["bb000003", "cc000001"], 1)   # opnieuw verslagen, en een nieuwe
        b.expect("FLAGR")
        b.pump(0.2)
        b.take("FLAGR")
        send(b, [*old, "cc000001"], 0)
        b.pump(0.3)
        back = sorted(line.split()[2] for line in b.take("FLAGR 0 "))
        check("late wisbeurt : nieuwe kills van A blijven, ook bij B", back == ["bb000003", "cc000001"], str(back))
        got = flags(a)
        check("late wisbeurt : A houdt alleen zijn nieuwe kills", got == ["bb000003", "cc000001"], str(got))
        time.sleep(0.8)
        send(b, ["bb000005"], 1)
        got = flags(a)
        check("late wisbeurt : na zijn eigen wisbeurt telt B weer mee", "bb000005" in got, str(got))

        # B laadt daarna een save van voor de bloedmaan : oude timer en oude vlaggen tellen niet.
        a.send("TIME 20.0 6 0 8.0")
        b.expect("TIME")
        a.take("TIME")
        b.send("TIME 21.0 6 0 2790.0")
        line = a.expect("TIME")
        check("oude save na de bloedmaan : A krijgt niet meteen weer bloedmaan", line.split()[5] == "8.0", line)
        send(b, old, 1)
        got = flags(a)
        check("oude save na de bloedmaan : oude vlaggen genegeerd", got == ["bb000003", "bb000005", "cc000001"], str(got))

        # Een gewone geladen save van A wist maar een paar vlaggen : dat is geen wisbeurt.
        send(a, ["cc000001"], 0)
        time.sleep(0.8)
        send(b, ["cc000001"], 1)
        got = flags(a)
        check("geladen save : een losse vlag wordt weer gedeeld", "cc000001" in got, str(got))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def moon_renumber_tests(check):
    """Beide spelers weg na de bloedmaan van A ; B komt als eerste terug en krijgt het nummer van A."""
    port = free_port()
    relay = start_relay(port, None, limits={"MOON_WINDOW_S": 1.0})
    peers = []
    try:
        a, b = Fake(port), Fake(port, source="127.0.0.2")
        peers = [a, b]
        a.send("TIME 10.0 5 0 2500.0")
        b.expect("TIME")
        b.send("TIME 11.0 5 0 2510.0")
        a.expect("TIME")
        a.send("FLAGR bb000001 1")
        b.expect("FLAGR")
        a.send("FLAGR bb000001 0\nTIME 12.0 5 0 1.0")
        b.expect("TIME")
        old = b.pid
        a.close()
        b.expect("BYE")
        b.close()
        time.sleep(0.3)
        b = Fake(port, source="127.0.0.2")
        peers.append(b)
        b.send("TIME 14.0 5 0 2513.0\nFLAGR bb000001 1")
        time.sleep(0.2)
        a = Fake(port)
        peers.append(a)
        a.send("STATE")
        a.expect("STATEEND")
        a.pump(0.3)
        flags, times = a.take("FLAGR"), a.take("TIME")
        check("bloedmaan : B terug onder een ander nummer, oude vlag en timer blijven genegeerd",
              b.pid != old and not flags and times and all(t.split()[5] == "-1.0" for t in times), f"{b.pid} {flags} {times}")
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def moon_sync_tests(tmp, check):
    """CAP MOON : wie de bloedmaan van de sessie miste wordt stil bijgewerkt (klacht van 23-12-2026 : de host had hem alleen,
    de vriend die later kwam kreeg een eigen). Dag 20 = speltijd 7200."""
    day = 360.0
    limits = {"MOON_GRACE_S": 0.6, "MOON_RED_WAIT_S": 0.3, "MOON_REPEAT_S": 0.2, "STATE_SAVE_TICKS": 1}
    relays, peers = [], []

    def server(state=None, **more):
        port = free_port()
        relays.append(start_relay(port, state, limits={**limits, **more}))
        return port

    def stop():
        while peers:
            peers.pop().close()
        time.sleep(0.4)   # de relay schrijft zijn geheugen nog weg
        for relay in relays:
            relay.kill()
            relay.wait()
        relays.clear()

    def join(port, save=None, source=None):
        peer = Fake(port, source=source)
        peers.append(peer)
        peer.send("CAP MOON 1" + (f"\nPROF {save * 32}" if save else ""))
        peer.expect("CAP MOON 1")
        return peer

    def tick(peer, absolute, timer, red=0):
        """Een seconde van het spel : eerst de rode dag, dan de klok."""
        peer.send(f"MOON {red}\nTIME {absolute % day:.3f} {int(absolute // day)} 0 {timer:.1f} 3")

    def orders(peer, wait=0.25):
        peer.pump(wait)
        return peer.take("MOON")

    def known(peer):
        """De bloedmaanvlaggen die de relay bewaart, gevraagd door een speler die meetelt."""
        peer.pump(0.2)
        peer.take("FLAGR")
        peer.send("STATE")
        peer.expect("STATEEND")
        return [line.split()[2] for line in peer.take("FLAGR 0 ")]

    def saved(path):
        with open(path, encoding="utf-8") as f:
            return json.load(f)

    old = [f"bb0000{i:02x}" for i in range(12)]
    try:
        # 1. De klacht : host alleen, bloedmaan, vriend komt later met zijn stand van ervoor.
        state = os.path.join(tmp, "moon-sync.json")
        port = server(state)
        a = join(port, "a")
        tick(a, 19 * day + 350, 350.0, red=1)
        a.send("\n".join(f"FLAGR {h} 1" for h in old) + "\nFLAG aa000001 1\nTREE 00001234 1 0 0\nODEL 00005678 1")
        check("bloedmaan sessie : voor de bloedmaan onthoudt de relay alles", known(a) == old, "")
        tick(a, 20 * day, 0.0, red=1)
        a.send("MOON 2")
        check("bloedmaan sessie : na MOON 2 zijn alle bloedmaanvlaggen weg", known(a) == [], "")
        a.take("FLAG 0 ")
        a.send("STATE")
        a.expect("STATEEND")
        check("bloedmaan sessie : kisten, schrijnen en Koroks blijven", a.take("FLAG 0 ") == ["FLAG 0 aa000001 1"], str(a.lines))
        a.take("TREE")
        a.take("ODEL")
        a.send("FLAGR cc000001 1\nTREE 00004321 1 0 0")
        tick(a, 20 * day + 100, 100.0)
        check("bloedmaan sessie : wie hem zelf had krijgt geen opdracht", orders(a) == [], "")
        b = join(port, "b")
        tick(b, 12 * day, 2600.0)
        got = b.expect("MOON")
        check("vriend komt later : stil bijwerken, met de timer van de sessie", got == "MOON 2 100.0", got)
        a.take("TIME")
        b.send("STATE\n" + "\n".join(f"FLAGR {h} 1" for h in old) + "\nFLAGR bb000003 0")
        b.expect("STATEEND")
        flags = b.take("FLAGR")
        check("vriend komt later : nog geen vlaggen, die zou hij zelf weer wissen", flags == [], str(flags))
        tick(b, 20 * day + 101, 2601.0)
        line = a.expect("TIME")
        check("vriend komt later : zijn hoge timer komt niet bij de host", line.split()[5] == "100.0", line)
        got = a.take("FLAGR")
        check("vriend komt later : zijn oude verslagen vijanden komen niet terug bij de host", got == [], str(got))
        time.sleep(0.3)
        tick(b, 20 * day + 102, 2602.0)
        got = b.expect("MOON")
        check("vriend komt later : opdracht herhaald tot hij antwoordt", got == "MOON 2 100.0", got)
        orders(b)
        b.take("TREE")
        b.send("MOON 3")
        got = b.expect("FLAGR")
        b.pump(0.4)
        trees = b.take("TREE 0 ")
        check("vriend bijgewerkt : krijgt wat er na de bloedmaan gebeurde",
              got == "FLAGR 0 cc000001 1" and trees == ["TREE 0 00004321 1 0 0"], f"{got} {trees}")
        tick(b, 20 * day + 103, 101.0)
        b.send("FLAGR bb000005 1")
        got = a.expect("FLAGR")
        check("vriend bijgewerkt : telt weer gewoon mee", got == f"FLAGR {b.pid} bb000005 1" and orders(b) == [], got)
        check("vriend bijgewerkt : allebei dezelfde stand", known(a) == known(b) == ["bb000005", "cc000001"], "")

        # 2. Geen kettingreactie : de dagen erna krijgt niemand een opdracht en blijft de timer laag.
        wrong = []
        for i in range(1, 9):
            for peer in (a, b):
                tick(peer, 20 * day + 103 + i * 40, 101.0 + i * 40)
            wrong += orders(a, 0.1) + orders(b, 0.1) + [t for p in (a, b) for t in p.take("TIME") if float(t.split()[5]) > 101 + i * 40]
        check("na de bloedmaan : geen opdrachten en geen hogere timer meer", wrong == [], str(wrong))

        # 3. Iemand laadt een save van voor de bloedmaan (ook de host zelf).
        now = 20 * day + 440
        tick(b, now, 440.0)
        orders(a), orders(b)
        a.take("TIME")
        tick(a, 18 * day, 1900.0)
        got = a.expect("MOON")
        check("host laadt oude save : hij wordt stil bijgewerkt", got == "MOON 2 440.0" and orders(b) == [], got)
        a.send("\n".join(f"FLAGR {h} 1" for h in old))
        check("host laadt oude save : de vriend merkt er niets van", known(b) == ["bb000005", "cc000001"], "")
        a.send("MOON 3")
        orders(a)
        tick(a, now + 1, 441.0)
        check("host laadt oude save : na het bijwerken klaar", orders(a) == [], "")
        # Dezelfde nacht opnieuw : de save is van vlak voor middernacht, de timer verraadt hem.
        tick(a, 20 * day - 5, 355.0, red=1)
        got = a.expect("MOON")
        check("save van vlak voor de bloedmaan : ook stil bijgewerkt, geen tweede filmpje", got.startswith("MOON 2 "), got)
        a.send("MOON 3")
        orders(a)
        # Een save van erna met een gewone timer : niets aan de hand.
        tick(a, now - 100, 340.0)
        check("save van na de bloedmaan : geen opdracht", orders(a) == [], "")

        # 4. Server opnieuw gestart : de vriend was nog niet bijgewerkt en is dagen weg geweest.
        b.close()
        peers.remove(b)
        a.expect("BYE")
        c = join(port, "c")
        tick(c, 5 * day, 30.0)
        got = c.expect("MOON")
        check("lage timer, maar een save van voor de bloedmaan : toch bijwerken", got.startswith("MOON 2 "), got)
        stop()
        moon = saved(state).get("moon")
        check("bloedmaan bewaard : tijdstip en wie hem nog moet inhalen",
              moon is not None and moon["at"] == 20 * day and moon["late"] == ["c" * 32], str(moon))
        port = server(state)
        c = join(port, "c")
        tick(c, 25 * day, 300.0)
        got = c.expect("MOON")
        check("na een herstart van de server : nog steeds bijwerken", got.startswith("MOON 2 "), got)
        c.send("MOON 3")
        orders(c)
        tick(c, 25 * day + 1, 301.0)
        check("na een herstart van de server : een keer is genoeg", orders(c) == [], "")
        b = join(port, "b")
        tick(b, 21 * day, 350.0)
        check("dagen weg, maar wel met de bloedmaan in de save : niets te doen", orders(b) == [], "")
        stop()
        moon = saved(state).get("moon")
        check("bijgewerkte save staat niet meer op de lijst", moon is not None and moon["late"] == [], str(moon))

        # 5. Allebei online, B is die middernacht ergens anders (schrijn, menu, laadscherm, tussenfilm, dood).
        port = server(MOON_GRACE_S=1.2)
        a, b, c, d = (join(port) for _ in range(4))
        for i, peer in enumerate((a, b, c, d)):
            tick(peer, 20 * day - 3 + i / 10, 357.0, red=1)
        a.send("\n".join(f"FLAGR {h} 1" for h in old))
        a.pump(0.2)
        for peer in (a, b, c, d):
            orders(peer, 0.05)
        tick(a, 20 * day + 1, 1.0, red=1)
        a.send("MOON 2")
        for peer in (b, c, d):
            tick(peer, 20 * day - 1, 359.0, red=1)
        got = orders(b) + orders(c) + orders(d)
        check("bloedmaan met vier : de anderen krijgen eerst de kans op hun eigen filmpje", got == [], str(got))
        b.send("FLAGR bb000001 1\nMOON 2")   # B zag hem 2 s later zelf
        a.send("FLAGR cc000002 1")
        a.pump(0.2)
        tick(b, 20 * day + 3, 2.0, red=1)
        got = orders(a) + orders(b)
        check("eigen filmpje kort na de ander : dezelfde bloedmaan, geen opdracht", got == [], str(got))
        time.sleep(1.2)
        for peer in (c, d):   # C bleef in een menu, D zat in een schrijn : het spel stelde hem daar een dag uit
            tick(peer, 20 * day + 4, 0.0 if peer is d else 359.0, red=1)
        got = [c.expect("MOON"), d.expect("MOON")]
        check("menu of schrijn om middernacht : daarna stil bijwerken", all(g.startswith("MOON 2 ") for g in got), str(got))
        for peer in (a, b):
            tick(peer, 20 * day + 5, 5.0, red=1)   # het spel zet de rode dag pas na 150 beelden uit
        got = orders(a) + orders(b)
        check("rood van net na de bloedmaan begint geen nieuwe rode dag", got == [], str(got))
        c.send("MOON 3")
        orders(c)
        check("bloedmaan met vier : C bijgewerkt, D nog niet", known(c) == ["cc000002"], "")
        got = orders(d)
        tick(d, 20 * day + 6, 1.0, red=1)
        check("bloedmaan met vier : D houdt zijn opdracht", d.expect("MOON").startswith("MOON 2 "), str(got))
        d.send("MOON 3")
        orders(d)
        for at in range(10, 201, 38):
            for i, peer in enumerate((a, b, c, d)):
                tick(peer, 20 * day + at + i, at + i)
        check("bloedmaan met vier : daarna is iedereen gelijk", [orders(p, 0.1) for p in (a, b, c, d)] == [[]] * 4, "")

        # 6. Rode dag : allebei tegelijk rood, dan ook allebei de volgende middernacht het filmpje.
        base = 28 * day
        for at in range(20 * 360 + 270, 28 * 360 + 1, 90):
            for peer in (a, b, c, d):
                tick(peer, at, min(at - 20 * 360, 2510))
        for peer in (b, c, d):
            tick(peer, base + 1, 2519.0)
        tick(a, base + 2, 1.0, red=1)
        for peer in (a, b, c, d):
            orders(peer, 0.05)
        time.sleep(0.4)
        tick(a, base + 3, 2.0, red=1)
        tick(b, base + 3, 2521.0)
        got = b.expect("MOON")
        check("rode dag : wie net te laag stond wordt ook rood", got == "MOON 1 2.0 28", got)
        a.pump(0.2)
        a.take("TIME")
        tick(d, base + 3.5, 2521.0)
        line = a.expect("TIME")
        check("rode dag : hun oude timer telt niet mee", float(line.split()[5]) < 10.0, line)
        tick(c, base - 20, 2499.0)
        got = orders(c)
        check("rode dag : met een klok die achterloopt nog niet (anders een dag te vroeg)", got == [], str(got))
        tick(b, base + 4, 3.0, red=1)
        check("rode dag : overgenomen, dan geen opdracht meer", orders(b) == [], "")
        tick(a, base + day, 0.0, red=1)
        a.send("MOON 2")
        a.pump(0.2)
        tick(b, base + day, 0.0, red=1)
        b.send("MOON 2")
        orders(b)
        tick(a, base + day + 9, 9.0)
        check("volgende bloedmaan van de sessie telt gewoon", orders(a) == [] and known(a) == [], "")
        stop()

        # 7. Bewaarde stand van nl.7.14 : geen record. Dan samen de hoogste timer, dus samen de volgende bloedmaan.
        state = os.path.join(tmp, "moon-old.json")
        with open(state, "w", encoding="utf-8") as f:
            json.dump({"flags": ["aa000001"], "moon_flags": ["bb000001"], "time": "100.000 20 0 400.0"}, f)
        port = server(state)
        a, b = join(port), join(port)
        tick(a, 20 * day + 101, 401.0)
        b.expect("TIME")
        tick(b, 12 * day, 2600.0)
        tick(a, 20 * day + 102, 402.0)
        got = [t.split()[5] for t in (a.pump(0.3), a.take("TIME"))[1]]
        check("stand van nl.7.14 : allebei de hoogste timer, zo valt hij bij allebei tegelijk",
              got[-1:] == ["2600.0"] and orders(b) == [] and known(a) == ["bb000001"], str(got))
        stop()
        for bad in ({"at": 1e12, "timer": 5}, {"at": "x"}, {"at": True}, {"at": -5}, [1], {"at": 7000, "timer": "y", "late": [5, "z"]}):
            with open(state, "w", encoding="utf-8") as f:
                json.dump({"flags": [], "moon_flags": [], "time": "100.000 20 0 400.0", "moon": bad}, f)
            port = server(state)
            a = join(port)
            tick(a, 20 * day + 101, 100.0)
            ok = orders(a) == []
            check(f"kapotte bloedmaanregel in het geheugen ({bad}) : de server loopt gewoon", ok, "")
            stop()

        # 8. Plateau nog niet af : dat spel kan geen bloedmaan krijgen, zijn timer loopt eindeloos door.
        port = server()
        a = join(port)
        tick(a, 20 * day, 0.0, red=1)
        a.send("MOON 2")
        tick(a, 20 * day + 50, 50.0)
        b = join(port)
        tick(b, 20 * day + 51, 5000.0)
        a.take("TIME")
        got = b.expect("MOON")
        tick(b, 20 * day + 52, 5001.0)
        line = a.expect("TIME")
        check("vriend nog op het plateau : geeft de host geen bloedmaan, wordt zelf stil bijgewerkt",
              got == "MOON 2 50.0" and line.split()[5] == "50.0", f"{got} {line}")

        # Een save uit de toekomst (zonder de vriend gespeeld) geeft de host ook geen extra bloedmaan.
        c = join(port)
        tick(c, 60 * day, 2400.0)
        got = c.expect("MOON")
        check("vriend met een latere dag : ook stil bijgewerkt", got == "MOON 2 50.0", got)
        c.close()
        peers.remove(c)
        a.expect("BYE")

        # 9. Iedereen loopt achter : de laatste timer telt, nooit meer dan de tijd sinds de bloedmaan.
        b.close()
        peers.remove(b)
        a.expect("BYE")
        tick(a, 10 * day, 2500.0)
        got = a.expect("MOON")
        check("alleen de host, met een oude save : timer van de sessie van daarvoor", got == "MOON 2 50.0", got)

        # 10. Een plugin zonder CAP MOON hoort er niets van, en kan het ook niet sturen.
        plain = Fake(port)
        peers.append(plain)
        plain.send("MOON 2\nTIME 10.0 9 0 2600.0")
        check("oudere plugin : geen MOON", orders(plain, 0.5) == [], "")
    finally:
        stop()

def sky_tests(check):
    """CAP SKY : een weertabel voor de sessie, en het weer van wie dichtbij is (wens van 24-12-2026)."""
    def table(first, second, third):
        """Drie dagen, elk klimaat hetzelfde ; per dag een cijfer of zes."""
        return "".join((d * 6)[:6] for d in (first, second, third)) * 20

    peers = []

    def join(port, sky=True):
        peer = Fake(port)
        peers.append(peer)
        if sky:
            peer.send("CAP SKY 1")
            peer.expect("CAP SKY 1")
        return peer

    def now(peer, day, hour, weather=0, sky=None, at=None, scene="MainField", climate=0):
        """Een seconde van het spel, met plek en tabel als die gegeven zijn."""
        if at is not None:
            peer.send(f"MTX 1 0 0 {at[0]} 0 1 0 {at[1]} 0 0 1 {at[2]} 0 {scene}")
        peer.send(f"TIME {hour * 15:.1f} {day} {weather} 100.0 {climate}" + (f"\nSKY {day} {sky}" if sky else ""))

    def got(peer, prefix="SKY ", wait=0.25):
        peer.pump(wait)
        return peer.take(prefix)

    limits = {"STATE_SAVE_TICKS": 1}
    port = free_port()
    relay = start_relay(port, None, limits=limits)
    try:
        mine, his = table("0", "123012", "2"), table("2", "0", "7")
        a = join(port)
        now(a, 5, 12, sky=mine)
        check("weer : de eerste tabel is die van de sessie, geen bericht terug", got(a) == [], "")

        # Later erbij, met een eigen tabel : meteen die van de sessie.
        b = join(port)
        check("weer : wie erbij komt hoort de tabel van de sessie", got(b) == [f"SKY 5 {mine}"], "")
        now(b, 5, 12, sky=his)
        check("weer : een eigen tabel voor dezelfde dag wordt rechtgezet", got(b) == [f"SKY 5 {mine}"] and got(a) == [], "")
        now(b, 5, 12.1, sky=mine)
        check("weer : gelijk is stil", got(b) == [] and got(a) == [], "")

        # Dagen achter : genegeerd tot zijn klok gelijk staat.
        now(b, 2, 12, sky=his)
        check("weer : een tabel van een oudere dag telt niet", got(b) == [] and got(a) == [], "")

        # Nieuwe dag : opschuiven, de derde dag komt van wie eerst meldt, daarna ligt hij vast.
        rolled = table("123012", "2", "3")
        now(a, 6, 0.1, sky=rolled)
        check("weer : nieuwe dag, iedereen dezelfde tabel", got(b) == [f"SKY 6 {rolled}"] and got(a) == [], "")
        now(b, 6, 0.1, sky=table("123012", "2", "1"))
        check("weer : wie als tweede dobbelt neemt de worp van de eerste over", got(b) == [f"SKY 6 {rolled}"] and got(a) == [], "")

        # Alleen de nieuwe dag komt van de melder, ook als zijn eerste dagen anders zijn.
        now(b, 7, 0.1, sky=table("7", "7", "1"))
        want = table("2", "3", "1")
        check("weer : bekende dagen blijven staan", got(a) == [f"SKY 7 {want}"] and got(b) == [f"SKY 7 {want}"], "")
        now(a, 9, 6, sky=table("7", "0", "2"))
        want = table("1", "0", "2")
        check("weer : twee dagen verder (geslapen) schuift ook goed", got(b) == [f"SKY 9 {want}"] and got(a) == [f"SKY 9 {want}"], "")

        # Iemand met een veel latere wereld komt erbij : het weer verspringt niet.
        c = join(port)
        got(c)
        now(c, 60, 12, sky=his)
        check("weer : sprong van weken, het weer van de sessie blijft", got(a) == [f"SKY 60 {want}"] == got(c), "")

        # Een dag die nog niemand heeft bereikt, en onzin.
        now(a, 60, 12.5)
        for bad in (f"SKY 61 {his}", f"SKY 60 {his[:-1]}", f"SKY 60 {his[:-1]}9", f"SKY -1 {his}", f"SKY 1e3 {his}", "SKY 60", f"SKY 99999999 {his}"):
            a.send(bad)
        check("weer : onmogelijke regels genegeerd", got(a) == [] and got(c) == [], "")
        now(a, 60, 13, sky=want)
        check("weer : en de lijn leeft nog", got(a) == [] and bool(b.expect("TIME ")), "")

        # Oudere plugin : houdt de oude regel en krijgt geen SKY.
        old = join(port, sky=False)
        old.send(f"SKY 60 {his}")
        now(a, 60, 13.5, weather=2, climate=4)
        line = old.expect("TIME 0 202.5")
        check("weer : oudere plugin krijgt weer en klimaat van de referentie", line.split()[4] == "2" and line.split()[6] == "4", line)
        check("weer : ... en geen SKY", got(old, "SKY") == [] and got(a) == [], "")
        line = b.expect("TIME 0 202.5")
        check("weer : nieuwe plugin krijgt daar geen weer meer in", line.split()[4] == "-1" and len(line.split()) == 6, line)
    finally:
        while peers:
            peers.pop().close()
        relay.kill()
        relay.wait()

    port = free_port()
    relay = start_relay(port, None, limits=limits)
    try:
        # Dichtbij : het laagste nummer bepaalt, los pas op 400 m.
        a, b, c = join(port), join(port), join(port)

        def near(peer, x, weather=0, z=0, **more):
            now(peer, 5, 12, weather=weather, at=(x, 200, z), **more)
            return got(peer, "SKYN", 0.15)

        near(a, 0, 7)
        check("dichtbij : 250 m, dan het weer van de ander", near(b, 250) == ["SKYN 7"], "")
        check("dichtbij : 350 m, nog vast", near(b, 350) == [], "")
        near(a, 0, 2)
        check("dichtbij : zijn weer wisselt, meteen door", got(b, "SKYN") == ["SKYN 2"], "")
        check("dichtbij : 450 m, los", near(b, 450) == ["SKYN -1"], "")
        check("dichtbij : 350 m, nog steeds los (geen geflikker op de rand)", near(b, 350) == [], "")
        check("dichtbij : het laagste nummer volgt nooit", near(a, 300, 1) == [] and got(b, "SKYN") == ["SKYN 1"], "")

        # Derde speler bij B, ver van A : hij volgt B.
        near(a, 0, 7)
        near(b, 290, 7)
        check("dichtbij : derde speler volgt wie bij hem is", near(c, 580, 0) == ["SKYN 7"], "")
        check("dichtbij : ... en springt naar A als die ook dichtbij is", near(b, 100, 3) == [] and near(c, 200, 0)[-1:] == ["SKYN 7"], "")
        near(a, 0, 1)
        check("dichtbij : dan telt A", got(c, "SKYN") == ["SKYN 1"], "")

        # Schrijn, rare waarden, vertrek.
        near(a, 0, 0, scene="CDungeon/Dungeon036")
        check("dichtbij : A in een schrijn telt niet, C volgt B", got(c, "SKYN") == ["SKYN 3"] and got(b, "SKYN")[-1:] == ["SKYN -1"], "")
        check("dichtbij : zelf in een schrijn, geen weer van buiten", near(c, 200, 0, scene="CDungeon/Dungeon036") == ["SKYN -1"], "")
        near(c, 200)
        near(b, 100, 500)
        check("dichtbij : onbekende weersoort telt niet", got(c, "SKYN")[-1:] == ["SKYN -1"], "")
        near(a, 0, 7)
        got(c, "SKYN")
        a.close()
        time.sleep(0.2)
        check("dichtbij : A weg, dan heeft B weer zijn eigen weer", near(b, 100, 2)[-1:] == ["SKYN -1"], "")
        check("dichtbij : ... en volgt C hem", got(c, "SKYN")[-1:] == ["SKYN 2"], "")
    finally:
        while peers:
            peers.pop().close()
        relay.kill()
        relay.wait()


def crc(name):
    import zlib
    return f"{zlib.crc32(name.encode()):08x}"


def world_tests(tmp, check):
    """Wereld-ID (plugin worlds.hpp) : voortgang van een andere wereld komt nooit ongevraagd binnen."""
    NONE = "0" * 16
    TOWER, TOWER2, SHRINE = crc("MapTower_01"), crc("MapTower_05"), crc("Clear_Dungeon033")
    SAVE = {name: f"{number:032x}" for number, name in enumerate(("a", "b", "c", "d"), 0xa1)}
    procs, peers = [], []
    limits = {"STATE_SAVE_TICKS": 1}

    def server(name, data=None):
        folder = os.path.join(tmp, f"wereld-{name}")
        os.makedirs(folder, exist_ok=True)
        state = os.path.join(folder, "partie-coop.json")
        if data is not None:
            with open(state, "w", encoding="utf-8") as f:
                json.dump(data, f)
        port = free_port()
        procs.append(start_relay(port, state, "--log", os.path.join(folder, "..", f"wereld-{name}.log"),
                                 "--host-rule", "1", limits=limits))
        return port, state

    def join(port, save, mark=None, real=0, guest=False, old=False):
        """old : mod van voor de kenmerken ; mark None : save zonder kenmerk."""
        f = Fake(port, password="", source="127.0.0.2" if guest else None)
        peers.append(f)
        f.expect("WELCOME")
        if not old:
            f.send("CAP WRLD 1")
            f.world = f.expect("CAP WRLD 1 ").split()[3]
        f.send(f"PROF {SAVE[save]}")
        if not old:
            f.send(f"WRLD {mark or NONE} {real}")
        return f

    def status(f):
        return int(f.expect("WRLD ").split()[1])

    def quiet(f):
        f.pump(0.4)
        return not f.take("WRLD ")

    def flags_of(f):
        f.take("FLAG")
        f.send("STATE")
        f.pump(0.6)
        return {line.split()[2] for line in f.take("FLAG ")}

    def saved(state, good=lambda data: True):
        end = time.time() + 6
        data = {}
        while time.time() < end:
            try:
                with open(state, encoding="utf-8") as f:
                    data = json.load(f)
                if good(data):
                    break
            except (OSError, ValueError):
                pass
            time.sleep(0.1)
        return data

    def stop():
        for p in peers:
            p.close()
        for proc in procs:
            proc.kill()
            proc.wait()
        peers.clear()
        procs.clear()

    # Beide nieuw : geen vraag, alles gedeeld, en na een herstart hetzelfde nummer.
    try:
        port, state = server("nieuw")
        b = join(port, "b", guest=True)
        check("wereld : een gast begint geen wereld, hij wacht op de host", quiet(b))
        a = join(port, "a")
        check("wereld : allebei nieuw, geen vraag", (status(a), status(b)) == (1, 1))
        a.send(f"FLAG {TOWER} 1")
        check("wereld : voortgang gaat naar de ander", b.expect("FLAG").split()[2] == TOWER)
        kept = saved(state, lambda d: TOWER in d.get("flags", ()))
        check("wereld : nummer en vlaggen bewaard", kept.get("world", {}).get("id") == a.world and kept["world"]["born"] is True, str(kept)[:200])
        world = a.world
        c = join(port, "c", mark=world, guest=True)
        check("wereld : save met het goede kenmerk hoort er meteen bij", status(c) == 1 and TOWER in flags_of(c))
        d = join(port, "d", guest=True)
        check("wereld : nieuwe derde speler krijgt de vraag alleen zelf", status(d) == 2 and quiet(a) and quiet(b) and quiet(c))
        check("wereld : zonder antwoord wordt er niets gedeeld", not flags_of(d))
        d.send(f"FLAG {TOWER2} 1\nRUPJ 900 1")
        a.pump(0.4)
        check("wereld : ook niets van hem naar de wereld", not a.take("FLAG") and not d.take("RUPT"))
        d.send(MTX)
        check("wereld : samen spelen gaat wel gewoon", a.expect(f"MTX {d.pid} ").startswith("MTX"))
        d.send("WRLA 1")
        check("wereld : na ja hoort hij erbij", status(d) == 1 and TOWER in flags_of(d))
        a.send("WRLA 1")
        check("wereld : antwoord zonder vraag telt niet", quiet(a))
        for bad in ("WRLD 123 0", f"WRLD {NONE} 5000", f"WRLD {'A' * 16} 0", "WRLD", "WRLA 2", "WRLE 1"):
            a.send(bad)
        check("wereld : kapotte regels tellen niet", quiet(a) and TOWER in flags_of(a))
    finally:
        stop()

    # Minigame (plugin minigame_guard.hpp) : de mod meldt "geen kenmerk, nog niet bekend". Dan wordt er met hem niets gedeeld en ook
    # niets gevraagd ; de anderen spelen door, en na het terugladen krijgt hij wat er intussen gebeurde.
    try:
        port, state = server("minigame")
        a = join(port, "a")
        status(a)
        b, c = join(port, "b", mark=a.world, guest=True), join(port, "c", mark=a.world, guest=True)
        check("minigame : drie spelers in een wereld", (status(b), status(c)) == (1, 1))
        a.send(f"FLAG {TOWER} 1\nRUPJ 100 1")
        b.send("RUPJ 100 1")
        c.send("RUPJ 100 1")
        for f in (a, b, c):
            f.pump(0.4)
            f.take("")
        for name, player, others in (("gast", b, (a, c)), ("host", a, (b, c))):
            other, third = others
            tower = {"gast": TOWER2, "host": SHRINE}[name]
            player.send(f"WRLD {NONE} -1")
            check(f"minigame : {name} erin, geen vraag", quiet(player) and quiet(other) and quiet(third))
            wrong = crc("MapTower_09")
            player.send(f"FLAG {wrong} 1\nFLAGL {wrong} 1\nRUP 5000 2\nTIME 120.0 99 0")
            other.pump(0.4)
            third.pump(0.1)
            got = [line for f in others for line in f.take("FLAG") + f.take("RUPT") if wrong in line or "5" in line.split()[1:2]]
            check(f"minigame : niets van de {name} naar de anderen", not got, str(got))
            player.take("")
            other.send(f"FLAG {tower} 1\nRUP 7 {3 if name == 'gast' else 4}")
            check(f"minigame : de anderen delen gewoon door ({name} weg)", third.expect("FLAG").split()[2] == tower and third.expect("RUPT"))
            player.send("STATE")
            player.pump(0.5)
            got = player.take("FLAG") + player.take("RUPT") + player.take("TIME")
            check(f"minigame : niets naar de {name}, ook niet als hij erom vraagt", not got, str(got))
            player.send(MTX)
            check(f"minigame : de anderen zien de {name} wel", other.expect(f"MTX {player.pid} ").startswith("MTX"))
            player.send("MGAME surf1 77 1 0 5 1 1000")
            got = other.expect(f"MGAME {player.pid} ")
            check(f"minigame : de stand van de {name} komt wel door", got == f"MGAME {player.pid} surf1 77 1 0 5 1 1000", got)
            other.send("MGAME surf1 77 1 0 5 2 1500")
            got = player.expect(f"MGAME {other.pid} ")
            check(f"minigame : de {name} hoort de stand van een ander", got == f"MGAME {other.pid} surf1 77 1 0 5 2 1500", got)
            ms = {"gast": 60000, "host": 50000}[name]
            other.send("CAP MBEST 1")
            other.pump(0.3)
            other.take("")
            player.send(f"NICK {name.encode().hex()}\nMGAME surf1 77 1 0 6 9 {ms}")
            got = other.expect("MBEST surf1")
            check(f"minigame : de tijd van de {name} telt, ook met zijn save dicht", got.split()[4:6] == ["9", str(ms)], got)
            player.send(f"WRLD {a.world} -1")
            check(f"minigame : {name} terug, meteen weer open", status(player) == 1)
            have = flags_of(player)
            check(f"minigame : {name} krijgt wat er intussen was, en niets van zichzelf", tower in have and TOWER in have and wrong not in have, str(have))
            player.take("RUPT")
            player.send("RUPJ 100 9")
            total = player.expect("RUPT").split()[1]
            check(f"minigame : {name} terug met het geld van toen, het gedeelde totaal telt", total == {"gast": "107", "host": "114"}[name], total)
            for f in (a, b, c):
                f.pump(0.2)
                f.take("")
        kept = saved(state, lambda d: SHRINE in d.get("flags", ()))
        check("minigame : dezelfde wereld, niets fout bewaard", kept["world"]["id"] == a.world and crc("MapTower_09") not in kept["flags"]
              and kept.get("rupees") == 114, str(kept.get("rupees")))
        b.send("WRLD 00000000000000ab 5")
        b.send(f"WRLD {NONE} -1\nMGAME surf1 78 1 0 6 9 40000")
        c.send("CAP MBEST 1")
        c.pump(0.5)
        got = [line for line in c.take("MBEST surf1") if " 40000 " in line]
        check("minigame : een tijd uit een andere save telt hier niet", not got, str(got))
        b.close()
        again = join(port, "b", mark=a.world, guest=True)
        check("minigame : weggevallen in een minigame, daarna gewoon terug", status(again) == 1 and SHRINE in flags_of(again))
    finally:
        stop()

    # Nieuwe wereld met een vriend die nog de vorige mod heeft : niemand weet of zijn save oud is.
    try:
        port, state = server("nieuw-v11")
        c = join(port, "c", old=True, guest=True)
        a = join(port, "a")
        c.send(f"FLAG {TOWER} 1")
        a.pump(0.4)
        check("wereld : gast met de vorige mod brengt niets in een nieuwe wereld", status(a) == 1 and not a.take("FLAG") and not flags_of(a))
        c.send(MTX)
        check("wereld : maar speelt wel mee", a.expect(f"MTX {c.pid} ").startswith("MTX"))
    finally:
        stop()
    try:
        port, state = server("allebei-v11")
        c = join(port, "c", old=True, guest=True)
        a = join(port, "a", old=True)
        check("wereld : allebei de vorige mod, de gast verbindt opnieuw zodra de host er is", c.closed(3))
        c = join(port, "c", old=True, guest=True)
        a.send(f"FLAG {TOWER} 1")
        check("wereld : en dan gaat alles zoals vroeger", c.expect("FLAG").split()[2] == TOWER)
    finally:
        stop()

    # Oude wereld bij een nieuwe server.
    try:
        port, state = server("oud-bij-nieuw")
        a = join(port, "a", real=9)
        check("wereld : oude save op een lege server, vraag aan de host", status(a) == 6)
        a.send(f"FLAG {TOWER} 1")
        b = join(port, "b", guest=True)
        check("wereld : intussen wacht de gast", quiet(b))
        a.send("WRLA 0")
        check("wereld : nee, dan niets delen", status(a) == 0 and not flags_of(a))
        a.send(f"WRLD {'5' * 16} 9")
        check("wereld : ook met een kenmerk van elders eerst de vraag", status(a) == 6)
        a.send("WRLA 1")
        check("wereld : ja, dan houdt de wereld haar eigen nummer", a.expect("WRLD ") == f"WRLD 1 {'5' * 16}")
        check("wereld : de gast krijgt daarna zijn eigen antwoord", b.expect("CAP WRLD 1 ").endswith("5" * 16) and status(b) == 1)
        a.send(f"FLAG {TOWER} 1")
        check("wereld : en dan pas de voortgang", b.expect("FLAG").split()[2] == TOWER)
    finally:
        stop()

    # Niet elke keer vragen : wie hier al meedeed en precies even ver is hoort er zo bij. Een ander punt van hetzelfde profiel niet.
    six = [crc(f"Clear_Dungeon{n:03d}") for n in range(6)]
    try:
        port, state = server("bekend", {"flags": six, "mail": {SAVE["a"]: []}, "rupees": 0})
        a = join(port, "a", real=6)
        check("bekend : even ver als de wereld, geen vraag", status(a) == 1)
        a.send(f"WRLD {NONE} 5")
        check("bekend : ouder punt van hetzelfde profiel, toch de vraag", status(a) == 4 and not flags_of(a))
        a.send(f"WRLD {NONE} 7")
        check("bekend : verder dan de wereld, de vraag", status(a) == 4)
        b = join(port, "b", real=6, guest=True)
        check("bekend : een nieuwe speler die even ver is krijgt de vraag", status(b) == 3)
        b.send("WRLA 1")
        status(b)
        b.send(f"WRLD {NONE} 6")
        check("bekend : na een keer ja niet nog eens", status(b) == 1)
        b.send(f"WRLD {'5' * 16} 6")
        check("bekend : maar met het kenmerk van een andere wereld wel", status(b) == 3)
        kept = saved(state, lambda d: SAVE["b"] in d.get("world", {}).get("known", ()))["world"]
        check("bekend : bewaard, maar niet als save van voor de kenmerken", SAVE["b"] in kept.get("known", ()) and SAVE["b"] not in kept["old"], str(kept)[:200])
    finally:
        stop()

    # Server van voor de kenmerken : bekende saves een vraag, en niets kwijt.
    old_state = {"flags": [TOWER, SHRINE], "mail": {SAVE["a"]: [], SAVE["b"]: []}, "rupees": 500}
    try:
        port, state = server("v11", old_state)
        a = join(port, "a", real=2)
        check("wereld : save van voor de kenmerken, een duidelijke vraag aan de host", status(a) == 4)
        a.send("WRLA 0")
        check("wereld : nee wist niets", status(a) == 0 and set(saved(state)["flags"]) == {TOWER, SHRINE})
        a.send(f"WRLD {NONE} 2")
        status(a)
        a.send("WRLA 1")
        check("wereld : ja, alles gaat door", status(a) == 1 and flags_of(a) >= {TOWER, SHRINE})
        b = join(port, "b", real=2, old=True)
        check("wereld : bekende speler met de vorige mod speelt gewoon door", flags_of(b) >= {TOWER, SHRINE})
        c = join(port, "c", real=30, old=True, guest=True)
        check("wereld : onbekende save met de vorige mod krijgt niets", not flags_of(c))
        c.send(f"FLAG {TOWER2} 1")
        a.pump(0.4)
        check("wereld : en geeft niets", not a.take("FLAG"))
        c.send(MTX)
        check("wereld : maar hij is wel gewoon te zien, niet geweigerd", a.expect(f"MTX {c.pid} ").startswith("MTX") and not c.closed(0.3))
        d = join(port, "d", mark="7" * 16, real=5, guest=True)
        check("wereld : save van een andere vriend, vraag", status(d) == 3)
        d.send("WRLA 1")
        check("wereld : ja, hij krijgt de wereld", status(d) == 1 and flags_of(d) >= {TOWER, SHRINE})
        d.send(f"FLAG {TOWER2} 1\nFLAG {TOWER} 1\nRUPJ 90000 1\nWRLE")
        a.pump(0.5)
        check("wereld : wat hij al had blijft van hem", not a.take("FLAG") and TOWER2 not in flags_of(a))
        a.send("RUPJ 500 1")
        check("wereld : zijn geld verandert het totaal niet", a.expect("RUPT").split()[1] == "500")
        new = crc("Clear_Dungeon044")
        d.send(f"FLAG {new} 1\nFLAG {TOWER2} 1")
        got = [a.expect("FLAG").split()[2]]
        a.pump(0.4)
        got += [line.split()[2] for line in a.take("FLAG ")]
        check("wereld : wat hij daarna doet wordt gedeeld, het oude nooit", got == [new], str(got))
        kept = saved(state, lambda s: s["world"]["own"].get(SAVE["d"], {}).get("done"))
        check("wereld : dat blijft zo na een herstart", kept["world"]["own"][SAVE["d"]] == {"done": True, "flags": [TOWER2], "moon": []}, str(kept["world"]["own"]))
        a.send(f"FLAG {TOWER2} 1")
        check("wereld : doet een ander die toren ook, dan is hij van iedereen", d.expect("FLAG").split()[2] == TOWER2)
    finally:
        stop()

    # De host laadt een nieuwe of een andere save : de server wisselt van wereld en bewaart de vorige.
    try:
        port, state = server("wissel", old_state)
        listed = state.replace(".json", ".niet-delen.txt")
        a = join(port, "a", real=0)
        first = a.world
        check("wereld : host met een nieuwe save op een oude server, vraag", status(a) == 5)
        a.send("WRLA 0")
        check("wereld : nee, dan begint de server een nieuwe wereld", a.closed(8))
        a = join(port, "a", real=0)
        second = a.world
        check("wereld : zonder oude voortgang", second != first and status(a) == 1 and not flags_of(a))
        archive = os.path.join(os.path.dirname(state), "werelden", first)
        check("wereld : de oude wereld is bewaard", set(saved(os.path.join(archive, "partie-coop.json"))["flags"]) == {TOWER, SHRINE})
        a.send(f"FLAG {TOWER2} 1")
        saved(state, lambda d: TOWER2 in d.get("flags", ()))
        g = join(port, "b", mark=first, real=2, guest=True)
        check("wereld : een gast laat de server nooit wisselen", status(g) == 3)
        a.send(f"WRLD {first} 2")
        check("wereld : host laadt zijn oude save weer, de server wisselt terug", a.closed(8))
        a = join(port, "a", mark=first, real=2)
        got = flags_of(a)
        check("wereld : precies de oude voortgang", status(a) == 1 and {TOWER, SHRINE} <= got and TOWER2 not in got, str(got))
        kept = saved(os.path.join(os.path.dirname(state), "werelden", second, "partie-coop.json"))
        check("wereld : de nieuwe wereld is ook bewaard", kept.get("flags") == [TOWER2], str(kept)[:200])
        check("wereld : lijst niet verzonnen", not os.path.exists(listed))
    finally:
        stop()


def rupee_load_tests(tmp, check):
    """Eigen save geladen (RUPW/RUPK/RUPN) : alleen zijn eigen uitgaven en verkopen gaan terug."""
    state = os.path.join(tmp, "rupees-laden.json")
    A, B, C = "a1" * 16, "b2" * 16, "c3" * 16
    seqs = {}

    def join(save, money, own):
        p = Fake(port)
        peers.append(p)
        p.send(f"PROF {save}")
        seqs[p] = 0
        return p, load(p, money, own)

    def load(p, money, own):
        seqs[p] += 1
        p.send(f"RUPW {own} {seqs[p]}\nRUPJ {money} {seqs[p]}")
        return p.expect("RUPN"), f"RUPT {total(p, seqs[p])} {seqs[p]}"

    def change(p, delta, keep=0):
        seqs[p] += 1
        p.send((f"RUPK {keep} {seqs[p]}\n" if keep else "") + f"RUP {delta} {seqs[p]}")
        return total(p, seqs[p])

    def total(p, ack):
        while True:
            words = p.expect("RUPT").split()
            if int(words[2]) >= ack:
                return int(words[1])

    peers = []
    port = free_port()
    relay = start_relay(port, state, limits={"STATE_SAVE_TICKS": 1})
    try:
        a, got = join(A, 500, "-")
        check("geld laden : eerste keer, teller begint op 0", got == ("RUPN 0 1", "RUPT 500 1"), str(got))
        b, _ = join(B, 500, "-")
        c, _ = join(C, 500, "-")
        change(a, -100)                      # opgeslagen met teller -100
        change(a, -50)                       # gekocht
        change(b, -30)                       # de vrienden gaan gewoon door
        check("geld laden : drie spelers, een totaal", change(c, 200) == 520)
        for p in (a, b):
            p.pump(0.2)
            p.take("RUPT")
        got = load(a, 400, -100)
        check("geld laden : Game Over na kopen, alleen zijn geld komt terug", got == (f"RUPN -100 {seqs[a]}", f"RUPT 570 {seqs[a]}"), str(got))
        check("geld laden : de anderen krijgen dat totaal ook", b.expect("RUPT").split()[1] == "570")
        check("geld laden : nog eens laden geeft niets extra", load(a, 400, -100)[1].split()[1] == "570")
        change(a, 80)                        # verkocht
        check("geld laden : verkocht en doodgegaan, dat geld gaat weer weg", load(a, 400, -100)[1].split()[1] == "570")
        change(a, 300, 300)                  # kist
        check("geld laden : geld uit een kist blijft", load(a, 400, -100)[1].split()[1] == "870")
        change(a, 60, 100)                   # kist van 100 en in dezelfde tel iets van 40 gekocht
        check("geld laden : kist en aankoop in een regel", load(a, 400, -100)[1].split()[1] == "970")
        got = load(a, 400, "-")
        check("geld laden : save zonder zekere stand draait niets terug", got == (f"RUPN -100 {seqs[a]}", f"RUPT 970 {seqs[a]}"), str(got))
        change(a, 900)
        change(b, -1850)
        check("geld laden : nooit onder 0", load(a, 400, -100)[1].split()[1] == "0")
        change(a, -5)
        change(b, 999990)
        check("geld laden : nooit boven het maximum", load(a, 400, 95)[1].split()[1] == "999999")
        a.send(f"RUPW 5 99\nRUPJ 400 {seqs[a] + 1}")
        seqs[a] += 1
        check("geld laden : een teller met een ander volgnummer telt niet", total(a, seqs[a]) == 999999 and not a.take("RUPN"))
        for bad in ("RUPW x 90", "RUPW 5", "RUPK - 90", "RUPW 99999999999 90"):
            a.send(bad)
        a.send("HP 9 16")
        b.expect("HP ")
        b.send("RUP -899999 50")             # teller van b telt door
        total(b, 50)
        # Spel van c gesloten zonder opslaan : hij komt terug met een save van voor zijn verkoop van 200.
        c.close()
        b.expect(f"BYE {c.pid}")
        c, got = join(C, 500, 0)
        check("geld laden : spel gesloten zonder opslaan", got[1].split()[1] == "99800", str(got))
        time.sleep(0.5)
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()
    with open(state, encoding="utf-8") as f:
        kept = json.load(f).get("rupee_net")
    check("geld laden : tellers bewaard, zonder die van een oudere mod", kept is not None and A not in kept and kept.get(C) == 0 and B in kept, str(kept))
    port = free_port()
    relay = start_relay(port, state)
    peers = []
    try:
        c, got = join(C, 700, 40)            # 40 verkocht en opgeslagen terwijl de server weg was
        check("geld laden : na een herstart van de server klopt de teller nog", got[1].split()[1] == "99840", str(got))
        a, got = join(A, 400, -100)
        check("geld laden : onbekende teller, dan niets terug", got == ("RUPN -100 1", "RUPT 99840 1"), str(got))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def rupee_tests(tmp, check):
    """Gedeelde rupees (plugin rupees.hpp) : RUPJ/RUP naar de relay, RUPT terug naar iedereen in de portemonnee."""
    state = os.path.join(tmp, "rupees.json")
    port = free_port()
    relay = start_relay(port, state, limits={"STATE_SAVE_TICKS": 1})
    peers = []
    try:
        a = Fake(port)
        b = Fake(port)
        peers.extend((a, b))
        a.send("RUP 50 1")
        a.pump(0.4)
        check("rupees : RUP zonder portemonnee genegeerd", not a.take("RUPT"), str(a.lines))
        a.send("RUPJ 120 2")
        check("rupees : eerste binnenkomst zet het totaal (ack = volgnr)", a.expect("RUPT") == "RUPT 120 2")
        b.pump(0.3)
        check("rupees : wie nog niet binnen is krijgt geen RUPT", not b.take("RUPT"), str(b.lines))
        b.send("RUPJ 80 7")
        got = (a.expect("RUPT"), b.expect("RUPT"))
        check("rupees : binnenkomst met minder houdt het hoogste totaal", got == ("RUPT 120 2", "RUPT 120 7"), str(got))
        b.send("RUPJ 300 8")
        got = (a.expect("RUPT"), b.expect("RUPT"))
        check("rupees : tweede binnenkomst van dezelfde verbinding (oude save) laat het totaal staan",
              got == ("RUPT 120 2", "RUPT 120 8"), str(got))
        c = Fake(port)
        peers.append(c)
        c.send("RUPJ 300 1")
        got = (a.expect("RUPT"), b.expect("RUPT"), c.expect("RUPT"))
        check("rupees : eerste binnenkomst met meer verhoogt het totaal (max)",
              got == ("RUPT 300 2", "RUPT 300 8", "RUPT 300 1"), str(got))
        c.close()

        # Gelijktijdig : beide deltas tellen op, elk krijgt zijn eigen ack.
        a.send("RUP 10 3")
        b.send("RUP -30 9")
        a.pump(0.5)
        b.pump(0.1)
        ra, rb = a.take("RUPT"), b.take("RUPT")
        check("rupees : twee deltas tegelijk tellen op (300 + 10 - 30)",
              ra[-1].split()[1] == "280" and rb[-1].split()[1] == "280" and len(ra) == len(rb) == 2, f"{ra} {rb}")
        check("rupees : ack per ontvanger", ra[-1].split()[2] == "3" and rb[-1].split()[2] == "9", f"{ra} {rb}")

        # Nep-client zonder volgnr ("send RUP 50") : toegestaan, ack blijft staan.
        b.send("RUP 50")
        got = (a.expect("RUPT"), b.expect("RUPT"))
        check("rupees : RUP zonder volgnr (nep-client)", got == ("RUPT 330 3", "RUPT 330 9"), str(got))

        # Grenzen : nooit onder 0, nooit boven 999999.
        a.send("RUP -999999 4")
        check("rupees : totaal niet onder 0", a.expect("RUPT") == "RUPT 0 4")
        a.send("RUP 999999 5\nRUP 5 6")
        a.expect("RUPT")
        check("rupees : totaal niet boven 999999", a.expect("RUPT") == "RUPT 999999 6")
        b.pump(0.4)
        clamped = b.take("RUPT")
        check("rupees : de partner krijgt dezelfde begrensde totalen", clamped == ["RUPT 0 9", "RUPT 999999 9", "RUPT 999999 9"],
              str(clamped))

        # Ongeldige regels : niets verandert, geen antwoord.
        for bad in ("RUP 1000000 7", "RUP -1000000 7", "RUP abc 7", "RUP 1.5 7", "RUP 5 0", "RUP 5 -1", "RUP 5 4294967296",
                    "RUP 5 7 8", "RUP", "RUPJ -1 7", "RUPJ 1000000 7", "RUPJ 0x10 7", "RUP 1_0 7", "RUP 123456789012 7"):
            a.send(bad)
        a.send("HP 9 16")
        b.expect("HP ")
        a.pump(0.2)
        check("rupees : ongeldige RUP/RUPJ genegeerd", not a.take("RUPT") and not b.take("RUPT"), f"{a.lines} {b.lines}")

        # Allebei tegelijk kopen en verkopen (999999 - 20 - 30 + 10 - 9 = 999950), allebei op hetzelfde totaal uit.
        a.send("RUP -20 7\nRUP 10 8")
        b.send("RUP -30 10\nRUP -9 11")
        a.pump(0.5)
        b.pump(0.1)
        ra, rb = a.take("RUPT"), b.take("RUPT")
        check("rupees : tegelijk kopen en verkopen telt precies een keer",
              bool(ra and rb) and ra[-1] == "RUPT 999950 8" and rb[-1] == "RUPT 999950 11", f"{ra} {rb}")
        # Storing : het laatste totaal is bekend, daarna komt wat er zonder verbinding af ging. Een keer, en de ander betaalt niet mee.
        b.close()
        a.expect(f"BYE {b.pid}")
        a.send("RUP -50 9")
        a.expect("RUPT")
        b = Fake(port)
        peers.append(b)
        b.send("RUPJ 999950 12\nRUP -100 13")
        b.pump(0.5)
        a.pump(0.1)
        ra, rb = a.take("RUPT"), b.take("RUPT")
        check("rupees : uitgegeven tijdens een storing telt daarna precies een keer",
              bool(ra and rb) and ra[-1] == "RUPT 999800 9" and rb[-1] == "RUPT 999800 13", f"{ra} {rb}")
        a.send("RUP 199 10")
        a.expect("RUPT")
        b.expect("RUPT")

        a.send("RUP -4999 11")
        check("rupees : na ongeldige regels gaat het gewoon door", a.expect("RUPT") == "RUPT 995000 11")
        b.close()
        a.expect(f"BYE {b.pid}")
        time.sleep(0.5)
        with open(state, encoding="utf-8") as f:
            saved = json.load(f)
        check("rupees : totaal in de state-JSON", saved.get("rupees") == 995000, str(saved))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    port = free_port()
    relay = start_relay(port, state)
    try:
        c = Fake(port)
        try:
            c.send("RUPJ 10 1")
            check("rupees : totaal na herstart teruggelezen (max met binnenkomst)", c.expect("RUPT") == "RUPT 995000 1")
            c.send("RUP -100000 2")
            c.expect("RUPT")
            d = Fake(port)
            try:
                d.send("RUPJ 995000 1")
                check("rupees : oudere save geeft uitgegeven geld niet terug", d.expect("RUPT") == "RUPT 895000 1")
            finally:
                d.close()
            d = Fake(port)
            try:
                d.send("RUPJ 995001 1")
                check("rupees : zelf toegevoegd geld telt wel", d.expect("RUPT") == "RUPT 995001 1")
            finally:
                d.close()
        finally:
            c.close()
    finally:
        relay.kill()
        relay.wait()

    with open(state, "w", encoding="utf-8") as f:
        json.dump({"flags": [], "rupees": "veel"}, f)
    port = free_port()
    relay = start_relay(port, state)
    try:
        c = Fake(port)
        try:
            c.send("RUPJ 42 1")
            check("rupees : ongeldige waarde in de state-JSON genegeerd", c.expect("RUPT") == "RUPT 42 1")
        finally:
            c.close()
    finally:
        relay.kill()
        relay.wait()


def friendly_fire_tests(check):
    """De host kiest (--friendly-fire) : iedereen hoort de keuze na WELCOME, en uit houdt treffers tegen."""
    for value, extra in (("0", ()), ("0", ("--friendly-fire", "0")), ("1", ("--friendly-fire", "1"))):
        port = free_port()
        relay = start_relay(port, None, *extra)
        try:
            a, b = Fake(port, password=""), Fake(port, password="")
            rules = [p.expect("RULE FF ") for p in (a, b)]
            check(f"RULE FF {value} voor iedereen ({' '.join(extra) or 'standaard'})", rules == [f"RULE FF {value}"] * 2, str(rules))
            for kind in (1, 2, 3, 4):
                a.send(f"PVP {kind} 22")
            a.send("SAVED 0")
            b.expect("SAVED")
            got = b.take("PVP")
            wanted = [f"PVP {a.pid} {k} 22" for k in ((1, 2, 3, 4) if value == "1" else (4,))]
            check(f"treffers bij RULE FF {value}", got == wanted, str(got))
            # Element en zwaarte horen bij de PVP erachter : alleen met AAN, en geldig.
            for line in ("PVPE 2 1", "PVP 1 9", "PVPE 5 1", "PVPE 1 3", "PVPE 1", "SAVED 0"):
                a.send(line)
            b.expect("SAVED")
            got = [l for l in b.lines if l.startswith("PVP")]
            check(f"element bij RULE FF {value}", got == ([f"PVPE {a.pid} 2 1", f"PVP {a.pid} 1 9"] if value == "1" else []), str(got))
            b.take("PVP")
            a.close()
            b.close()
        finally:
            relay.kill()
            relay.wait()


def friendly_fire_group_tests(check):
    """Drie en vier spelers : een klap komt alleen bij wie geraakt is, in de goede volgorde, ook als hij niet de maat is."""
    for value in ("1", "0"):
        port = free_port()
        relay = start_relay(port, None, "--max-players", "4", "--mates", "1", "--friendly-fire", value)
        players = []
        try:
            for _ in range(4):
                players.append(Fake(port, password=""))
                # Zonder eigen naam is een stille speler op hetzelfde adres dezelfde speler die opnieuw verbindt.
                players[-1].send(f"NICK {f'Klap{len(players)}'.encode().hex()}")
                players[-1].send("CAP POPS 2")
                players[-1].expect("RULE FF ")
            a, rest = players[0], players[1:]
            for n, p in enumerate(rest):       # een zwaai die alle drie raakt : elk zijn eigen bericht
                a.send(f"PVPE {n + 1} 2 {p.pid}")
                a.send(f"PVP 1 {20 + n} {p.pid}")
                a.send(f"PVP 4 {30 + n} {p.pid}")
            a.send(f"PVP 1 99 {a.pid}")         # zichzelf en iemand die er niet is
            a.send("PVP 1 99 98765")
            rest[2].send(f"PVP 2 7 {rest[0].pid}")
            for p in players:
                p.pump(0.6)
            for n, p in enumerate(rest):
                hits = [f"PVPE {a.pid} {n + 1} 2", f"PVP {a.pid} 1 {20 + n}"] if value == "1" else []
                wanted = hits + [f"PVP {a.pid} 4 {30 + n}"] + ([f"PVP {rest[2].pid} 2 7"] if n == 0 and value == "1" else [])
                got = [l for l in p.lines if l.startswith("PVP")]
                check(f"FF {value}, vier spelers : P{n + 2} krijgt alleen zijn eigen klappen", sorted(got) == sorted(wanted) and got[:len(hits)] == hits, str(got))
            check(f"FF {value}, vier spelers : de slaander krijgt niets", not [l for l in a.lines if l.startswith("PVP")], str(a.lines))
        finally:
            for p in players:
                p.close()
            relay.kill()
            relay.wait()


def friendly_fire_mixed_tests(check):
    """Drie spelers van wie een met V1.1 (geen CAP POPS, geen ontvanger), en een laatkomer : niemand krijgt andermans klap of loopt vast."""
    port = free_port()
    relay = start_relay(port, None, "--max-players", "4", "--mates", "1", "--friendly-fire", "1")
    players = []
    try:
        def join(new, x):
            p = Fake(port, password="")
            players.append(p)
            p.expect("WELCOME")
            p.send(f"NICK {f'Mix{len(players)}'.encode().hex()}")
            if new:
                p.send("CAP POPS 2")
            p.send(f"MTX 1 0 0 {x} 0 1 0 0 0 0 1 0 0 MainField")
            check(f"speler {len(players)} hoort bij binnenkomst dat elkaar raken aan staat", p.expect("RULE FF ") == "RULE FF 1")
            return p
        old, a = join(False, 0), join(True, 2)
        old.send("PVP 1 11")
        check("V1.1 raakt zijn maat (twee spelers)", a.expect("PVP ") == f"PVP {old.pid} 1 11")
        c = join(True, 300)
        for p in players:
            p.pump(0.8)
            p.lines.clear()
        old.send("PVP 1 12")
        for p in players:
            p.pump(0.5)
        got = [[l for l in p.lines if l.startswith("PVP")] for p in (a, c)]
        check("V1.1 met drie : zijn klap komt bij precies een speler, zijn maat", got == [[f"PVP {old.pid} 1 12"], []], str(got))
        for source, amount in ((a, 13), (c, 14)):
            source.send(f"PVPE 2 1 {old.pid}")
            source.send(f"PVP 1 {amount} {old.pid}")
        c.send(f"PVP 2 15 {a.pid}")
        for p in players:
            p.lines.clear()
        old.pump(0.8)
        a.pump(0.5)
        got = [l for l in old.lines if l.startswith("PVP ")]
        check("V1.1 krijgt de klappen van beide anderen", sorted(got) == sorted([f"PVP {a.pid} 1 13", f"PVP {c.pid} 1 14"]), str(got))
        check("de derde raakt ook wie niet zijn maat is", [l for l in a.lines if l.startswith("PVP")] == [f"PVP {c.pid} 2 15"], str(a.lines))
        d = join(True, 4)
        d.send(f"PVP 3 16 {c.pid}")
        check("de vierde, later binnen, raakt de derde", c.expect("PVP ") == f"PVP {d.pid} 3 16")
        c.close()
        players.remove(c)
        old.lines.clear()
        a.send(f"PVP 1 17 {c.pid}")          # net vertrokken
        a.send(f"PVP 1 18 {d.pid}")
        check("een klap op wie net weg is gaat nergens heen", d.expect("PVP ") == f"PVP {a.pid} 1 18" and not old.take("PVP "))
        for p in players:                     # iedereen leeft nog
            p.lines.clear()
        old.send("SAVED 0")
        check("niemand is losgeraakt", all(p.expect("SAVED ") == f"SAVED {old.pid} 0" for p in (a, d)))
    finally:
        for p in players:
            p.close()
        relay.kill()
        relay.wait()


def rescue_tests(tmp, check):
    """De wachttijd hoort bij de redder ; de relay is de waarheid, ook na opnieuw verbinden of een herstart."""
    state = os.path.join(tmp, "rescue.json")
    limits = {"RESCUE_DELAY": 30.0, "STATE_SAVE_TICKS": 1}
    port = free_port()

    def join(name):
        player = Fake(port, password="")
        player.expect("WELCOME")
        player.send(f"NICK {name.encode().hex()}")
        return player

    def left(player, pid):
        """Laatst gemelde stand van de klok van pid."""
        player.pump(0.5)
        got = [int(l.split()[2]) for l in player.take(f"RCLK {pid} ")]
        return got[-1] if got else None

    relay = start_relay(port, state, limits=limits)
    try:
        a = join("Een")
        b = join("Twee")
        check("redden : bij binnenkomst staan beide klokken op 0",
              [left(p, q.pid) for p in (a, b) for q in (a, b)] == [0, 0, 0, 0])
        a.send("SAVED 12")
        got = b.expect("SAVED")
        check("redding doorgegeven aan de redder", got == f"SAVED {a.pid} 12", got)
        clocks = [left(p, b.pid) for p in (a, b)]
        check("de klok loopt bij de redder, en beiden zien hem", all(c is not None and 28 <= c <= 30 for c in clocks), str(clocks))
        check("de geredde kan zelf nog redden", left(a, a.pid) is None and left(b, a.pid) is None)
        b.send("SAVED 0")
        clocks = [left(p, a.pid) for p in (a, b)]
        check("andersom loopt een eigen klok", all(c is not None and 28 <= c <= 30 for c in clocks), str(clocks))

        b.close()
        a.expect("BYE")
        time.sleep(1.2)
        b = join("Twee")
        again = left(b, b.pid)
        check("opnieuw verbinden zet de klok niet terug", again is not None and 20 <= again <= 29, str(again))

        # Nieuwe lijn terwijl de oude nog openstaat : zelfde bijnaam twee keer, daarna weer uniek.
        ghost, b = b, join("Twee")
        b.pump(0.3)
        b.take("RCLK")
        ghost.close()
        again = left(b, b.pid)
        check("klok terug zodra de oude lijn weg is", again is not None and 15 <= again <= 29, str(again))
        time.sleep(0.6)
        for player in (a, b):
            player.close()
    finally:
        relay.kill()
        relay.wait()
    with open(state, encoding="utf-8") as f:
        text = f.read()
    check("geen bijnaam in het geheugenbestand", "Twee" not in text and "Twee".encode().hex() not in text and len(json.loads(text)["rescues"]) == 2, text)

    relay = start_relay(port, state, limits=limits)
    try:
        b = join("Twee")
        again = left(b, b.pid)
        check("herstart van de relay houdt de klok", again is not None and 10 <= again <= 28, str(again))
        other = join("Drie")
        check("een andere speler begint op 0", left(other, other.pid) == 0)
        b.close()
        other.close()
    finally:
        relay.kill()
        relay.wait()

    relay = start_relay(port, None, limits={"RESCUE_DELAY": 1.0})
    try:
        a, b = Fake(port, password=""), Fake(port, password="")
        a.send("SAVED 1")
        started = left(b, b.pid)
        time.sleep(0.8)
        b.send("NICK " + "Twee".encode().hex())
        check("na de wachttijd staat de klok op 0", started == 1 and left(a, b.pid) == 0)
        a.close()
        b.close()
    finally:
        relay.kill()
        relay.wait()


def busy_state_tests(tmp, check):
    """Een ander programma leest het bestand net bij het afsluiten : even wachten, en anders code 1 met het oude bestand heel."""
    for held, code in ((0.5, 0), (4.0, 1)):
        state = os.path.join(tmp, f"occupe{code}.json")
        with open(state, "w", encoding="utf-8") as f:
            f.write('{"flags": ["5ead8888"], "moon_flags": []}')
        port = free_port()
        relay = start_relay(port, state, limits={"STATE_SAVE_TICKS": 10**9}, shutdown_stdin=True)
        peers = []
        try:
            for _ in range(2):
                peers.append(Fake(port))
            a, b = peers
            a.send("FLAG 5ead9990 1")
            b.expect(f"FLAG {a.pid} 5ead9990")
            with open(state, encoding="utf-8"):
                relay.stdin.write(b"SHUTDOWN\r\n")
                relay.stdin.flush()
                end = time.monotonic() + held
                while time.monotonic() < end and relay.poll() is None:
                    time.sleep(0.02)
                during = relay.poll()
            result = relay.wait(timeout=5)
            with open(state, encoding="utf-8") as f:
                text = f.read()
            check(f"etat occupe {held} s a l'arret : {'sauve ensuite' if code == 0 else 'code 1, ancien etat intact'}",
                  result == code and during == (None if code == 0 else 1) and "5ead8888" in text
                  and ("5ead9990" in text) == (code == 0), f"{during} {result} {text}")
        finally:
            for peer in peers:
                peer.close()
            relay.stdin.close()
            if relay.poll() is None:
                relay.kill()
                relay.wait()


def host_tests(check):
    """Zonder host speelt een gast niet verder. De host is wie op de pc van de server speelt (127.0.0.1) ; 127.0.0.2 is een gast."""
    def join(port, source=None, cap=True):
        p = Fake(port, source=source, password="-")   # de mod antwoordt altijd ; zonder wachtwoord is alles goed
        p.expect("WELCOME")
        if cap:
            p.send("CAP HOST 1")
        return p

    port = free_port()
    output = tempfile.mktemp(suffix=".log")
    relay = start_relay(port, None, "--host-rule", "1", output=output)
    try:
        guest = join(port, "127.0.0.2")
        check("host : gast is er eerst, dan is de host er niet", guest.expect("HOST") == "HOST 2")
        old = join(port, "127.0.0.3", cap=False)
        host = join(port)
        check("host : speelt op de pc van de server, dus geen gast", host.expect("HOST") == "HOST 0")
        check("host : gast hoort dat hij er is", guest.expect("HOST") == "HOST 1")
        guest.pump(1.5)
        check("host : zonder plek (laden, titelscherm) is niet weg", not guest.take("HOST"))
        old.close()
        guest.pump(0.5)
        check("host : andere gast weg verandert niets", not guest.take("HOST"))
        host.close()
        check("host : weg, gast hoort het", guest.expect("HOST") == "HOST 2")
        host = join(port, cap=False)
        check("host : met een oude mod telt hij ook", guest.expect("HOST") == "HOST 1")
        guest.close()
        host.pump(0.5)
        check("host : gast weg, de host hoort niets", not host.take("HOST"))
        host.close()
        time.sleep(0.3)
    finally:
        relay.kill()
        relay.wait()
    with open(output, encoding="utf-8") as f:
        counts = [line.split()[-1] for line in f if " GUESTS " in line]
    check("host : aantal gasten in het log voor de launcher", counts == ["1", "2", "1", "0"], str(counts))
    os.remove(output)

    port = free_port()
    relay = start_relay(port, None)
    try:
        guest = join(port, "127.0.0.2")
        check("host : losse server zonder hostregel laat iedereen spelen", guest.expect("HOST") == "HOST 0")
        guest.close()
    finally:
        relay.kill()
        relay.wait()

    port = free_port()
    relay = start_relay(port, None, shutdown_stdin=True)
    try:
        guest = join(port, "127.0.0.2")
        check("host : door de launcher gestart geldt de regel vanzelf", guest.expect("HOST") == "HOST 2")
        guest.close()
    finally:
        relay.kill()
        relay.wait()

    port = free_port()
    relay = start_relay(port, None, "--host-rule", "1", "--host-address", "127.0.0.2")
    try:
        guest = join(port)
        check("host : proef, de speler op deze pc is de gast", guest.expect("HOST") == "HOST 2")
        host = join(port, "127.0.0.2")
        check("host : proef, de nep-host telt", guest.expect("HOST") == "HOST 1" and host.expect("HOST") == "HOST 0")
        guest.close()
        host.close()
    finally:
        relay.kill()
        relay.wait()


def seat_tests(check):
    """Hooguit twee spelers, en wie terugkomt krijgt altijd zijn plek."""
    def join(port, name, source=None):
        p = Fake(port, source=source)
        p.send("AUTH 0")
        p.expect("WELCOME")
        if name:
            p.send("NICK " + name.encode().hex())
        return p

    def inside(p, seconds=8.0):
        try:
            return p.expect("RULE FF", seconds) == "RULE FF 0"
        except (AssertionError, OSError):
            return False

    port = free_port()
    relay = start_relay(port, None, "--max-players", "2", limits={"SEAT_KEEP": 3.0})
    peers = []
    try:
        a, b = join(port, "Een"), join(port, "Twee", "127.0.0.2")
        peers += [a, b]
        check("vol : twee spelers komen binnen", inside(a) and inside(b))
        a.pump(0.3), b.pump(0.3)
        c = join(port, "Drie", "127.0.0.3")
        peers.append(c)
        c.send("HP 7 16")
        check("vol : de derde krijgt FULL en wordt afgesloten", c.expect("FULL") == "FULL 2" and c.closed(), str(c.lines))
        a.pump(0.3)
        check("vol : de anderen merken niets van de derde", not a.take("NICK 3") and not a.take("HP") and not a.take("BYE") and not a.take("CAP"), str(a.lines))
        d = join(port, None, "127.0.0.3")   # zonder bijnaam : na even wachten
        peers.append(d)
        check("vol : een derde zonder bijnaam ook", d.expect("FULL", 8) == "FULL 2")
        a.send("TPQ 1")
        check("twee spelers : bericht letterlijk gelijk", b.expect("TPQ") == "TPQ 1 1")

        # b valt weg zonder afscheid : de oude verbinding blijft open, hij komt terug vanaf een ander adres.
        time.sleep(3.2)
        a.send("HP 9 16")
        again = join(port, "Twee", "127.0.0.4")
        peers.append(again)
        again.send("HP 5 16")
        check("half open : zelfde bijnaam komt binnen", inside(again))
        check("half open : de oude verbinding is weg voor de ander", a.expect("BYE") == f"BYE {b.pid}")
        check("half open : wat hij tijdens het wachten stuurde komt aan", a.expect("HP") == f"HP {again.pid} 5 16")
        check("half open : bijnaam doorgegeven", a.expect(f"NICK {again.pid}").endswith("Twee".encode().hex()))

        # Meteen opnieuw verbinden (de oude lijn was net nog actief) : even wachten, dan binnen.
        again.send("HP 6 16")
        fast = join(port, "Twee", "127.0.0.4")
        peers.append(fast)
        check("half open : ook als de oude net nog iets stuurde", inside(fast))

        # Een ander op hetzelfde adres (huisgenoot) verdringt een stille speler niet.
        time.sleep(3.2)
        mate = join(port, "Huisgenoot", "127.0.0.4")
        peers.append(mate)
        check("zelfde adres, andere bijnaam : geen verdringing", mate.expect("FULL", 8) == "FULL 2" and not fast.closed(0.3))

        # Zonder bijnaam : het adres telt. Hij verbreekt net en komt meteen terug, daarna half open.
        fast.close()
        time.sleep(0.2)
        nameless = join(port, None, "127.0.0.4")
        peers.append(nameless)
        check("net weg : terug zonder bijnaam, zelfde adres, komt binnen", inside(nameless))
        time.sleep(3.2)
        nameless2 = join(port, None, "127.0.0.4")
        peers.append(nameless2)
        check("half open : zelfde adres zonder bijnaam komt binnen", inside(nameless2))

        # Netjes weg : de plek blijft even voor hem, een vreemde komt er pas daarna in.
        nameless2.close()
        time.sleep(0.2)
        e = join(port, "Drie", "127.0.0.3")
        peers.append(e)
        check("net weg : zijn plek blijft even vrij", e.expect("FULL", 8) == "FULL 2")
        back = join(port, "Twee", "127.0.0.4")
        peers.append(back)
        check("net weg : zelf mag hij er meteen in", inside(back))
        back.close()
        time.sleep(3.3)
        f = join(port, "Drie", "127.0.0.3")
        peers.append(f)
        check("daarna mag een ander erin", inside(f))

        # Zelfde bijnaam als iemand die gewoon speelt : geen verdringing.
        g = join(port, "Drie", "127.0.0.5")
        peers.append(g)
        refused = None
        for _ in range(80):
            f.send("HP 4 16")
            g.pump(0.1)
            refused = refused or next(iter(g.take("FULL")), None)
            if refused:
                break
        check("zelfde bijnaam als een actieve speler : geweigerd, niet verdrongen", refused == "FULL 2" and not f.closed(0.3))
    except (AssertionError, OSError) as exc:
        check("grens van twee spelers", False, f"{exc} (regel {exc.__traceback__.tb_lineno}, relay {'draait' if relay.poll() is None else 'gestopt'})")
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # Met wachtwoord : zelfde regels, en de proef van de launcher neemt geen plek in.
    port = free_port()
    relay = start_relay(port, None, "--max-players", "2", "--password", "geheim")
    peers = []
    try:
        probes = [Fake(port, version=None) for _ in range(3)]
        peers += probes
        a, b, c = (Fake(port, password="geheim") for _ in range(3))
        peers += [a, b, c]
        c.send("NICK " + "Drie".encode().hex())
        check("vol met wachtwoord : proefverbindingen tellen niet", inside(a) and inside(b))
        a.send("NICK " + "Een".encode().hex()), b.send("NICK " + "Twee".encode().hex())
    except (AssertionError, OSError) as exc:
        check("grens met wachtwoord", False, str(exc))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()

    # Drie spelers toegestaan : ontvanger achter persoonlijke berichten.
    port = free_port()
    relay = start_relay(port, None, "--max-players", "3", limits={"MANY_NEEDS_POPS": False})
    peers = []
    try:
        for name in ("Een", "Twee", "Drie"):
            peers.append(join(port, name))
            peers[-1].send("CAP POPS 2")   # een mod van voor V1.2 heeft maar een klok, en hoort hem dus alleen van zijn maat
            inside(peers[-1])
        a, b, c = peers
        check("drie spelers : iedereen krijgt CAP TO", all(p.expect("CAP TO") == "CAP TO 1" for p in peers))
        for line, got in (("TPQ 1", "TPQ 1 1"), ("TPR 1", "TPR 1 1"), ("GIVE 5 7 Item_Fruit_A 1 0 0 0", None), ("GIVR 5 6 1", "GIVR 1 5 6 1"),
                          ("GIVD 5 6 1", "GIVD 1 5 6 1")):
            verb = line.split()[0]
            a.send(f"{line} {c.pid}")
            c.pump(0.3), b.pump(0.3)
            mine = c.take(verb)
            check(f"{verb} : alleen de ontvanger, zonder zijn nummer", mine == [got or f"{verb} 1 {line.split(' ', 1)[1]}"] and not b.take(verb), str(mine))
        a.send("TPQ 2 9"), a.send(f"TPQ 2 {a.pid}"), a.send("TPQ 2 x")
        b.pump(0.3), c.pump(0.3)
        check("onbekende ontvanger : niet doorgegeven", not b.take("TPQ") and not c.take("TPQ"))
        a.send("TPR 0")
        check("zonder ontvanger (oudere mod) : naar iedereen", b.expect("TPR") == c.expect("TPR") == "TPR 1 0")
        b.take("RCLK"), c.take("RCLK")
        a.send(f"SAVED 12 {c.pid}")
        check("gered : alleen de redder hoort het", c.expect("SAVED") == "SAVED 1 12")
        clock = b.expect("RCLK").split()
        check("gered : de klok van de juiste redder loopt", clock[1] == str(c.pid) and int(clock[2]) > 0 and not b.take("SAVED"), str(clock))
    except (AssertionError, OSError) as exc:
        check("ontvanger bij drie spelers", False, str(exc))
    finally:
        for peer in peers:
            peer.close()
        relay.kill()
        relay.wait()


def return_tests(check):
    """Met zijn tweeen op een server voor vier : wie wegvalt en terugkomt is dezelfde speler, en geen enkele regel van hem gaat verloren."""
    still = "1 0 0 0 0 1 0 0 0 0 1 0"
    state = ["GEAR 00000001 0 0", f"WPN 2 00000002 {still}", f"VEH 1 {still}", f"HORS 1 0 0 0 0 {still}", "HP 5 16", "ACT 3"]

    def join(port, source, new):
        p = Fake(port, source=source)
        p.send("AUTH 0")
        p.expect("WELCOME")
        if new:
            p.send("CAP ROST 1\nCAP POPS 2")
        p.send("NICK " + (b"Een" if source == "127.0.0.1" else b"Twee").hex())
        for line in state:
            p.send(line)
        return p

    for new, mods in ((False, "mod van V1.1"), (True, "mod van nu")):
        port = free_port()
        relay = start_relay(port, None, "--max-players", "4")   # zoals de launcher hem start
        peers = []
        try:
            a, b = join(port, "127.0.0.1", new), join(port, "127.0.0.2", new)
            peers += [a, b]
            b.expect("RULE FF"), a.expect("ACT")
            for how in ("half open", "net weg"):
                if how == "half open":     # oude verbinding blijft open, hij komt terug vanaf een ander adres
                    time.sleep(3.2)
                else:
                    peers[-1].close()
                a.send("HP 9 16")
                a.pump(0.2)
                a.lines.clear()
                again = join(port, "127.0.0.4", new)
                peers.append(again)
                again.expect("RULE FF", 9)
                a.expect("ACT")
                missing = [line for line in state if f"{line.split()[0]} {again.pid} {line.split(' ', 1)[1]}" not in a.lines + [f"ACT {again.pid} 3"]]
                check(f"terug met zijn tweeen, {mods}, {how} : alles komt aan", not missing, f"{missing} {a.lines}")
                check(f"terug met zijn tweeen, {mods}, {how} : de ander merkt geen derde speler",
                      not any(line.startswith("POP ") for line in a.lines) and not again.closed(0.3), str(a.lines))
        except (AssertionError, OSError) as exc:
            check(f"terug met zijn tweeen, {mods}", False, str(exc))
        finally:
            for peer in peers:
                peer.close()
            relay.kill()
            relay.wait()


def mate_tests(check):
    """--mates 1 : drie en vier spelers, ieder ziet er een als partner ; de wereld is van iedereen."""
    port = free_port()
    relay = start_relay(port, None, "--max-players", "4", "--mates", "1", limits={"MATE_HOLD": 0.5, "MATE_PIN": 3.0, "MANY_NEEDS_POPS": False})
    peers = []
    still = "1 0 0 0 0 1 0 0 0 0 1 0"

    def join(name):
        p = Fake(port)
        p.send("AUTH 0")
        p.expect("WELCOME")
        p.send("NICK " + name.encode().hex())
        p.expect("RULE FF", 8.0)
        peers.append(p)
        return p

    def at(p, x, scene="MainField"):
        p.send(f"MTX 1 0 0 {x} 0 1 0 0 0 0 1 0 0 {scene}")

    def settle(seconds=1.4):
        end = time.time() + seconds
        while time.time() < end:
            for p in peers:
                p.pump(0.05)

    def clear():
        for p in peers:
            p.pump(0.1)
            p.lines.clear()

    def senders(p, verb):
        return {line.split()[1] for line in p.take(verb + " ")}

    try:
        a, b, c = join("Een"), join("Twee"), join("Drie")
        at(a, 0), at(b, 100), at(c, 1000)
        c.send("GEAR 1a2b3c4d 0 0"), b.send("GEAR 5a2b3c4d 0 0"), b.send("WPN 2 0badf00d " + " ".join(["0.100"] * 12))
        b.send(f"VEH 1 {still}")
        settle()
        clear()
        for p, x in ((a, 0), (b, 100), (c, 1000)):
            at(p, x), p.send("HP 8 16"), p.send("ACT 3")
        settle(0.6)
        got = {p.pid: (senders(p, "MTX"), senders(p, "HP"), senders(p, "ACT")) for p in peers}
        one = {str(a.pid)}, {str(b.pid)}
        check("maat : ieder krijgt poses, leven en acties van een speler, de dichtstbijzijnde",
              got == {a.pid: (one[1],) * 3, b.pid: (one[0],) * 3, c.pid: (one[1],) * 3}, str(got))

        # De wereld blijft van iedereen.
        c.send("FLAG 5ead9990 1"), c.send("LIFE cafe0001 40"), c.send("ODEL cafe0002")
        settle(0.6)
        check("maat : vlaggen, vijandleven en kapotte spullen gaan naar iedereen",
              all(senders(p, verb) == {str(c.pid)} for p in (a, b) for verb in ("FLAG", "LIFE", "ODEL")), f"{a.lines} {b.lines}")
        c.send("BRND 1 1 3 0 MainField")
        check("maat : brandend gras van een ander komt op naam van de maat",
              a.expect("BRND") == f"BRND {b.pid} 1 1 3 0 MainField" and b.expect("BRND") == f"BRND {a.pid} 1 1 3 0 MainField")
        b.send("BRND 1 1 1 0 MainField")
        check("maat : van de maat zelf onder zijn eigen nummer", a.expect("BRND").split()[1] == str(b.pid))

        # c komt veel dichter bij a : a wisselt, met alles wat bij c hoort en zonder de resten van b.
        clear()
        at(c, 5), at(a, 0), at(b, 100)
        settle()
        lines = list(a.lines)
        first = next((i for i, line in enumerate(lines) if line.startswith(f"MTX {c.pid} ")), 99)
        gear = next((i for i, line in enumerate(lines) if line.startswith(f"GEAR {c.pid} 1a2b3c4d")), -1)
        check("wissel : eerst de plek, dan de kleding van de nieuwe maat", first < gear, str(lines))
        check("wissel : zijn naam", f"NICK {c.pid} {'Drie'.encode().hex()}" in lines, str(lines))
        check("wissel : wapen en motor van de vorige gaan uit", any(line.startswith(f"WPN {c.pid} 2 00000000 ") for line in lines)
              and any(line.startswith(f"VEH {c.pid} 0 ") for line in lines), str(lines))
        check("wissel : niemand is weg", not any(line.startswith("BYE") for line in lines))

        # Bijna even ver : niet heen en weer.
        clear()
        for x in (6, 4, 6, 4):
            at(c, x), at(b, 5), at(a, 0)
            settle(0.6)
        check("even ver : a houdt zijn maat", senders(a, "MTX") == {str(c.pid)}, str(a.lines))

        # Andere scene : wie hier is gaat voor.
        at(c, 1, "CDungeon/Dungeon001"), at(b, 900), at(a, 0)
        settle()
        clear()
        at(b, 900), at(c, 1, "CDungeon/Dungeon001")
        settle(0.5)
        check("andere scene : de speler in dezelfde wereld gaat voor", senders(a, "MTX") == {str(b.pid)})

        # Een vraag van c aan a : die twee worden even elkaars maat, ook al is b dichterbij.
        at(c, 3000), at(a, 0), at(b, 50)
        settle()
        clear()
        c.send(f"TPQ 1 {a.pid}")
        settle(0.5)
        place = [i for i, line in enumerate(a.lines) if line.startswith(f"MTX {c.pid} ")]
        asked = [i for i, line in enumerate(a.lines) if line == f"TPQ {c.pid} 1"]
        check("vraag : a kent c eerst, dan pas komt de vraag", bool(place and asked) and place[0] < asked[0], str(a.lines))
        clear()
        b.send(f"TPQ 1 {a.pid}")
        check("vraag : een derde krijgt nee zolang dat loopt", b.expect("TPR") == f"TPR {a.pid} 0")
        a.pump(0.3)
        check("vraag : en a merkt daar niets van", not a.take("TPQ"), str(a.lines))
        b.send(f"GIVE 7 7 Item_Fruit_A 1 0 0 0 {a.pid}")
        check("gift : zelfde, het voorwerp blijft bij de gever", b.expect("GIVR") == f"GIVR {a.pid} {b.pid} 7 0" and not a.take("GIVE"))
        a.send(f"TPR 1 {c.pid}")
        check("vraag : het antwoord komt aan", c.expect("TPR") == f"TPR {a.pid} 1")
        settle(3.6)
        at(a, 0), at(b, 50), at(c, 3000)
        settle()
        clear()
        at(b, 50), at(c, 3000)
        settle(0.5)
        check("vraag : daarna weer de dichtstbijzijnde", senders(a, "MTX") == {str(b.pid)})

        # Vierde speler, en iemand die weggaat.
        d = join("Vier")
        for _ in range(3):
            at(a, 0), at(b, 50), at(c, 3000), at(d, 3010)
            settle(0.6)
        clear()
        at(a, 0), at(b, 50), at(c, 3000), at(d, 3010)
        settle(0.5)
        pairs = {p.pid: senders(p, "MTX") for p in peers}
        check("vier spelers : twee paren", pairs == {a.pid: {str(b.pid)}, b.pid: {str(a.pid)}, c.pid: {str(d.pid)}, d.pid: {str(c.pid)}}, str(pairs))
        clear()
        gone = d.pid
        d.close()
        peers.remove(d)
        settle(1.4)
        check("weg : alleen zijn maat hoort het", c.take("BYE") == [f"BYE {gone}"] and not a.take("BYE") and not b.take("BYE"))
        at(b, 50), at(c, 3000), at(a, 0)
        settle(0.5)
        check("weg : zijn maat krijgt een nieuwe", len(senders(c, "MTX")) == 1)
    except (AssertionError, OSError) as exc:
        check("maat kiezen", False, str(exc))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def pop_tests(check):
    """Drie en vier spelers met CAP POPS : iedereen ziet iedereen, en met zijn tweeen verandert er niets."""
    port = free_port()
    relay = start_relay(port, None, "--max-players", "4", limits={"MATE_HOLD": 0.5, "OLD_MOD_WAIT": 1.5, "SEAT_KEEP": 1.0, "MATE_DEMO": 1.0})
    peers, where = [], {}
    still = "1 0 0 0 0 1 0 0 0 0 1 0"

    def join(name, new=True, seconds=8.0):
        p = Fake(port, source=names[name])
        p.send("AUTH 0")
        p.expect("WELCOME")
        p.send("CAP ROST 1")
        if new:
            p.send("CAP POPS 2")
        p.send("NICK " + name.encode().hex())
        p.expect("RULE FF", seconds)
        peers.append(p)
        p.send("GEAR 0000000%d 0 0" % len(peers)), p.send(f"WPN 2 0000000{len(peers)} {still}")
        return p

    def settle(seconds=0.6):
        end = time.time() + seconds
        while time.time() < end:
            for p in peers:
                x, scene = where[p.pid]
                p.send(f"MTX 1 0 0 {x} 0 1 0 0 0 0 1 0 0 {scene}")
                p.pump(0.05)

    def clear():
        for p in peers:
            p.pump(0.1)
            p.lines.clear()

    def seen(p):
        """Wie p als maat ziet en wie als extra pop."""
        return ({int(line.split()[1]) for line in p.lines if line.startswith("MTX ")},
                {int(line.split()[2]) for line in p.lines if line.startswith("POP MTX ")})

    names = {"Host": "127.0.0.1", "Anna": "127.0.0.2", "Bram": "127.0.0.3", "Cas": "127.0.0.4", "Oud": "127.0.0.5"}
    try:
        a = join("Host")
        b = join("Anna")
        where |= {a.pid: (0, "MainField"), b.pid: (3000, "MainField")}
        a.send("ACT 3")
        settle()
        check("poppen, twee spelers : gewone regels en geen POP", seen(a) == ({b.pid}, set()) and seen(b) == ({a.pid}, set())
              and b.take("ACT") == [f"ACT {a.pid} 3"] and not any(line.startswith("POP") for p in peers for line in p.lines))
        check("poppen, twee spelers : kleding komt een keer, niets wordt gewist", a.take("GEAR") == [f"GEAR {b.pid} 00000002 0 0"], str(a.lines))

        clear()
        a.send("DEMO Demo001_0 Start"), a.send(f"BOMB 0 1 5 {still} 0 MainField"), a.send("SWAI 1a2b3c4d 1 9")
        settle(0.3)
        got = [line for line in b.lines if not line.startswith("MTX ")]
        check("poppen, twee spelers : filmpje, bom en schakelaar zonder iets extra's", got == [f"DEMO {a.pid} Demo001_0 Start",
              f"BOMB {a.pid} 0 1 5 {still} 0 MainField", f"SWAI {a.pid} 1a2b3c4d 1 9 MainField"], str(got))

        # Een mod van voor V1.2 als derde : een duidelijke melding, geen half meedoen.
        clear()
        try:
            join("Oud", new=False, seconds=4.0)
            check("oude mod als derde : geweigerd", False)
        except (AssertionError, OSError):
            pass
        old = Fake(port, source=names["Oud"])
        old.send("AUTH 0"), old.send("CAP ROST 1"), old.send("NICK " + "Oud".encode().hex())
        shut = old.closed(5.0)
        check("oude mod als derde : andere versie en de lijn gaat dicht", shut and f"HELLO {old.pid} {VERSION + 1}" in old.lines
              and not any(line.startswith("RULE") for line in old.lines), str(old.lines))
        old.close()
        a.pump(0.2)
        check("oude mod als derde : de anderen merken er niets van", not a.take("SEAT") and not a.take("BYE"), str(a.lines))

        # De derde : ieder ziet er twee, een gewoon en een als pop, met kleding en wapen.
        c = join("Bram")
        where[c.pid] = (50, "MainField")
        clear()
        settle(1.5)
        got = {p.pid: seen(p) for p in peers}
        check("drie spelers : ieder ziet de twee anderen", all(m | x == {q.pid for q in peers if q is not p} and len(m) >= 1
              for p in peers for m, x in [got[p.pid]]), str(got))
        settle(0.3)
        clear()
        settle(0.5)
        got = {p.pid: seen(p) for p in peers}
        check("drie spelers : een maat en een pop, nooit dezelfde", all(len(m) == 1 and len(x) == 1 and not m & x for m, x in got.values()), str(got))
        d = join("Cas")
        where[d.pid] = (60, "MainField")
        clear()
        settle(1.5)
        firsts = {}
        for i, line in enumerate(a.lines):
            if line.startswith("POP "):
                firsts.setdefault((int(line.split()[2]), line.split()[1]), i)
        pops = {pid for pid, verb in firsts}
        check("vier spelers : een pop begint met zijn plek, dan kleding en wapen", d.pid in pops and
              firsts[d.pid, "MTX"] < firsts[d.pid, "GEAR"] < 9999 and firsts[d.pid, "MTX"] < firsts[d.pid, "WPN"], str(firsts))
        clear()
        settle(0.5)
        got = {p.pid: seen(p) for p in peers}
        check("vier spelers : ieder ziet de drie anderen, elk op een manier",
              all(len(m) == 1 and len(x) == 2 and not m & x for m, x in got.values()), str(got))

        # Actie, leven, paard : van iedereen, bij ieder een keer.
        clear()
        d.send("ACT 5"), d.send("HP 8 16"), d.send(f"HORS 1 0 0 0 0 {still}"), d.send(f"HPRK 1 0 0 0 0 {still} MainField"), d.send(f"HPR2 1 3c 0 0 0 {still} MainField")
        settle(0.4)
        ok = all(len([line for line in p.lines if line.removeprefix("POP ").startswith(f"{verb} {d.pid} ")]) == 1
                 for p in (a, b, c) for verb in ("ACT", "HP", "HORS", "HPRK", "HPR2"))
        check("vier spelers : actie, leven en paard komen bij ieder een keer aan", ok, str([p.lines for p in (a, b, c)]))

        # Bom, ijs, kampvuur, schakelaar en vuur : bij iedereen, met het echte nummer (de mod houdt ze per speler uit elkaar).
        clear()
        for line in (f"BOMB 0 1 5 {still} 0 MainField", f"ICE 1 7 1 {still} MainField", "CAMP 2 3 2 1 2 3 MainField",
                     "SWAI 1a2b3c4d 1 9", "FIRE 0 1 2 3 MainField", f"RUNE 1 1a2b3c4d 100 {still} MainField"):
            d.send(line)
        settle(0.4)
        ok = all([line.split()[1] for line in p.take(verb)] == [str(d.pid)] for p in (a, b, c)
                 for verb in ("BOMB", "ICE", "CAMP", "SWAI", "FIRE", "RUNE"))
        check("vier spelers : bom, ijs, kampvuur, schakelaar, vuur en rune van iedereen, op eigen naam", ok, str([p.lines for p in (a, b, c)]))
        clear()
        a.send(f"ICEX {d.pid} 1 7 MainField"), a.send(f"CAMX {d.pid} 2 3 0 MainField")
        settle(0.3)
        check("vier spelers : een vraag over ijs of kampvuur alleen bij de maker", len(d.take("ICEX")) == len(d.take("CAMX")) == 1
              and not any(p.take(verb) for p in (b, c) for verb in ("ICEX", "CAMX")))

        # Filmpje : de mod speelt het alleen mee met zijn maat, dus die wordt hij eerst, bij iedereen.
        for who, others in ((c, (a, b, d)), (d, (a, b, c))):
            clear()
            who.send("DEMO Demo001_0 Start")
            settle(0.4)
            ok = True
            for p in others:
                at = next((i for i, line in enumerate(p.lines) if line.startswith(f"DEMO {who.pid} ")), -1)
                before = [line.split()[1] for line in p.lines[:max(at, 0)] if line.startswith("MTX ")]
                now = seen(p)[0]
                ok &= at >= 0 and len(now) <= 2 and [line.split()[1] for line in p.lines if line.startswith("MTX ")][-1] == str(who.pid)
                ok &= not before or before[-1] == str(who.pid)
            check("vier spelers : wie een filmpje krijgt is dan ieders maat", ok, str([p.lines for p in others]))
            settle(1.2)
        clear()
        c.send("DEMO Demo001_0 Start"), settle(0.2), b.send("DEMO Demo002_0 Start")
        settle(0.3)
        last = [line.split()[1] for line in a.lines if line.startswith("MTX ")][-1]
        check("vier spelers : een tweede filmpje haalt niemand uit het eerste", last == str(c.pid) and len(a.take("DEMO")) == 2, str(a.lines))
        settle(1.2)

        # Wereld : precies een keer bij ieder ander, ook als twee het tegelijk melden.
        clear()
        a.send("FLAG 5ead9991 1"), c.send("FLAG 5ead9991 1"), d.send("LIFE cafe0003 12")
        settle(0.5)
        flags = [len([line for p2 in [p] for line in p2.lines if line.startswith("FLAG ") and "5ead9991" in line]) for p in peers]
        check("vier spelers : een vlag (Korok, schrijn, quest) komt bij ieder hooguit een keer", sum(flags) == 3 and max(flags) == 1, str(flags))
        check("vier spelers : vijandleven bij alle anderen", all(len(p.take("LIFE")) == 1 for p in (a, b, c)) and not d.take("LIFE"))

        # Maat blijft als hij in de buurt is : anders springt de gewone pop steeds over.
        mate = {p.pid: next(iter(seen(p)[0])) for p in peers if seen(p)[0]}
        where[a.pid], where[b.pid], where[c.pid], where[d.pid] = (0, "MainField"), (70, "MainField"), (50, "MainField"), (5, "MainField")
        settle(1.0)
        clear()
        where[c.pid], where[d.pid] = (5, "MainField"), (50, "MainField")
        settle(1.5)
        clear()
        settle(0.4)
        first = seen(a)[0]
        where[c.pid], where[d.pid] = (50, "MainField"), (5, "MainField")
        settle(1.5)
        clear()
        settle(0.4)
        check("maat : wisselt niet zolang hij binnen 100 m is", seen(a)[0] == first and len(first) == 1, f"{mate} {first} {seen(a)}")

        # Een schrijn in : zijn pop weg, en weer terug met alles erbij.
        other = next(p for p in (b, c, d) if p.pid not in first)
        where[other.pid] = (1, "CDungeon/Dungeon001")
        clear()
        settle(0.6)
        check("andere scene : POP BYE, daarna geen regels meer", f"POP BYE {other.pid}" in a.lines and not a.lines[-1].startswith(f"POP MTX {other.pid}")
              and any(line.startswith(f"SPOT {other.pid} ") for line in a.lines), str(a.lines[:9]))
        where[other.pid] = (20, "MainField")
        clear()
        settle(0.6)
        check("terug in de scene : plek en kleding opnieuw", any(line.startswith(f"POP GEAR {other.pid} ") for line in a.lines))

        # Redden : de klok van elke speler is bij iedereen bekend, en alleen de redder moet wachten.
        clear()
        a.send(f"SAVED 12 {c.pid}")
        settle(0.5)
        clocks = {p.pid: {line.split()[1]: int(line.split()[2]) for line in p.take("RCLK")} for p in peers}
        check("redden : ieder hoort dat juist de redder moet wachten", all(set(k) == {str(c.pid)} and k[str(c.pid)] > 100 for k in clocks.values()), str(clocks))
        check("redden : alleen de redder krijgt SAVED", len(c.take("SAVED")) == 1 and not b.take("SAVED") and not d.take("SAVED"))

        # Uitvallen en terugkomen, zelfde nummer ; een vijfde past er niet bij.
        number = next(int(line.split()[2]) for line in reversed(b.take("SEAT") or [f"SEAT {d.pid} 4 -"]) if line.split()[1] == str(d.pid))
        gone = d.pid
        d.close()
        peers.remove(d)
        settle(0.6)
        check("uitvallen : iedereen hoort dat hij weg is", all(f"SEAT {gone} 0 -" in p.lines for p in peers))
        d = join("Cas")
        where[d.pid] = (5, "MainField")
        clear()
        settle(1.2)
        check("terugkomen : iedereen ziet hem weer", all(d.pid in seen(p)[0] | seen(p)[1] for p in (a, b, c)))
        a.send("CAP ROST 1")
        check("terugkomen : zelfde nummer", any(line.startswith(f"SEAT {d.pid} {number} ") for line in [a.expect(f"SEAT {d.pid}")]))
        try:
            join("Oud", seconds=3.0)
            check("vijfde speler : de server is vol", False)
        except (AssertionError, OSError) as exc:
            check("vijfde speler : de server is vol", "FULL 4" in str(exc), str(exc))
    except (AssertionError, OSError, StopIteration) as exc:
        check("poppen", False, repr(exc))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def group_tests(check):
    """Vier spelers in twee groepjes (veld en schrijn, of 3 km uit elkaar) : elk groepje speelt samen door, en iedereen kan bij iedereen."""
    port = free_port()
    relay = start_relay(port, None, "--max-players", "4", limits={"MATE_HOLD": 0.5, "MATE_PIN": 2.0, "TPQ_REPEAT_S": 0.2, "GIVE_REPEAT_S": 0.2})
    still = "1 0 0 0 0 1 0 0 0 0 1 0"
    sword = "0 Weapon_Sword_044 1 3600 0 0"
    shrine = "CDungeon/Dungeon001"
    peers, where = [], {}

    def settle(seconds=0.6):
        end = time.time() + seconds
        while time.time() < end:
            for p in peers:
                x, scene = where[p.pid]
                p.send(f"MTX 1 0 0 {x} 0 1 0 0 0 0 1 0 0 {scene}")
                p.pump(0.05)

    def clear():
        for p in peers:
            p.pump(0.1)
            p.lines.clear()

    def mates():
        clear()
        settle(0.5)
        return {p.pid: {int(line.split()[1]) for line in p.take("MTX ")} for p in peers}

    def world(p, scene):
        """Alles wat p in de wereld doet en een ander moet zien of horen."""
        for line in (f"BOMB 0 1 5 {still} 0 {scene}", f"ICE 1 7 1 {still} {scene}", f"CAMP 2 3 2 1 2 3 {scene}", "SWAI 1a2b3c4d 1 9",
                     f"FIRE 0 1 2 3 {scene}", f"RUNE 1 1a2b3c{p.pid:02x} 100 {still} {scene}", "LIFE cafe0003 12", "GDRP 7 Weapon_Sword_044 1 1 2 3"):
            p.send(line)

    verbs = ("BOMB", "ICE", "CAMP", "SWAI", "FIRE", "RUNE", "LIFE", "GDRP")

    def from_who(p):
        return {verb: [int(line.split()[1]) for line in p.take(verb + " ")] for verb in verbs}

    try:
        for n in range(1, 5):
            p = Fake(port, source=f"127.0.0.{n}")
            p.send("AUTH 0")
            p.expect("WELCOME")
            p.send("CAP ROST 1"), p.send("CAP POPS 2"), p.send("NICK " + f"Speler{n}".encode().hex()), p.send(f"PROF {n:032x}"), p.send("CAP MAIL 1")
            p.expect("RULE FF", 8.0)
            peers.append(p)
            where[p.pid] = (n, "MainField")
        a, b, c, d = peers
        couple = {a.pid: {b.pid}, b.pid: {a.pid}, c.pid: {d.pid}, d.pid: {c.pid}}

        for name, places in (("veld en schrijn", ((0, "MainField"), (5, "MainField"), (0, shrine), (5, shrine))),
                             ("3 km uit elkaar", ((0, "MainField"), (5, "MainField"), (3000, "MainField"), (3005, "MainField")))):
            where |= {p.pid: place for p, place in zip(peers, places)}
            settle(1.6)
            got = mates()
            check(f"groepjes, {name} : ieder heeft zijn buurman als maat", got == couple, str(got))
            clear()
            world(a, where[a.pid][1]), world(d, where[d.pid][1])
            settle(0.5)
            together = where[a.pid][1] == where[d.pid][1]
            want = {a: [d] if together else [], b: [a, d] if together else [a], c: [a, d] if together else [d], d: [a] if together else []}
            seen = {p.pid: from_who(p) for p in peers}
            check(f"groepjes, {name} : bom, ijs, vuur, rune, schakelaar, leven en voorwerp bij wie er is, een keer",
                  all(sorted(who) == sorted(q.pid for q in want[p]) for p in peers for who in seen[p.pid].values()), str(seen))

            # Vraag, uitnodiging, gift en redding : van ieder naar ieder, ook naar het andere groepje, en bij niemand anders.
            asked = given = saved = True
            for i, p in enumerate(peers):
                for j, q in enumerate(peers):
                    if p is q:
                        continue
                    settle(0.25)
                    clear()
                    give = 64 * (100 + 16 * i + 4 * j + (0 if together else 1))
                    p.send(f"TPQ {1 + j % 2} {q.pid}"), p.send(f"GIVE {give} {sword} {q.pid}"), p.send(f"SAVED 12 {q.pid}")
                    settle(0.25)
                    hits = {verb: [r.pid for r in peers for line in r.lines if line.startswith(f"{verb} {p.pid} ")] for verb in ("TPQ", "GIVE", "SAVED")}
                    asked &= hits["TPQ"] == [q.pid]
                    given &= hits["GIVE"] == [q.pid]
                    saved &= hits["SAVED"] == [q.pid]
                    q.send(f"GIVR {p.pid} {give} 0 {p.pid}")
            check(f"groepjes, {name} : ieder kan ieder vragen voor een reis", asked)
            check(f"groepjes, {name} : ieder kan ieder iets geven", given)
            check(f"groepjes, {name} : ieder kan ieder redden", saved)
            settle(2.2)

        # Vast aan iemand in het andere groepje (reis) : wat zijn buurman doet blijft komen.
        where |= {a.pid: (0, "MainField"), b.pid: (5, "MainField"), c.pid: (0, shrine), d.pid: (5, shrine)}
        settle(1.6)
        a.send(f"MATE {c.pid} 2")
        settle(0.3)
        clear()
        world(b, "MainField")
        b.send("ACT 5")
        settle(0.4)
        got = from_who(a)
        check("groepjes : op weg naar een ander, en de buurman blijft te zien", all(who == [b.pid] for who in got.values())
              and a.take("POP ACT") == [f"POP ACT {b.pid} 5"], f"{got} {a.lines[:6]}")
        where[a.pid] = (3, shrine)
        clear()
        settle(0.8)
        clear()
        settle(0.4)
        both = {int(line.split()[1]) for line in a.lines if line.startswith("MTX ")} | {int(line.split()[2]) for line in a.lines if line.startswith("POP MTX ")}
        check("groepjes : aangekomen ziet hij het andere groepje", both == {c.pid, d.pid}, str(both))
        clear()
        settle(0.3)
        check("groepjes : wie alleen achterblijft krijgt geen poppen", not any(line.startswith("POP MTX") for line in b.lines), str(b.lines[:4]))
        clear()
        b.send("FLAG 5ead9992 1")
        settle(0.4)
        check("groepjes : wat een ander ver weg opent, telt voor iedereen", all(len(p.take("FLAG ")) == 1 for p in (a, c, d)))
    except (AssertionError, OSError) as exc:
        check("groepjes", False, repr(exc))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def choose_tests(check):
    """Aan wie (CAP ROST 1) : vragen en giften gaan naar de gekozen speler, ook als die niemands maat is."""
    port = free_port()
    relay = start_relay(port, None, "--max-players", "4", "--mates", "1", limits={"MATE_HOLD": 0.3, "TPQ_REPEAT_S": 30.0, "MANY_NEEDS_POPS": False})
    peers = []
    sword = "0 Weapon_Sword_044 1 3600 0 0"

    def join(n, cap=True):
        p = Fake(port)
        p.send("AUTH 0")
        p.expect("WELCOME")
        if cap:
            p.send("CAP ROST 1")
        p.send(f"NICK {b'Speler'.hex()}3{n}")
        p.send(f"PROF {n:032x}")
        p.send("CAP MAIL 1")
        p.expect("RULE FF", 8.0)
        peers.append(p)
        return p

    def settle(seconds=0.5):
        """Iedereen blijft op zijn plek staan ; daarna staat in lines wat er binnenkwam."""
        end = time.time() + seconds
        while time.time() < end:
            for p in peers:
                p.send(f"MTX 1 0 0 {where[p.pid]} 0 1 0 0 0 0 1 0 0 MainField")
                p.pump(0.05)

    def clear():
        for p in peers:
            p.pump(0.1)
            p.lines.clear()

    def mate(p):
        p.pump(0.05)
        p.lines.clear()
        settle(0.4)
        return {int(line.split()[1]) for line in p.take("MTX ")}

    where = {}
    try:
        a, b, c = join(1), join(2), join(3)
        where |= {a.pid: 0, b.pid: 20, c.pid: 3000}
        settle(1.5)
        check("aan wie : a en b zijn elkaars maat", mate(a) == {b.pid} and mate(b) == {a.pid})

        # Twee vragen tegelijk, een van iemand die niet de maat is.
        clear()
        b.send(f"TPQ 1 {a.pid}"), c.send(f"TPQ 2 {a.pid}")
        settle()
        check("aan wie : twee vragen tegelijk komen allebei aan", sorted(a.take("TPQ")) == sorted([f"TPQ {b.pid} 1", f"TPQ {c.pid} 2"]))
        check("aan wie : niemand krijgt vanzelf nee", not b.take("TPR") and not c.take("TPR"))
        check("aan wie : de vraag wisselt geen maten", mate(a) == {b.pid} and mate(b) == {a.pid})
        a.send(f"TPR 1 {c.pid}")
        settle()
        check("aan wie : alleen de vrager hoort het antwoord", c.take("TPR") == [f"TPR {a.pid} 1"] and not b.take("TPR"))
        c.send(f"TPQ 2 {a.pid}"), b.send(f"TPQ 1 {a.pid}")
        settle()
        check("aan wie : het antwoord aan c maakt de vraag van b niet nieuw", a.take("TPQ") == [f"TPQ {c.pid} 2"], str(a.lines))

        # Twee giften tegelijk aan dezelfde speler, met hetzelfde nummer.
        clear()
        b.send(f"GIVE 640 {sword} {a.pid}"), c.send(f"GIVE 640 {sword} {a.pid}")
        settle()
        check("geven : twee gevers met hetzelfde nummer", sorted(a.take("GIVE")) == sorted(f"GIVE {p.pid} 640 {sword}" for p in (b, c)))
        a.send(f"GIVR {c.pid} 640 1 {c.pid}"), a.send(f"GIVR {b.pid} 640 0 {b.pid}")
        settle()
        check("geven : elk zijn eigen antwoord", c.take("GIVR") == [f"GIVR {a.pid} {c.pid} 640 1"] and b.take("GIVR") == [f"GIVR {a.pid} {b.pid} 640 0"])
        b.send("GIVO 640"), c.send("GIVO 640")
        settle()
        got, taken = a.take("MAIL"), c.take("MAIL")
        check("geven : precies een zwaard, van c", len(got) == 1 and f" GIVX {c.pid} " in got[0] and len(taken) == 1 and " GIVT " in taken[0], f"{got} {taken}")
        check("geven : de geweigerde houdt het zijne", b.take("GIVF") == ["GIVF 640"] and not b.take("MAIL"))

        # De maat wisselt tussen aanbod en besluit.
        b.send(f"GIVE 704 {sword} {c.pid}")
        c.expect("GIVE")
        a.send(f"MATE {c.pid} 5")
        settle(0.3)
        check("reis : a ziet nu c", mate(a) == {c.pid})
        check("reis : b houdt zijn maat", mate(b) == {a.pid})
        clear()
        c.send(f"GIVR {b.pid} 704 1 {b.pid}")
        b.expect("GIVR")
        b.send("GIVO 704")
        check("geven : gaat door na een maatwissel", " GIVX " in c.expect("MAIL") and " GIVT " in b.expect("MAIL"))
        for bad in ("MATE 0 5", f"MATE {a.pid} 5", "MATE 99 5", f"MATE {b.pid} 0", f"MATE {b.pid} 9999", f"MATE {b.pid} x", "MATE"):
            a.send(bad)
        check("reis : foute regels doen niets", mate(a) == {c.pid})

        # Ontvanger valt weg na zijn ja : het voorwerp wacht op hem.
        b.send(f"GIVE 768 {sword} {c.pid}")
        c.expect("GIVE")
        c.send(f"GIVR {b.pid} 768 1 {b.pid}")
        b.expect("GIVR")
        gone = c.pid
        c.close(), peers.remove(c)
        b.expect(f"SEAT {gone} 0")
        b.send("GIVO 768")
        check("weg na zijn ja : de gever geeft het af", " GIVT " in b.expect("MAIL"))
        c = join(3)
        where[c.pid] = 3000
        c.pump(1.5)
        mail = [line for line in c.take("MAIL") if f" 768 {sword}" in line]
        check("weg na zijn ja : hij krijgt het een keer als hij terug is", len(mail) == 1 and " GIVX " in mail[0], str(mail))

        # Een oude mod kent maar een partner : dan worden die twee nog elkaars maat.
        d = join(4, cap=False)
        where[d.pid] = 6000
        settle(0.8)
        clear()
        b.send(f"TPQ 1 {d.pid}")
        settle()
        place = [i for i, line in enumerate(d.lines) if line.startswith(f"MTX {b.pid} ")]
        asked = [i for i, line in enumerate(d.lines) if line == f"TPQ {b.pid} 1"]
        check("oude mod : wordt eerst de maat van de vrager", bool(place and asked) and place[0] < asked[0], str(d.lines[:5]))
        a.send(f"GIVE 832 {sword} {d.pid}")
        settle()
        check("oude mod : is hij bezig, dan blijft de gift bij de gever", a.take("GIVR") == [f"GIVR {d.pid} {a.pid} 832 0"] and not d.take("GIVE"))
    except (AssertionError, OSError) as exc:
        check("aan wie", False, str(exc))
    finally:
        for p in peers:
            p.close()
        relay.kill()
        relay.wait()


def number_tests(tmp, check):
    """Vaste spelernummers (CAP ROST 1) en de plek van wie niet je maat is (SPOT)."""
    state = os.path.join(tmp, "nummers.json")
    names = {"Host": "127.0.0.1", "Anna": "127.0.0.2", "Bram": "127.0.0.3", "Cas": "127.0.0.4"}
    peers = []

    def join(name, port, cap=True, nick=True, save=None):
        p = Fake(port, source=names[name], password="-")
        p.expect("WELCOME")
        if cap:
            p.send("CAP ROST 1")
        if save:
            p.send("PROF " + save)
        if nick:
            p.send("NICK " + name.encode().hex())
        peers.append(p)
        return p

    def seats(p, seconds=0.5):
        """{verbinding: (nummer, bijnaam)} volgens wat p hoorde ; de laatste regel telt."""
        p.pump(seconds)
        got = {}
        for line in p.take("SEAT "):
            _, pid, n, nick = line.split()
            got[int(pid)] = (int(n), "" if nick == "-" else bytes.fromhex(nick).decode())
        return got

    def stop(relay):
        for p in peers:
            p.close()
        peers.clear()
        relay.kill()
        relay.wait()

    four = ("--max-players", "4", "--mates", "1", "--host-rule", "1")
    port = free_port()
    relay = start_relay(port, state, *four, limits={"MANY_NEEDS_POPS": False})
    try:
        # Eerst twee gasten, dan pas de host : die is toch P1.
        anna = join("Anna", port)
        check("nummers : een gast is nooit P1, ook niet als hij er het eerst is", seats(anna) == {anna.pid: (2, "Anna")})
        bram = join("Bram", port)
        host = join("Host", port)
        want = {anna.pid: (2, "Anna"), bram.pid: (3, "Bram"), host.pid: (1, "Host")}
        got = [seats(p) for p in (host, bram)]
        check("nummers : host P1, de anderen op volgorde", got == [want, want], str(got))
        cas = join("Cas", port, cap=False)
        host.pump(0.4)
        check("nummers : ook een oude mod krijgt er een, de anderen horen het", seats(host).get(cas.pid) == (4, "Cas"))
        cas.pump(0.3)
        check("oude mod : krijgt geen SEAT, SPOT of CAP ROST", not cas.take("SEAT") and not cas.take("SPOT") and not cas.take("CAP ROST"),
              str(cas.lines))

        # Weg en terug, in een andere volgorde : zelfde nummers.
        for p in (anna, bram):
            p.close()
            peers.remove(p)
        got = seats(host)
        check("nummers : wie weggaat meldt de server aan iedereen", got.get(anna.pid) == got.get(bram.pid) == (0, ""), str(got))
        bram = join("Bram", port)
        anna = join("Anna", port)
        got = seats(host)
        check("nummers : na opnieuw verbinden hetzelfde nummer", got == {bram.pid: (3, "Bram"), anna.pid: (2, "Anna")}, str(got))
        anna.send("NICK " + b"Annie".hex())
        check("nummers : andere bijnaam, zelfde nummer", seats(host) == {anna.pid: (2, "Annie")})

        # Oude verbinding staat nog open : pas een nummer als duidelijk is dat die dood is.
        again = join("Bram", port)
        got = seats(host, 4.0)
        check("nummers : terug terwijl de oude verbinding nog openstaat", got == {bram.pid: (0, ""), again.pid: (3, "Bram")}, str(got))
        peers.remove(bram)
        bram.close()
        time.sleep(1.2)
    finally:
        stop(relay)
    with open(state, encoding="utf-8") as f:
        text = f.read()
    check("nummers : geen bijnaam in het bestand", "Bram" not in text and b"Bram".hex() not in text and '"numbers"' in text)

    port = free_port()
    relay = start_relay(port, state, *four, limits={"MATE_HOLD": 0.5, "MANY_NEEDS_POPS": False})
    try:
        cas = join("Cas", port)
        bram = join("Bram", port)
        annie = Fake(port, source=names["Anna"], password="-")
        annie.expect("WELCOME")
        annie.send("CAP ROST 1")
        annie.send("NICK " + b"Annie".hex())
        peers.append(annie)
        host = join("Host", port)
        got = seats(host, 1.0)
        check("nummers : blijven na een herstart van de server", got == {cas.pid: (4, "Cas"), bram.pid: (3, "Bram"), annie.pid: (2, "Annie"),
                                                                           host.pid: (1, "Host")}, str(got))
        # SPOT : alleen over wie niet je maat is, en niet vaker dan nodig.
        def at(p, x, scene="MainField"):
            p.send(f"MTX 1 0 0.6 {x} 0 1 0 20 0 0 -0.8 30 0 {scene}")

        def round_(times=1):
            for _ in range(times):
                at(host, 0), at(annie, 10), at(bram, 500), at(cas, 510, "CDungeon/Dungeon001")
                for p in peers:
                    p.pump(0.05)

        bram.send("HP 7 12")
        round_(16)
        for p in peers:
            p.lines.clear()
        start = time.time()
        round_(8)
        took = time.time() - start
        spots = host.take("SPOT ")
        about = {int(line.split()[1]) for line in spots}
        mates = {int(line.split()[1]) for line in host.take("MTX ")}
        check("plek : van iedereen die niet je maat is", mates == {annie.pid} and about == {bram.pid, cas.pid}, f"{mates} {about}")
        check("plek : met kijkrichting, leven en scene", f"SPOT {bram.pid} 500 20 30 0.6 -0.8 7 12 MainField" in spots, str(spots[:3]))
        check("plek : niet vaker dan vijf keer per seconde", sum(line.startswith(f"SPOT {bram.pid} ") for line in spots) <= took / 0.2 + 2)
    finally:
        stop(relay)

    # Twee spelers, zoals nu : geen SPOT ; wie een andere bijnaam kiest blijft P2.
    port = free_port()
    state = os.path.join(tmp, "nummers2.json")
    relay = start_relay(port, state, "--max-players", "2", "--host-rule", "1")
    try:
        host, anna = join("Host", port), join("Anna", port)
        check("twee spelers : host P1, gast P2", seats(host) == {host.pid: (1, "Host"), anna.pid: (2, "Anna")})
        for _ in range(3):
            host.send(MTX), anna.send(MTX)
        host.pump(0.4)
        check("twee spelers : geen SPOT", not host.take("SPOT") and bool(host.take("MTX")))
        anna.close()
        peers.remove(anna)
        time.sleep(0.2)
        anna = Fake(port, source=names["Anna"], password="-")
        peers.append(anna)
        anna.expect("WELCOME")
        anna.send("CAP ROST 1")
        anna.send("NICK " + b"Iemand anders".hex())
        check("twee spelers : ook met een andere bijnaam is de gast P2", seats(host).get(anna.pid) == (2, "Iemand anders"))
        anna.close()
        peers.remove(anna)
        time.sleep(0.2)
        nameless = Fake(port, source=names["Anna"], password="-")
        peers.append(nameless)
        nameless.expect("WELCOME")
        check("twee spelers : zonder bijnaam komt het nummer na even wachten", seats(host, 2.8).get(nameless.pid) == (2, ""))
    finally:
        stop(relay)

    import runpy
    numbers = runpy.run_path(os.path.join(RUN, "relay.py"))["Numbers"]()
    numbers.read({"n" + "0" * 16: 2, "s" + "1" * 16: 3, "x": 2, "n" + "2" * 16: True, "n" + "3" * 16: 1, "n" + "4" * 16: "2"})
    check("nummers : kapotte regels in het bestand tellen niet", numbers.keys == {"n" + "0" * 16: 2, "s" + "1" * 16: 3})
    check("nummers : vol, dan het nummer van wie het langst weg is", numbers.pick(["n" + "9" * 16], False, {1}, 3) == 2)
    check("nummers : niemand houdt een nummer bezet dat al speelt", numbers.pick(["n" + "0" * 16], False, {1, 2}, 4) == 4)
    numbers.learn(["n" + "0" * 16], 1)
    check("nummers : wie host wordt geeft zijn oude nummer vrij", numbers.keys == {"s" + "1" * 16: 3})


def main():
    results = []

    def check(name, cond, detail=""):
        results.append((name, bool(cond)))
        print(f"{'OK    ' if cond else 'ECHEC '} {name}{' : ' + detail if detail and not cond else ''}", flush=True)

    tmp = tempfile.mkdtemp(prefix="relaytest_")
    state = os.path.join(tmp, "state.json")
    port = free_port()
    relay = start_relay(port, state)
    try:
        time.sleep(0.3)  # la connexion de sonde de start_relay doit etre fermee cote relais
        a = Fake(port)
        b = Fake(port)
        check("identifiants 1 puis 2", (a.pid, b.pid) == (1, 2), f"{a.pid}, {b.pid}")

        # Version du protocole.
        relay_v, plugin_v = read_versions()
        check("meme version du protocole dans relay.py et protocol.hpp", relay_v == plugin_v, f"{relay_v} / {plugin_v}")
        hp = a.hello.split()
        check("HELLO donne la version du relais et un defi de 16 caracteres hexadecimaux",
              hp[:3] == ["HELLO", "1", str(VERSION)] and len(hp) == 5 and len(hp[3]) == 16 and all(ch in "0123456789abcdef" for ch in hp[3]),
              a.hello)
        check("... un defi neuf a chaque connexion", a.challenge != b.challenge, f"{a.challenge} / {b.challenge}")
        a.send("AUTH 0000")
        check("sans mot de passe, toute reponse au defi est acceptee (WELCOME)", a.expect("WELCOME") == "WELCOME")
        bad = Fake(port, version=VERSION - 1)
        refused = bad.closed()
        check("jeu de la version precedente refuse et deconnecte", refused and f"REFUSE {VERSION}" in bad.lines, str(bad.lines))
        bad.close()
        old = Fake(port, version=None)
        a.send(MTX)
        b.expect("MTX")
        old.pump(0.4)
        check("jeu sans version : il ne recoit rien de la session", not old.take("MTX"), str(old.lines))
        old.send(MTX)
        refused = old.closed()
        check("... et il est refuse des qu'il envoie un etat", refused and f"REFUSE {VERSION}" in old.lines, str(old.lines))
        old.close()
        a.pump(0.4)
        b.pump(0.1)
        check("... sans que son etat passe ni que son depart soit annonce", not a.take("MTX") and not a.take("BYE") and not b.take("BYE"),
              f"{a.lines} {b.lines}")

        a.send(MTX)
        line = b.expect("MTX")
        check("position de J1 retransmise avec son identifiant et la scene MainField", line == "MTX 1 " + MTX[4:], line)
        a.pump(0.3)
        check("J1 ne recoit pas sa propre position", not a.take("MTX"))
        b.send("POS 10 20 30")
        a.expect("POS 2 ")
        b.send("MTX 1 0 0 100001 0 1 0 20 0 0 1 30 0 MainField")
        b.send("EDST cafe0000 5.0")
        b.send("HP 9 16")
        a.expect("HP 2 ")
        a.take("MTX 2 ")
        check("un rapport d'ennemi exige une pose dans les bornes avec une carte",
              not (a.take("EOWN ") + a.take("EDST ")), str(a.lines))
        b.send(MTX)
        a.expect("MTX 2 ")
        scene = "CDungeon/Dungeon_A-036"
        a.send(f"{MTX_MATRIX} 6 {scene}")
        line = b.expect("MTX")
        check("animation et cle de scene conservees entre deux scenes", line == f"MTX 1 {MTX_MATRIX[4:]} 6 {scene}", line)
        long_scene = "CDungeon/" + "x" * 54
        a.send(f"{MTX_MATRIX} 0 {long_scene}")
        line = b.expect("MTX")
        check("cle de scene de 63 caracteres acceptee", line == f"MTX 1 {MTX_MATRIX[4:]} 0 {long_scene}", line)

        for invalid in ("", " 6", " MainField", " 1.5 MainField", " 1_0 MainField", " 6 mainfield",
                        " 6 Dungeon036", " 6 /Dungeon036", " 6 CDungeon/", " 6 CDungeon//Dungeon036",
                        " 6 CDungeon/Dungeon/036", " 6 CDungeon/Dungeon.036", " 6 CDungeon/Dungeon 036",
                        " 6 CDungeon/Dungeon\\036", f" 6 {long_scene}x", " 6 MainField extra"):
            a.send(MTX_MATRIX + invalid)
        a.sock.sendall(f"{MTX_MATRIX} 6 CDungeon/Dungéon036\n".encode("utf-8"))
        a.send("POS 1 2 3")  # termine les envois precedents et verifie le format historique
        pos = b.expect("POS ")
        check("MTX sans animation ou avec scene invalide, non ASCII ou trop longue ignore", not b.take("MTX "), str(b.lines))
        check("POS historique retransmis sans cle de scene", pos == "POS 1 1 2 3", pos)
        a.send("HP 4 12")
        check("coeurs d'un joueur retransmis avec son identifiant", b.expect("HP") == "HP 1 4 12")
        a.send("GEAR 1a2b3c4d 00000000 deadbeef")
        line = b.expect("GEAR")
        check("armure d'un joueur retransmise avec son identifiant", line == "GEAR 1 1a2b3c4d 00000000 deadbeef", line)
        wpn = "WPN 2 0badf00d " + " ".join(["0.100"] * 12)
        a.send(wpn)
        line = b.expect("WPN")
        check("objet porte retransmis avec l'identifiant", line == "WPN 1 " + wpn[4:], line)
        for slot in (14, -1, 13):
            a.send(f"WPN {slot} 0badf00d " + " ".join(["0.100"] * 12))
        a.send("ACT 99")
        b.expect("ACT")
        check("WPN plek 13 en hoger niet doorgegeven", not b.take("WPN"), str(b.lines))
        a.send("WPN 5 0badf00d " + " ".join(["0.100"] * 12))
        check("WPN emplacement 5 toujours accepte", b.expect("WPN").startswith("WPN 1 5 "))
        a.send("WPN 6 0badf00d " + " ".join(["0.100"] * 12))
        check("WPN plek 6 (Sheikah Slate) doorgegeven", b.expect("WPN").startswith("WPN 1 6 "))
        a.send("WPN 12 0badf00d " + " ".join(["0.100"] * 12))
        check("WPN plek 12 (spullen in zijn armen) doorgegeven", b.expect("WPN").startswith("WPN 1 12 "))
        a.send("WPN 6 0badf00d " + " ".join(["0.100"] * 12) + " 3")
        line = b.expect("WPN")
        check("Sheikah Slate aan de riem (3) doorgegeven", line.startswith("WPN 1 6 ") and line.endswith(" 3"), line)
        a.send("WPN 7 783fbc7f " + " ".join(["0.100"] * 12) + " 2")
        line = b.expect("WPN")
        check("WPN plek 7 (pijl op de boog) met de hand doorgegeven", line.startswith("WPN 1 7 783fbc7f") and line.endswith(" 2"), line)
        a.send("WPN 7 783fbc7f " + " ".join(["0.100"] * 12) + " x")
        check("WPN met een onzinhand niet doorgegeven", not b.take("WPN"), str(b.lines))
        a.send("CAP FIRE 1")
        check("CAP FIRE beantwoord", a.expect("CAP FIRE") == "CAP FIRE 1")
        torch = "WPN 0 0badf00d " + " ".join(["0.100"] * 12) + " 2"
        for fire in (" 1", " 2", ""):
            a.send(torch + fire)
            line = b.expect("WPN")
            check(f"WPN met vuur{fire or ' uit'} doorgegeven", line == "WPN 1 " + torch[4:] + fire, line)
        for fire in (" 3", " -1", " x", " 1 1"):
            a.send(torch + fire)
        a.send("ACT 98")
        b.expect("ACT")
        check("WPN met onzinvuur niet doorgegeven", not b.take("WPN"), str(b.lines))
        # Revenir a des poses fraiches sur la meme carte apres les tests de MTX.
        a.send(MTX)
        b.expect("MTX 1 ")
        b.send(MTX)
        a.expect("MTX 2 ")
        matrix = " ".join(["0.500"] * 12)
        bomb = f"BOMB 0 1 7 {matrix} 0 MainField"
        a.send(bomb)
        line = b.expect("BOMB")
        check("bombe de la tablette retransmise avec l'identifiant et la scene", line == "BOMB 1 " + bomb[5:], line)
        for bad in (f"BOMB 0 x 7 {matrix} 0 MainField", "BOMB 1 3 7 nan " + " ".join(["0.500"] * 11) + " 0 MainField",
                    "BOMB 1 3 7 " + " ".join(["0.500"] * 11) + " 0 MainField",
                    f"BOMB 0 0 7 {matrix} x MainField", f"BOMB 0 0 7 {matrix} 1 2 MainField",
                    f"BOMB 0 0 7 {matrix} 2 MainField", f"BOMB 0 0 7 {matrix} 1",
                    f"BOMB 0 0 7 {matrix} 1 CDungeon//Dungeon036"):
            a.send(bad)
        for slot in (2, -1, 99):
            a.send(f"BOMB {slot} 1 7 {matrix} 0 MainField")
        a.send("SAVED 12")
        line = b.expect("SAVED")
        check("sauvetage annonce au partenaire avec l'identifiant", line == "SAVED 1 12", line)
        check("BOMB incorrecte ou sans cle de scene valide non retransmise", not b.take("BOMB"), str(b.lines))
        exploded = f"BOMB 0 0 7 {matrix} 1 MainField"
        a.send(exploded)
        got = b.expect("BOMB")
        check("bombe explosee retransmise avec sa scene", got == "BOMB 1 " + exploded[5:], got)
        # Departs de feu (NOTES 6.24) : type 0..3, position finie et carte.
        a.send("FIRE 0 -630.25 128.50 -334.00 MainField")
        got = b.expect("FIRE")
        check("depart de feu retransmis avec l'identifiant et la scene", got == "FIRE 1 0 -630.25 128.50 -334.00 MainField", got)
        for bad in ("FIRE 4 1 2 3 MainField", "FIRE -1 1 2 3 MainField", "FIRE 0 nan 2 3 MainField",
                    "FIRE 0 1 2 MainField", "FIRE 0 1 2 3 4 MainField", "FIRE x 1 2 3 MainField", "FIRE 0 1 2 3"):
            a.send(bad)
        a.send("SAVED 13")
        b.expect("SAVED")
        check("FIRE hors des types 0..3, non fini, trop court ou trop long non retransmis", not b.take("FIRE"), str(b.lines))
        # Piliers de glace (NOTES 6.25) : emplacement 0..2, present 0/1, matrice finie et carte.
        ice = "ICE 2 5 1 " + " ".join(["0.250"] * 12) + " MainField"
        a.send(ice)
        got = b.expect("ICE")
        check("pilier de glace retransmis avec l'identifiant et la scene", got == "ICE 1 " + ice[4:], got)
        for bad in ("ICE 3 5 1 " + matrix, "ICE 0 5 2 " + matrix,
                    "ICE 0 5 1 nan " + " ".join(["0.250"] * 11), "ICE 0 5 1 " + " ".join(["0.250"] * 11)):
            a.send(bad + " MainField")
        a.send("SAVED 14")
        b.expect("SAVED")
        check("ICE hors des emplacements 0..2, present different de 0/1, non fini ou trop court non retransmis",
              not b.take("ICE"), str(b.lines))

        # Magnesis en Stasis : een voorwerp heeft een leider tegelijk, wie het eerst pakt wint.
        held = "1.0000 0.0000 0.0000 10.000 0.0000 1.0000 0.0000 20.000 0.0000 0.0000 1.0000 30.000"

        def rune_done(sender, receiver):
            sender.send("SAVED 14")
            receiver.expect("SAVED")
            return receiver.take("RUNE")

        a.send(f"RUNE 1 0badf00d 4294967295 {held} MainField")
        got = b.expect("RUNE")
        check("vastgehouden voorwerp doorgegeven met afzender", got == f"RUNE 1 1 0badf00d 4294967295 {held} MainField", got)
        b.send(f"RUNE 1 0badf00d 5 {held} MainField")
        check("tweede speler op hetzelfde voorwerp geweigerd", not rune_done(b, a), str(a.lines))
        b.send(f"RUNE 2 0badf00e 5 {held} MainField")
        check("ander voorwerp mag wel", a.expect("RUNE").startswith("RUNE 2 2 0badf00e "))
        b.send(f"RUNE 0 0badf00e 6 {held} MainField")
        a.expect("RUNE")
        a.send(f"RUNE 3 0badf00d 7 {held} MainField")
        b.expect("RUNE")
        b.send(f"RUNE 3 0badf00d 8 {held} MainField")
        check("uitrollend voorwerp: alleen vastpakken neemt over", not rune_done(b, a), str(a.lines))
        b.send(f"RUNE 1 0badf00d 9 {held} MainField")
        check("losgelaten voorwerp overgenomen", a.expect("RUNE").startswith("RUNE 2 1 0badf00d 9 "))
        a.send(f"RUNE 0 0badf00d 10 {held} MainField")
        check("de vorige houder kan het niet meer beeindigen", not rune_done(a, b), str(b.lines))
        b.send(f"RUNE 0 0badf00d 11 {held} MainField")
        a.expect("RUNE")
        a.send(f"RUNE 1 0badf00f 11 {held} MainField")
        b.expect("RUNE")
        b.send(f"RUNE 2 0badf00f 12 {held} MainField")
        check("Stasis gaat voor Magnesis van de ander", a.expect("RUNE").startswith("RUNE 2 2 0badf00f 12 "))
        a.send(f"RUNE 1 0badf00f 13 {held} MainField")
        check("Magnesis neemt Stasis niet over", not rune_done(a, b), str(b.lines))
        b.send(f"RUNE 0 0badf00f 14 {held} MainField")
        a.expect("RUNE")
        a.send(f"RUNE 1 0badf00d 12 {held} MainField")
        check("na het einde weer vrij", b.expect("RUNE").startswith("RUNE 1 1 0badf00d 12 "))
        time.sleep(1.7)
        a.send(MTX)  # wie zo lang geen stand stuurt telt niet meer mee in de scene
        b.expect("MTX 1 ")
        b.send(MTX)
        a.expect("MTX 2 ")
        b.send(f"RUNE 1 0badf00d 13 {held} MainField")
        check("na 1,5 s stilte weer vrij", a.expect("RUNE").startswith("RUNE 2 1 0badf00d 13 "))
        b.send(f"RUNE 0 0badf00d 14 {held} MainField")
        a.expect("RUNE")
        rest = " ".join(held.split()[1:])
        for bad in (f"RUNE 4 0badf00d 1 {held} MainField", f"RUNE -1 0badf00d 1 {held} MainField",
                    f"RUNE 1 00000000 1 {held} MainField", f"RUNE 1 0badf00d -1 {held} MainField",
                    f"RUNE 1 0badf00d 4294967296 {held} MainField", f"RUNE 1 0badf00d 1 nan {rest} MainField",
                    f"RUNE 1 0badf00d 1 11 {rest} MainField", f"RUNE 1 0badf00d 1 {rest} MainField",
                    f"RUNE 1 0badf00d 1 {held}", f"RUNE 1 0badf00d 1 {held} CDungeon/Dungeon038", "RUNE"):
            a.send(bad)
        check("RUNE met verkeerde soort, tijd, plek, lengte of scene niet doorgegeven", not rune_done(a, b), str(b.lines))
        hit = "RIMP 0badf00d 400.0 100.0 0.0 10.0 20.0 30.0 0 1 0 5 MainField"
        a.send(hit)
        got = b.expect("RIMP")
        check("klap op een stilgezet voorwerp doorgegeven", got == "RIMP 1 " + hit[5:], got)
        a.send(hit.replace(" 5 M", " -1 M"))
        check("klap zonder wapensoort (-1) doorgegeven", b.expect("RIMP").endswith(" -1 MainField"))
        for bad in (hit.replace("400.0", "inf"), hit.replace("400.0", "2000000"), hit.replace("0badf00d", "00000000"),
                    hit.replace("30.0", "20001"), hit.replace(" 5 M", " 256 M"), hit.replace(" 5 M", " -2 M"), hit.replace(" 5 M", " M")):
            a.send(bad)
        a.send("SAVED 14")
        b.expect("SAVED")
        check("ongeldige RIMP niet doorgegeven", not b.take("RIMP"), str(b.lines))

        # Pijlen in de vlucht : klaarleggen, vliegen, een keer inslaan.
        def arrow_after(line):
            a.send(line)
            a.send("SAVED 17")
            b.expect("SAVED")
            return b.take("ARRW")

        shot = "10.00 21.00 30.00 0.00 -1.00 55.00 MainField"
        for line in ("ARRW 0 1 3 " + shot, "ARRW 1 1 7 " + shot, "ARRW 1 1 7 " + shot, "ARRW 2 1 7 " + shot):
            a.send(line)
            got = b.expect("ARRW")
            check(f"pijl doorgegeven, fase {line[5]}", got == "ARRW 1 " + line[5:], got)
        check("een pijl slaat maar een keer in", not arrow_after("ARRW 2 1 7 " + shot), str(b.lines))
        check("geen inslag zonder vlucht", not arrow_after("ARRW 2 4 8 " + shot), str(b.lines))
        for bad in ("ARRW 4 1 9 " + shot, "ARRW -1 1 9 " + shot, "ARRW 1 6 9 " + shot, "ARRW 1 -1 9 " + shot, "ARRW 1 1 0 " + shot,
                    "ARRW 1 1 65536 " + shot, "ARRW 0 1 6 " + shot, "ARRW 1 1 9 nan 21 30 0 -1 55 MainField",
                    "ARRW 1 1 9 10 21 30 0 -1 401 MainField", "ARRW 1 1 9 99999 21 30 0 -1 55 MainField",
                    "ARRW 1 1 9 10 21 30 0 -1 55", "ARRW 1 1 9 10 21 30 0 -1 55 1 MainField",
                    "ARRW 1 1 9 10 21 30 0 -1 55 CDungeon/Dungeon038", "ARRW"):
            a.send(bad)
        check("ARRW met verkeerde fase, soort, nummer, plek, snelheid, lengte of scene niet doorgegeven", not arrow_after("ARRW 1"), str(b.lines))
        relay_code = types.SimpleNamespace(**runpy.run_path(os.path.join(RUN, "relay.py")))
        heard, at, speed = {}, [1.0, 2.0, 3.0], [0.0, 0.0, 50.0]
        flying = [relay_code.arrow_allowed(heard, 1, 0, n, at, speed, 100.0) for n in range(1, relay_code.MAX_ARROWS + 2)]
        check("hoogstens 16 pijlen van een speler tegelijk", flying == [True] * relay_code.MAX_ARROWS + [False], str(flying))
        check("bekende pijl mag door terwijl het vol is", relay_code.arrow_allowed(heard, 1, 0, 1, at, speed, 101.0))
        check("inslag met een andere soort telt niet", not relay_code.arrow_allowed(heard, 2, 1, 2, at, speed, 101.0))
        check("na 1,5 s stilte is er weer plaats, en telt de oude pijl niet meer", relay_code.arrow_allowed(heard, 1, 0, 99, at, speed, 102.0)
              and not relay_code.arrow_allowed(heard, 2, 0, 3, at, speed, 102.0))
        passed = sum(relay_code.arrow_allowed({"second": 200, "lines": n}, 0, 0, 1, at, speed, 200.5) for n in range(relay_code.MAX_ARROW_LINES + 50))
        check("begrensd aantal regels per seconde", passed == relay_code.MAX_ARROW_LINES, str(passed))

        # Geparkeerde motor : soort 0/1, wereldmatrix en scene ; alleen naar wie in dezelfde scene is.
        spot = "1.000 0.000 0.000 -1130.250 0.000 1.000 0.000 238.500 0.000 0.000 1.000 1890.750"
        parked = f"VPRK 1 {spot} MainField"
        a.send(parked)
        got = b.expect("VPRK")
        check("geparkeerde motor doorgegeven met afzender en scene", got == "VPRK 1 " + parked[5:], got)
        a.send("VPRK 0 " + " ".join(["0.000"] * 12) + " MainField")
        check("geparkeerde motor weg (soort 0) doorgegeven", b.expect("VPRK").startswith("VPRK 1 0 "), str(b.lines))
        short = " ".join(spot.split()[:11])
        for bad in (f"VPRK 2 {spot} MainField", f"VPRK -1 {spot} MainField", f"VPRK x {spot} MainField",
                    f"VPRK 1 nan {short} MainField", f"VPRK 1 inf {short} MainField", f"VPRK 1 {short} MainField",
                    f"VPRK 1 {spot} 0 MainField", f"VPRK 1 {spot}", f"VPRK 1 {spot} CDungeon//Dungeon036",
                    f"VPRK 1 {short} 20001 MainField", "VPRK 1 1 0 0 20001 0 1 0 0 0 0 1 0 MainField",
                    "VPRK 1 11 0 0 0 0 1 0 0 0 0 1 0 MainField", "VPRK", f"VPRK 1 {spot} CDungeon/Dungeon_A-036"):
            a.send(bad)
        a.send("SAVED 14")
        b.expect("SAVED")
        check("VPRK met verkeerde soort, plek, draaiing, lengte of scene niet doorgegeven", not b.take("VPRK"), str(b.lines))
        b.send(f"{MTX_MATRIX} 0 CDungeon/Dungeon_A-036")
        a.expect("MTX 2 ")
        a.send(MTX)
        b.expect("MTX 1 ")
        a.send(parked)
        a.send("SAVED 14")
        b.expect("SAVED")
        check("VPRK niet naar een speler in een andere scene", not b.take("VPRK"), str(b.lines))
        b.send(MTX)
        a.expect("MTX 2 ")
        a.send(parked)
        check("... en weer wel als hij terug is", b.expect("VPRK") == "VPRK 1 " + parked[5:], str(b.lines))
        # Achtergelaten paard : uiterlijk binnen de grenzen van de plugin, verder als de motor.
        mare = f"HPRK 1 3d b a 9 {spot} MainField"
        a.send(mare)
        got = b.expect("HPRK")
        check("achtergelaten paard doorgegeven met afzender en scene", got == "HPRK 1 " + mare[5:], got)
        a.send("HPRK 0 0 0 0 0 " + " ".join(["0.000"] * 12) + " MainField")
        check("achtergelaten paard weg (lijf 0) doorgegeven", b.expect("HPRK").startswith("HPRK 1 0 "), str(b.lines))
        for bad in (f"HPRK 6 0 0 0 0 {spot} MainField", f"HPRK 1 3e 0 0 0 {spot} MainField", f"HPRK 1 0 c 0 0 {spot} MainField",
                    f"HPRK 1 0 0 b 0 {spot} MainField", f"HPRK 1 0 0 0 a {spot} MainField", f"HPRK -1 0 0 0 0 {spot} MainField",
                    f"HPRK 1 0 0 0 {spot} MainField", f"HPRK 1 0 0 0 0 nan {short} MainField", f"HPRK 1 0 0 0 0 {short} MainField",
                    f"HPRK 1 0 0 0 0 {short} 20001 MainField", f"HPRK 1 0 0 0 0 {spot}", "HPRK",
                    f"HPRK 1 0 0 0 0 {spot} CDungeon/Dungeon_A-036"):
            a.send(bad)
        a.send("SAVED 14")
        b.expect("SAVED")
        check("HPRK met verkeerd uiterlijk, plek, lengte of scene niet doorgegeven", not b.take("HPRK"), str(b.lines))
        # Tweede los paard (Epona) : los van het eerste, met dezelfde controle.
        second = f"HPR2 1 3c 5 0 0 {spot} MainField"
        a.send(second), a.send(second.replace(" 3c ", " 3e ")), a.send(f"HPR2 1 3c 5 0 0 {spot}")
        a.send("SAVED 14")
        b.expect("SAVED")
        got = b.take("HPR2")
        check("tweede los paard doorgegeven, een verkeerd niet", got == ["HPR2 1 " + second[5:]] and not b.take("HPRK"), str(got))
        # nl.7.12 : lopen en "weg" herhalen komen allemaal door ; vanuit een schrijn hoort de ander buiten niets, dus zijn
        # paard blijft daar op de laatste plek staan (horse.cpp, ReceiveParked).
        gone = "HPRK 0 0 0 0 0 " + " ".join(["0.000"] * 12)
        for x in ("1890.750", "1893.250", "2001.750"):
            a.send(mare.replace("1890.750", x))
        a.send(gone + " MainField")
        a.send(gone + " MainField")
        a.send("SAVED 14")
        b.expect("SAVED")
        got = [l.split() for l in b.take("HPRK")]
        check("lopend en gefloten paard : elke plek en elke 'weg' in volgorde", [g[2] + " " + g[-2] for g in got]
              == ["1 1890.750", "1 1893.250", "1 2001.750", "0 0.000", "0 0.000"], str(got))
        a.send(mare)
        b.expect("HPRK")
        a.send(f"{MTX_MATRIX} 0 CDungeon/Dungeon038")
        a.send(gone + " CDungeon/Dungeon038")
        a.send(mare)
        a.send("SAVED 14")
        b.expect("SAVED")
        check("in een schrijn : geen 'weg' en geen plek naar de ander buiten", not b.take("HPRK"), str(b.lines))
        a.send(MTX)
        b.expect("MTX 1 ")
        a.send(mare)
        check("... en terug buiten weer wel", b.expect("HPRK") == "HPRK 1 " + mare[5:], str(b.lines))
        a.send("ZZZZ 1 2 3")
        a.send("SAVED 14")
        check("een bericht dat de relay niet kent wordt genegeerd, de verbinding blijft",
              b.expect("SAVED") == "SAVED 1 14" and not b.take("ZZZZ"), str(b.lines))

        wheel = "HROT 3993a07b -0.5 -0.2 MainField"
        a.send(wheel)
        check("phase hydraulique transmise dans la carte commune", b.expect("HROT 1 ") == "HROT 1 " + wheel[5:])
        for bad in ("HROT 0 0 0 MainField", "HROT 100000000 0 0 MainField", "HROT 7 nan 0 MainField",
                    "HROT 7 3.2 0 MainField", "HROT 7 0 8.1 MainField", "HROT 7 0 0"):
            a.send(bad)
        a.send("SAVED 14")
        b.expect("SAVED")
        check("phase hydraulique invalide rejetee", not b.take("HROT "), str(b.lines))

        shatter = f"ICEX {b.pid} 2 5 MainField"
        a.send(shatter)
        check("destruction de glace transmise a son proprietaire", b.expect("ICEX 1 ") == "ICEX 1 " + shatter[5:])
        for bad in (f"ICEX {a.pid} 0 5 MainField", f"ICEX {b.pid} 3 5 MainField",
                    f"ICEX {b.pid} 0 0 MainField", f"ICEX {b.pid} 0 4294967296 MainField"):
            a.send(bad)
        a.send("SAVED 14")
        b.expect("SAVED")
        check("destruction de glace invalide rejetee", not b.take("ICEX "), str(b.lines))

        shrine_a, shrine_b = "CDungeon/Dungeon036", "CDungeon/Dungeon061"
        a.send(f"{MTX_MATRIX} 0 {shrine_a}")
        b.expect("MTX 1 ")
        b.send(f"{MTX_MATRIX} 0 {shrine_b}")
        a.expect("MTX 2 ")
        effects = (exploded, ice, "FIRE 0 10 20 30 MainField", wheel, shatter)
        effect_verbs = tuple(line.split()[0] + " " for line in effects)
        for effect in effects:
            a.send(effect.replace("MainField", shrine_a))
        a.send("HP 9 16")
        check("le canal global reste utilisable entre deux sanctuaires", b.expect("HP 1 ") == "HP 1 9 16")
        check("effets et phase hydraulique confines au sanctuaire",
              not any(b.take(kind) for kind in effect_verbs), str(b.lines))

        # Le meme placement peut exister dans deux cartes, aux memes coordonnees.
        shared_hash = "cafe0036"
        animation = f"EAS {shared_hash} QuickTurn 1"
        a.send(f"EMTX {shared_hash} 20.0 {MTX_MATRIX[4:]}")
        a.send(f"EDST {shared_hash} 20.0")
        a.send(animation)
        own_a = a.expect(f"EOWN {a.pid} {shared_hash} ")
        a.send("HP 9 16")
        b.expect("HP 1 ")
        foreign = b.take("EOWN ") + b.take("EDST ") + b.take("EMTX ")
        check("un sanctuaire ne recoit ni le bail, ni la position, ni la distance de l'autre",
              not foreign, str(foreign))
        foreign_animation = b.take("EAS ")
        check("un sanctuaire ne recoit pas l'animation du meme placement dans l'autre",
              not foreign_animation, str(foreign_animation))
        b.send(f"EDST {shared_hash} 5.0")
        b.send("HP 9 16")
        a.expect("HP 2 ")
        b.pump(0.1)
        own_b = b.take(f"EOWN {b.pid} {shared_hash} ")
        check("deux sanctuaires arbitrent independamment le meme placement",
              bool(own_b) and own_b[0].endswith(f" {shrine_b}") and own_a.endswith(f" {shrine_a}")
              and not a.take(f"EOWN {b.pid} {shared_hash} "), str(own_b))

        b.send(f"{MTX_MATRIX} 0 {shrine_a}")
        a.expect("MTX 2 ")
        b.take("EOWN ")
        a.take("EOWN ")
        a.send(f"EDST {shared_hash} 20.0")
        line = b.expect(f"EDST {a.pid} {shared_hash} ")
        check("les distances reprennent lorsque les joueurs partagent leur sanctuaire",
              line == f"EDST {a.pid} {shared_hash} 20.0 {shrine_a}", line)
        a.send(f"EMTX {shared_hash} 20.0 {MTX_MATRIX[4:]}")
        line = b.expect(f"EMTX {a.pid} {shared_hash} ")
        check("la matrice porte la carte du sanctuaire commun",
              line == f"EMTX {a.pid} {shared_hash} 20.0 {MTX_MATRIX[4:]} {shrine_a}", line)
        a.send(animation)
        line = b.expect("EAS ")
        check("l'animation retrouve son creneau dans la carte commune",
              line == f"EAS {a.pid} {shared_hash} QuickTurn 1 {shrine_a}", line)
        b.pump(1.05)
        check("le bail de l'autre sanctuaire ne suit pas le joueur",
              bool(b.take(f"EOWN {a.pid} {shared_hash} ")) and not b.take(f"EOWN {b.pid} {shared_hash} "), str(b.lines))
        a.send(f"{MTX_MATRIX} 0 {shrine_b}")
        a.send(f"{MTX_MATRIX} 0 {shrine_a}")
        b.pump(1.05)
        check("un aller-retour invalide la distance et le bail de la visite precedente",
              not b.take(f"EOWN {a.pid} {shared_hash} "), str(b.lines))
        b.take("MTX 1 ")

        b.send(f"{MTX_MATRIX} 0 {shrine_b}")
        a.expect("MTX 2 ")
        a.send(f"{MTX_MATRIX} 0 {shrine_a}")
        b.expect("MTX 1 ")
        drop = "GDRP 7 Weapon_Sword_001 10 20 30 1800"
        a.send(drop)
        a.send("KAGO 1")
        a.send("HP 9 16")
        b.expect("HP 1 ")
        foreign = b.take("GDRP ") + b.take("KAGO ")
        check("objets laches et effets des Prodiges confines a leur sanctuaire", not foreign, str(foreign))
        b.send("GPCK 6 1 0")
        check("le retrait d'une copie deja partagee peut traverser les cartes", a.expect("GPCK 2 ") == "GPCK 2 6 1 0")

        b.send(f"{MTX_MATRIX} 0 {shrine_a}")
        a.expect("MTX 2 ")
        a.send(drop)
        check("objet lache transmis avec le sanctuaire de la source", b.expect("GDRP 1 ") == "GDRP 1 " + drop[5:] + f" 0 0 {shrine_a}")
        a.send("KAGO 1")
        check("effet du Prodige dans la carte commune transmis", b.expect("KAGO 1 ") == "KAGO 1 1")
        for effect in effects:
            a.send(effect)  # ancienne carte de la source, recue apres la pose du nouveau sanctuaire
        a.send("HP 10 16")
        b.expect("HP 1 ")
        check("les effets mis en file sur la carte precedente restent ignores apres deplacement",
              not any(b.take(kind) for kind in effect_verbs), str(b.lines))
        restored = []
        for effect in effects:
            packet = effect.replace("MainField", shrine_a)
            a.send(packet)
            verb, payload = packet.split(" ", 1)
            restored.append(b.expect(verb + " ") == f"{verb} {a.pid} {payload}")
        check("effets et phase hydraulique repartent dans le meme sanctuaire", all(restored))
        a.send(MTX)
        b.expect("MTX 1 ")
        b.send(MTX)
        a.expect("MTX 2 ")

        # Interrupteurs au sol (NOTES 6.27) : HashId hexadecimal, 0 ou 1.
        a.send("SWST 1a2b3c4d 1")
        got = b.expect("SWST")
        check("interrupteur retransmis avec l'identifiant", got == "SWST 1 1a2b3c4d 1", got)
        for bad in ("SWST 1a2b3c4d 2", "SWST zz 1", "SWST 1a2b3c4d", "SWST 1a2b3c4d 1 0", "SWST 123456789 1"):
            a.send(bad)
        a.send("SAVED 15")
        b.expect("SAVED")
        check("SWST hors de 0/1, hachage invalide, trop court ou trop long non retransmis", not b.take("SWST"), str(b.lines))
        # Carte partagee (map_share.hpp) : punaises et tampons.
        a.send("MPIN 2 1 -1234.50 220.00 873.25 0")
        got = b.expect("MPIN")
        check("punaise retransmise avec l'identifiant", got == "MPIN 1 2 1 -1234.50 220.00 873.25 0", got)
        a.send("MSTP 0 30 10.00 20.00 30.00")
        got = b.expect("MSTP")
        check("tampon retransmis avec l'identifiant", got == "MSTP 1 0 30 10.00 20.00 30.00", got)
        for bad in ("MPIN 5 1 0 0 0 0", "MPIN 0 2 0 0 0 0", "MPIN 0 1 0 0 0 2", "MPIN 0 1 0 0 0", "MPIN 0 1 nan 0 0 0",
                    "MSTP 2 30 0 0 0", "MSTP 0 26 0 0 0", "MSTP 0 37 0 0 0", "MSTP 0 30 99999 0 0"):
            a.send(bad)
        a.send("SAVED 16")
        b.expect("SAVED")
        check("MPIN / MSTP hors bornes non retransmis", not b.take("MPIN") and not b.take("MSTP"), str(b.lines))
        # Elkaar raken (pvp.hpp) en gedeelde kleding (item_share.hpp).
        # Standaard uit (geen --friendly-fire) : alleen een steen of kist (soort 4) komt aan.
        for off in ("PVP 1 22", "PVP 2 22", "PVP 3 22", "PVP 4 22"):
            a.send(off)
        got = b.expect("PVP")
        check("elkaar raken uit : alleen soort 4 retransmis", got == "PVP 1 4 22" and not b.take("PVP"), got)
        a.send("ARMR Armor_001_Upper")
        got = b.expect("ARMR")
        check("kleding retransmise avec l'identifiant", got == "ARMR 1 Armor_001_Upper", got)
        for bad in ("PVP 5 10", "PVP 4 0", "PVP 4 401", "PVP 1 0", "PVP 1 401", "PVP 1", "PVP 1 2 3", "PVP 1 x", "ARMR Weapon_Sword_001",
                    "ARMR Armor_001 extra", "ARMR Armor-001"):
            a.send(bad)
        a.send("SAVED 16")
        b.expect("SAVED")
        check("PVP / ARMR hors bornes non retransmis", not b.take("PVP") and not b.take("ARMR"), str(b.lines))
        # Teleportverzoeken (tpa.hpp).
        a.send("TPQ 2")
        got = b.expect("TPQ")
        check("teleportverzoek retransmis avec l'identifiant", got == "TPQ 1 2", got)
        a.send("TPR 1")
        got = b.expect("TPR")
        check("antwoord retransmis avec l'identifiant", got == "TPR 1 1", got)
        a.send("TPH 1 1 657")
        got = b.expect("TPH")
        check("houden van de stick gemeld", got == "TPH 1 1 1 657", got)
        for bad in ("TPH 3 0 0", "TPH 1 4 0", "TPH 1 1 -1", "TPH 1 1", "TPQ 0", "TPQ 3", "TPQ", "TPQ 1 1", "TPR 2", "TPR x", "TPR"):
            a.send(bad)
        a.send("SAVED 16")
        b.expect("SAVED")
        check("TPQ / TPR hors bornes non retransmis", not b.take("TPQ") and not b.take("TPR") and not b.take("TPH"), str(b.lines))
        # Dezelfde vraag meteen nog eens (dubbel verzonden) : een keer doorgegeven ; intrekken (TPR 0) gaat wel door.
        a.send("TPQ 1")
        a.send("TPQ 1")
        a.send("TPR 0")
        got = b.expect("TPR")
        check("intrekken (TPR 0) retransmis", got == "TPR 1 0", got)
        got = b.take("TPQ")
        check("zelfde TPQ binnen 2 s een keer retransmis", got == ["TPQ 1 1"], str(got))
        # Snel geven (transfers.cpp) : aanbod, antwoord van de ontvanger, besluit van de gever.
        a.send("GIVE 4097 7 Item_Fruit_A 5 0 0 0")
        got = b.expect("GIVE")
        check("aanbod retransmis avec l'identifiant", got == "GIVE 1 4097 7 Item_Fruit_A 5 0 0 0", got)
        a.send("GIVE 4098 0 Weapon_Sword_043 1 800 1 12")
        got = b.expect("GIVE")
        check("aanbod wapen met bonus retransmis", got == "GIVE 1 4098 0 Weapon_Sword_043 1 800 1 12", got)
        a.send("GIVE 4099 2 BombArrow 999 0 0 0")
        got = b.expect("GIVE")
        check("aanbod pijlen tot 999 retransmis", got == "GIVE 1 4099 2 BombArrow 999 0 0 0", got)
        # Vanuit het menu : kleding (kleur 0..15) en een gekookt gerecht (GIVK vlak voor zijn GIVE, in die volgorde).
        a.send("GIVE 4101 5 Armor_001_Upper 1 7 0 0")
        got = b.expect("GIVE")
        check("aanbod kleding met kleur retransmis", got == "GIVE 1 4101 5 Armor_001_Upper 1 7 0 0", got)
        a.send("GIVK 4102 20 180 45 -1 0 Item_Fruit_A Item_Mushroom_A")
        a.send("GIVE 4102 8 Item_Cook_A_01 1 0 0 0")
        got = b.expect("GIVE")
        cook = b.take("GIVK")
        check("gekookt gerecht retransmis", got == "GIVE 1 4102 8 Item_Cook_A_01 1 0 0 0"
              and cook == ["GIVK 1 4102 20 180 45 -1 0 Item_Fruit_A Item_Mushroom_A"], f"{got} {cook}")
        a.send("GIVK 4103 20 180 45 13 2")
        got = b.expect("GIVK")
        check("gerecht zonder ingredienten retransmis", got == "GIVK 1 4103 20 180 45 13 2", got)
        b.send("GIVR 1 4097 1")
        got = a.expect("GIVR")
        check("antwoord geven retransmis avec l'identifiant", got == "GIVR 2 1 4097 1", got)
        a.send("GIVD 4097 2 1")
        got = b.expect("GIVD")
        check("besluit geven retransmis avec l'identifiant", got == "GIVD 1 4097 2 1", got)
        a.send("GIVD 4099 0 0")
        got = b.expect("GIVD")
        check("verlopen aanbod (ontvanger 0) retransmis", got == "GIVD 1 4099 0 0", got)
        for bad in ("GIVE 4100 7 Item_Fruit_A 0 0 0 0", "GIVE 4100 7 Item_Fruit_A 1000 0 0 0",
                    "GIVE 4100 9 Obj_KeySmall 1 0 0 0", "GIVE 4100 5 Armor_001_Upper 1 16 0 0",
                    "GIVE 4100 5 Armor_001_Upper 2 0 0 0", "GIVE 4100 5 Item_Fruit_A 1 0 0 0",
                    "GIVE 4100 7 Item-Fruit 1 0 0 0", "GIVE 4100 7 Item_Fruit_A 1 5 0 0",
                    "GIVE 4100 7 Item_Fruit_A 1 0 1 0", "GIVE 4100 0 Weapon_Sword_043 2 800 0 0",
                    "GIVE 4100 0 Weapon_Sword_043 1 0 0 0", "GIVE 0 7 Item_Fruit_A 1 0 0 0",
                    "GIVE 1_0 7 Item_Fruit_A 1 0 0 0", "GIVE 4100 7 Item_Fruit_A +5 0 0 0",
                    "GIVE 4100 7 Item_Fruit_A 1 0 0", "GIVE 4100 7 Item_Fruit_A 1 0 0 0 0"):
            a.send(bad)
        for bad in ("GIVK 4100 20 180 45 -2 0", "GIVK 4100 -1 180 45 0 0", "GIVK 0 20 180 45 0 0", "GIVK 4100 20 180 45 0",
                    "GIVK 4100 1001 180 45 0 0", "GIVK 4100 20 180 45 0 0 Item-Fruit", "GIVK 4100 20 180 45 0 0 A B C D E F"):
            a.send(bad)
        for bad in ("GIVR 1 4097 2", "GIVR 0 4097 1", "GIVR 1 0 1", "GIVR 1 4097", "GIVR x 4097 1"):
            b.send(bad)
        for bad in ("GIVD 0 2 1", "GIVD 4097 2 3", "GIVD 4097 -1 1", "GIVD 4097 2"):
            a.send(bad)
        a.send("SAVED 16")
        b.expect("SAVED")
        b.send("SAVED 17")
        a.expect("SAVED")
        check("GIVE / GIVK / GIVR / GIVD hors bornes non retransmis",
              not b.take("GIVE") and not b.take("GIVK") and not a.take("GIVR") and not b.take("GIVD"), str(a.lines + b.lines))
        # Objets detruits (NOTES 6.28) : un HashId hexadecimal.
        a.send("ODEL 5e6f7a8b")
        got = b.expect("ODEL")
        check("objet detruit retransmis avec l'identifiant", got == "ODEL 1 5e6f7a8b", got)
        for bad in ("ODEL zz", "ODEL", "ODEL 1 2", "ODEL 123456789"):
            a.send(bad)
        a.send("SAVED 16")
        b.expect("SAVED")
        check("ODEL invalide, vide, trop long non retransmis", not b.take("ODEL"), str(b.lines))
        # Torches d'enigme (NOTES 6.29) : un HashId hexadecimal.
        a.send("TRCH 0a1b2c3d")
        got = b.expect("TRCH")
        check("torche allumee retransmise avec l'identifiant", got == "TRCH 1 0a1b2c3d", got)
        for bad in ("TRCH zz", "TRCH", "TRCH 1 2", "TRCH 123456789"):
            a.send(bad)
        a.send("SAVED 17")
        b.expect("SAVED")
        check("TRCH invalide, vide, trop long non retransmis", not b.take("TRCH"), str(b.lines))
        b.send("TROF 0a1b2c3d")
        got = a.expect("TROF")
        check("torche eteinte retransmise dans l'autre sens", got == "TROF 2 0a1b2c3d", got)
        for bad in ("TROF zz", "TROF", "TROF 1 2", "TROF 123456789", "TROF 0", "TROF -1"):
            b.send(bad)
        b.send("SAVED 17")
        a.expect("SAVED")
        check("TROF invalide non retransmis", not a.take("TROF"), str(a.lines))
        # Plateaux gyroscopiques (NOTES 6.31) : HashId et 9 nombres.
        a.send("GYRO 0a1b2c3d 1 0 0 0 0.97815 -0.20791 0 0.20791 0.97815")
        got = b.expect("GYRO")
        check("plateau gyroscopique retransmis avec l'identifiant", got == "GYRO 1 0a1b2c3d 1 0 0 0 0.97815 -0.20791 0 0.20791 0.97815", got)
        for bad in ("GYRO 0a1b2c3d 1 0 0 0 1 0 0 0", "GYRO zz 1 0 0 0 1 0 0 0 1", "GYRO 0a1b2c3d 1 0 0 0 1 0 0 0 nan"):
            a.send(bad)
        a.send("SAVED 18")
        b.expect("SAVED")
        check("GYRO incomplet, hachage invalide, nombre non fini non retransmis", not b.take("GYRO"), str(b.lines))
        # Interrupteurs a IA On/Off (NOTES 6.35) : seuls les joueurs dans la meme visite recoivent le signal.
        b.take("MTX")
        a.take("MTX")
        a.send(MTX)
        b.send(MTX)
        b.expect("MTX 1 " + MTX[4:])
        a.expect("MTX 2 " + MTX[4:])
        a.send("SWAI 1a2b3c4d 1 9")
        got = b.expect("SWAI")
        check("interrupteur IA retransmis avec l'identifiant et la carte", got == "SWAI 1 1a2b3c4d 1 9 MainField", got)
        for bad in ("SWAI 1a2b3c4d 2 9", "SWAI zz 1 9", "SWAI 1a2b3c4d 1", "SWAI 0 1 9", "SWAI 123456789 0 9",
                    "SWAI 1a2b3c4d 1 0", "SWAI 1a2b3c4d 1 -5", "SWAI 1a2b3c4d 1 2147483648", "SWAI 1a2b3c4d 1 1_0",
                    "SWAI 1a2b3c4d 1 +9"):
            a.send(bad)
        a.send("SAVED 19")
        b.expect("SAVED")
        check("SWAI hors de 0/1, hachage nul ou invalide non retransmis", not b.take("SWAI"), str(b.lines))
        a.send("PULSE 1a2b3c4d 1\nSWAI 1a2b3c4d 1 9")
        b.expect("SWAI")
        check("tijdschakelaar : een oudere mod krijgt PULSE niet", not b.take("PULSE"), str(b.lines))
        b.send("CAP PULSE 1")
        b.expect("CAP PULSE 1")
        a.send("PULSE 1a2b3c4d 2\nPULSE 0 1\nPULSE 1a2b3c4d 1")
        got = b.expect("PULSE")
        check("tijdschakelaar : de partner hoort dat er iemand op staat", got == "PULSE 1 1a2b3c4d 1 MainField" and not b.take("PULSE"), got)
        b.take("MTX")
        a.send("PT 4000\n" + MTX)
        b.expect("MTX 1 ")
        a.send("CAP PT 1")
        a.expect("CAP PT 1")
        a.send("PT 5000\n" + MTX)
        b.expect("MTX 1 ")
        check("tijd van een pose : een oudere mod krijgt PT niet", not b.take("PT "), str(b.lines))
        b.send("CAP PT 1")
        b.expect("CAP PT 1")
        a.send("PT 5050\n" + MTX)
        got = b.expect("PT ")
        check("tijd van een pose : komt net voor de pose zelf", got == "PT 1 5050" and b.expect("MTX 1 ") == "MTX 1 " + MTX[4:], got)
        a.send("PT 5100\nPT -1\n" + MTX + "\n" + MTX)
        b.expect("MTX 1 ")
        b.expect("MTX 1 ")
        check("tijd van een pose : ongeldig of zonder tijd is gewoon de pose", not b.take("PT "), str(b.lines))
        dungeon = f"{MTX_MATRIX} 0 MainFieldDungeon/RemainsWater"
        b.send(dungeon)
        a.expect("MTX 2 " + dungeon[4:])
        a.send("SWAI 7c8019ae 1 257\nSAVED 20")
        b.expect("SAVED 1 20")
        check("minuterie de Ruta : le joueur sur une autre carte ne recoit pas l'impulsion", not b.take("SWAI"))
        b.send(MTX + "\nSTATE")
        b.expect("STATEEND")
        check("minuterie de Ruta : aucune impulsion rejouee a l'arrivee sur la carte", not b.take("SWAI"))
        a.take("MTX")
        a.send(MTX)
        b.expect("MTX 1 ")
        b.send(MTX)
        a.expect("MTX 2 ")
        a.send("KAGO 1")
        got = b.expect("KAGO")
        check("effet visuel de Revali retransmis avec l'identifiant", got == "KAGO 1 1", got)
        b.send("KAGO 2")
        got = a.expect("KAGO")
        check("effet visuel d'Urbosa retransmis dans l'autre sens", got == "KAGO 2 2", got)
        a.send("KAGO 6")
        got = b.expect("KAGO")
        check("bouclier de Daruk à trois charges retransmis", got == "KAGO 1 6", got)
        a.send("KAGO 3")
        got = b.expect("KAGO")
        check("extinction du bouclier de Daruk retransmise", got == "KAGO 1 3", got)
        for bad in ("KAGO 0", "KAGO 7", "KAGO 1 2", "KAGO Wind", "KAGO +1"):
            a.send(bad)
        a.send("SAVED 20")
        b.expect("SAVED")
        check("KAGO invalide non retransmis", not b.take("KAGO"), str(b.lines))
        a.send("GIFT Weapon_Sword_001 1800")
        line = b.expect("GIFT")
        check("don d'arme retransmis avec l'identifiant", line == "GIFT 1 Weapon_Sword_001 1800", line)
        a.send("GIFT Weapon_Sword_001 1800 80000001 44")
        line = b.expect("GIFT")
        check("don d'arme avec son bonus retransmis tel quel", line == "GIFT 1 Weapon_Sword_001 1800 80000001 44", line)
        a.send("GDRP 3 Weapon_Sword_001 -2899.50 314.10 -560.20 1800")
        line = b.expect("GDRP")
        check("objet lache au sol retransmis avec l'identifiant et la carte",
              line == "GDRP 1 3 Weapon_Sword_001 -2899.50 314.10 -560.20 1800 0 0 MainField", line)
        a.send("GDRX 3 Item_Enemy_00 -2899.50 314.10 -560.20 1")
        line = b.expect("GDRX")
        check("GDRX (buit, of nog eens gemeld) komt met de scene bij de ander",
              line == "GDRX 1 3 Item_Enemy_00 -2899.50 314.10 -560.20 1 0 0 MainField", line)
        a.send("GDRP 4 Weapon_Sword_001 nan 314.10 -560.20 1800")
        a.send("GDRP 4 ../x 1.0 2.0 3.0 1")
        a.send("GPCK 3 1")
        line = b.expect("GPCK")
        check("GDRP a position non finie ou nom invalide non retransmis", not b.take("GDRP"), str(b.lines))
        check("objet ramasse retransmis avec l'identifiant", line == "GPCK 1 3 1", line)
        a.send("GDRP 5 Weapon_Sword_001 1.00 2.00 3.00 1800 80000001 44")
        line = b.expect("GDRP")
        check("le bonus de l'objet precede la carte",
              line == "GDRP 1 5 Weapon_Sword_001 1.00 2.00 3.00 1800 80000001 44 MainField", line)
        a.send("GDRP 8 Weapon_Sword_001 1.00 2.00 3.00 1800 80000001")
        line = b.expect("GDRP")
        check("un bonus partiel de la version 7 garde sa place avant la carte",
              line == "GDRP 1 8 Weapon_Sword_001 1.00 2.00 3.00 1800 80000001 0 MainField", line)
        a.send("GPCK 5 1 1")
        line = b.expect("GPCK")
        check("objet detruit (raison 1) retransmis", line == "GPCK 1 5 1 1", line)
        a.send("GPCK 5 1 1 9")
        a.send("GPCK 6 1 x")
        a.send("MEAL 2")
        b.expect("MEAL")
        check("GPCK trop long ou raison non entiere non retransmis", not b.take("GPCK"), str(b.lines))
        a.send("MEAL 8")
        line = b.expect("MEAL")
        check("repas partage retransmis avec l'identifiant", line == "MEAL 1 8", line)
        a.send("EAS 52859ed1 Attack_Swing_01")
        line = b.expect("EAS")
        check("animation d'ennemi retransmise avec le creneau implicite", line == "EAS 1 52859ed1 Attack_Swing_01 0 MainField", line)
        a.send("EAS 52859ed1 QuickTurn 1")
        line = b.expect("EAS")
        check("animation d'ennemi du creneau 1 retransmise avec son creneau", line == "EAS 1 52859ed1 QuickTurn 1 MainField", line)
        a.send("EAS 52859ed1 QuickTurn x")
        a.pump(0.6)
        check("animation d'ennemi au creneau invalide non retransmise", not b.take("EAS"), str(b.lines))
        # Audit Codex 2026-11-16 : octet non ASCII (le relais plantait a l'envoi), ligne trop longue
        # (la fin etait lue par le plugin comme une ligne a part), compteur de jours enorme.
        a.sock.sendall(b"PAD 0 \xff 0 0 1\n")
        a.sock.sendall(b"PAD 0 1 0 0 " + b"X" * 499 + b"DENY\n")
        a.send("TIME 100.0 " + "9" * 309 + " 0")
        a.pump(0.6)
        b.pump(0.6)
        check("PAD non ASCII ou trop long non retransmis", not b.take("PAD"), str(b.lines))
        a.send("MEAL 4")
        line = b.expect("MEAL")
        check("relais toujours en marche apres des lignes invalides", line == "MEAL 1 4", line)
        a.send("ACT 3")
        line = b.expect("ACT")
        check("action du joueur retransmise avec l'identifiant", line == "ACT 1 3", line)
        a.send("DEMO Demo025_0 Demo025_0")
        line = b.expect("DEMO")
        check("cinematique retransmise avec l'identifiant", line == "DEMO 1 Demo025_0 Demo025_0", line)
        a.send("TALK Find_Impa Finish_Npc_Kakariko005_Talk")
        line = b.expect("TALK")
        check("conversation de PNJ retransmise avec l'identifiant",
              line == "TALK 1 Find_Impa Finish_Npc_Kakariko005_Talk", line)
        a.send("TALK Find_Impa bad-entry")
        a.send("TALK Npc_Kakariko001 Talk")
        line = b.expect("TALK")
        check("conversation au nom invalide rejetee", line == "TALK 1 Npc_Kakariko001 Talk", line)
        a.send("MGAME surf1 4000000000 1 1 5 3 21350")
        line = b.expect("MGAME")
        check("minigame doorgegeven met het spelernummer", line == "MGAME 1 surf1 4000000000 1 1 5 3 21350", line)
        for bad in ("surf1 0 1 1 5 3 0", "surf1 7 1 2 5 3 0", "surf1 7 1 1 9 3 0", "surf1 7 1 1 5 1_0 0", "surf-1 7 1 1 5 3 0", "surf1 7 1 1 5 3"):
            a.send("MGAME " + bad)
        a.send("MGAME surf1 7 2 0 6 9 65432")
        line = b.expect("MGAME")
        check("minigame met rare waarden niet doorgegeven", line == "MGAME 1 surf1 7 2 0 6 9 65432", line)
        for bad in ("boog1 0 1 3", "boog1 7 1 200", "boog1 7 1 -1", "boog1 7 1", "boog-1 7 1 3"):
            a.send("MGHIT " + bad)
        a.send("MGHIT boog1 4000000000 1 3")
        line = b.expect("MGHIT")
        check("boogschieten : geraakt doel naar de ander, rare waarden niet", line == "MGHIT 1 boog1 4000000000 1 3", line)
        line = a.expect("MGHIT")
        check("boogschieten : ook de schutter hoort dat het doel van hem is", line == "MGHIT 1 boog1 4000000000 1 3", line)
        b.send("MGHIT boog1 4000000000 1 3")
        line = b.expect("MGHIT")
        check("boogschieten : wie later is, hoort wie het eerst was", line == "MGHIT 1 boog1 4000000000 1 3", line)
        b.send("MGHIT boog1 4000000000 1 4")
        line = a.expect("MGHIT")
        check("boogschieten : de eerste krijgt het volgende doel, de schutter hoort niets dubbel", line == "MGHIT 2 boog1 4000000000 1 4", line)
        b.expect("MGHIT")
        a.send("MGHIT boog1 4000000000 2 3")
        line = b.expect("MGHIT")
        check("boogschieten : een nieuwe ronde begint opnieuw", line == "MGHIT 1 boog1 4000000000 2 3", line)
        a.expect("MGHIT")
        a.send("DROT bb510a4c 0.43633")
        line = b.expect("DROT")
        check("inclinaison de Creature divine retransmise avec l'identifiant", line == "DROT 1 bb510a4c 0.43633", line)
        a.send("DROT bb510a4c 0.43633 2")
        line = b.expect("DROT")
        check("inclinaison avec drapeaux d'etat retransmise", line == "DROT 1 bb510a4c 0.43633 2", line)
        a.send("DROT bb510a4c nan")
        a.send("DROT 123456789 0.1")
        a.pump(0.6)
        check("inclinaison invalide (angle non fini, hachage trop long) non retransmise", not b.take("DROT"), str(b.lines))
        a.send(MTX)
        b.expect("MTX 1 ")
        b.send(MTX)
        a.expect("MTX 2 ")
        a.send("EDST e0fd0fdd 11.25")
        line = b.expect("EDST")
        check("distance du joueur qui suit retransmise avec l'identifiant", line == "EDST 1 e0fd0fdd 11.25 MainField", line)
        a.send("EDST e0fd0fdd inf")
        a.send("EDST zz 3")
        a.pump(0.6)
        check("distance invalide (non finie, hachage invalide) non retransmise", not b.take("EDST"), str(b.lines))
        # Arbitrage du role des ennemis (NOTES 6.00) : le plus proche fait foi, avec 2 m de marge.
        def rest(seconds):
            # Les vrais jeux envoient leur pose a 10 Hz. Sans pose pendant SCENE_POSE_LIFETIME (3 s), le relais
            # redemarre la scene du joueur et invalide son bail : l'arbitre changeait alors de main selon le timing.
            end = time.monotonic() + seconds
            while time.monotonic() < end:
                a.send(MTX)
                b.send(MTX)
                time.sleep(min(0.4, max(0.0, end - time.monotonic())))
        rest(0.1)
        # Elke afstand met een verse pose ervoor, zoals een echt spel (10 per seconde). Zonder pose telde een speler op een
        # drukke pc na LEASE_SILENT (1 s) als stilstaand en kwam de verwachte wissel nooit.
        # Numeros de bail : un compteur commun du serveur (un autre ennemi a deja pu en prendre).
        a.send(MTX + "\nEDST cafe0001 20.0")
        line = b.expect("EOWN 1 cafe0001")
        n1 = int(line.split()[3])
        check("arbitre : un seul joueur annonce l'ennemi, il fait foi", line.startswith("EOWN 1 cafe0001 "), line)
        b.take("EOWN")
        check("arbitre : le bail est aussi envoye a celui qui le recoit", a.expect("EOWN 1 cafe0001") == line)
        b.send(MTX + "\nEDST cafe0001 19.0")
        b.pump(0.4)
        check("arbitre : l'autre plus pres de 1 m seulement ne prend pas la main", not b.take("EOWN 2 cafe0001"), str(b.lines))
        b.send(MTX + "\nEDST cafe0001 10.0")
        b.pump(0.4)
        check("arbitre : bail garde 1,5 s par son proprietaire a jour (NOTES 6.10), meme si l'autre est bien plus pres",
              not b.take("EOWN 2 cafe0001"), str(b.lines))
        rest(1.3)
        a.send(MTX + "\nEDST cafe0001 20.0")  # le proprietaire reste a jour
        b.send(MTX + "\nEDST cafe0001 10.0")
        line = b.expect("EOWN 2 cafe0001")
        n2 = int(line.split()[3])
        check("arbitre : apres ce delai, l'autre plus pres de 10 m prend la main (numero plus grand)", n2 > n1, line)
        a.send(MTX + "\nEDST cafe0001 9.0")
        b.pump(0.4)
        check("arbitre : retour seulement au-dela de la marge (9 m contre 10 m : rien de nouveau)",
              not [l for l in b.take("EOWN 1 cafe0001") if int(l.split()[3]) > n2], str(b.lines))
        rest(1.3)
        b.send(MTX + "\nEDST cafe0001 10.0")
        a.send(MTX + "\nEDST cafe0001 5.0")
        line = b.expect("EOWN 1 cafe0001 ")
        n3 = int(line.split()[3])
        check("arbitre : 5 m contre 10 m, la main revient", n3 > n2 and line.endswith(" MainField"), line)
        b.take("EOWN")
        rest(1.2)
        line = b.expect("EOWN 1 cafe0001")
        check("arbitre : bail rappele chaque seconde", line == f"EOWN 1 cafe0001 {n3} MainField", line)
        # Essai aim2 : pas de passage de main pendant une teleportation du proprietaire (Fleau reste invisible).
        a.send("EAS cafe0001 Warp_Disappear 0")
        rest(1.6)
        a.send(MTX + "\nEDST cafe0001 20.0")
        b.send(MTX + "\nEDST cafe0001 5.0")
        b.pump(0.4)
        check("arbitre : main gardee pendant « Warp_Disappear » du proprietaire, meme 15 m plus loin",
              not [l for l in b.take("EOWN 2 cafe0001")], str(b.lines))
        a.send("EAS cafe0001 Warp_Appear 0")
        b.pump(0.2)
        # Verse poses : na LEASE_SILENT (1 s) zonder pose geldt een speler als stilstaand en wisselt de leiding niet.
        a.send(MTX)
        b.send(MTX)
        a.send(MTX + "\nEDST cafe0001 20.0")
        b.send(MTX + "\nEDST cafe0001 5.0")
        line = b.expect("EOWN 2 cafe0001 ")
        check("arbitre : apres la reapparition, le plus proche prend la main", int(line.split()[3]) > n3, line)
        rest(1.6)
        a.send(MTX + "\nEDST cafe0001 5.0")
        b.send(MTX + "\nEDST cafe0001 20.0")
        b.expect("EOWN 1 cafe0001 ")
        a.take("EOWN")
        b.take("EOWN")
        b.take("EAS")   # annonces de teleportation retransmises (verifiees plus bas pour les noms invalides)
        # NOTES 6.11 : distances calculees par le serveur (position des joueurs, position de l'ennemi annoncee par
        # son proprietaire). B annonce 40 m (copie en retard), mais sa position le met a 10 m, contre 30 m pour A.
        pose_a = "MTX 1 0 0 30 0 1 0 0 0 0 1 0 0 MainField"
        pose_b = "MTX 1 0 0 10 0 1 0 0 0 0 1 0 0 MainField"
        a.send(pose_a)
        b.send(pose_b)
        # TCP ne garantit l'ordre que sur une connexion. Attendre la diffusion
        # des deux poses avant de comparer les distances calculees par le relais.
        b.expect("MTX 1 " + pose_a[4:])
        a.expect("MTX 2 " + pose_b[4:])
        enemy0 = "1 0 0 0 0 1 0 0 0 0 1 0"
        a.send(f"EMTX cafe0002 5.0 {enemy0}")
        line = b.expect("EOWN 1 cafe0002")
        check("arbitre (distances du serveur) : le premier qui annonce l'ennemi fait foi", line.startswith("EOWN 1 cafe0002 "), line)
        time.sleep(1.6)
        a.send(pose_a)
        b.send(pose_b)
        b.expect("MTX 1 " + pose_a[4:])
        a.expect("MTX 2 " + pose_b[4:])
        a.send(f"EMTX cafe0002 5.0 {enemy0}")
        b.send("EDST cafe0002 40.0")
        line = b.expect("EOWN 2 cafe0002")
        check("arbitre (distances du serveur) : B a 10 m prend la main malgre ses 40 m annonces", line.startswith("EOWN 2 cafe0002 "), line)
        a.pump(0.3)
        a.take("EOWN")
        b.take("EOWN")
        a.send("EAS 52859ed1 nom;invalide")
        a.pump(0.6)
        check("animation d'ennemi au nom invalide non retransmise", not b.take("EAS"), str(b.lines))

        # Drapeaux : premiere annonce retransmise, doublon ignore, valeur 0 ignoree.
        a.send("FLAG 6ca64187 1")
        check("drapeau nouveau retransmis", b.expect("FLAG") == "FLAG 1 6ca64187 1")
        b.send("FLAG 6ca64187 1")
        b.send("FLAG 0000beef 0")
        a.pump(0.6)
        check("doublon et valeur 0 non retransmis", not a.take("FLAG"), str(a.lines))

        # Horloge : le premier qui annonce devient la reference ; l'autre est ignore.
        a.send("TIME 100.5 3 0")
        check("heure de la reference redistribuee sous l'identifiant 0", b.expect("TIME") == "TIME 0 100.5 3 0")
        b.send("TIME 50.0 1 0")
        a.pump(0.6)
        check("heure d'un autre joueur non redistribuee", not a.take("TIME"), str(a.lines))

        # Pilote : hors numerotation, pas de BYE a son depart.
        p = Fake(port)
        p.send("PILOT")
        time.sleep(0.4)
        c = Fake(port)
        check("le pilote ne prend pas d'identifiant de joueur (J3 = 3)", c.pid == 3, str(c.pid))
        p.send("PAD 2 1 0 0 200")
        line = b.expect("PAD")
        check("commande de manette du pilote remise a sa cible seulement", line.split()[2:] == ["1", "0", "0", "200"], line)
        a.pump(0.3)
        check("... et pas aux autres", not a.take("PAD"))
        p.close()
        a.pump(0.6)
        check("depart du pilote non annonce", not a.take("BYE"), str(a.lines))

        a.send(MTX)
        c.expect("MTX 1 ")
        b.send(MTX)
        c.expect("MTX 2 ")
        c.send(MTX)
        a.expect("MTX 3 ")
        a.send(shatter)
        a.send("HP 9 16")
        c.expect("HP 1 ")
        check("destruction de glace reservee au proprietaire dans la carte commune",
              b.expect("ICEX 1 ") == "ICEX 1 " + shatter[5:] and not c.take("ICEX "), str(c.lines))

        # Etat complet pour un joueur qui entre en jeu.
        c.send("STATE")
        flag = c.expect("FLAG")
        t = c.expect("TIME")
        end = c.expect("STATEEND")
        check("etat complet : drapeau, heure, fin", (flag, t, end) == ("FLAG 0 6ca64187 1", "TIME 0 100.5 3 0", "STATEEND 1"),
              f"{flag} | {t} | {end}")

        # La reference de l'heure part : BYE, puis le suivant qui annonce prend le relais.
        a.close()
        check("depart de J1 annonce", b.expect("BYE") == "BYE 1")
        b.take("TIME"); c.take("TIME")
        b.send("TIME 200.0 4 0")
        check("releve de l'horloge : J2 devient la reference", c.expect("TIME") == "TIME 0 200.0 4 0")
        c.send("TIME 10.0 1 0")
        b.pump(0.6)
        check("... et J3, en retard, n'est pas ecoute", not b.take("TIME"), str(b.lines))

        # Un joueur en pause ne retient pas les autres : le plus avance fait avancer l'heure.
        c.send("TIME 201.0 4 0")
        check("un joueur plus avance fait avancer l'heure de la session", b.expect("TIME") == "TIME 0 201.0 4 -1")
        b.send("TIME 200.5 4 0")
        # J2, joueur de reference pour la meteo, est en retard : J3 recoit sa meteo avec l'heure de la session.
        check("... et l'ancien meneur, reste en arriere, ne la fait pas reculer", c.expect("TIME") == "TIME 0 201.0 4 0", str(c.lines))
        b.send("TIME 2.0 5 0 123.4")
        check("passage de minuit, et minuteur de lune de sang transmis tel quel", c.expect("TIME") == "TIME 0 2.0 5 0 123.4")

        # Minuteur de lune de sang : le plus avance des joueurs en ligne, donne aussi au meneur de l'heure.
        c.send("TIME 1.0 5 0 500.0")        # J3 en retard pour l'heure, en avance pour le minuteur
        b.pump(0.6)
        check("un joueur en retard n'impose pas son heure, meme avec un minuteur plus avance", not b.take("TIME"), str(b.lines))
        b.send("TIME 3.0 5 0 124.0")
        check("le minuteur redistribue est le plus avance de la session", c.expect("TIME") == "TIME 0 3.0 5 0 500.0")
        check("... et le meneur de l'heure le recoit aussi", b.expect("TIME") == "TIME 0 3.0 5 -1 500.0")
        b.send("TIME 3.5 5 0 499.0")
        c.expect("TIME")
        b.pump(0.6)
        check("... mais plus une fois son minuteur a jour", not b.take("TIME"), str(b.lines))

        # Meteo : celle du joueur de plus petit identifiant (J2), jamais celle d'un autre.
        b.send("TIME 4.0 5 2 499.0")
        check("meteo du joueur de reference redistribuee", c.expect("TIME") == "TIME 0 4.0 5 2 500.0")
        c.send("TIME 4.5 5 7 500.0")
        check("la meteo d'un autre joueur n'est pas redistribuee (-1 pour la reference)", b.expect("TIME") == "TIME 0 4.5 5 -1 500.0")
        b.send("TIME 4.2 5 3 500.0")
        check("reference en retard sur l'heure : sa meteo passe quand meme", c.expect("TIME") == "TIME 0 4.5 5 3 500.0")

        # Climat (protocole v3) : celui de la reference meteo accompagne sa meteo ; jamais celui d'un autre.
        b.send("TIME 4.6 5 2 500.0 7")
        line = c.expect("TIME")
        check("climat de la reference meteo transmis avec sa meteo", line == "TIME 0 4.6 5 2 500.0 7", line)
        c.send("TIME 4.7 5 3 500.0 9")
        line = b.expect("TIME")
        check("... la reference ne recoit pas de climat (ni celui d'un autre joueur)", line == "TIME 0 4.7 5 -1 500.0", line)

        # Drapeaux « lune de sang » : retenus, donnes dans l'etat, oublies a leur remise a zero.
        b.send("FLAGR aaaa0001 1")
        check("drapeau de lune de sang retransmis", c.expect("FLAGR") == "FLAGR 2 aaaa0001 1")
        c.send("STATE")
        got = c.expect("FLAGR")
        end = c.expect("STATEEND")
        check("... et present dans l'etat complet", (got, end) == ("FLAGR 0 aaaa0001 1", "STATEEND 2"), f"{got} | {end}")
        c.take("FLAG"); c.take("TIME")
        b.send("FLAGR aaaa0001 0")
        c.pump(0.6)
        check("sa remise a zero n'est pas imposee aux autres", not c.take("FLAGR"), str(c.lines))
        c.send("STATE")
        end = c.expect("STATEEND")
        check("... mais le serveur l'oublie", end == "STATEEND 1" and not c.take("FLAGR"), f"{end} {c.lines}")
        c.take("FLAG"); c.take("TIME")

        # Vie des ennemis : retransmise, gardee pour l'etat complet, oubliee a la lune de sang.
        # Confirmer les deux poses de cette étape : une pose J3 du scénario
        # précédent peut encore être dans la file de J2.
        b.send(f"{MTX_MATRIX} 4 MainField")
        c.expect(f"MTX 2 {MTX_MATRIX[4:]} 4 MainField")
        c.send(f"{MTX_MATRIX} 5 MainField")
        b.expect(f"MTX 3 {MTX_MATRIX[4:]} 5 MainField")
        b.send("LIFE 52859ed1 8")
        check("vie d'ennemi retransmise", c.expect("LIFE") == "LIFE 2 52859ed1 8 MainField")
        c.send("LIFE 52859ed1 3")
        check("... dans les deux sens", b.expect("LIFE") == "LIFE 3 52859ed1 3 MainField")
        c.send("STATE")
        got = c.expect("LIFE")
        c.expect("STATEEND")
        check("derniere vie annoncee donnee dans l'etat complet", got == "LIFE 0 52859ed1 3 MainField", str(got))
        c.take("FLAG"); c.take("TIME")
        b.send("FLAGR aaaa0002 1")
        c.expect("FLAGR")
        b.send("FLAGR aaaa0002 0")
        c.pump(0.4)
        c.send("STATE")
        c.expect("STATEEND")
        check("... et oubliee apres une lune de sang", not c.take("LIFE"), str(c.lines))
        c.take("FLAG"); c.take("TIME"); c.take("FLAGR")

        # Lignes invalides : le relais ne tombe pas et continue de servir les autres.
        z = Fake(port)
        junk = [b"\xff\xfe\x00garbage", b"MTX a b c d e f g h i j k l", b"TIME x y z", b"TIME 1 2", b"FLAG zz 1",
                b"FLAGR 1", b"LIFE q 3", b"WPN 1", b"PAD", b"PAD 1 2 3 4 5 6 7", b"GIFT", b"VERX", b"AUTH",
                b"TIME 1e999 1 0 nan inf", b"EMTX " + b"1 " * 14, b" ", b""]
        z.sock.sendall(b"\n".join(junk) + b"\n")
        time.sleep(0.3)
        b.send(MTX)
        line = c.expect("MTX")
        check("lignes invalides ou binaires : le relais continue de servir", line.startswith("MTX 2 "), line)
        z.close()
        y = Fake(port)
        try:
            y.sock.sendall(b"X" * 200000)
        except OSError:
            pass
        cut = y.closed(3.0)
        check("plus de 64 Ko sans fin de ligne : liaison fermee", cut, str(y.lines[:3]))
        y.close()
        b.send(MTX)
        line = c.expect("MTX")
        check("... et le relais tourne toujours", line.startswith("MTX 2 "), line)
        c.take("BYE"); b.take("BYE"); c.take("TIME"); b.take("TIME")

        # Un joueur qui revient reprend le plus petit identifiant libre.
        a2 = Fake(port)
        check("identifiant libere repris (1)", a2.pid == 1, str(a2.pid))

        # Memoire sur disque, relue par un relais relance.
        time.sleep(6.0)
        with open(state, encoding="utf-8") as f:
            saved = json.load(f)
        check("memoire ecrite sur disque", saved.get("flags") == ["6ca64187"], str(saved))
        for x in (a2, b, c):
            x.close()
        relay.kill()
        relay.wait()
        port2 = free_port()
        relay = start_relay(port2, state)
        time.sleep(0.3)
        d = Fake(port2)
        d.send("STATE")
        check("memoire relue apres redemarrage", d.expect("FLAG") == "FLAG 0 6ca64187 1")
        end = d.expect("STATEEND")
        d.pump(0.3)
        check("heure de la session relue apres redemarrage", d.take("TIME") == ["TIME 0 4.7 5 -1 500.0"] and end == "STATEEND 1", str(d.lines))
        d.close()

        # Essai de latence : chaque ligne envoyee est retardee, l'ordre est garde.
        relay.kill()
        relay.wait()
        port3 = free_port()
        relay = start_relay(port3, os.path.join(tmp, "lag.json"), "--lag", "300", "--jitter", "200")
        time.sleep(0.3)
        e = Fake(port3)
        f2 = Fake(port3)
        t0 = time.time()
        for i in range(5):
            e.send(f"MTX 1 0 0 {i} 0 1 0 0 0 0 1 0 0 MainField")
        got = [f2.expect("MTX", 3.0) for _ in range(5)]
        delay = time.time() - t0
        order = [l.split()[5] for l in got]
        check("--lag 300 : lignes retardees d'au moins 0,3 s", delay >= 0.28, f"{delay:.3f} s")
        check("... et --jitter ne change pas leur ordre", order == ["0", "1", "2", "3", "4"], str(order))

        elsewhere = f"{MTX_MATRIX} 0 CDungeon/Dungeon061"
        f2.send(MTX)
        e.expect("MTX 2 ")
        effects = ("FIRE 0 10 20 30 MainField", "HROT 3993a07b -0.5 -0.2 MainField", "ICEX 2 2 5 MainField",
                   "GDRP 7 Weapon_Sword_001 10 20 30 1800", "KAGO 1", "SWAI 7c8019ae 1 257",
                   "EAS cafe0061 QuickTurn 1", "LIFE cafe0061 12", f"EMTX cafe0061 5.0 {MTX_MATRIX[4:]}")
        effect_prefixes = tuple(line.split(" ", 1)[0] + " " for line in effects)
        for line in (*effects, "EDST cafe0061 5.0", "HP 9 16"):
            e.send(line)
        time.sleep(0.1)  # la file est alimentee, aucune ligne retardee ne peut encore etre ecrite
        f2.send(elsewhere)
        e.expect("MTX 2 ")
        f2.expect("HP 1 9 16")
        scoped = (*effect_prefixes, "EDST ", "EOWN ")
        stale = [line for prefix in scoped for line in f2.take(prefix)]
        check("--lag : le changement de carte du destinataire annule les messages spatiaux en file", not stale, str(stale))

        f2.send(MTX)
        e.expect("MTX 2 ")
        for line in (*effects, elsewhere, MTX, "HP 10 16"):
            e.send(line)
        f2.expect("HP 1 10 16")
        stale = [line for prefix in effect_prefixes for line in f2.take(prefix)]
        check("--lag : un aller-retour de la source annule les effets de son ancienne visite", not stale, str(stale))

        for line in effects:
            e.send(line)
        e.send("HP 11 16")
        f2.expect("HP 1 11 16")
        received = [line for prefix in effect_prefixes for line in f2.take(prefix)]
        expected = ["FIRE 1 0 10 20 30 MainField", "HROT 1 3993a07b -0.5 -0.2 MainField", "ICEX 1 2 2 5 MainField",
                    "GDRP 1 7 Weapon_Sword_001 10 20 30 1800 0 0 MainField", "KAGO 1 1",
                    "SWAI 1 7c8019ae 1 257 MainField",
                    "EAS 1 cafe0061 QuickTurn 1 MainField", "LIFE 1 cafe0061 12 MainField",
                    f"EMTX 1 cafe0061 5.0 {MTX_MATRIX[4:]} MainField"]
        check("--lag : les effets de la nouvelle visite sont livres dans la carte commune", received == expected, str(received))

        e.send("FLAG 01234567 1")
        f2.expect("FLAG ")
        f2.send(MTX + "\nSTATE")
        time.sleep(0.1)  # la reponse au STATE est en file et le retard n'est pas encore ecoule
        f2.send(elsewhere)
        flag = f2.expect("FLAG ")
        f2.expect("STATEEND")
        lives = f2.take("LIFE ")
        check("--lag : le changement de carte invalide les PV en attente de STATE et conserve FLAG",
              not lives and flag == "FLAG 0 01234567 1", str(lives))
        e.close()
        f2.close()

        # Mot de passe de session (protocole v4) : defi + SHA-256, jamais le mot de passe en clair.
        relay.kill()
        relay.wait()
        port4 = free_port()
        pw = "sel-de-test-" + "x" * 50   # plus de 55 octets avec le defi : empreinte sur deux blocs
        relay = start_relay(port4, os.path.join(tmp, "pw.json"), "--password", pw)
        time.sleep(0.3)
        g = Fake(port4, password=pw)
        check("mot de passe juste : WELCOME", g.expect("WELCOME") == "WELCOME")
        h = Fake(port4)
        g.send(MTX)
        h.pump(0.5)
        check("... un jeu qui n'a pas encore repondu au defi ne recoit rien de la session", not h.take("MTX"), str(h.lines))
        h.send(f"AUTH {digest(h.challenge, pw)}")
        h.expect("WELCOME")
        g.send(MTX)
        line = h.expect("MTX")
        check("... puis recoit la session une fois entre", line == "MTX 1 " + MTX[4:], line)
        bad = Fake(port4, password="mauvais")
        refused = bad.closed()
        check("mauvais mot de passe : DENY et liaison fermee", refused and "DENY" in bad.lines and "WELCOME" not in bad.lines, str(bad.lines))
        bad.close()
        replay = Fake(port4)
        replay.send(f"AUTH {digest(g.challenge, pw)}")   # reponse valable pour un autre defi
        refused = replay.closed()
        check("reponse rejouee d'une autre connexion refusee (DENY)", refused and "DENY" in replay.lines, str(replay.lines))
        replay.close()
        sneak = Fake(port4)
        sneak.send(MTX)
        refused = sneak.closed()
        g.pump(0.4)
        h.pump(0.1)
        check("etat envoye sans repondre au defi : DENY, rien ne passe",
              refused and "DENY" in sneak.lines and not g.take("MTX") and not h.take("MTX") and not g.take("BYE"), f"{sneak.lines} {g.lines}")
        sneak.close()
        pil = Fake(port4, version=None)
        pil.send("PILOT")
        check("outil de test sans reponse au defi refuse aussi", pil.closed() and "DENY" in pil.lines, str(pil.lines))
        pil.close()
        pil = Fake(port4, version=None, password=pw)
        pil.expect("WELCOME")
        pil.send("PILOT")
        time.sleep(0.2)
        pil.send(f"PAD {h.pid} 1 0 0 200")
        line = h.expect("PAD")
        check("outil de test avec le mot de passe : ses commandes passent", line.split()[2:] == ["1", "0", "0", "200"], line)
        pil.close()
        g.close()
        h.close()
    finally:
        relay.kill()
        relay.wait()

    friendly_fire_tests(check)
    friendly_fire_group_tests(check)
    friendly_fire_mixed_tests(check)
    rescue_tests(tmp, check)
    robustness_tests(tmp, check)
    relay_survival_tests(tmp, check)
    resume_tests(tmp, check)
    night_enemy_tests(check)
    critter_tests(check)
    presence_tests(check)
    shared_item_tests(check)
    with tempfile.TemporaryDirectory() as quest_tmp:
        quest_tests(quest_tmp, check)
        terminal_tests(quest_tmp, check)
        korok_reset_tests(quest_tmp, check)
        leftovers_tests(quest_tmp, check)
    beast_angle_tests(check)
    life_together_tests(check)
    life_scene_tests(check)
    world_event_tests(check)
    campfire_tests(check)
    grass_tests(check)
    lease_stop_tests(check)
    lease_first_tests(check)
    steady_tests(check)
    aggro_tests(check)
    endurance_tests(check)
    ruta_telemetry_tests(check)
    ruta_release_tests(tmp, check)
    mod_version_tests(tmp, check)
    for giver_first in (False, True):
        ledger_tests(tmp, check, giver_first)
    ledger_locked_tests(tmp, check)
    nickname_tests(check)
    encounter_tests(check)
    encounter_visit_tests(check)
    encounter_progress_tests(check)
    beast_kill_tests(check)
    boss_fight_tests(check)
    beast_eye_tests(check)
    beast_eye_delay_tests(check)
    dialogue_line_tests(check)
    dialogue_read_tests(check)
    stasis_arrow_tests(check)
    missing_anim_tests(check)
    dialogue_resume_tests(check)
    blood_moon_tests(check)
    late_wipe_tests(check)
    moon_renumber_tests(check)
    moon_sync_tests(tmp, check)
    sky_tests(check)
    world_tests(tmp, check)
    rupee_tests(tmp, check)
    rupee_load_tests(tmp, check)
    mail_tests(tmp, check)
    dropout_tests(tmp, check)
    broken_state_tests(tmp, check)
    seat_tests(check)
    return_tests(check)
    mate_tests(check)
    pop_tests(check)
    group_tests(check)
    choose_tests(check)
    number_tests(tmp, check)
    host_tests(check)

    failed = [n for n, ok in results if not ok]
    print(f"\n{len(results) - len(failed)} / {len(results)} essais passes")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
