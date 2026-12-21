"""Administration du journal des transferts (tools/coop_ledger.py), relais arrêté ou non.

Récupération explicite quand le jeu ne peut pas trancher (deux exemplaires durables après le rechargement d'un
point antérieur au débit) : la divergence reste bloquée jusqu'à une décision humaine.

Usage :
  python tools/ledger_admin.py <journal.sqlite3> etat
  python tools/ledger_admin.py <journal.sqlite3> historique <transfert>
  python tools/ledger_admin.py <journal.sqlite3> resoudre <transfert> garder_les_deux|objet_rendu
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import coop_ledger as L  # noqa: E402


def show(t):
    return (f"{t.transfer_id}  {t.state:<9}  {t.item} x{t.count}  donneur {t.giver[:8]}  "
            f"receveur {(t.receiver or '-')[:8]}  rev {t.giver_rev}/{t.receiver_rev}")


def main(argv):
    if len(argv) < 3 or not os.path.exists(argv[1]):
        print(__doc__)
        return 2
    led = L.Ledger(argv[1])
    try:
        cmd = argv[2]
        if cmd == "etat":
            print(f"partie {led.session_id}, profils {', '.join(p[:8] for p in led.members())}")
            for title, rows in (("en dépôt", led.escrow()), ("divergences", led.disputes())):
                print(f"{title} : {len(rows)}")
                for t in rows:
                    print("  " + show(t))
            opened = [t for p in led.members() for t in led.pending(p)]
            print(f"ouverts : {len({t.transfer_id for t in opened})}")
            for t in {t.transfer_id: t for t in opened}.values():
                print("  " + show(t))
            return 0
        if cmd == "historique" and len(argv) == 4:
            t = led.get(argv[3])
            if t is None:
                print("transfert inconnu")
                return 1
            print(show(t))
            for seq, state, actor, detail, at in led.events(argv[3]):
                print(f"  {seq:>5}  {state:<9}  {actor[:8]}  {detail or ''}")
            return 0
        if cmd == "resoudre" and len(argv) == 5:
            r = led.resolve(argv[3], argv[4], actor="administration")
            print("résolu" if r.ok else f"refus : {r.reason}")
            return 0 if r.ok else 1
        print(__doc__)
        return 2
    finally:
        led.close()


if __name__ == "__main__":
    sys.exit(main(sys.argv))
