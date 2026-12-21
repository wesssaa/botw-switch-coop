"""Essais du journal transactionnel des objets coop (tools/coop_ledger.py), sans le jeu.

Chaque essai travaille sur un fichier SQLite temporaire. Un « redémarrage » rouvre le même fichier,
une « coupure » lève une exception juste avant le commit (rien ne doit en rester).

Usage : python tools/test_coop_ledger.py      (code de sortie 0 si tout passe)
"""
import os
import sqlite3
import sys
import tempfile
import threading
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import coop_ledger as L  # noqa: E402

A = "a" * 32   # profil donneur
B = "b" * 32   # profil receveur
C = "c" * 32   # troisième profil
T1 = "1" * 32
T2 = "2" * 32
ITEM = dict(item="Weapon_Sword_001", count=1, durability=2200, modifier=0, modifier_value=0)


class LedgerCase(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.path = os.path.join(self.dir.name, "ledger.sqlite3")
        self.led = L.Ledger(self.path)

    def tearDown(self):
        self.led.close()
        self.dir.cleanup()

    def restart(self):
        self.led.close()
        self.led = L.Ledger(self.path)
        return self.led

    def debited(self, tid=T1, giver=A, rev=10):
        self.assertTrue(self.led.open_intent(tid, giver, **ITEM).ok)
        r = self.led.confirm_debit(tid, giver, rev)
        self.assertTrue(r.ok, r.reason)
        return r


class Identity(LedgerCase):
    def test_session_id_is_stable_across_restarts(self):
        sid = self.led.session_id
        self.assertRegex(sid, r"^[0-9a-f]{32}$")
        self.assertEqual(self.restart().session_id, sid)

    def test_identifiers_are_validated(self):
        self.assertFalse(L.valid_id("xyz"))
        self.assertFalse(L.valid_id("A" * 32))  # minuscules uniquement
        self.assertFalse(L.valid_id("a" * 31))
        self.assertTrue(L.valid_id(L.new_id()))
        r = self.led.open_intent("bad", A, **ITEM)
        self.assertFalse(r.ok)
        self.assertEqual(r.reason, "identifiant")
        r = self.led.open_intent(T1, "bad", **ITEM)
        self.assertFalse(r.ok)

    def test_item_fields_are_validated(self):
        for bad in (dict(ITEM, item="x y"), dict(ITEM, count=0), dict(ITEM, count=1000), dict(ITEM, durability=-1)):
            self.assertFalse(self.led.open_intent(T1, A, **bad).ok, bad)

    def test_join_records_members(self):
        self.led.join(A)
        self.led.join(B)
        self.led.join(A)
        self.assertEqual(sorted(self.restart().members()), [A, B])


class Lifecycle(LedgerCase):
    def test_full_transfer(self):
        r = self.led.open_intent(T1, A, **ITEM)
        self.assertEqual((r.ok, r.state), (True, L.INTENT))
        self.assertEqual(self.led.confirm_debit(T1, A, 10).state, L.ESCROW)
        r = self.led.claim(T1, B)
        self.assertEqual((r.ok, r.state, r.transfer.receiver), (True, L.ASSIGNED, B))
        r = self.led.confirm_credit(T1, B, 7)
        self.assertEqual((r.ok, r.state), (True, L.DELIVERED))
        t = self.restart().get(T1)
        self.assertEqual((t.state, t.giver_rev, t.receiver_rev), (L.DELIVERED, 10, 7))

    def test_equipment_variants_keep_durability_and_bonus_across_restarts(self):
        variants = {
            T1: dict(ITEM, durability=1800, modifier=0x80000002, modifier_value=7),
            T2: dict(ITEM, durability=2200, modifier=0x01, modifier_value=10),
        }
        for tid, variant in variants.items():
            self.assertTrue(self.led.open_intent(tid, A, **variant).ok)
            self.assertEqual(self.led.confirm_debit(tid, A, 10).state, L.ESCROW)
            self.assertEqual(self.led.claim(tid, B).state, L.ASSIGNED)

        self.restart()
        for tid in variants:
            self.assertEqual(self.led.confirm_credit(tid, B, 7).state, L.DELIVERED)

        self.restart()
        for tid, variant in variants.items():
            transfer = self.led.get(tid)
            self.assertEqual((transfer.state, transfer.receiver_rev), (L.DELIVERED, 7))
            self.assertEqual({key: getattr(transfer, key) for key in variant}, variant)

    def test_network_ack_is_not_a_debit(self):
        # Une intention seule ne met rien en dépôt : personne ne peut la réclamer.
        self.led.open_intent(T1, A, **ITEM)
        r = self.led.claim(T1, B)
        self.assertFalse(r.ok)
        self.assertEqual(r.reason, "pas_en_depot")
        self.assertEqual(self.led.get(T1).state, L.INTENT)

    def test_cancel_only_before_debit(self):
        self.led.open_intent(T1, A, **ITEM)
        self.assertFalse(self.led.cancel(T1, B).ok)  # seul le donneur annule
        self.assertEqual(self.led.cancel(T1, A).state, L.CANCELLED)
        self.assertEqual(self.led.cancel(T1, A).state, L.CANCELLED)  # idempotent
        self.debited(T2)
        r = self.led.cancel(T2, A)
        self.assertFalse(r.ok)
        self.assertEqual(self.led.get(T2).state, L.ESCROW)

    def test_debit_requires_giver_and_revision(self):
        self.led.open_intent(T1, A, **ITEM)
        self.assertFalse(self.led.confirm_debit(T1, B, 3).ok)
        self.assertFalse(self.led.confirm_debit(T1, A, -1).ok)
        self.assertEqual(self.led.get(T1).state, L.INTENT)

    def test_credit_requires_assigned_receiver(self):
        self.debited()
        self.assertFalse(self.led.confirm_credit(T1, B, 1).ok)  # pas encore attribué
        self.led.claim(T1, B)
        self.assertFalse(self.led.confirm_credit(T1, C, 1).ok)
        self.assertEqual(self.led.get(T1).state, L.ASSIGNED)

    def test_giver_can_take_back_from_escrow(self):
        self.debited()
        r = self.led.claim(T1, A)
        self.assertTrue(r.ok)
        self.assertEqual(self.led.confirm_credit(T1, A, 11).state, L.DELIVERED)

    def test_events_journal_every_transition(self):
        self.debited()
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 3)
        states = [e[1] for e in self.restart().events(T1)]
        self.assertEqual(states, [L.INTENT, L.ESCROW, L.ASSIGNED, L.DELIVERED])

    def test_pending_lists_open_transfers_for_a_profile(self):
        self.debited(T1)
        self.led.open_intent(T2, A, **ITEM)
        self.assertEqual({t.transfer_id for t in self.led.pending(A)}, {T1, T2})
        self.assertEqual({t.transfer_id for t in self.led.escrow()}, {T1})
        self.led.claim(T1, B)
        self.assertEqual({t.transfer_id for t in self.led.pending(B)}, {T1})
        self.led.confirm_credit(T1, B, 1)
        self.assertEqual({t.transfer_id for t in self.led.pending(B)}, set())


class Idempotence(LedgerCase):
    def test_repeated_intent_returns_recorded_state(self):
        self.debited()
        r = self.led.open_intent(T1, A, **ITEM)
        self.assertEqual((r.ok, r.state), (True, L.ESCROW))
        self.assertEqual(len(self.led.events(T1)), 2)

    def test_reused_id_with_other_contents_is_refused(self):
        self.led.open_intent(T1, A, **ITEM)
        r = self.led.open_intent(T1, A, **dict(ITEM, item="Weapon_Sword_002"))
        self.assertFalse(r.ok)
        self.assertEqual(r.reason, "conflit")
        r = self.led.open_intent(T1, B, **ITEM)
        self.assertFalse(r.ok)

    def test_repeated_debit_same_revision_is_idempotent(self):
        self.debited(rev=10)
        self.assertTrue(self.led.confirm_debit(T1, A, 10).ok)
        r = self.led.confirm_debit(T1, A, 12)
        self.assertFalse(r.ok)
        self.assertEqual(r.reason, "conflit")

    def test_repeated_claim_and_credit(self):
        self.debited()
        self.led.claim(T1, B)
        self.assertTrue(self.led.claim(T1, B).ok)
        self.led.confirm_credit(T1, B, 4)
        self.assertTrue(self.led.confirm_credit(T1, B, 4).ok)
        self.assertTrue(self.led.claim(T1, B).ok)  # retransmission tardive : état enregistré
        self.assertFalse(self.led.confirm_credit(T1, B, 5).ok)
        self.assertEqual(len(self.led.events(T1)), 4)


class Duplication(LedgerCase):
    def test_second_claimer_is_refused(self):
        self.debited()
        self.assertTrue(self.led.claim(T1, B).ok)
        r = self.led.claim(T1, C)
        self.assertFalse(r.ok)
        self.assertEqual(r.reason, "deja_attribue")
        self.assertEqual(self.led.get(T1).receiver, B)

    def test_concurrent_claims_from_two_connections_single_winner(self):
        self.debited()
        self.led.close()
        winners = []
        barrier = threading.Barrier(8)

        def worker(profile):
            led = L.Ledger(self.path)
            try:
                barrier.wait()
                if led.claim(T1, profile).ok:
                    winners.append(profile)
            finally:
                led.close()

        profiles = [f"{i:x}" * 32 for i in range(8)]
        threads = [threading.Thread(target=worker, args=(p,)) for p in profiles]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
        self.led = L.Ledger(self.path)
        self.assertEqual(len(winners), 1, winners)
        self.assertEqual(self.led.get(T1).receiver, winners[0])

    def test_network_id_reuse_does_not_transfer_rights(self):
        # Le journal ne connaît que les profils : l'identifiant réseau 2 réattribué à C ne vaut rien.
        self.debited()
        self.led.claim(T1, B)
        self.assertFalse(self.led.confirm_credit(T1, C, 1).ok)


class Crash(LedgerCase):
    def crash_during(self, op, *args):
        self.led.fail_before_commit = True
        with self.assertRaises(L.InjectedFailure):
            op(*args)
        self.led.fail_before_commit = False
        return self.restart()

    def test_crash_before_each_commit_leaves_previous_state(self):
        led = self.crash_during(self.led.open_intent, T1, A, *ITEM.values())
        self.assertIsNone(led.get(T1))
        led.open_intent(T1, A, **ITEM)
        led = self.crash_during(led.confirm_debit, T1, A, 10)
        self.assertEqual(led.get(T1).state, L.INTENT)
        led.confirm_debit(T1, A, 10)
        led = self.crash_during(led.claim, T1, B)
        self.assertEqual(led.get(T1).state, L.ESCROW)
        led.claim(T1, B)
        led = self.crash_during(led.confirm_credit, T1, B, 2)
        self.assertEqual(led.get(T1).state, L.ASSIGNED)
        self.assertEqual(len(led.events(T1)), 3)

    def test_retry_after_crash_completes(self):
        led = self.crash_during(self.led.open_intent, T1, A, *ITEM.values())
        self.assertTrue(led.open_intent(T1, A, **ITEM).ok)
        self.assertEqual(led.confirm_debit(T1, A, 1).state, L.ESCROW)

    def test_durability_settings(self):
        conn = sqlite3.connect(self.path)
        try:
            self.assertEqual(conn.execute("PRAGMA journal_mode").fetchone()[0], "wal")
        finally:
            conn.close()
        self.assertEqual(self.led.conn.execute("PRAGMA synchronous").fetchone()[0], 2)  # FULL


class Reconcile(LedgerCase):
    """Le joueur charge un point : il annonce sa révision et les marqueurs présents dans ce point."""

    def test_giver_crash_after_save_confirms_debit(self):
        self.led.open_intent(T1, A, **ITEM)
        rep = self.led.reconcile(A, 10, debits={T1}, credits=set())
        self.assertEqual(self.led.get(T1).state, L.ESCROW)
        self.assertEqual(rep[T1], "debit_confirme")

    def test_giver_loads_save_without_intent_debit_cancels(self):
        self.led.open_intent(T1, A, **ITEM)
        rep = self.led.reconcile(A, 9, debits=set(), credits=set())
        self.assertEqual(self.led.get(T1).state, L.CANCELLED)
        self.assertEqual(rep[T1], "annule")

    def test_giver_reload_before_debit_while_in_escrow_reverts(self):
        # L'ancien point contient encore l'objet ; le dépôt le rend : un seul exemplaire.
        self.debited(rev=10)
        rep = self.led.reconcile(A, 9, debits=set(), credits=set())
        self.assertEqual(self.led.get(T1).state, L.REVERTED)
        self.assertEqual(rep[T1], "rendu_au_donneur")
        self.assertFalse(self.led.claim(T1, B).ok)

    def test_giver_reload_before_debit_after_delivery_is_disputed(self):
        self.debited(rev=10)
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 3)
        rep = self.led.reconcile(A, 9, debits=set(), credits=set())
        self.assertEqual(self.led.get(T1).state, L.DISPUTED)
        self.assertEqual(rep[T1], "divergence")
        self.assertIn(T1, {t.transfer_id for t in self.led.disputes()})

    def test_giver_took_back_then_reloads_before_debit(self):
        for state_after in ("assigned", "delivered"):
            tid = T1 if state_after == "assigned" else T2
            self.debited(tid, rev=10)
            self.led.claim(tid, A)
            if state_after == "delivered":
                self.led.confirm_credit(tid, A, 11)
            rep = self.led.reconcile(A, 9, debits=set(), credits=set())
            self.assertEqual(self.led.get(tid).state, L.REVERTED, state_after)
            self.assertEqual(rep[tid], "rendu_au_donneur")
            self.assertEqual(self.led.escrow(), [])

    def test_giver_reload_with_debit_marker_changes_nothing(self):
        self.debited(rev=10)
        self.led.claim(T1, B)
        rep = self.led.reconcile(A, 12, debits={T1}, credits=set())
        self.assertEqual(self.led.get(T1).state, L.ASSIGNED)
        self.assertEqual(rep, {})

    def test_receiver_crash_after_save_confirms_credit(self):
        self.debited()
        self.led.claim(T1, B)
        rep = self.led.reconcile(B, 5, debits=set(), credits={T1})
        self.assertEqual(self.led.get(T1).state, L.DELIVERED)
        self.assertEqual(rep[T1], "credit_confirme")

    def test_receiver_disconnect_before_save_returns_to_escrow(self):
        self.debited()
        self.led.claim(T1, B)
        rep = self.led.reconcile(B, 5, debits=set(), credits=set())
        self.assertEqual(self.led.get(T1).state, L.ESCROW)
        self.assertIsNone(self.led.get(T1).receiver)
        self.assertEqual(rep[T1], "remis_en_depot")
        self.assertTrue(self.led.claim(T1, C).ok)

    def test_receiver_reload_before_credit_after_delivery_restores_escrow(self):
        # Le crédit est perdu avec l'ancien point : sans retour en dépôt, l'objet disparaîtrait.
        self.debited()
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 5)
        rep = self.led.reconcile(B, 4, debits=set(), credits=set())
        self.assertEqual(self.led.get(T1).state, L.ESCROW)
        self.assertEqual(rep[T1], "remis_en_depot")

    def test_receiver_reload_with_credit_marker_changes_nothing(self):
        self.debited()
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 5)
        self.assertEqual(self.led.reconcile(B, 6, debits=set(), credits={T1}), {})
        self.assertEqual(self.led.get(T1).state, L.DELIVERED)

    def test_durable_credit_of_escrowed_item_is_delivered(self):
        # Essai tx3 : remis en dépôt au chargement, puis crédit déjà appliqué sans nouvelle attribution.
        self.debited()
        self.led.claim(T1, B)
        self.led.reconcile(B, 5, debits=set(), credits=set())
        self.assertEqual(self.led.get(T1).state, L.ESCROW)
        rep = self.led.reconcile(B, 6, debits=set(), credits={T1})
        t = self.led.get(T1)
        self.assertEqual((t.state, t.receiver, rep[T1]), (L.DELIVERED, B, "credit_confirme"))
        # Le donneur ne peut pas se « livrer » son propre dépôt par un marqueur.
        self.debited(T2)
        self.assertEqual(self.led.reconcile(A, 11, debits={T1, T2}, credits={T2}), {})
        self.assertEqual(self.led.get(T2).state, L.ESCROW)

    def test_reconcile_is_idempotent_and_journaled(self):
        self.debited()
        self.led.claim(T1, B)
        self.led.reconcile(B, 5, debits=set(), credits=set())
        self.assertEqual(self.led.reconcile(B, 5, debits=set(), credits=set()), {})
        self.assertEqual(self.led.loaded_revision(B), 5)
        self.assertEqual(self.restart().events(T1)[-1][1], L.ESCROW)

    def test_unknown_markers_are_ignored(self):
        self.assertEqual(self.led.reconcile(A, 1, debits={T2}, credits={T1}), {})

    def test_unknown_provenance_changes_nothing_and_blocks_new_exchanges(self):
        # Point chargé sans annexe ni marqueurs lisibles : ne pas le traiter comme « aucun marqueur ».
        self.led.open_intent(T1, A, **ITEM)
        self.debited(T2)
        self.led.claim(T2, B)
        self.assertTrue(self.led.mark_unknown(B).ok)
        self.assertEqual(self.led.get(T2).state, L.ASSIGNED)
        self.assertEqual(self.led.get(T1).state, L.INTENT)
        self.debited("4" * 32)
        r = self.led.claim("4" * 32, B)
        self.assertEqual((r.ok, r.reason), (False, "point_indetermine"))
        self.assertEqual(self.led.get("4" * 32).state, L.ESCROW)
        r = self.led.open_intent("3" * 32, B, **ITEM)
        self.assertEqual((r.ok, r.reason), (False, "point_indetermine"))
        self.assertTrue(self.restart().is_unknown(B))
        self.led.reconcile(B, 8, debits=set(), credits={T2})
        self.assertFalse(self.led.is_unknown(B))
        self.assertTrue(self.led.open_intent("3" * 32, B, **ITEM).ok)

    def test_resolve_dispute_explicitly(self):
        self.debited(rev=10)
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 3)
        self.led.reconcile(A, 9, debits=set(), credits=set())
        self.assertFalse(self.led.resolve(T1, "n_importe").ok)
        r = self.led.resolve(T1, "garder_les_deux")
        self.assertEqual(r.state, L.RESOLVED)
        self.assertEqual(self.led.disputes(), [])


class Settlement(LedgerCase):
    """Marqueur présent dans tous les points d'un profil : son côté du transfert est soldé, le marqueur peut partir."""

    def delivered(self):
        self.debited(rev=10)
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 3)

    def test_only_delivered_transfers_settle_and_by_the_right_side(self):
        self.debited()
        self.assertFalse(self.led.settle(A, "D", T1).ok)          # encore en dépôt
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 3)
        self.assertFalse(self.led.settle(B, "D", T1).ok)          # B n'est pas le donneur
        self.assertFalse(self.led.settle(A, "C", T1).ok)
        self.assertTrue(self.led.settle(A, "D", T1).ok)
        self.assertTrue(self.led.settle(A, "D", T1).ok)           # idempotent
        self.assertTrue(self.led.settle(B, "C", T1).ok)
        self.assertEqual(self.restart().get(T1).state, L.DELIVERED)

    def test_settled_giver_without_marker_is_not_a_divergence(self):
        self.delivered()
        self.led.settle(A, "D", T1)
        self.assertEqual(self.led.reconcile(A, 20, debits=set(), credits=set()), {})
        self.assertEqual(self.led.get(T1).state, L.DELIVERED)

    def test_settled_receiver_without_marker_keeps_delivery(self):
        self.delivered()
        self.led.settle(B, "C", T1)
        self.assertEqual(self.led.reconcile(B, 9, debits=set(), credits=set()), {})
        self.assertEqual(self.led.get(T1).state, L.DELIVERED)

    def test_unsettled_side_still_reconciled(self):
        self.delivered()
        self.led.settle(A, "D", T1)
        self.assertEqual(self.led.reconcile(B, 9, debits=set(), credits=set())[T1], "remis_en_depot")

    def test_settled_history_exceeds_a_full_save_marker_table(self):
        ids = [f"{index + 100:032x}" for index in range(513)]
        for revision, tid in enumerate(ids, 1):
            self.debited(tid, rev=revision)
            self.assertTrue(self.led.claim(tid, B).ok)
            self.assertTrue(self.led.confirm_credit(tid, B, revision).ok)
            self.assertTrue(self.led.settle(A, "D", tid).ok)
            self.assertTrue(self.led.settle(B, "C", tid).ok)
        self.restart()
        self.assertEqual(self.led.reconcile(A, 514, debits=set(), credits=set()), {})
        self.assertEqual(self.led.reconcile(B, 514, debits=set(), credits=set()), {})
        self.assertTrue(all(self.led.get(tid).state == L.DELIVERED for tid in ids))


class Admin(LedgerCase):
    def test_admin_tool_lists_and_resolves_disputes(self):
        import contextlib
        import io
        import ledger_admin
        self.debited(rev=10)
        self.led.claim(T1, B)
        self.led.confirm_credit(T1, B, 3)
        self.led.reconcile(A, 9, debits=set(), credits=set())
        self.led.close()
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(ledger_admin.main(["x", self.path, "etat"]), 0)
            self.assertEqual(ledger_admin.main(["x", self.path, "resoudre", T1, "inconnu"]), 1)
            self.assertEqual(ledger_admin.main(["x", self.path, "resoudre", T1, "garder_les_deux"]), 0)
        self.assertIn("divergences : 1", out.getvalue())
        self.led = L.Ledger(self.path)
        self.assertEqual(self.led.get(T1).state, L.RESOLVED)


if __name__ == "__main__":
    unittest.main(verbosity=1)
