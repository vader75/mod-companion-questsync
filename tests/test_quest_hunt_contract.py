"""Quest hunt: a companion may start a fight its own quest log needs.

The feature is one switch and one number per companion, plus a narrow rule about which
creatures are fair game. These tests pin the parts that are easy to widen by accident: the
gates, the "ask the AI, do not drive it" shape, and the release-time purge.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")
HUNT = (ROOT / "src" / "QuestHunt.inc").read_text(encoding="utf-8")
UI = (ROOT / "addon" / "CompanionSync" / "UI.lua").read_text(encoding="utf-8")
CORE = (ROOT / "addon" / "CompanionSync" / "Core.lua").read_text(encoding="utf-8")


class QuestHuntSettings(unittest.TestCase):
    def test_realm_defaults_are_explicit_and_clamped(self):
        self.assertIn('GetOption<bool>("CompanionQuestSync.QuestHunt", false)', SOURCE)
        self.assertIn('GetOption<float>("CompanionQuestSync.QuestHuntRadius", 30.0f)', SOURCE)
        self.assertIn("kQuestHuntRadiusMin", SOURCE)
        self.assertIn("kQuestHuntRadiusMax", SOURCE)
        conf = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")
        self.assertIn("CompanionQuestSync.QuestHunt = 0", conf)
        self.assertIn("CompanionQuestSync.QuestHuntRadius = 30.0", conf)

    def test_migration_adds_both_columns_with_an_inheriting_default(self):
        migration = ROOT / "sql" / "companion-quest-hunt.sql"
        self.assertTrue(migration.exists(), "missing quest hunt migration")
        sql = migration.read_text(encoding="utf-8")
        for column in ("quest_hunt", "quest_hunt_radius"):
            self.assertIn("ADD COLUMN %s" % column, sql)
        self.assertEqual(sql.count("DEFAULT 0"), 2)
        self.assertIn("0 inherits the realm setting", sql)

    def test_stored_values_are_owner_scoped(self):
        self.assertIn("AND module = 'cq' AND state = 'owned'", HUNT)
        self.assertIn("owner_guid = {}", HUNT)
        self.assertIn("HasCurrentCustody(owner, bot, false)", HUNT)  # untracked is still owned


class QuestHuntGates(unittest.TestCase):
    def test_only_with_the_owner_out_of_combat_and_outdoors(self):
        gates = HUNT.split("bool HuntGatesOpen", 1)[1].split("bool HuntTargetUsable", 1)[0]
        for rule in ("owner->GetGroup() != bot->GetGroup()",
                     "bot->GetMap()->Instanceable()",
                     "bot->GetMap()->IsBattlegroundOrArena()",
                     "bot->IsInCombat() || owner->IsInCombat()",
                     "CompanionEngage(bot->GetGUID().GetCounter()) == \"never\"",
                     "IsWithinDistInMap(owner, reach + 10.0f)"):
            self.assertIn(rule, gates)

    def test_prey_must_answer_an_objective_and_be_fair_game(self):
        target = HUNT.split("bool HuntTargetUsable", 1)[1].split("Creature* HuntFor", 1)[0]
        self.assertIn("CREATURE_TYPE_CRITTER", target)
        self.assertIn("CREATURE_ELITE_WORLDBOSS", target)
        self.assertIn("mob->IsQuestGiver() && !need.entries.count(mob->GetEntry())", target)
        self.assertIn("mob->GetLevel() > bot->GetLevel() + 4", target)
        self.assertIn("IsWithinLOSInMap", target)

    def test_credit_and_drops_both_count_as_wanted(self):
        self.assertIn("GetReqKillOrCastCurrentCount", HUNT)
        self.assertIn("RequiredItemId", HUNT)
        self.assertIn("GetCreatureQuestItemList", HUNT)
        self.assertIn("QUEST_STATUS_INCOMPLETE", HUNT)


class QuestHuntActsThroughTheAi(unittest.TestCase):
    def test_one_ai_order_not_a_strategy_or_a_move(self):
        self.assertIn('GetValue<Unit*>("current target")->Set(prey)', HUNT)
        self.assertIn('DoSpecificAction("attack", Event(), true)', HUNT)
        self.assertIn("ReleasePassive(bot)", HUNT)
        self.assertNotIn("ChangeStrategy(", HUNT)
        self.assertNotIn("MoveChase(", HUNT)
        self.assertNotIn("MovePoint(", HUNT)

    def test_the_engagement_policy_does_not_cancel_a_live_hunt(self):
        self.assertIn("HuntHoldsEngage(bot)", SOURCE)
        self.assertIn("g_huntLease[botGuid] = now + 20", HUNT)

    def test_a_released_body_leaves_no_hunt_state_behind(self):
        self.assertIn("PurgeHuntState(botGuid);", SOURCE)
        purge = HUNT.split("void PurgeHuntState", 1)[1].split("bool HuntHoldsEngage", 1)[0]
        for map_name in ("g_huntLease", "g_huntNextTry", "g_huntSaid"):
            self.assertIn(map_name, purge)

    def test_the_pass_runs_on_the_two_second_clock(self):
        self.assertIn("RunQuestHunt(player);", SOURCE)
        self.assertIn("#include \"QuestHunt.inc\"", SOURCE)


class QuestHuntSurface(unittest.TestCase):
    def test_card_has_a_switch_and_a_reach(self):
        self.assertIn('card.huntButton = Button(card, "Hunt: Default", 150', UI)
        self.assertIn('card.huntReachButton = Button(card, "Reach: 30", 118', UI)
        self.assertIn('G.Run(".companionsync hunt " .. name .. " " .. choice)', UI)
        self.assertIn('G.Run(".companionsync hunt reach " .. name .. " " .. nextReach)', UI)
        # server-confirmed: the label comes from the last payload, never from the click
        self.assertIn('card.huntButton:SetText("Hunt: " .. huntLabel)', UI)
        self.assertIn('card.huntReachButton:SetText("Reach: " .. (hunt and hunt.reach or 0))', UI)

    def test_addon_parses_the_hunt_line(self):
        self.assertIn('text:match("^Hunt (.*)$")', CORE)
        self.assertIn("G.QuestHunt[name] = { mode = tonumber(mode), reach = tonumber(reach), stored = tonumber(stored) }", CORE)

    def test_command_is_registered_and_documented(self):
        self.assertIn('{ "hunt",      HandleHuntCommand,      SEC_PLAYER, Console::No }', SOURCE)
        readme = (ROOT / "README.md").read_text(encoding="utf-8")
        self.assertIn(".companionsync hunt <name>", readme)
        self.assertIn("`QuestHunt`", readme)


if __name__ == "__main__":
    unittest.main()
