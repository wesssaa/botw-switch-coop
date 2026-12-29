"""Essais des regles de partage des drapeaux (audit des objets de quete, liste blanche, plugin).

Cas synthetiques sans le jeu, puis, si le catalogue et l'audit ont ete generes dans build/,
controles sur les vraies donnees : ancienne et nouvelle liste blanche, include du plugin.

Usage : build\\venv\\Scripts\\python.exe -I tools\\test_sync_rules.py   (code 0 si tout passe)
"""
import csv
import os
import re
import struct
import sys
import tempfile
import unittest
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)
sys.path.insert(0, HERE)
import audit_quest_objects as aq  # noqa: E402
import build_sync_flags as bsf  # noqa: E402

GAMEDATA = os.path.join(ROOT, "build", "gamedata")
INC = os.path.join(ROOT, "plugin", "overlay", "source", "program", "quest_local_flags.inc")


def row(name, save=True, event=False):
    return {"type": "bool_data", "name": name, "crc32": f"{zlib.crc32(name.encode()):08x}",
            "IsSave": str(save), "IsProgramWritable": "True", "IsEventAssociated": str(event)}


def obj(h, name, links=(), params=None, pos=(0.0, 0.0, 0.0)):
    o = {"HashId": h, "UnitConfigName": name, "Translate": list(pos),
         "LinksToObj": [{"DefinitionName": k, "DestUnitHashId": d} for k, d in links]}
    if params:
        o["!Parameters"] = params
    return o


def run(objs, extra_rows=(), prefix="MainField"):
    rows = [row(f"{prefix}_{o['UnitConfigName']}_{o['HashId']}") for o in objs
            if not o["UnitConfigName"].startswith("LinkTag")]
    rows += list(extra_rows)
    return aq.audit_units({prefix: [(o, "test") for o in objs]}, rows)


class QuestObjectRules(unittest.TestCase):
    def test_torch_spawned_with_quest_object_stays_local(self):
        # Torche d'Elimith : SyncLink avec le journal, cree par une porte qui lit un drapeau de quete.
        objs = [obj(1, "Weapon_Sword_043", [("SyncLink", 9)]),
                obj(2, "Obj_DiaryTamul_A_01", [("SyncLink", 9)]),
                obj(9, "LinkTagNone"),
                obj(3, "LinkTagAnd", [("Create", 2)], {"SaveFlag": "Quest_Diary"})]
        res = run(objs, [row("Quest_Diary")])
        self.assertEqual(res["MainField_Weapon_Sword_043_1"][0], "apparition")
        self.assertIn("Quest_Diary", res["MainField_Weapon_Sword_043_1"][1])

    def test_furnace_signal_to_quest_flag_stays_local(self):
        # Fourneau : son signal passe par une porte sans drapeau puis par celle qui ecrit la quete.
        objs = [obj(1, "TwnObj_AncientReactorCoreOff_A_01", [("BasicSig", 5)]),
                obj(5, "LinkTagAnd", [("BasicSig", 6)]),
                obj(6, "LinkTagAnd", [], {"SaveFlag": "Open_HatenoLabo"})]
        res = run(objs, [row("Open_HatenoLabo")])
        self.assertEqual(res["MainField_TwnObj_AncientReactorCoreOff_A_01_1"][0], "effet")

    def test_shared_progress_flag_keeps_object_shared(self):
        objs = [obj(1, "Obj_RockBroken_A_02"),
                obj(3, "LinkTagAnd", [("Create", 1)], {"SaveFlag": "Clear_RemainsWater"})]
        self.assertEqual(run(objs, [row("Clear_RemainsWater")]), {})

    def test_world_state_and_phase_flags_are_not_quests(self):
        objs = [obj(1, "Enemy_Stal", []), obj(2, "FldObj_DownloadTerminal_A_01"),
                obj(3, "LinkTagAnd", [("Create", 1)], {"SaveFlag": "WM_IsNightA"}),
                obj(4, "LinkTagAnd", [("Create", 2)], {"SaveFlag": "MapTower_07_Demo"})]
        self.assertEqual(run(objs, [row("WM_IsNightA"), row("MapTower_07_Demo")]), {})

    def test_unsaved_or_map_state_flag_is_not_a_quest(self):
        objs = [obj(1, "Item_Fruit_A"), obj(2, "Item_Fruit_B"),
                obj(3, "LinkTagAnd", [("Create", 1)], {"SaveFlag": "TempQuestFlag"}),
                obj(4, "LinkTagAnd", [("Create", 2)], {"SaveFlag": "MainField_LinkTagAnd_77"})]
        self.assertEqual(run(objs, [row("TempQuestFlag", save=False), row("MainField_LinkTagAnd_77")]), {})

    def test_condition_read_through_upstream_gate(self):
        # La porte qui cree l'objet est alimentee par une autre porte qui lit la quete.
        objs = [obj(1, "Enemy_Bokoblin_Middle"),
                obj(3, "LinkTagAnd", [("Create", 1)]),
                obj(4, "LinkTagOr", [("BasicSig", 3)], {"SaveFlag": "Village_Raid_Activated"})]
        res = run(objs, [row("Village_Raid_Activated")])
        self.assertEqual(res["MainField_Enemy_Bokoblin_Middle_1"][0], "apparition")

    def test_shorter_path_to_spawn_condition_is_checked(self):
        objs = [obj(1, "Item_Apple"),
                obj(2, "LinkTagAnd", [("Create", 1)]),
                obj(3, "LinkTagOr", [("BasicSig", 2)]),
                obj(4, "LinkTagOr", [("BasicSig", 3)]),
                obj(5, "LinkTagOr", [("BasicSig", 4)]),
                obj(6, "LinkTagOr", [("BasicSig", 5), ("BasicSig", 2)]),
                obj(7, "LinkTagAnd", [("BasicSig", 6)], {"SaveFlag": "Quest_Start"})]
        for order in (objs, list(reversed(objs))):
            res = run(order, [row("Quest_Start")])
            self.assertEqual(res["MainField_Item_Apple_1"][:2], ("apparition", ["Quest_Start"]))

    def test_shorter_path_to_quest_effect_is_checked(self):
        objs = [obj(1, "Item_Apple", [("BasicSig", 2), ("BasicSig", 6)]),
                obj(2, "LinkTagOr", [("BasicSig", 3)]),
                obj(3, "LinkTagOr", [("BasicSig", 4)]),
                obj(4, "LinkTagOr", [("BasicSig", 5)]),
                obj(5, "LinkTagOr", [("BasicSig", 6)]),
                obj(6, "LinkTagOr", [("BasicSig", 7)]),
                obj(7, "LinkTagAnd", [], {"SaveFlag": "Quest_Done"})]
        for order in (objs[0]["LinksToObj"], list(reversed(objs[0]["LinksToObj"]))):
            objs[0]["LinksToObj"] = order
            res = run(objs, [row("Quest_Done")])
            self.assertEqual(res["MainField_Item_Apple_1"][:2], ("effet", ["Quest_Done"]))

    def test_event_pickup_unless_owned_by_enemy(self):
        objs = [obj(1, "Weapon_Sword_022"), obj(2, "Weapon_Sword_004", params={"EnemyOwnItem": True}),
                obj(3, "BoarMeat"), obj(4, "Enemy_Bokoblin_Junior", [("Reference", 3)])]
        rows = [row("MainField_Weapon_Sword_022_1", event=True), row("MainField_Weapon_Sword_004_2", event=True),
                row("MainField_BoarMeat_3", event=True)]
        res = aq.audit_units({"MainField": [(o, "t") for o in objs]}, rows)
        self.assertEqual(set(res), {"MainField_Weapon_Sword_022_1"})

    def test_ruta_arrow_stock_stays_local_without_quest_links(self):
        objs = [obj(1, "Obj_ElectricArrow_A_01", pos=(3753.86, 547.71, -657.80)),
                obj(2, "Obj_ElectricArrow_B_01", pos=(3800.72, 597.00, -611.43)),
                obj(3, "Obj_ElectricArrow_A_01", pos=(3337.40, 256.70, -491.70)),
                obj(4, "Obj_FireArrow_A_01", pos=(3753.86, 547.71, -657.80))]
        self.assertEqual(set(run(objs, [row("Water_Relic_Step1")])),
                         {"MainField_Obj_ElectricArrow_A_01_1", "MainField_Obj_ElectricArrow_B_01_2"})

    def test_shrines_divine_beasts_and_hidden_shrines_stay_shared(self):
        gate = obj(3, "LinkTagAnd", [("Create", 1)], {"SaveFlag": "IsPlayed_Demo115_0"})
        eye = obj(1, "TwnObj_GanonGrudgeSolid_Eyeball_A_01")
        self.assertEqual(run([eye, gate], [row("IsPlayed_Demo115_0")], prefix="MainFieldDungeon"), {})
        self.assertEqual(run([eye, gate], [row("IsPlayed_Demo115_0")], prefix="CDungeon"), {})
        sp = obj(1, "DgnObj_DungeonEntranceSP")
        self.assertEqual(run([sp, gate], [row("IsPlayed_Demo115_0")]), {})

    def test_passive_links_do_not_propagate(self):
        objs = [obj(1, "Item_Apple", [("Reference", 6)]),
                obj(6, "LinkTagAnd", [], {"SaveFlag": "Quest_Done"})]
        self.assertEqual(run(objs, [row("Quest_Done")]), {})

    def test_only_quest_enemy_placements_are_included(self):
        names = {"MainField_Enemy_Bokoblin_Junior_123", "MainField_Item_Enemy_Loot_456"}
        units = {"MainField": [(obj(123, "Enemy_Bokoblin_Junior"), "quest"),
                              (obj(124, "Enemy_Bokoblin_Junior"), "ordinary"),
                              (obj(456, "Item_Enemy_Loot"), "quest")]}
        self.assertEqual(aq.quest_enemy_ids(names, units), [123])

    def test_collision_with_an_independent_placement_is_refused(self):
        names = {"MainField_Enemy_Bokoblin_Junior_123"}
        units = {"MainField": [(obj(123, "Enemy_Bokoblin_Junior"), "outside")],
                 "CDungeon": [(obj(123, "FldObj_Box"), "shrine")]}
        with self.assertRaisesRegex(SystemExit, "identifiant ennemi de quete ambigu"):
            aq.quest_enemy_ids(names, units)


class WhitelistGeneration(unittest.TestCase):
    def _catalog(self, d, names):
        tsv = os.path.join(d, "flags.tsv")
        with open(tsv, "w", encoding="utf-8", newline="") as f:
            w = csv.DictWriter(f, ["type", "name", "crc32", "IsSave", "IsProgramWritable", "IsEventAssociated"],
                               delimiter="\t", lineterminator="\n")
            w.writeheader()
            for n in names:
                w.writerow(row(n))
        return tsv

    def _quest_local(self, d, names):
        path = os.path.join(d, "quest-local.tsv")
        with open(path, "w", encoding="utf-8", newline="") as f:
            f.write("flag\tcrc32\treason\tquest_flags\tsource\tpos\n")
            for n in names:
                f.write(f"{n}\t0\tapparition\tX\tt\t\n")
        return path

    def _read(self, path):
        with open(path, "rb") as f:
            data = f.read()
        n = struct.unpack_from("<I", data, 4)[0]
        return set(struct.unpack_from(f"<{n}I", data, 8))

    def test_quest_objects_removed_others_kept(self):
        known = sorted(bsf.KNOWN_QUEST_OBJECTS)
        other = "MainField_Item_Ore_A_123"
        names = known + [other] + bsf.GUARDS
        with tempfile.TemporaryDirectory() as d:
            tsv = self._catalog(d, names)
            self._quest_local(d, known)
            out = os.path.join(d, "sync-flags.bin")
            self.assertEqual(bsf.main(tsv, out), 0)
            got = self._read(out)
        self.assertIn(zlib.crc32(other.encode()), got)
        for n in known:
            self.assertNotIn(zlib.crc32(n.encode()), got)

    def test_beast_bosses_keep_their_own_death_flags(self):
        bosses = {
            "RemainsWind": ("Bow", 0xA005BD2A),
            "RemainsWater": ("Spear", 0x2E950876),
            "RemainsFire": ("Lsword", 0x2835855B),
            "RemainsElectric": ("Sword", 0xDC8AA82C),
        }
        names = {scene: f"MainFieldDungeon_Enemy_SiteBoss_{actor}_{placement}"
                 for scene, (actor, placement) in bosses.items()}
        shared = ["Clear_RemainsWater", "MainFieldDungeon_Enemy_Guardian_Mini_Baby_Dark_2110680702",
                  "MainFieldDungeon_Enemy_SiteBoss_Spear_R_3121090412"]
        local = sorted(bsf.KNOWN_QUEST_OBJECTS)
        with tempfile.TemporaryDirectory() as d:
            tsv = self._catalog(d, list(names.values()) + shared + local + bsf.GUARDS)
            self._quest_local(d, local)
            out = os.path.join(d, "sync-flags.bin")
            self.assertEqual(bsf.main(tsv, out), 0)
            hashes = self._read(out)
        for name in names.values():
            self.assertNotIn(zlib.crc32(name.encode()), hashes)
        for name in shared:
            self.assertIn(zlib.crc32(name.encode()), hashes)

        with open(os.path.join(os.path.dirname(INC), "flags.cpp"), encoding="utf-8") as source:
            placements = re.findall(r'"MainFieldDungeon/(Remains\w+)",\s*(0x[0-9a-f]+),\s*Crc32\("([^"]+)"\)',
                                    source.read())
        self.assertEqual({scene: (int(placement, 16), flag) for scene, placement, flag in placements},
                         {scene: (placement, names[scene]) for scene, (_, placement) in bosses.items()})

    def test_items_that_grow_back_are_not_kept_forever(self):
        def group(name, reset, revival=""):
            return bsf.group_of({**row(name), "ResetType": reset, "Revival": revival})

        self.assertEqual(group("MainField_Item_Fruit_H_1", "0", "RevivalRandom"), 10)
        self.assertEqual(group("MainField_Barrel_2", "0", "RevivalRandomForDrop"), 10)
        self.assertEqual(group("MainField_Item_Fruit_A_3", "3", "RevivalRandom"), 10)      # winkel, om middernacht
        self.assertEqual(group("MainField_Animal_RupeeRabbit_A_4", "4", "RevivalUnderGodTime"), 10)
        self.assertEqual(group("MainField_WallCrack_5", "0", "RevivalNone"), 2)
        self.assertEqual(group("MainField_Enemy_Bokoblin_Junior_6", "1", "RevivalBloodyMoon"), 2)
        self.assertEqual(group("MainField_TBox_Field_Iron_7", "0", "RevivalRandom"), 4)
        self.assertEqual(group("MainField_Item_Fruit_H_8", "0"), 2)                       # oude tabel zonder kolom

    def test_incomplete_audit_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            tsv = self._catalog(d, list(bsf.KNOWN_QUEST_OBJECTS) + bsf.GUARDS)
            self._quest_local(d, [])
            with self.assertRaises(SystemExit):
                bsf.main(tsv, os.path.join(d, "x.bin"))

    def test_missing_audit_is_refused(self):
        with tempfile.TemporaryDirectory() as d:
            tsv = self._catalog(d, bsf.GUARDS)
            with self.assertRaises(SystemExit):
                bsf.main(tsv, os.path.join(d, "x.bin"))


class Fountains(unittest.TestCase):
    def test_fountains_are_progress(self):
        """Een keer betalen : de fonteinen zelf zijn van iedereen, wat de feeen al zeiden niet."""
        for i in range(1, 6):
            self.assertEqual(bsf.group_of(row(f"RevivalGreatFairy{i}")), 1)
        for name in ("GreatFairy1_Talk", "GreatFairy1_AllRevival", "IsOtherFairyRevivalForGreatFairy1", "RevivalGreatFairy10"):
            self.assertEqual(bsf.group_of(row(name)), 0, name)


class QuestSteps(unittest.TestCase):
    """Groep 5 : welke queststappen gaan naar de ander (build_sync_flags.quest_step_shared)."""

    def _step(self, quest, name, save="True", once="True", reset="0"):
        return bsf.quest_step_shared(quest, {"name": name, "type": "bool_data", "IsSave": save, "IsOneTrigger": once,
                                             "ResetType": reset})

    def test_permanent_steps_are_shared(self):
        self.assertTrue(self._step("Find_Impa", "Find_Impa_Activated"))
        self.assertTrue(self._step("Water_Relic", "Water_Relic_Step1"))
        self.assertTrue(self._step("Electric_Relic", "Electric_Relic_Finished", once="False"))

    def test_temporary_steps_stay_local(self):
        self.assertFalse(self._step("Wind_Relic", "Wind_Relic_BattlePlaying", once="False"))
        self.assertTrue(self._step("Electric_Relic", "Electric_Relic_Invasion", once="False"))  # uitzondering, zie QUEST_STEP_EXTRA
        self.assertFalse(self._step("Wind_Relic", "Wind_Relic_ParashawlFailed", save="False", once="False"))
        self.assertFalse(self._step("FirstOhenro", "FirstOhenro_Step1", save="False", reset="2"))

    def test_quests_that_take_the_bag_and_minigames_stay_local(self):
        for quest in ("Gaman", "100enemy", "MiniGame_Bowling", "SunazarashiRace_mini", "FirstTower", "TutorialDungeon"):
            self.assertFalse(self._step(quest, quest + "_Finish"), quest)
        self.assertTrue(self._step("isso_treasure_mini", "isso_treasure_mini_Finish"))
        self.assertFalse(self._step("GanonQuest", "GanonQuest_Finished"))
        self.assertFalse(self._step("Get_MasterSword", "Get_MasterSword_Finish"))


@unittest.skipUnless(os.path.isfile(os.path.join(GAMEDATA, "quest-steps.tsv")), "quest-steps.tsv niet in build/")
class RelicSteps(unittest.TestCase):
    def test_plugin_knows_every_shared_middle_step(self):
        """relic_steps.hpp kent elke gedeelde tussenstap van de vier Beesten (als rij, of bewust niet los), en alle bijvlaggen bestaan."""
        with open(os.path.join(GAMEDATA, "flags.tsv"), encoding="utf-8") as source:
            rows = {r["name"]: r for r in csv.DictReader(source, delimiter="\t")}
        steps = bsf.load_quest_steps(os.path.join(GAMEDATA, "quest-steps.tsv"), rows)
        # Dungeon, Step5 en Defeat volgen vanzelf uit Clear_Remains* (StepDependencyFlags van de quest).
        late = {"Wind_Relic_Dungeon", "Water_Relic_Step5", "Fire_Relic_Dungeon", "Electric_Relic_Defeat"}
        want = {n for n in steps if re.match(r"(Wind|Water|Fire|Electric)_Relic_", n) and not n.endswith(("_Activated", "_Finished"))}
        with open(os.path.join(os.path.dirname(INC), "relic_steps.hpp"), encoding="utf-8") as source:
            text = source.read()
        have = re.findall(r'\{ Hash\("(\w+)"\), \d,', text)
        alone = re.findall(r'"(\w+)"', re.search(r"Alone\[\] = \{(.*?)\};", text)[1])
        self.assertEqual(sorted(have + alone + sorted(late)), sorted(want))
        for name in re.findall(r'(?:Hash|On|Off)\("(\w+)"\)', text):
            self.assertIn(name, rows)
            self.assertEqual(rows[name]["type"], "bool_data", name)


def inc_hashes(name="QuestLocalFlags"):
    with open(INC, encoding="utf-8") as f:
        contents = f.read()
    array = re.search(rf"\b{name}\[\]\s*=\s*\{{([^}}]*)\}};", contents)
    if array is None:
        raise AssertionError(f"Table absente de {INC}: {name}")
    return [int(h, 16) for h in re.findall(r"0x([0-9a-f]{8})", array[1])]


class PluginInclude(unittest.TestCase):
    def test_sorted_unique_and_contains_known_cases(self):
        hashes = inc_hashes()
        self.assertEqual(hashes, sorted(set(hashes)), "binary_search exige une liste triee sans doublon")
        for n in bsf.KNOWN_QUEST_OBJECTS:
            self.assertIn(zlib.crc32(n.encode()), hashes)

    def test_quest_enemy_placements_are_sorted_and_include_ruta_lynels(self):
        ids = inc_hashes("QuestLocalEnemyIds")
        self.assertEqual(ids, sorted(set(ids)))
        self.assertIn(0x53391ba1, ids)
        self.assertIn(0x88983cc1, ids)


@unittest.skipUnless(os.path.isfile(os.path.join(GAMEDATA, "quest-local.tsv")), "audit non genere dans build/")
class RealData(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        with open(os.path.join(GAMEDATA, "quest-local.tsv"), encoding="utf-8") as f:
            cls.local = {r["flag"]: r for r in csv.DictReader(f, delimiter="\t")}

    def test_include_matches_audit(self):
        self.assertEqual(set(inc_hashes()), {zlib.crc32(n.encode()) for n in self.local})
        enemies = {int(n.rsplit("_", 1)[1]) for n in self.local
                   if n.startswith(("MainField_Enemy_", "AocField_Enemy_"))}
        self.assertEqual(set(inc_hashes("QuestLocalEnemyIds")), enemies)

    def test_blue_flame_objects_found(self):
        for n in ("MainField_Weapon_Sword_043_1046727917", "MainField_TwnObj_AncientReactorCoreOff_A_01_1862424862",
                  "MainField_FldObj_DownloadTerminal_A_01_2750385337"):
            self.assertIn(n, self.local)

    def test_beast_map_downloads_stay_local_with_old_and_new_whitelists(self):
        tsv = os.path.join(GAMEDATA, "flags.tsv")
        if not os.path.isfile(tsv):
            self.skipTest("catalogue absent")
        with open(tsv, encoding="utf-8") as source:
            rows = list(csv.DictReader(source, delimiter="\t"))
        downloads = {r["name"] for r in rows
                     if r["name"].startswith("MainFieldDungeon_FldObj_DownloadTerminal_A_01_")}
        self.assertEqual(len(downloads), 6)
        plugin = os.path.join(os.path.dirname(INC), "flags.cpp")
        with open(plugin, encoding="utf-8") as source:
            protected = set(re.findall(r'Crc32\("(MainFieldDungeon_FldObj_DownloadTerminal_A_01_\d+)"\)',
                                       source.read()))
        self.assertEqual(downloads, protected)

        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "new.bin")
            bsf.main(tsv, out)
            shared = WhitelistGeneration._read(None, out)
        self.assertFalse(shared & {zlib.crc32(n.encode()) for n in downloads})
        self.assertIn(zlib.crc32(b"MainFieldDungeon_FldObj_Terminal_A_01_2418182701"), shared)

    def test_unlinked_ruta_arrows_found_in_audit_and_include(self):
        for flag, crc in (("MainField_Obj_ElectricArrow_A_01_1804270533", 0x1dd1fbfe),
                          ("MainField_Obj_ElectricArrow_A_01_3442737001", 0xe3f81cd9),
                          ("MainField_Obj_ElectricArrow_B_01_3315793647", 0x57f3b8f6)):
            self.assertIn(flag, self.local)
            self.assertIn(crc, inc_hashes())

    def test_rule_stays_narrow(self):
        # Garde-fou contre une regle trop large : moins de 3 % des objets de carte partages.
        self.assertLess(len(self.local), 1000)
        self.assertFalse([n for n in self.local if n.startswith(("CDungeon_", "MainFieldDungeon_"))])

    def test_new_and_old_whitelists(self):
        """La nouvelle liste n'a aucun objet de quete. Une ancienne liste peut en contenir : le plugin les
        refuse alors a l'envoi comme a la reception (include)."""
        tsv = os.path.join(GAMEDATA, "flags.tsv")
        if not os.path.isfile(tsv):
            self.skipTest("catalogue absent")
        quest = {zlib.crc32(n.encode()) for n in self.local}
        with tempfile.TemporaryDirectory() as d:
            out = os.path.join(d, "new.bin")
            bsf.main(tsv, out)
            new = WhitelistGeneration._read(None, out)
        self.assertFalse(new & quest)
        self.assertGreater(len(new), 30000, "le partage general ne doit pas etre reduit")
        old_path = os.path.join(ROOT, "build", "deploy", "romfs", "botw-coop", "sync-flags.bin")
        if os.path.isfile(old_path):
            old = WhitelistGeneration._read(None, old_path)
            self.assertTrue(old & quest <= set(inc_hashes()))


if __name__ == "__main__":
    unittest.main(verbosity=1)
