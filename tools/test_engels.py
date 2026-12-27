"""Elke tekst van de mod in het spel bestaat in het Nederlands en in het Engels. Leest de broncode ; geen spel nodig.

Een tekst hoort in Tr("nl", "en"), in  english ? "en" : "nl"  of in een van de tabellen hieronder. Vangt niet : een Nederlandse
reden die eerst via een functie of variabele loopt (de meeste van die redenen zijn voor het logboek).
"""
import os
import re
import sys

SRC = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "plugin", "overlay", "source", "program")
DUTCH = set("de het een niet geen wordt staat kies klik je jij jouw jullie met naar bij dan nu ook zijn hem hij nog klaar terug spelen spel vriend "
            "kan moet eerst deze dit voor van uit aan om ja nee wacht wachten weg geven houd houden druk open maak doe geweigerd gestopt speler "
            "spelers verbonden verbinding ontvangen mislukt boog schild wapen pijl voorwerp poort baan uitslag minuten seconden plek tas reis "
            "teleporteren lukt gered redden verslagen roept vraagt wil zegt punten jouw samen tegen wie waar welke wereld heiligdom".split())
ENGLISH = set("the and not your you with from then this that are were done cancel back play friend close try again can must first for yes no "
              "which when wait waiting gone give hold press stopped player players connected received failed bow shield weapon arrow gate track "
              "results bag trip saved rescue defeated asks wants said points together who where world shrine sword open".split())
# In beide talen hetzelfde.
SAME = {"%s is in %s", "Shift", "Caps Lock", "Enter", "Backspace", "Tab", "Menu", "View", "Share", "Ctrl", "Alt", "Esc"}
BOTH = {"online", "offline", "Record: %s   %s", "Finish", "%s · Dur. %d", "%s · %s%s · Dur. %d", "Bonus %x/%d"}
# Teksten die met snprintf worden gemaakt en alleen in het logboek komen.
LOG_ONLY = {"leven %d -> %d, %s", "geldt als onze klap", "geldt niet als klap (net gemaakt of gevallen)", "bij allebei : %s eerst, verschil %.1f s",
            "wij", "partner", "speld %d", " wereld %016lx %x %x", "vallen kan niet, code %d",
            "objet de carte illisible (%d)"}
SINKS = {"Post", "Say", "SayInMenu", "say", "WaitFor", "SetPaneText", "ToUtf16", "ToGameText", "Refuse"}
BANNER, PAUSE, GIVE = 46, 64, 60   # notify.hpp, partner_ui.cpp, transfers.cpp (MenuLine)
# Langste naam van een knop die een speler redelijk kan hebben (icon_words.hpp).
KEYS = {"P": ("Backspace", "Backspace"), "A": ("de linkermuisknop", "right click")}

ONE = r'"(?:[^"\\]|\\.)*"'
MANY = rf'{ONE}(?:\s*{ONE})*'
ROWS = {   # tabellen : (nl, en) naast elkaar
    "relic_news.hpp": rf'\{{ Hash\({ONE}\), \d, {ONE}, ({ONE}), ({ONE}) \}}',
    "icon_words.hpp": rf'\{{ {ONE}, ({ONE}), ({ONE}) \}}',
    "mouse_moves_rules.hpp": rf'\{{ ({ONE}), ({ONE}) \}}',
    "minigame.cpp": rf'\{{ (?:{ONE}|minigame_archery::GameId), ({ONE}), ({ONE}), \d, \d \}}',
}
INDIRECT = {("line.m_Step->m_Nl", "line.m_Step->m_En"), ("info.m_NameNl", "info.m_NameEn")}


def plain(literals):
    text = "".join(m[1:-1] for m in re.findall(ONE, literals))
    text = re.sub(r"\\x([0-9a-f]{2})", lambda m: chr(int(m[1], 16)), text.encode("utf-8").decode("latin-1")).encode("latin-1").decode("utf-8")
    return text.replace("\\n", "\n").replace("\\f", "\f").replace('\\"', '"')


def words(text):
    return set(re.findall(r"[^\W\d_]+", re.sub(r"%[-+.0-9]*l*[a-z]", " ", text).lower()))


def literals(text):
    """(begin, eind, tekst, omringende aanroepen) ; zonder commentaar en ruwe tekst."""
    stack, i = [], 0
    while i < len(text):
        c = text[i]
        if text.startswith("//", i):
            i = (text.find("\n", i) + 1 or len(text)) - 1
        elif text.startswith("/*", i):
            i = text.index("*/", i) + 1
        elif c == "'" and (m := re.compile(r"'(?:\\x[0-9a-f]+|\\[0-7]+|\\.|[^'\\])'").match(text, i)):
            i = m.end() - 1
        elif c == '"' and text[i - 1] == "R":
            mark = text[i + 1:text.index("(", i)]
            i = text.index(f'){mark}"', i) + len(mark) + 1
        elif c == '"':
            m = re.compile(ONE, re.S).match(text, i)
            yield i, m.end(), m[0], tuple(stack)
            i = m.end() - 1
        elif c in "([{":
            m = re.search(r"([A-Za-z_]\w*)\s*$", text[max(0, i - 60):i])
            stack.append(m[1] if m and c == "(" else c)
        elif c in ")]}" and stack:
            stack.pop()
        i += 1


def arguments(text, i):
    """De argumenten van een aanroep, i staat net na het haakje."""
    parts, depth, start = [], 1, i
    while True:
        c = text[i]
        if c == '"':
            i = re.compile(ONE, re.S).match(text, i).end()
            continue
        depth += (c in "([{") - (c in ")]}")
        if depth == 0 or (c == "," and depth == 1):
            parts.append(" ".join(text[start:i].split()))
            start = i + 1
        if depth == 0:
            return parts, i
        i += 1


def filled(text, side):
    return re.sub(r"\{(\w+)\}", lambda m: KEYS.get(m[1], (m[1], m[1]))[side], text)


def check(name, text):
    """(aantal teksten, fouten) van een bronbestand."""
    wrong, pairs, spans = [], [], []
    code = re.sub(r"/\*.*?\*/", lambda m: re.sub(r"[^\n]", " ", m[0]), text, flags=re.S)
    line = lambda at: f"{name}:{text.count(chr(10), 0, at) + 1}"
    for m in re.finditer(r"(?<![\w>])Tr\(", code):
        args, end = arguments(code, m.end())
        if len(args) != 2 or name == "config.hpp":
            continue
        if all(re.fullmatch(MANY, a) for a in args):
            pairs.append((m.start(), args[0], args[1]))
            spans.append((m.start(), end))
        elif tuple(args) not in INDIRECT:
            wrong.append(f"{line(m.start())} : Tr zonder twee vaste teksten : {args}")
    for m in re.finditer(rf"\b(?:english|g_English) \?\s*({MANY})\s*:\s*({MANY})", code):
        pairs.append((m.start(), m[2], m[1]))
        spans.append(m.span())
    if name in ROWS:
        rows = list(re.finditer(ROWS[name], code))
        if not rows:
            wrong.append(f"{name} : tabel met teksten niet gevonden, pas ROWS aan")
        for m in rows:
            pairs.append((m.start(), m[1], m[2]))
            spans.append(m.span())
    for at, a, b in pairs:
        nl, en = plain(a), plain(b)
        say = lambda what: wrong.append(f"{line(at)} : {what} : {nl!r} / {en!r}")
        if words(en) & DUTCH - ENGLISH:
            say("Nederlands in het Engels")
        if words(nl) & ENGLISH - DUTCH:
            say("Engels in het Nederlands")
        if nl == en and nl not in SAME and len(nl) > 1:
            say("twee keer hetzelfde")
        if re.findall(r"%[-+0-9]*[a-z]", nl) != re.findall(r"%[-+0-9]*[a-z]", en):
            say("andere invulplekken")
        if sorted(re.findall(r"\{\w+\}", nl)) != sorted(re.findall(r"\{\w+\}", en)):
            say("andere knoppen")
    for start, end, literal, calls in literals(text):
        inside = next((s for s in spans if s[0] <= start < s[1]), None)
        value = plain(literal)
        sink = next((c for c in reversed(calls) if c in SINKS), None)
        if inside is None:
            if not re.search(r"[^\W\d_]{3}", re.sub(r"%[-+.0-9]*l*[a-z]", "", value)) or value in BOTH | LOG_ONLY or "Log" in calls:
                continue
            if calls and calls[-1] in SINKS - {"Refuse"}:
                wrong.append(f"{line(start)} : tekst zonder vertaling : {value!r}")
            elif "snprintf" in calls and words(value) & DUTCH:
                wrong.append(f"{line(start)} : Nederlandse tekst zonder Engels (alleen logboek ? zet hem in LOG_ONLY) : {value!r}")
        elif sink and "%s" not in value:
            length = max(len(filled(value, 0)) if words(value) & DUTCH else 0, len(filled(value, 1)))
            most = {"WaitFor": BANNER - len("Teleport waits: "), "say": PAUSE, "SayInMenu": GIVE}.get(sink, BANNER)
            if length > most:
                wrong.append(f"{line(start)} : {length} tekens, er passen er {most} : {value!r}")
    return len(pairs), wrong


def main():
    # Eerst de test zelf : hij moet deze fouten vinden.
    for bad in ('Post("Wacht even op je vriend");', 'Post(Tr("Wacht even", "Wacht even"));', 'Post(Tr("%d punten", "%s points"));', 'Post(Tr("Druk op {A}", "Press {B}"));',
                'std::snprintf(msg, sizeof(msg), "%s is weg", name);', 'Say(Tr("Kan nu niet", reden));', 'const char* t = english ? "Kies een spel" : "Choose a game";',
                'Post(Tr("Dit is een veel te lange tekst voor de banner van het spel", "Short"));'):
        assert check("proef.cpp", bad)[1], bad
    for good in ('Post(Tr("Kan nu niet", "Not possible now"));', 'Logging.Log("de vriend is weg");', '/* Post("het spel") */', "Post(Tr(\"%s is weg\", \"%s left\"), '\"');"):
        assert not check("proef.cpp", good)[1], good
    count, wrong = 0, []
    for name in sorted(os.listdir(SRC)):
        if name.endswith((".cpp", ".hpp")):
            with open(os.path.join(SRC, name), encoding="utf-8") as f:
                n, bad = check(name, f.read())
            count += n
            wrong += bad
    assert count > 400, f"maar {count} teksten gevonden : de test leest de broncode niet goed"
    print("\n".join("FOUT " + w for w in wrong) or f"goed : {count} teksten, allemaal in twee talen")
    return bool(wrong)


if __name__ == "__main__":
    sys.stdout.reconfigure(encoding="utf-8")
    sys.exit(main())
