"""Journal transactionnel des objets coop (docs/TRANSACTIONS_OBJETS.md).

Le relais enregistre chaque transition d'un transfert dans une transaction SQLite et ne répond qu'après
le commit. Les décisions du relais sont donc durables, indépendamment du jeu.

Cycle d'un transfert :
  INTENT    le donneur annonce l'objet ; il l'a encore dans son inventaire (un accusé réseau ne débite rien).
  ESCROW    le donneur a sauvegardé un point qui ne contient plus l'objet (révision giver_rev) :
            le relais garde l'objet en dépôt.
  ASSIGNED  une seule attribution durable à un receveur (le premier qui le réclame).
  DELIVERED le receveur a sauvegardé un point qui contient l'objet (révision receiver_rev).
  CANCELLED intention abandonnée avant tout débit.
  REVERTED  le donneur a rechargé un point antérieur au débit pendant le dépôt : il a de nouveau l'objet.
  DISPUTED  le donneur a rechargé un point antérieur au débit alors que le receveur l'a déjà : deux exemplaires,
            résolution explicite demandée.
  RESOLVED  divergence tranchée explicitement.

Toutes les opérations sont idempotentes : une demande répétée rend l'état enregistré sans nouvelle transition.
Le journal ne connaît que des profils durables (32 chiffres hexadécimaux) ; un identifiant réseau du relais
reste un identifiant de routage et ne donne aucun droit.
"""
import os
import re
import secrets
import sqlite3
import time
from dataclasses import dataclass

INTENT, ESCROW, ASSIGNED, DELIVERED = "INTENT", "ESCROW", "ASSIGNED", "DELIVERED"
CANCELLED, REVERTED, DISPUTED, RESOLVED = "CANCELLED", "REVERTED", "DISPUTED", "RESOLVED"
OPEN_STATES = (INTENT, ESCROW, ASSIGNED)
RESOLUTIONS = ("garder_les_deux", "objet_rendu")

ID = re.compile(r"[0-9a-f]{32}")
ITEM_NAME = re.compile(r"[A-Za-z0-9_]{1,47}")
SCHEMA_VERSION = 1


class InjectedFailure(RuntimeError):
    """Coupure simulée par les essais juste avant un commit."""


def new_id():
    return secrets.token_hex(16)


def valid_id(value):
    return isinstance(value, str) and ID.fullmatch(value) is not None


@dataclass(frozen=True)
class Transfer:
    transfer_id: str
    giver: str
    receiver: str
    item: str
    count: int
    durability: int
    modifier: int
    modifier_value: int
    state: str
    giver_rev: int
    receiver_rev: int
    created_at: float
    updated_at: float


@dataclass(frozen=True)
class Result:
    ok: bool
    state: str = None
    transfer: Transfer = None
    reason: str = None


COLUMNS = ("transfer_id, giver, receiver, item, count, durability, modifier, modifier_value, state, "
           "giver_rev, receiver_rev, created_at, updated_at")


class Ledger:
    def __init__(self, path, timeout=30.0):
        self.path = path
        self.fail_before_commit = False
        # isolation_level=None : les transactions sont ouvertes explicitement (BEGIN IMMEDIATE), ce qui
        # sérialise les écrivains de plusieurs connexions sans lecture périmée entre lecture et écriture.
        self.conn = sqlite3.connect(path, timeout=timeout, isolation_level=None, check_same_thread=False)
        self.conn.execute("PRAGMA journal_mode=WAL")
        self.conn.execute("PRAGMA synchronous=FULL")
        self.conn.execute("PRAGMA foreign_keys=ON")
        self.conn.execute(f"PRAGMA busy_timeout={int(timeout * 1000)}")
        with self._tx():
            for statement in SCHEMA:
                self.conn.execute(statement)
            columns = {row[1] for row in self.conn.execute("PRAGMA table_info(members)")}
            if "unknown" not in columns:  # journal créé avant le marquage des points indéterminés
                self.conn.execute("ALTER TABLE members ADD COLUMN unknown INTEGER NOT NULL DEFAULT 0")
            columns = {row[1] for row in self.conn.execute("PRAGMA table_info(transfers)")}
            for side in ("giver_settled", "receiver_settled"):  # journal créé avant le solde des marqueurs
                if side not in columns:
                    self.conn.execute(f"ALTER TABLE transfers ADD COLUMN {side} INTEGER NOT NULL DEFAULT 0")
            row = self.conn.execute("SELECT value FROM meta WHERE key='session_id'").fetchone()
            if row is None:
                self.conn.execute("INSERT INTO meta VALUES ('session_id', ?)", (new_id(),))
                self.conn.execute("INSERT INTO meta VALUES ('schema', ?)", (str(SCHEMA_VERSION),))
        self.session_id = self.conn.execute("SELECT value FROM meta WHERE key='session_id'").fetchone()[0]

    def close(self):
        if self.conn is not None:
            self.conn.close()
            self.conn = None

    # --- transactions -----------------------------------------------------------------------------

    class _Tx:
        def __init__(self, ledger):
            self.ledger = ledger

        def __enter__(self):
            self.ledger.conn.execute("BEGIN IMMEDIATE")
            return self.ledger.conn

        def __exit__(self, kind, value, tb):
            conn = self.ledger.conn
            if kind is None and self.ledger.fail_before_commit:
                conn.execute("ROLLBACK")
                raise InjectedFailure("coupure simulée avant le commit")
            conn.execute("COMMIT" if kind is None else "ROLLBACK")
            return False

    def _tx(self):
        return Ledger._Tx(self)

    def _row(self, conn, tid):
        row = conn.execute(f"SELECT {COLUMNS} FROM transfers WHERE transfer_id=?", (tid,)).fetchone()
        return Transfer(*row) if row else None

    def _move(self, conn, t, state, actor, detail=None, **fields):
        now = time.time()
        sets = ", ".join(f"{k}=?" for k in fields)
        conn.execute(f"UPDATE transfers SET state=?, updated_at=?{', ' + sets if sets else ''} WHERE transfer_id=?",
                     (state, now, *fields.values(), t.transfer_id))
        conn.execute("INSERT INTO events (transfer_id, state, actor, detail, at) VALUES (?, ?, ?, ?, ?)",
                     (t.transfer_id, state, actor, detail, now))
        return self._row(conn, t.transfer_id)

    @staticmethod
    def _ok(t):
        return Result(True, t.state, t)

    @staticmethod
    def _no(reason, t=None):
        return Result(False, t.state if t else None, t, reason)

    # --- lecture ----------------------------------------------------------------------------------

    def get(self, tid):
        return self._row(self.conn, tid)

    def events(self, tid):
        return self.conn.execute("SELECT seq, state, actor, detail, at FROM events WHERE transfer_id=? ORDER BY seq",
                                 (tid,)).fetchall()

    def _select(self, where, args=()):
        return [Transfer(*r) for r in self.conn.execute(
            f"SELECT {COLUMNS} FROM transfers WHERE {where} ORDER BY created_at, transfer_id", args)]

    def pending(self, profile):
        """Transferts ouverts où le profil est donneur ou receveur désigné."""
        return self._select("state IN (?, ?, ?) AND (giver=? OR receiver=?)", (*OPEN_STATES, profile, profile))

    def escrow(self):
        return self._select("state=?", (ESCROW,))

    def disputes(self):
        return self._select("state=?", (DISPUTED,))

    def members(self):
        return [r[0] for r in self.conn.execute("SELECT profile FROM members ORDER BY profile")]

    def is_unknown(self, profile):
        row = self.conn.execute("SELECT unknown FROM members WHERE profile=?", (profile,)).fetchone()
        return bool(row and row[0])

    @staticmethod
    def _blocked(conn, profile):
        row = conn.execute("SELECT unknown FROM members WHERE profile=?", (profile,)).fetchone()
        return bool(row and row[0])

    def mark_unknown(self, profile):
        """Point chargé de provenance inconnue (annexe absente ou illisible) : aucun transfert ne change d'état,
        mais le profil ne peut ni donner ni réclamer avant le chargement d'un point identifié (reconcile)."""
        if not valid_id(profile):
            return self._no("identifiant")
        with self._tx() as conn:
            conn.execute("INSERT OR IGNORE INTO members (profile, joined_at) VALUES (?, ?)", (profile, time.time()))
            conn.execute("UPDATE members SET unknown=1 WHERE profile=?", (profile,))
        return Result(True)

    def loaded_revision(self, profile):
        row = self.conn.execute("SELECT loaded_rev FROM members WHERE profile=?", (profile,)).fetchone()
        return row[0] if row else None

    # --- opérations -------------------------------------------------------------------------------

    def join(self, profile):
        if not valid_id(profile):
            return self._no("identifiant")
        with self._tx() as conn:
            conn.execute("INSERT OR IGNORE INTO members (profile, joined_at) VALUES (?, ?)", (profile, time.time()))
        return Result(True)

    def open_intent(self, tid, giver, item, count, durability, modifier=0, modifier_value=0):
        if not (valid_id(tid) and valid_id(giver)):
            return self._no("identifiant")
        if not (isinstance(item, str) and ITEM_NAME.fullmatch(item) and isinstance(count, int) and 0 < count < 1000
                and isinstance(durability, int) and 0 <= durability < 2**31
                and isinstance(modifier, int) and 0 <= modifier < 2**32
                and isinstance(modifier_value, int) and -2**31 <= modifier_value < 2**31):
            return self._no("objet")
        with self._tx() as conn:
            t = self._row(conn, tid)
            if t is not None:
                same = (t.giver, t.item, t.count, t.durability, t.modifier, t.modifier_value) == (
                    giver, item, count, durability, modifier, modifier_value)
                return self._ok(t) if same else self._no("conflit", t)
            if self._blocked(conn, giver):
                return self._no("point_indetermine")
            now = time.time()
            conn.execute("INSERT OR IGNORE INTO members (profile, joined_at) VALUES (?, ?)", (giver, now))
            conn.execute(f"INSERT INTO transfers ({COLUMNS}) VALUES (?, ?, NULL, ?, ?, ?, ?, ?, ?, NULL, NULL, ?, ?)",
                         (tid, giver, item, count, durability, modifier, modifier_value, INTENT, now, now))
            conn.execute("INSERT INTO events (transfer_id, state, actor, detail, at) VALUES (?, ?, ?, ?, ?)",
                         (tid, INTENT, giver, item, now))
            return self._ok(self._row(conn, tid))

    def confirm_debit(self, tid, giver, revision):
        """Le donneur a sauvegardé un point sans l'objet, marqué par ce transfert (révision du point)."""
        if not (isinstance(revision, int) and revision >= 0):
            return self._no("revision")
        with self._tx() as conn:
            t = self._row(conn, tid)
            if t is None:
                return self._no("inconnu")
            if t.giver != giver:
                return self._no("pas_le_donneur", t)
            if t.state == INTENT:
                return self._ok(self._move(conn, t, ESCROW, giver, f"rev {revision}", giver_rev=revision))
            if t.giver_rev == revision and t.state not in (CANCELLED, REVERTED):
                return self._ok(t)
            return self._no("conflit", t)

    def cancel(self, tid, giver):
        with self._tx() as conn:
            t = self._row(conn, tid)
            if t is None:
                return self._no("inconnu")
            if t.giver != giver:
                return self._no("pas_le_donneur", t)
            if t.state == CANCELLED:
                return self._ok(t)
            if t.state != INTENT:
                return self._no("deja_debite", t)
            return self._ok(self._move(conn, t, CANCELLED, giver))

    def claim(self, tid, receiver):
        """Attribution unique : le premier receveur l'emporte, les suivants sont refusés."""
        if not valid_id(receiver):
            return self._no("identifiant")
        with self._tx() as conn:
            t = self._row(conn, tid)
            if t is None:
                return self._no("inconnu")
            if t.state in (ASSIGNED, DELIVERED):
                return self._ok(t) if t.receiver == receiver else self._no("deja_attribue", t)
            if t.state != ESCROW:
                return self._no("pas_en_depot", t)
            if self._blocked(conn, receiver):
                return self._no("point_indetermine", t)
            conn.execute("INSERT OR IGNORE INTO members (profile, joined_at) VALUES (?, ?)", (receiver, time.time()))
            return self._ok(self._move(conn, t, ASSIGNED, receiver, receiver=receiver))

    def confirm_credit(self, tid, receiver, revision):
        """Le receveur a sauvegardé un point qui contient l'objet, marqué par ce transfert."""
        if not (isinstance(revision, int) and revision >= 0):
            return self._no("revision")
        with self._tx() as conn:
            t = self._row(conn, tid)
            if t is None:
                return self._no("inconnu")
            if t.receiver != receiver:
                return self._no("pas_le_receveur", t)
            if t.state == ASSIGNED:
                return self._ok(self._move(conn, t, DELIVERED, receiver, f"rev {revision}", receiver_rev=revision))
            if t.state == DELIVERED and t.receiver_rev == revision:
                return self._ok(t)
            return self._no("conflit", t)

    def reconcile(self, profile, revision, debits, credits):
        """Le profil a chargé le point `revision`, qui contient les marqueurs de débit et de crédit donnés.

        Rend {transfer_id: action} pour chaque transfert modifié. Aucune action ne crée de second exemplaire :
        un dépôt revient au donneur seulement si son point contient encore l'objet et que personne ne l'a ;
        un crédit perdu remet l'objet en dépôt ; deux exemplaires durables deviennent une divergence.
        """
        if not (valid_id(profile) and isinstance(revision, int) and revision >= 0):
            return {}
        debits, credits = set(debits), set(credits)
        report = {}
        with self._tx() as conn:
            conn.execute("INSERT OR IGNORE INTO members (profile, joined_at) VALUES (?, ?)", (profile, time.time()))
            conn.execute("UPDATE members SET loaded_rev=?, unknown=0 WHERE profile=?", (revision, profile))
            rows = [Transfer(*r) for r in conn.execute(
                f"SELECT {COLUMNS} FROM transfers WHERE (giver=? OR receiver=?) AND state IN (?, ?, ?, ?)",
                (profile, profile, INTENT, ESCROW, ASSIGNED, DELIVERED))]
            # Crédit durable d'un objet encore en dépôt (attribution perdue entre une remise en dépôt et un crédit déjà
            # appliqué, essai tx3) : le point engagé prouve que ce profil l'a ; personne d'autre ne l'a reçu.
            for tid in sorted(credits):
                t = self._row(conn, tid)
                if t is not None and t.state == ESCROW and t.giver != profile:
                    self._move(conn, t, DELIVERED, profile, f"point rev {revision}", receiver=profile, receiver_rev=revision)
                    report[tid] = "credit_confirme"
            for t in rows:
                detail = f"point rev {revision}"
                giver_done, receiver_done = conn.execute(
                    "SELECT giver_settled, receiver_settled FROM transfers WHERE transfer_id=?", (t.transfer_id,)).fetchone()
                if t.giver == profile and not giver_done:
                    has_debit = t.transfer_id in debits
                    if t.state == INTENT:
                        if has_debit:
                            t = self._move(conn, t, ESCROW, profile, detail, giver_rev=revision)
                            report[t.transfer_id] = "debit_confirme"
                        else:
                            t = self._move(conn, t, CANCELLED, profile, detail)
                            report[t.transfer_id] = "annule"
                        continue
                    if not has_debit:
                        # Point antérieur au débit : il contient l'objet. S'il était en dépôt, ou repris par le
                        # donneur lui-même sans crédit durable, cet exemplaire est le seul.
                        if t.state == ESCROW or (t.receiver == profile and t.transfer_id not in credits):
                            self._move(conn, t, REVERTED, profile, detail)
                            report[t.transfer_id] = "rendu_au_donneur"
                            continue
                        if t.receiver != profile:
                            self._move(conn, t, DISPUTED, profile, detail)
                            report[t.transfer_id] = "divergence"
                            continue
                if t.receiver == profile and not receiver_done:
                    has_credit = t.transfer_id in credits
                    if t.state == ASSIGNED and has_credit:
                        self._move(conn, t, DELIVERED, profile, detail, receiver_rev=revision)
                        report[t.transfer_id] = "credit_confirme"
                    elif t.state in (ASSIGNED, DELIVERED) and not has_credit:
                        self._move(conn, t, ESCROW, profile, detail, receiver=None, receiver_rev=None)
                        report[t.transfer_id] = "remis_en_depot"
        return report

    def settle(self, profile, kind, tid):
        """Le marqueur `kind` (D donneur, C receveur) de ce transfert livré figure dans tous les points du profil :
        aucun point accessible ne peut plus le contredire. Ce côté n'est plus réconcilié et le jeu peut retirer le
        marqueur de ses prochaines sauvegardes (plafond de marqueurs)."""
        if kind not in ("D", "C") or not valid_id(profile):
            return self._no("format")
        side = "giver_settled" if kind == "D" else "receiver_settled"
        with self._tx() as conn:
            t = self._row(conn, tid)
            if t is None:
                return self._no("inconnu")
            owner = t.giver if kind == "D" else t.receiver
            if t.state != DELIVERED or owner != profile:
                return self._no("non_soldable", t)
            done = conn.execute(f"SELECT {side} FROM transfers WHERE transfer_id=?", (tid,)).fetchone()[0]
            if not done:
                conn.execute(f"UPDATE transfers SET {side}=1 WHERE transfer_id=?", (tid,))
                conn.execute("INSERT INTO events (transfer_id, state, actor, detail, at) VALUES (?, ?, ?, ?, ?)",
                             (tid, DELIVERED, profile, f"solde {kind}", time.time()))
            return self._ok(t)

    def settled(self, tid, kind):
        side = "giver_settled" if kind == "D" else "receiver_settled"
        row = self.conn.execute(f"SELECT {side} FROM transfers WHERE transfer_id=?", (tid,)).fetchone()
        return bool(row and row[0])

    def resolve(self, tid, choice, actor="relais"):
        if choice not in RESOLUTIONS:
            return self._no("choix")
        with self._tx() as conn:
            t = self._row(conn, tid)
            if t is None:
                return self._no("inconnu")
            if t.state == RESOLVED:
                return self._ok(t)
            if t.state != DISPUTED:
                return self._no("pas_en_divergence", t)
            return self._ok(self._move(conn, t, RESOLVED, actor, choice))


SCHEMA = (
    "CREATE TABLE IF NOT EXISTS meta (key TEXT PRIMARY KEY, value TEXT NOT NULL)",
    "CREATE TABLE IF NOT EXISTS members (profile TEXT PRIMARY KEY, joined_at REAL NOT NULL, loaded_rev INTEGER, "
    "unknown INTEGER NOT NULL DEFAULT 0)",
    "CREATE TABLE IF NOT EXISTS transfers (transfer_id TEXT PRIMARY KEY, giver TEXT NOT NULL, receiver TEXT, "
    "item TEXT NOT NULL, count INTEGER NOT NULL, durability INTEGER NOT NULL, modifier INTEGER NOT NULL, "
    "modifier_value INTEGER NOT NULL, state TEXT NOT NULL, giver_rev INTEGER, receiver_rev INTEGER, "
    "created_at REAL NOT NULL, updated_at REAL NOT NULL)",
    "CREATE INDEX IF NOT EXISTS transfers_state ON transfers(state)",
    "CREATE TABLE IF NOT EXISTS events (seq INTEGER PRIMARY KEY AUTOINCREMENT, "
    "transfer_id TEXT NOT NULL REFERENCES transfers(transfer_id), state TEXT NOT NULL, actor TEXT NOT NULL, "
    "detail TEXT, at REAL NOT NULL)",
)


# --- protocole du relais ----------------------------------------------------------------------------
#
# Chemin facultatif : actif seulement si le relais est lancé avec --ledger et si le jeu annonce son profil.
# Un plugin qui n'envoie pas PROF ne reçoit aucune de ces lignes et garde GDRP / GPCK / GIFT.
#
# Jeu -> relais :
#   PROF <profil>                               profil durable (32 hex) de ce joueur
#   TXO <transfert> <objet> <nombre> <durabilité> <bonus hex> <valeur>   intention de don
#   TXD <transfert> <révision>                  débit écrit dans un point de sauvegarde du donneur
#   TXC <transfert>                             réclamation d'un objet en dépôt
#   TXN <transfert>                             refus signalé au donneur, le dépôt reste récupérable
#   TXK <transfert> <révision>                  crédit écrit dans un point de sauvegarde du receveur
#   TXX <transfert>                             abandon d'une intention non débitée
#   TXL <révision> / TXM <D|C> <transfert> ... / TXE   point chargé et marqueurs qu'il contient
# Relais -> jeu (toujours après le commit SQLite) :
#   CAP TXN 1 <session>                         journal disponible, identité durable de la partie
#   TXPEER <id réseau> <0|1>                    capacité transactionnelle d'un autre joueur
#   TXA <transfert> <état>                      demande acceptée, état enregistré
#   TXF <transfert> <motif>                     demande refusée (état inchangé)
#   TXV <transfert> <id donneur> <objet> <nombre> <durabilité> <bonus hex> <valeur> <profil donneur>   objet en dépôt
#   TXT <transfert> <id réseau>                 objet attribué : retirer sa copie guide
#   TXN <transfert> <id réseau>                 un partenaire a refusé le dépôt
#   TXR <transfert> <action> / TXRE <n>         résultat d'une réconciliation
#   TXP <transfert> <état> <rôle G|R>           transferts encore ouverts du profil
#   TXU <révision>                              point chargé de provenance inconnue : rien n'est réconcilié,
#                                               dons et réclamations bloqués jusqu'au prochain TXL / TXE
#   TXS <D|C> <transfert>                       marqueur présent dans tous les points du profil : solder ce côté
#   (relais -> jeu) TXZ <transfert> <D|C>       côté soldé : le marqueur peut quitter les prochaines sauvegardes
TX_COMMANDS = {"PROF", "TXO", "TXD", "TXC", "TXN", "TXK", "TXX", "TXL", "TXM", "TXE", "TXU", "TXS"}
MAX_MARKERS = 4096


class LedgerProtocol:
    """Traduit les lignes du protocole en opérations du journal. `send(client, texte)` envoie une ligne,
    `peers(client)` rend les autres joueurs connectés, `log(texte)` journalise."""

    def __init__(self, ledger, send, peers, log):
        self.ledger, self.send, self.peers, self.log = ledger, send, peers, log
        self.errors = 0

    @staticmethod
    def _profile(client):
        return getattr(client, "profile", None)

    def _reply(self, client, tid, result):
        if result.ok:
            self.send(client, f"TXA {tid} {result.state}\n")
        else:
            self.send(client, f"TXF {tid} {result.reason}\n")
        return result

    def _offer(self, t):
        return f"{t.item} {t.count} {t.durability} {t.modifier:x} {t.modifier_value} {t.giver}"

    def _catch_up(self, client, profile):
        """Après PROF : dépôts réclamables, attributions en cours à ce profil, puis ses transferts ouverts.
        Le jeu reprend ainsi une réclamation interrompue sans renvoyer un rapport de point périmé."""
        for t in self.ledger.escrow():
            self.send(client, f"TXV {t.transfer_id} {self._giver_pid(t)} {self._offer(t)}\n")
        for t in self.ledger.pending(profile):
            if t.state == ASSIGNED and t.receiver == profile:
                self.send(client, f"TXV {t.transfer_id} {self._giver_pid(t)} {self._offer(t)}\n")
        for t in self.ledger.pending(profile):
            self.send(client, f"TXP {t.transfer_id} {t.state} {'G' if t.giver == profile else 'R'}\n")

    def _giver_pid(self, t):
        for c in self.peers(None):
            if self._profile(c) == t.giver:
                return c.pid
        return 0

    def disconnect(self, client):
        if self._profile(client):
            for other in self.peers(client):
                self.send(other, f"TXPEER {client.pid} 0\n")

    def handle(self, client, parts):
        """Vrai si la ligne relève du journal (traitée ou refusée)."""
        try:
            return self._handle(client, parts)
        except sqlite3.Error as exc:
            # Database bezet of schijf vol : deze ene bewerking mislukt, de relay loopt door.
            conn = self.ledger.conn
            try:
                if conn.in_transaction:
                    conn.execute("ROLLBACK")
            except sqlite3.Error:
                pass
            self.errors += 1
            if self.errors <= 5 or self.errors % 100 == 0:
                self.log(f"journaal : fout nr. {self.errors} ({type(exc).__name__})")
            self.send(client, f"TXF {parts[1] if len(parts) > 1 and parts[0] != 'PROF' else '-'} journal\n")
            return True

    def _handle(self, client, parts):
        kind = parts[0] if parts else ""
        if kind not in TX_COMMANDS:
            return False
        if getattr(client, "pilot", False):
            return True
        if kind == "PROF":
            if len(parts) != 2 or not valid_id(parts[1]):
                self.send(client, "TXF - identifiant\n")
                return True
            for other in self.peers(client):
                if self._profile(other) == parts[1]:
                    # Reconnexion avant la fermeture de l'ancienne liaison : la plus récente l'emporte.
                    other.profile = None
                    self.log(f"profil {parts[1][:8]} repris par le joueur {client.pid} (ancien {other.pid})")
            first = self._profile(client) is None
            client.profile = parts[1]
            self.ledger.join(parts[1])
            self.send(client, f"CAP TXN 1 {self.ledger.session_id}\n")
            self._catch_up(client, parts[1])
            if first:
                for other in self.peers(client):
                    self.send(other, f"TXPEER {client.pid} 1\n")
                    if self._profile(other):
                        self.send(client, f"TXPEER {other.pid} 1\n")
            self.log(f"joueur {client.pid} : profil {parts[1][:8]}, journal des transferts actif")
            return True
        profile = self._profile(client)
        if profile is None:
            self.send(client, f"TXF {parts[1] if len(parts) > 1 else '-'} sans_profil\n")
            return True
        try:
            if kind == "TXO" and len(parts) == 7:
                tid = parts[1]
                r = self._reply(client, tid, self.ledger.open_intent(
                    tid, profile, parts[2], int(parts[3]), int(parts[4]), int(parts[5], 16), int(parts[6])))
                if r.ok:
                    self.log(f"joueur {client.pid} : intention de don {tid[:8]} {parts[2]} x{parts[3]} -> {r.state}")
            elif kind == "TXD" and len(parts) == 3:
                tid = parts[1]
                r = self._reply(client, tid, self.ledger.confirm_debit(tid, profile, int(parts[2])))
                if r.ok and r.state == ESCROW:
                    self.log(f"joueur {client.pid} : débit sauvegardé {tid[:8]} (rev {parts[2]}), objet en dépôt")
                    self.send(client, f"TXV {tid} {client.pid} {self._offer(r.transfer)}\n")
                    for other in self.peers(client):
                        self.send(other, f"TXV {tid} {client.pid} {self._offer(r.transfer)}\n")
            elif kind == "TXC" and len(parts) == 2:
                tid = parts[1]
                r = self._reply(client, tid, self.ledger.claim(tid, profile))
                if r.ok:
                    self.log(f"joueur {client.pid} : objet {tid[:8]} attribué")
                    for other in self.peers(client):
                        self.send(other, f"TXT {tid} {client.pid}\n")
                elif r.reason == "deja_attribue":
                    self.log(f"joueur {client.pid} : réclamation {tid[:8]} refusée, déjà attribué")
            elif kind == "TXS" and len(parts) == 3 and parts[1] in ("D", "C"):
                r = self.ledger.settle(profile, parts[1], parts[2])
                if r.ok:
                    self.send(client, f"TXZ {parts[2]} {parts[1]}\n")
            elif kind == "TXN" and len(parts) == 2:
                tid = parts[1]
                t = self.ledger.get(tid) if valid_id(tid) else None
                if t is not None and t.state == ESCROW and profile != t.giver:
                    for other in self.peers(client):
                        if self._profile(other) == t.giver:
                            self.send(other, f"TXN {tid} {client.pid}\n")
            elif kind == "TXK" and len(parts) == 3:
                tid = parts[1]
                r = self._reply(client, tid, self.ledger.confirm_credit(tid, profile, int(parts[2])))
                if r.ok:
                    self.log(f"joueur {client.pid} : crédit sauvegardé {tid[:8]} (rev {parts[2]}), livré")
            elif kind == "TXX" and len(parts) == 2:
                self._reply(client, parts[1], self.ledger.cancel(parts[1], profile))
            elif kind == "TXL" and len(parts) == 2:
                revision = int(parts[1])
                if revision < 0:
                    raise ValueError
                client.tx_load = (revision, set(), set())
            elif kind == "TXM" and len(parts) == 3 and parts[1] in ("D", "C"):
                load = getattr(client, "tx_load", None)
                if load is None or not valid_id(parts[2]) or len(load[1]) + len(load[2]) >= MAX_MARKERS:
                    raise ValueError
                (load[1] if parts[1] == "D" else load[2]).add(parts[2])
            elif kind == "TXU" and len(parts) == 2:
                if int(parts[1]) < 0:
                    raise ValueError
                client.tx_load = None
                self.ledger.mark_unknown(profile)
                self.send(client, "TXRE 0\n")
                for t in self.ledger.pending(profile):
                    self.send(client, f"TXP {t.transfer_id} {t.state} {'G' if t.giver == profile else 'R'}\n")
                self.log(f"joueur {client.pid} : point chargé de provenance inconnue, échanges suspendus")
            elif kind == "TXE" and len(parts) == 1:
                load = getattr(client, "tx_load", None)
                if load is None:
                    raise ValueError
                client.tx_load = None
                self.reconcile(client, profile, *load)
            else:
                raise ValueError
        except (ValueError, OverflowError):  # getal te groot voor SQLite : mag de relay niet stoppen
            self.send(client, f"TXF {parts[1] if len(parts) > 1 else '-'} format\n")
        return True

    def reconcile(self, client, profile, revision, debits, credits):
        report = self.ledger.reconcile(profile, revision, debits, credits)
        for tid, action in sorted(report.items()):
            self.send(client, f"TXR {tid} {action}\n")
            t = self.ledger.get(tid)
            if action in ("remis_en_depot", "debit_confirme"):
                # Nouvel objet en dépôt : le partenaire peut le réclamer (essai tx1 : rien n'était annoncé après le
                # débit confirmé par le point engagé du donneur).
                for other in self.peers(client):
                    self.send(other, f"TXV {tid} {self._giver_pid(t)} {self._offer(t)}\n")
            elif action in ("rendu_au_donneur", "annule"):
                for other in self.peers(client):
                    self.send(other, f"TXT {tid} {client.pid}\n")
            elif action == "divergence":
                for other in self.peers(client):
                    if self._profile(other) == t.receiver:
                        self.send(other, f"TXR {tid} divergence\n")
        self.send(client, f"TXRE {len(report)}\n")
        # Marqueurs déjà soldés revenus avec un ancien point : le jeu peut les retirer de nouveau.
        for kind, ids in (("D", debits), ("C", credits)):
            for tid in sorted(ids):
                if self.ledger.settled(tid, kind):
                    self.send(client, f"TXZ {tid} {kind}\n")
        for t in self.ledger.pending(profile):
            self.send(client, f"TXP {t.transfer_id} {t.state} {'G' if t.giver == profile else 'R'}\n")
        for t in self.ledger.escrow():
            self.send(client, f"TXV {t.transfer_id} {self._giver_pid(t)} {self._offer(t)}\n")
        disputes = [t for t in self.ledger.disputes() if profile in (t.giver, t.receiver)]
        for t in disputes:
            if t.transfer_id not in report:
                self.send(client, f"TXR {t.transfer_id} divergence\n")
        if report or disputes:
            self.log(f"joueur {client.pid} : point rev {revision} chargé, {len(report)} transfert(s) réconcilié(s)"
                     f" {report}, {len(disputes)} divergence(s) en attente")
