"""Nagespeelde gasten voor de proef met drie en vier spelers (het spel zelf is de host, P1).

Server : python tools/relay.py --port 47960 --max-players 4 --mates 1 --state <testmap>/spelers.json [--password ...]
Gasten : python tools/testspelers.py 47960 [aantal 1..3, standaard 3]   (wachtwoord in COOP_PASSWORD)

  P2 Rood    staat 4 m naast Link en loopt mee
  P3 Groen   loopt een rondje van 60 m om Link en zet na 20 s een kaartspeld op zijn plek
  P4 Geel    staat 600 m naar het oosten ; na 90 s valt hij 20 s weg (en moet daarna weer P4 zijn)
"""
import hashlib
import math
import os
import socket
import sys
import time

PORT = int(sys.argv[1])
COUNT = int(sys.argv[2]) if len(sys.argv) > 2 else 3
PASSWORD = os.environ.get("COOP_PASSWORD", "")
T0 = time.time()


def log(*a):
    print(f"{time.time() - T0:7.1f}s", *a, flush=True)


class Guest:
    def __init__(self, name, address):
        self.name, self.address = name, address
        self.sock, self.buf, self.pid, self.number, self.host = None, b"", 0, 0, None
        self.pin = False
        self.link = None    # (x, y, z, scene) van de host

    def connect(self):
        # Eigen adres : de server ziet wie op zijn eigen adres binnenkomt als de host.
        self.sock = socket.create_connection(("127.0.0.1", PORT), timeout=10, source_address=(self.address, 0))
        while b"\n" not in self.buf:
            self.buf += self.sock.recv(4096)
        line, self.buf = self.buf.split(b"\n", 1)
        hello = line.decode().split()
        self.pid = int(hello[1])
        proof = hashlib.sha256((hello[3] + PASSWORD).encode()).hexdigest() if PASSWORD else "0"
        self.send("VER 7", "AUTH " + proof, "NICK " + self.name.encode().hex(), "CAP ROST 1")
        self.sock.setblocking(False)

    def send(self, *lines):
        self.sock.sendall("".join(line + "\n" for line in lines).encode())

    def close(self):
        if self.sock:
            self.sock.close()
        self.sock, self.buf, self.link = None, b"", None

    def read(self):
        try:
            data = self.sock.recv(65536)
        except BlockingIOError:
            return
        if not data:
            raise ConnectionError("server weg")
        self.buf += data
        *lines, self.buf = self.buf.split(b"\n")
        for line in lines:
            p = line.decode("utf-8", "replace").split()
            if p[:1] == ["SEAT"]:
                if int(p[1]) == self.pid:
                    self.number = int(p[2])
                    log(self.name, "is P" + p[2])
                elif p[2] == "1":
                    self.host = int(p[1])
            elif p[:1] == ["MTX"] and int(p[1]) == self.host:
                self.link = (float(p[5]), float(p[9]), float(p[13]), p[-1])
            elif p[:1] == ["SPOT"] and int(p[1]) == self.host:
                self.link = (float(p[2]), float(p[3]), float(p[4]), p[-1])
            elif p[:1] in (["TPQ"], ["TPR"], ["GIVE"], ["SAVED"], ["MPIN"]):
                log(self.name, "krijgt", " ".join(p))

    def step(self, now, dx, dz, forward, life):
        if self.link is None:
            return
        x, y, z, scene = self.link[0] + dx, self.link[1], self.link[2] + dz, self.link[3]
        fx, fz = forward
        self.send(f"MTX {fz:.4f} 0 {fx:.4f} {x:.3f} 0 1 0 {y:.3f} {-fx:.4f} 0 {fz:.4f} {z:.3f} 0 {scene}")
        if int(now * 10) % 10 == 0:
            self.send(f"HP {life} 40")


guests = [Guest("Rood", "127.0.0.2"), Guest("Groen", "127.0.0.3"), Guest("Geel met een lange naam", "127.0.0.4")][:COUNT]
for guest in guests:
    guest.connect()
    time.sleep(2.5)     # op volgorde binnenkomen
away = 0
while True:
    now = time.time() - T0
    for i, guest in enumerate(guests):
        if i == 2:
            if away == 0 and now > 90:
                away = now
                guest.close()
                log(guest.name, "valt weg")
            elif guest.sock is None and now - away > 20:
                guest.connect()
                log(guest.name, "komt terug")
        if guest.sock is None:
            continue
        guest.read()
        a = now / 60 * 2 * math.pi
        dx, dz, forward, life = [(4, 0, (0, 1), 40), (60 * math.cos(a), 60 * math.sin(a), (-math.sin(a), math.cos(a)), 23), (600, 0, (-1, 0), 12)][i]
        guest.step(now, dx, dz, forward, life)
        if i == 1 and not guest.pin and now > 20 and guest.link:
            guest.pin = True
            guest.send(f"MPIN 2 1 {guest.link[0] + dx:.2f} {guest.link[1]:.2f} {guest.link[2] + dz:.2f} 0")
            log(guest.name, "zet een kaartspeld (geel)")
    time.sleep(0.1)
