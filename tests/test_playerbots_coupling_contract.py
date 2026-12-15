"""mod-playerbots settings the module mirrors, and the loot intake rule tied to them.

The module depends on three playerbots.conf settings (SyncQuestWithPlayer,
DropObsoleteQuests, AutoPickReward) and reads them under the current Playerbots.
prefix with the older AiPlayerbot. name as the fallback default. It never writes
them: it warns at boot about the two it cannot compensate for, and mirrors grey
quests when playerbots' obsolete-quest cleaner is switched off.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")
README = (ROOT / "README.md").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")


def load_settings():
    return SOURCE.split("void LoadSettings()", 1)[1].split("// The table names are interpolated", 1)[0]


def warning():
    return SOURCE.split("void WarnPlayerbotsCoupling(bool reload)", 1)[1].split(
        "class CompanionQuestSyncWorldScript", 1)[0]


class PlayerbotsCoupling(unittest.TestCase):
    def test_reads_the_playerbots_keys_with_the_legacy_prefix_as_fallback(self):
        settings = load_settings()
        for line in ('"Playerbots.SyncQuestWithPlayer",',
                     '"AiPlayerbot.SyncQuestWithPlayer", true, false), false);',
                     '"Playerbots.DropObsoleteQuests",',
                     '"AiPlayerbot.DropObsoleteQuests", true, false), false);',
                     '"Playerbots.AutoPickReward",',
                     '"AiPlayerbot.AutoPickReward", "yes", false), false);'):
            self.assertIn(line, settings)
        # Quiet reads: a missing legacy key must not print "Missing property AiPlayerbot.*".
        self.assertNotIn('"AiPlayerbot.SyncQuestWithPlayer", true)',
                         settings)
        self.assertNotIn('"AiPlayerbot.DropObsoleteQuests", true)', settings)
        self.assertNotIn('"AiPlayerbot.AutoPickReward", "yes")', settings)

    def test_sync_quest_with_player_is_warned_about_on_every_config_load(self):
        body = warning()
        self.assertIn("g_cfg.pbSyncQuestWithPlayer", body)
        self.assertIn("Playerbots.SyncQuestWithPlayer", body)
        self.assertIn('LOG_WARN("server.loading"', body)
        self.assertIn("Set Playerbots.SyncQuestWithPlayer = 0", body)
        self.assertIn("s_warned && !reload", body)
        refresh = SOURCE.split("void Refresh(bool reload)", 1)[1].split("g_custodyReady = false;", 1)[0]
        self.assertIn("LoadSettings();", refresh)
        self.assertIn("WarnPlayerbotsCoupling(reload);", refresh)

    def test_auto_pick_reward_is_noted_only_when_module_hand_ins_are_on(self):
        body = warning()
        self.assertIn('g_cfg.pbAutoPickReward != "yes" && g_cfg.handInMode != 0', body)
        self.assertIn("Playerbots.AutoPickReward", body)

    def test_grey_quests_are_refused_only_while_playerbots_cleaner_is_on(self):
        self.assertIn("if (g_cfg.pbDropObsoleteQuests && IsGreyFor(bot, quest))", SOURCE)
        self.assertNotIn("if (IsGreyFor(bot, quest))", SOURCE)
        self.assertIn("Playerbots.DropObsoleteQuests", SOURCE.split("bool IsGreyFor(", 1)[0][-300:])

    def test_docs_name_the_current_playerbots_prefix(self):
        self.assertIn("Playerbots.SyncQuestWithPlayer = 0", README)
        self.assertNotIn("AiPlayerbot.SyncQuestWithPlayer = 0", README)
        self.assertIn("Playerbots.DropObsoleteQuests", README)
        self.assertIn("Playerbots.AutoPickReward", README)
        self.assertIn("Playerbots.SyncQuestWithPlayer", CONF)
        self.assertIn("Playerbots.DropObsoleteQuests", CONF)
        self.assertIn("Playerbots.AutoPickReward", CONF)

    def test_loot_reserve_vetoes_anything_only_vendor_or_auction_would_take(self):
        reserve = SOURCE.split("bool ReserveCompanionLootSlot(", 1)[1].split("\n#endif", 1)[0]
        self.assertIn("usage != ITEM_USAGE_VENDOR && usage != ITEM_USAGE_AH", reserve)
        self.assertNotIn("ITEM_SUBCLASS_JUNK", reserve)
        self.assertNotIn("ITEM_CLASS_MISC", reserve)


if __name__ == "__main__":
    unittest.main()
