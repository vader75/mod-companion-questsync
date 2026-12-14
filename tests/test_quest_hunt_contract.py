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
        # A giver that carries a wanted collection item is prey too: testing the kill-credit
        # list alone skipped every giver whose quest asks for an item it drops.
        self.assertIn("mob->IsQuestGiver() && !HuntAnswers(need, bot, owner, mob->GetEntry())", target)
        self.assertIn("mob->GetLevel() > bot->GetLevel() + 4", target)
        self.assertIn("IsWithinLOSInMap", target)

    def test_a_hunt_fight_outlives_the_lease_that_started_it(self):
        # The lease is twenty seconds and the hunt refuses to look for new prey while a fight
        # runs, so without renewal ApplyEngagement re-installed passive mid-kill and the
        # companion stood there: the "companion will not attack" players report.
        self.assertIn("RenewHuntLeaseWhileFighting(bot);", HUNT)
        body = HUNT.split("void RenewHuntLeaseWhileFighting(Player* bot)", 1)[1].split("bool HuntGatesOpen", 1)[0]
        self.assertIn("!bot->IsInCombat()", body)
        self.assertIn("lease->second = static_cast<uint32>(time(nullptr)) + 20;", body)

    def test_a_civilian_flag_only_vetoes_what_no_quest_asks_for(self):
        # The Scavengers that drop Scavenger Paws are hostile beasts carrying
        # CREATURE_FLAG_EXTRA_CIVILIAN, so refusing civilians outright refused the prey the
        # player was standing next to.
        body = HUNT.split("bool HuntTargetUsable(", 1)[1].split("/// Why this creature matters", 1)[0]
        self.assertIn("if (mob->IsCivilian() && !HuntAnswers(need, bot, owner, mob->GetEntry()))", body)
        self.assertNotIn("|| mob->IsCivilian()", body)

    def test_it_says_which_quest_and_how_many_more(self):
        reason = HUNT.split("std::string HuntReasonFor(Player* who, Creature* mob, char const* line)", 1)[1]
        reason = reason.split("/// One companion, one hunt", 1)[0]
        self.assertIn("count - have", reason)
        self.assertIn("quest->GetTitle()", reason)
        self.assertIn("HuntReason(bot, owner, prey)", HUNT)

    def test_the_reason_names_whose_log_it_is(self):
        # The companion speaks for itself first ("I still need"), then for the player
        # ("for you - you still need"), because either log can be the one that is short.
        reason = HUNT.split("std::string HuntReason(Player* bot, Player* owner, Creature* mob)", 1)[1]
        reason = reason.split("std::string HuntReasonFor", 1)[0]
        self.assertIn("I still need", reason)
        self.assertIn("you still need", reason)
        self.assertLess(reason.index("HuntReasonFor(bot"), reason.index("HuntReasonFor(owner"))

    def test_both_logs_feed_the_need(self):
        # A companion whose own copy is complete still fights for a player who is short: quest
        # items are per player, so the union is what "help me finish this" means.
        body = HUNT.split("HuntNeed CollectHuntNeed(Player* bot, Player* owner)", 1)[1].split("/// Does this creature", 1)[0]
        self.assertIn("CollectHuntNeedFrom(bot, need)", body)
        self.assertIn("CollectHuntNeedFrom(owner, need)", body)

    def test_a_loot_table_drop_counts_as_carrying_it(self):
        # creature_questitem is empty for the Scavengers that carry Scavenger Paws; asking it
        # alone is why a companion never touched the mobs the player still needed.
        body = HUNT.split("bool CreatureCarriesItem(uint32 entry, uint32 item, Player* who)", 1)[1].split("bool HuntAnswers", 1)[0]
        self.assertIn("GetCreatureQuestItemList", body)
        self.assertIn("HaveQuestLootForPlayer(proto->lootid, who)", body)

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
    def test_the_card_reports_hunt_and_its_reach(self):
        # two rows in the card's own table, so the chip and the flyout share one definition
        self.assertIn('id = "hunt",      label = "Hunt"', UI)
        self.assertIn('id = "reach",     label = "Hunt reach"', UI)
        self.assertIn('G.Run(".companionsync hunt " .. name .. " " .. choice)', UI)
        self.assertIn('G.Run(".companionsync hunt reach " .. name .. " " .. nextReach)', UI)
        # server-confirmed: the value comes from the last payload, never from the click
        self.assertIn('local text = hunt.mode == 1 and "Off" or hunt.mode == 2 and "On" or "Default"', UI)
        self.assertIn('return (stored == 0 and "Realm" or (stored .. "y"))', UI)

    def test_the_line_carries_the_realm_mode_and_reach(self):
        # "Hunt: Default" and "Hunt reach: Realm" would otherwise be two words with nothing behind
        # them; the realm's own mode and reach lead the line so the panel can name them.
        hunt = (ROOT / 'src/QuestHunt.inc').read_text(encoding='utf-8')
        self.assertIn('"Hunt realm={},{}|{}"', hunt)
        self.assertIn('g_cfg.questHunt ? "On" : "Off", uint32(g_cfg.questHuntRadius)', hunt)
        self.assertIn('pair:match("^realm=([%a]+),(%d+)$")', CORE)
        self.assertIn('G.QuestHunt, G.QuestHuntRealm = {}, nil', CORE)
        self.assertIn('G.QuestHuntRealm and G.QuestHuntRealm.mode', UI)
        self.assertIn('G.QuestHuntRealm and G.QuestHuntRealm.reach', UI)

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
