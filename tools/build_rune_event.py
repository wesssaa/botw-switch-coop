"""Gebeurtenis CoopRune : de runen en de motor geven met de eigen « download »-scène van het spel (testpakket).

Waarom een eigen gebeurtenis (onderzocht op de RomFS 1.9.0, 21-12-2026) : de actie
EventSystemActor.Demo_OpenItemDownloadDemo staat alleen in
  - Demo003_0 <Item01..Item04> (ItemType 0 bom, 1 magneet, 2 stasis, 3 cryonis) : de terminals van het
    Plateau. Elk punt warpt Link naar Arg_Destination* (zonder argumenten : onbekend punt), laat de
    terminal-acteurs (DgnObj_DownloadTerminalBody_A_01, FldObj_DownloadTerminal_A_01) animeren, camera's
    C01..C04 rond de terminal, stem NPC_DRCVoice, en zet IsDownloadDemo en IsGet_Obj_<rune> aan ;
  - Demo032_0 <Demo032_0> (ItemType 4 camera, en de upgrades) : het lab van Hateno, keuzevlaggen van
    Purah en Symin, fader, terminal « HatenoTanmatsu » ; zet IsGet_Obj_Camera/Album/PictureBook/SheikPadLv2 ;
  - Demo645_0 <Demo645_0> (ItemType 5 motor) : einde van de Proef van de Held ; zet Clear_FinalTrial,
    Die_Boss_FinalTrial, BalladOfHeroes_Step06 en wisselt van scène (Demo_ChangeScene naar Demo646_0).
Geen van die punten kan los gestart worden zonder warp, ontbrekende acteurs of questvlaggen. Daarom een
eigen flowchart met alleen EventSystemActor-acties : per item IsDownloadDemo aan, de download-scène (met
dezelfde parameters als het origineel), even wachten, het menu sluiten, de IsGet-vlag(gen) aan.

Uitvoer (map romfs van de mod) :
  Event/CoopRune.sbeventpack : EventFlow/CoopRune.bfevfl, Demo/CoopRune.bdemo (kopie van de kale
      systeemdemo Demo025_2), Sound/Resource/Event_TerminalDownloadCommon.bars (geluid van de download,
      uit Demo003_0 van de gebruiker) ;
  Pack/Bootup.pack : Event/EventInfo.product.sbyml met de punten CoopRune<Rune_*> (minimale demo-instelling,
      zoals Demo025_1) ; bestaat <uitvoer>/Pack/Bootup.pack al (tools/build_coop_layout.py), dan wordt die
      aangevuld, anders die van de RomFS ;
  System/Resource/ResourceSizeTable.product.srsizetable : de nieuwe bestanden en de grotere EventInfo.

Volgorde : build_puppet.py (schrijft de tabel opnieuw) -> build_coop_layout.py (schrijft Bootup.pack opnieuw
uit de RomFS) -> dit script. Opnieuw draaien is veilig (de groottes gaan uit van de waarden van het spel).

Gebruik : python -I tools/build_rune_event.py <romfs> <uitvoer> [--evfl-path <map met evfl>] [--no-sound]
Afhankelijkheden : oead, rstb, evfl (PyPI ; evfl hoort niet bij de launcher : installeer het met
pip install -t <map> evfl en geef die map met --evfl-path).
"""
import argparse
import os
import sys

import oead
import rstb
import rstb.util

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from build_coop_layout import replace_in_sarc, check_alignment  # noqa: E402

EVENT = "CoopRune"
EVENT_INFO = "Event/EventInfo.product.sbyml"
EVENT_INFO_RSTB = "Event/EventInfo.product.byml"
SOUND = "Sound/Resource/Event_TerminalDownloadCommon.bars"
SOUND_SRC = "Demo003_0"
BDEMO_SRC = "Demo025_2"

# Punt -> (ItemType van Demo_OpenItemDownloadDemo, vlaggen voor, vlaggen na). Zelfde volgorde als het origineel :
# Demo003_0 zet IsGet_Obj_<rune> na de download, Demo032_0 zet IsGet_Obj_Camera ervoor en Album/PictureBook erna.
ENTRIES = [
    ("Rune_RemoteBomb", 0, [], ["IsGet_Obj_RemoteBomb"]),
    ("Rune_Magnesis", 1, [], ["IsGet_Obj_Magnetglove"]),
    ("Rune_Stasis", 2, [], ["IsGet_Obj_StopTimer"]),
    ("Rune_Cryonis", 3, [], ["IsGet_Obj_IceMaker"]),
    ("Rune_Camera", 4, ["IsGet_Obj_SheikPadLv2", "IsGet_Obj_Camera"], ["IsGet_Obj_Album", "IsGet_Obj_PictureBook"]),
    ("Rune_Motorcycle", 5, [], ["IsGet_Obj_Motorcycle"]),
]
CLOSE_AFTER = 90  # beelden tussen het einde van de download en het sluiten (origineel : 70 + een bericht)


def read_sarc(path):
    raw = open(path, "rb").read()
    return oead.Sarc(oead.yaz0.decompress(raw) if raw[:4] == b"Yaz0" else raw)


def build_flow():
    import io
    from evfl import EventFlow, Flowchart, Actor, ActorIdentifier, Container, Event, ActionEvent
    from evfl.common import StringHolder
    from evfl.util import IdGenerator, make_rindex

    flow = EventFlow()
    flow.name = EVENT
    chart = Flowchart()
    chart.name = EVENT
    esa = Actor()
    esa.identifier = ActorIdentifier("EventSystemActor")
    actions = ["Demo_WaitFrame", "Demo_FlagON", "Demo_OpenItemDownloadDemo", "Demo_CloseItemMenu"]
    esa.actions = [StringHolder(a) for a in actions]
    chart.actors.append(esa)

    def action(name, **params):
        e = Event()
        e.data = ActionEvent()
        e.data.actor = make_rindex(esa)
        e.data.actor_action = make_rindex(esa.find_action(name))
        e.data.params = Container()
        e.data.params.data["IsWaitFinish"] = True
        for k, v in params.items():
            e.data.params.data[k] = v
        return e

    idgen = IdGenerator()
    for entry, item_type, before, after in ENTRIES:
        chain = [action("Demo_FlagON", FlagName="IsDownloadDemo")]
        chain += [action("Demo_FlagON", FlagName=f) for f in before]
        chain.append(action("Demo_OpenItemDownloadDemo", ItemType=item_type, IsEquip=True, IsPowerUp=False,
                            IsPlayerClose=False))
        chain.append(action("Demo_WaitFrame", Frame=CLOSE_AFTER))
        chain.append(action("Demo_CloseItemMenu"))
        chain += [action("Demo_FlagON", FlagName=f) for f in after]
        # Voegt een WaitFrame(1) toe aan begin en eind (en elke 10 acties) : het BotW-gebeurtenissysteem ruimt dan
        # de actiecontexten op (evfl, botw_add_action_chain_and_entry).
        chart.botw_add_action_chain_and_entry(entry, chain, idgen)
    flow.flowchart = chart
    buf = io.BytesIO()
    if not flow.write(buf):
        raise SystemExit("bfevfl niet geschreven")
    data = buf.getvalue()
    # Teruglezen : namen, punten en acties.
    check = EventFlow()
    check.read(data)
    names = sorted(ep.name for ep in check.flowchart.entry_points)
    if names != sorted(e[0] for e in ENTRIES) or check.flowchart.name != EVENT:
        raise SystemExit("bfevfl teruggelezen anders dan verwacht")
    return data


def event_info_entry():
    """Minimale demo-instelling (zoals Demo025_1<Demo025_1>), plus het geluid van de download als dat meegaat."""
    e = oead.byml.Hash()
    e["demo_event"] = True
    e["disable_event_start_interval"] = True
    e["is_startable_air"] = True
    e["is_timeline"] = False
    e["mode"] = "Seamless"
    return e


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("romfs")
    ap.add_argument("out")
    ap.add_argument("--evfl-path", help="map waarin evfl staat (pip install -t)")
    ap.add_argument("--no-sound", action="store_true", help="zonder het geluid van de download (slink_user)")
    args = ap.parse_args()
    if args.evfl_path:
        sys.path.insert(0, os.path.abspath(args.evfl_path))
    try:
        import evfl  # noqa: F401
    except ImportError:
        raise SystemExit("evfl ontbreekt : pip install -t <map> evfl, en dan --evfl-path <map>")

    events = os.path.join(args.romfs, "Event")
    # 1. Gebeurtenispakket.
    bfevfl = build_flow()
    src_demo = read_sarc(os.path.join(events, f"{BDEMO_SRC}.sbeventpack"))
    bdemo = bytes(src_demo.get_file(f"Demo/{BDEMO_SRC}.bdemo").data)
    writer = oead.SarcWriter.from_sarc(src_demo)
    writer.files.clear()
    # Zoals de pakketten van het spel : elk bestand op 0x100 (from_sarc raadt anders 4).
    writer.set_min_alignment(0x100)
    writer.files[f"EventFlow/{EVENT}.bfevfl"] = bfevfl
    writer.files[f"Demo/{EVENT}.bdemo"] = bdemo
    if not args.no_sound:
        snd = read_sarc(os.path.join(events, f"{SOUND_SRC}.sbeventpack")).get_file(SOUND)
        if snd is None:
            raise SystemExit(f"{SOUND} niet in {SOUND_SRC}")
        writer.files[SOUND] = bytes(snd.data)
    _, pack = writer.write()
    pack = bytes(pack)
    reread = oead.Sarc(pack)
    if sorted(f.name for f in reread.get_files()) != sorted(writer.files.keys()):
        raise SystemExit("pakket teruggelezen anders dan verwacht")

    # 2. EventInfo in Bootup.pack (ter plaatse vervangen ; de rest van het archief blijft gelijk).
    boot_out = os.path.join(args.out, "Pack", "Bootup.pack")
    boot_game = os.path.join(args.romfs, "Pack", "Bootup.pack")
    boot_in = boot_out if os.path.exists(boot_out) else boot_game
    boot_bytes = open(boot_in, "rb").read()
    boot = oead.Sarc(boot_bytes)
    comp = bytes(boot.get_file(EVENT_INFO).data)
    info_raw = bytes(oead.yaz0.decompress(comp))
    info = oead.byml.from_binary(info_raw)
    game_info_len = len(oead.yaz0.decompress(bytes(oead.Sarc(open(boot_game, "rb").read()).get_file(EVENT_INFO).data)))
    for entry, _, _, _ in ENTRIES:
        e = event_info_entry()
        if not args.no_sound:
            e["slink_user"] = "Event_TerminalDownloadCommon"
        info[f"{EVENT}<{entry}>"] = e
    new_info = bytes(oead.byml.to_binary(info, big_endian=False, version=2))
    check = oead.byml.from_binary(new_info)
    if len(check) != len(info) or any(f"{EVENT}<{e[0]}>" not in check for e in ENTRIES):
        raise SystemExit("EventInfo teruggelezen anders dan verwacht")
    header = oead.yaz0.get_header(comp)
    new_comp = bytes(oead.yaz0.compress(new_info, data_alignment=header.data_alignment))
    new_boot = replace_in_sarc(boot_bytes, EVENT_INFO, new_comp)
    rb = oead.Sarc(new_boot)
    old_files = {f.name: bytes(f.data) for f in boot.get_files()}
    new_files = {f.name: bytes(f.data) for f in rb.get_files()}
    if set(old_files) != set(new_files):
        raise SystemExit("lijst van bestanden in Bootup.pack veranderd")
    for name, data in old_files.items():
        if name != EVENT_INFO and data != new_files[name]:
            raise SystemExit(f"{name} veranderd in Bootup.pack")
    check_alignment(boot_bytes, new_boot, 0x2000)

    # 3. Tabel met groottes. Te groot is onschuldig, te klein laat het spel vastlopen : de rekenmachine van rstb
    #    zat op de originelen 24 tot 48 bytes te laag (Demo003_0), dus 4 KiB marge.
    rstb_out = os.path.join(args.out, "System", "Resource", "ResourceSizeTable.product.srsizetable")
    rstb_game = os.path.join(args.romfs, "System", "Resource", "ResourceSizeTable.product.srsizetable")
    table = rstb.util.read_rstb(rstb_out if os.path.exists(rstb_out) else rstb_game, be=False)
    game_table = rstb.util.read_rstb(rstb_game, be=False)
    calc = rstb.SizeCalculator()
    sizes = {
        f"Event/{EVENT}.beventpack": calc.calculate_file_size_with_ext(pack, False, ".beventpack") + 4096,
        f"EventFlow/{EVENT}.bfevfl": calc.calculate_file_size_with_ext(bfevfl, False, ".bfevfl") + 4096,
        f"Demo/{EVENT}.bdemo": game_table.get_size(f"Demo/{BDEMO_SRC}.bdemo"),
        EVENT_INFO_RSTB: game_table.get_size(EVENT_INFO_RSTB) + max(0, len(new_info) - game_info_len) + 4096,
    }
    if not args.no_sound and not table.is_in_table(SOUND):
        raise SystemExit(f"{SOUND} niet in de tabel met groottes")
    for name, size in sizes.items():
        if size <= 4096:
            raise SystemExit(f"grootte onbekend voor {name}")
        table.set_size(name, size)

    # Schrijven op het eind : eerst de tabel, dan de bestanden.
    os.makedirs(os.path.dirname(rstb_out), exist_ok=True)
    rtmp = rstb_out[:-len(".srsizetable")] + ".tmp.srsizetable"  # extensie .s* : write_rstb comprimeert in Yaz0
    rstb.util.write_rstb(table, rtmp, be=False)
    back = rstb.util.read_rstb(rtmp, be=False)
    if any(back.get_size(n) != s for n, s in sizes.items()):
        raise SystemExit("tabel met groottes teruggelezen anders")
    os.replace(rtmp, rstb_out)
    dest = os.path.join(args.out, "Event", f"{EVENT}.sbeventpack")
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    with open(dest + ".tmp", "wb") as f:
        f.write(oead.yaz0.compress(pack))
    os.replace(dest + ".tmp", dest)
    os.makedirs(os.path.dirname(boot_out), exist_ok=True)
    with open(boot_out + ".tmp", "wb") as f:
        f.write(new_boot)
    os.replace(boot_out + ".tmp", boot_out)

    print(f"{dest} : {reread.get_num_files()} bestanden, {len(pack)} bytes uitgepakt, punten "
          f"{', '.join(e[0] for e in ENTRIES)}")
    print(f"EventInfo : {len(info_raw)} -> {len(new_info)} bytes ({EVENT}<...> x{len(ENTRIES)}), Bootup.pack uit "
          f"{'de uitvoer' if boot_in == boot_out else 'de RomFS'} : {len(boot_bytes)} -> {len(new_boot)} bytes")
    for name, size in sizes.items():
        print(f"  {size:8} {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
