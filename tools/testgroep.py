"""P2, P3 en P4 als nep-spelers naast een echt spel (de host, P1). Elke speler is een gewone testmaat.py met al zijn commando's.

Server : python tools/relay.py --port 47960 --state <testmap>/spelers.json   (vier spelers is standaard)
Groep  : python tools/testgroep.py 47960 <commandobestand> [aantal 1..3, standaard 3]   (wachtwoord in COOP_PASSWORD)

In het commandobestand, elke regel een opdracht :  <speler> <commando van testmaat.py>
  2 follow 3               P2 (Rood) loopt mee, 3 m voor Link
  3 tpa hier               P3 (Groen) vraagt Link om te komen ; tpa naar : hij wil zelf naar Link
  4 give Item_Fruit_A 2    P4 (Geel) geeft Link twee appels ; 4 krijg nee : hij weigert wat Link geeft
  2 vijand mee             P2 kent de vijanden ook ; daarna 2 vijand sla, of 2 vijand leven 4 (echt schade)
  3 hp 0 40                P3 is dood en kan dus niemand redden
  4 leave | 4 join         P4 valt weg en komt terug (moet weer P4 zijn)
  alle spiegel 3 0         allemaal tegelijk ; quit : alles stoppen
De spelers komen 3 s na elkaar binnen, zodat de nummers kloppen, en staan op 4, 6 en 8 m voor Link.
"""
import os
import subprocess
import sys
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
PORT, CMD = sys.argv[1], os.path.abspath(sys.argv[2])
PLAYERS = range(2, 2 + (int(sys.argv[3]) if len(sys.argv) > 3 else 3))


def show(player, pipe):
    for line in pipe:
        print(f"P{player} {line}", end="", flush=True)


open(CMD, "a").close()
with open(CMD) as f:
    f.seek(0, 2)
    pos = f.tell()
procs = {}
try:
    for player in PLAYERS:
        env = dict(os.environ, COOP_TESTSPELER=str(player), PYTHONIOENCODING="utf-8")
        procs[player] = subprocess.Popen([sys.executable, "-u", os.path.join(HERE, "testmaat.py"), PORT, f"{CMD}.p{player}"], env=env,
                                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8")
        threading.Thread(target=show, args=(player, procs[player].stdout), daemon=True).start()
        time.sleep(3)
    print("klaar : P" + ", P".join(map(str, PLAYERS)), flush=True)
    done = False
    while not done and any(p.poll() is None for p in procs.values()):
        with open(CMD) as f:
            f.seek(pos)
            new = f.read()
            pos = f.tell()
        for line in new.splitlines():
            who, _, command = line.strip().partition(" ")
            done |= who == "quit"
            to = PLAYERS if who == "alle" else [int(who)] if who.isdigit() and int(who) in PLAYERS else []
            if not to and who and who != "quit":
                print("onbekende speler :", line.strip(), flush=True)
            for player in to:
                with open(f"{CMD}.p{player}", "a") as f:
                    f.write(command + "\n")
        time.sleep(0.1)
finally:
    for p in procs.values():
        p.terminate()
        p.wait()
    for player in PLAYERS:
        if os.path.exists(f"{CMD}.p{player}"):
            os.remove(f"{CMD}.p{player}")
