"""Koppelt elk voetstuk op de kaart aan zijn toren of schrijn (plugin terminal_links.inc).

Een voetstuk heeft een eigen vlag ("de Sheikah Slate is erin geweest"), los van de vlag van de toren (MapTower_NN) of
de deur (Open_DungeonNNN). Staat de eerste aan zonder de tweede, dan is het voetstuk blauw en doet het niets meer,
terwijl de toren of de deur nog dicht is. flags.cpp zet dat recht met deze tabel.

De tweede tabel doet hetzelfde voor de Goddelijke Beesten : hun terminals en raadsels horen pas aan te staan als de
quest van dat Beest loopt. relay.py heeft dezelfde lijsten (BEAST_FLAGS en TOWER_TERMINALS, tussen de merktekens).

Gebruik : python tools/build_terminal_links.py <romfs-1.9.0> <flags.tsv> <uitvoer .inc> <relay.py>
Nodig in de RomFS : Pack/TitleBG.pack en Pack/Remains{Wind,Water,Fire,Electric}.pack (tools/romfs-extract).
"""
import csv
import re
import sys
import zlib

import oead


BEASTS = ("Wind", "Water", "Fire", "Electric")
# Vijanden, ogen van Ganon en vaten komen vanzelf terug ; kisten, hartvaten, de bazen en de kaartterminal zijn van ieder zelf.
NOT_BEAST = re.compile(r"Enemy_|GanonGrudge|TBox_|Obj_HeartUtuwa|Barrel|FldObj_DownloadTerminal_A_01$")


def crc(name):
    return zlib.crc32(name.encode())


def load_pack(path):
    raw = open(path, "rb").read()
    return oead.Sarc(raw if raw[:4] == b"SARC" else oead.yaz0.decompress(raw))


def beast_flags(romfs, known, beast):
    names = {n for n in known if re.match(rf"Remains{beast}_(?!SmallKey|1st$|2nd$)", n)}
    for f in load_pack(f"{romfs}/Pack/Remains{beast}.pack").get_files():
        if f.name.startswith("Map/MainFieldDungeon/") and f.name.endswith(".smubin"):
            for o in oead.byml.from_binary(oead.yaz0.decompress(bytes(f.data))).get("Objs", []):
                flag = f"MainFieldDungeon_{o['UnitConfigName']}_{int(o['HashId'])}"
                if flag in known and not NOT_BEAST.search(str(o["UnitConfigName"])):
                    names.add(flag)
    return names


def write_relay(path, towers, beasts):
    s = open(path, encoding="utf-8", newline="").read()
    nl = "\r\n" if "\r\n" in s else "\n"
    begin, end = "# BEGIN build_terminal_links.py", "# EINDE build_terminal_links.py"

    def lines(hashes):
        words = [f"{h:08x}" for h in sorted(hashes)]
        return nl.join('        "' + " ".join(words[i:i + 11]) + (' "' if i + 11 < len(words) else '"')
                       for i in range(0, len(words), 11))
    body = [begin, "TOWER_TERMINALS = frozenset(int(h, 16) for h in (", lines(towers), "    ).split())",
            "BEAST_FLAGS = {   # vlag van de quest, vlag van het bevrijde Beest -> alles in dat Beest"]
    for beast, names in beasts.items():
        body += [f"    (0x{crc(beast + '_Relic_Activated'):08x}, 0x{crc('Clear_Remains' + beast):08x}): "
                 f"frozenset(int(h, 16) for h in (  # {beast}", lines(map(crc, names)), "    ).split()),"]
    body += ["}", end]
    a, b = s.index(begin), s.index(end) + len(end)
    open(path, "w", encoding="utf-8", newline="").write(s[:a] + nl.join(body) + s[b:])


def main(romfs, catalog, out, relay):
    with open(catalog, encoding="utf-8") as f:
        known = {r["name"] for r in csv.DictReader(f, delimiter="\t") if r["type"] == "bool_data" and r["IsSave"] == "True"}
    pack = load_pack(romfs + "/Pack/TitleBG.pack")
    terminals, towers, shrines = [], [], []
    for f in pack.get_files():
        if not re.match(r"Map/MainField/.*_Static\.smubin$", f.name):
            continue
        for o in oead.byml.from_binary(oead.yaz0.decompress(bytes(f.data)))["Objs"]:
            name, pos = str(o["UnitConfigName"]), [float(x) for x in o["Translate"]]
            params = o.get("!Parameters", {})
            flag = f"MainField_{name}_{int(o['HashId'])}"
            if re.match(r"(FldObj_DownloadTerminal|DgnObj_EntranceTerminal)", name) and flag in known:
                terminals.append((flag, name, pos))
            if m := re.fullmatch(r"Location_MapTower(\d\d)", str(params.get("SaveFlag", ""))):
                towers.append((f"MapTower_{m[1]}", pos))
            if name == "LocationTag" and (m := re.fullmatch(r"Dungeon(\d{3})", str(params.get("MessageID", "")))):
                shrines.append((f"Open_Dungeon{m[1]}", pos))

    links = {}
    for flag, name, pos in terminals:
        # Plat gemeten : het reispunt van een toren ligt 70 m onder zijn voetstuk. Schrijnen liggen ver uit elkaar.
        gates, reach = (towers, 1.0) if name.startswith("FldObj") else (shrines, 60.0)
        dist, gate = min((((p[0] - pos[0]) ** 2 + (p[2] - pos[2]) ** 2) ** 0.5, g) for g, p in gates)
        if dist <= reach and gate in known:
            links[flag] = gate
        else:
            print(f"niet gekoppeld : {flag} op {[round(x) for x in pos]} (dichtstbij {gate}, {dist:.0f} m)")
    count = {k: sum(g.startswith(k) for g in links.values()) for k in ("MapTower", "Open_Dungeon")}
    print(count, "dubbel :", len(links) - len(set(links.values())))
    beasts = {b: beast_flags(romfs, known, b) for b in BEASTS}
    owners = [n for names in beasts.values() for n in names]
    if len(owners) != len(set(owners)):
        raise SystemExit("een vlag hoort bij twee Beesten")
    print({b: len(n) for b, n in beasts.items()})
    with open(out, "w", encoding="utf-8", newline="\n") as f:
        f.write("        /* Gemaakt door tools/build_terminal_links.py : { vlag van het voetstuk, vlag van zijn toren of schrijn }. */\n"
                "        constexpr TerminalLink TerminalLinks[] = {\n")
        for flag, gate in sorted(links.items(), key=lambda x: (x[1], x[0])):
            f.write(f"            {{ 0x{crc(flag):08x}, 0x{crc(gate):08x} }}, /* {gate} */\n")
        f.write("        };\n\n        /* { vlag van een terminal of raadsel, nummer van het Beest in BeastGates }. */\n"
                "        constexpr BeastFlag BeastFlags[] = {\n")
        for i, names in enumerate(beasts.values()):
            for name in sorted(names):
                f.write(f"            {{ 0x{crc(name):08x}, {i} }}, /* {name} */\n")
        f.write("        };\n")
    write_relay(relay, [crc(t) for t, g in links.items() if g.startswith("MapTower")], beasts)


if __name__ == "__main__":
    if len(sys.argv) != 5:
        sys.exit(__doc__)
    main(*sys.argv[1:])
