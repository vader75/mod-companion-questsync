import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")
BANTER = (ROOT / "src" / "CompanionBanter.inc").read_text(encoding="utf-8")
VOICE = (ROOT / "src" / "CompanionVoice.inc").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")
DOCS = (ROOT / "docs" / "companion-banter.md").read_text(encoding="utf-8")
README = (ROOT / "README.md").read_text(encoding="utf-8")


class CompanionBanterContract(unittest.TestCase):
    """Source-contract tests for the ambient adventure banter lane (CompanionBanter.inc)."""

    def test_conf_defaults_and_reads_exist(self):
        for key, value in (
            ("CompanionQuestSync.Banter.Enable", "1"),
            ("CompanionQuestSync.Banter.MinGapSeconds", "240"),
            ("CompanionQuestSync.Banter.MaxGapSeconds", "540"),
            ("CompanionQuestSync.Banter.ChancePercent", "70"),
            ("CompanionQuestSync.Banter.MaxPer15Min", "2"),
        ):
            self.assertIn(f"{key} = {value}", CONF)
            self.assertIn(f'GetOption<', SRC)
            self.assertIn(key, SRC)
            self.assertIn(key, DOCS)
        self.assertIn("Banter.Enable", README)
        self.assertIn("CompanionBanter.inc", SRC)
        self.assertIn('#include "CompanionBanter.inc"', SRC)

    def test_banter_rides_the_normal_tick_and_whisper_lane(self):
        onupdate = SRC.split("void OnUpdate(uint32 diff) override", 1)[1].split("_tacticsAccumulator += diff;", 1)[0]
        self.assertIn("UpdateCompanionBanter(diff)", onupdate)
        self.assertIn("banter: {} quips: {}", BANTER)
        self.assertIn("SayToOwner(speaker, owner, line, Timing::WhisperGap, 0, false, 0, ObjectGuid::Empty, false, true)",
                      BANTER)
        # Quest counts come from the sync pass, not from a second quest scan.
        self.assertIn("BanterOnQuestsCompleted(player->GetGUID().GetCounter(), report.completed)", SRC)
        # Session state is forgotten with the owner's logout.
        self.assertIn("ForgetBanterForOwner(ownerGuid)", SRC)

    def test_banter_never_steps_on_real_news_or_combat(self):
        for guard in (
            "g_passNotes.count(ownerGuid)",
            "g_whisperQueue[ownerGuid].empty()",
            "pending.second.ownerGuid == ownerGuid",
            "now - lastWhisper < 90",
            "L.quipTimes.size() >= g_cfg.banterMaxPerQuarter",
            "owner->IsAlive() && !owner->IsInCombat() && !owner->GetTradeData()",
            "!bot->IsAlive() || bot->IsInCombat()",
            "bot->GetMapId() != owner->GetMapId() || owner->GetDistance(bot) > 80.0f",
            "BanterRoll(1, 100) > g_cfg.banterChance",
            "while (L.recentTemplates.size() > 6)",
            "while (L.recentCats.size() > 3)",
        ):
            self.assertIn(guard, BANTER)

    def test_templates_cite_only_ledger_facts(self):
        block = BANTER.split("BanterTemplate const kBanterTemplates[] = {", 1)[1].split("};", 1)[0]
        allowed = {"owner", "zone", "prev", "quests", "since", "zones", "deaths", "lost",
                   "mins", "idle", "yards", "hour", "level", "start"}
        tokens = set(re.findall(r"\{(\w+)\}", block))
        self.assertTrue(tokens)
        self.assertTrue(tokens <= allowed, f"unknown tokens: {tokens - allowed}")
        # No single-quoted proper names in templates: nothing to invent or lose validation on.
        self.assertIsNone(re.search(r"'[A-Z]", block))
        cats = re.findall(r"\{\s*(BK_\w+)\s*,", block)
        self.assertGreaterEqual(len(cats), 30)
        for cat in ("BK_Milestone", "BK_Geography", "BK_Habits", "BK_Self", "BK_Time", "BK_Callback"):
            self.assertIn(cat, cats)

    def test_ledger_facts_are_sampled_not_invented(self):
        for source in ("report.completed", "owner->GetZoneId()", "owner->IsAlive()",
                       "owner->GetLevel()", "owner->GetPosition(x, y, z)",
                       "std::sqrt(dx * dx + dy * dy + dz * dz)"):
            self.assertIn(source, BANTER if source != "report.completed" else SRC)
        # Teleports are not walked: only plausible per-tick movement counts.
        self.assertIn("moved > 0.5f && moved < 60.0f", BANTER)
        self.assertIn("local.tm_hour", BANTER)

    def test_voice_rewords_banter_without_a_tail(self):
        prompt = VOICE.split("std::string VoiceBuildPrompt(", 1)[1].split("// ----------------------------------------------------------- delivery", 1)[0]
        self.assertIn("if (banter)", prompt)
        banter_prompt = prompt.split("if (banter)", 1)[1].split('if (g_cfg.voiceStyle == "loyal")', 1)[0]
        self.assertIn("ONE short, in-character whisper about adventuring together", banter_prompt)
        self.assertIn("do not add", banter_prompt)
        self.assertIn("Never insult or demean your partner", banter_prompt)
        self.assertIn("VoiceMustKeepLine(text)", banter_prompt)
        self.assertNotIn("playful tail", banter_prompt)
        self.assertIn("pending.banter", VOICE)
        self.assertIn("job.prompt = VoiceBuildPrompt(bot, owner, text, banter);", VOICE)


if __name__ == "__main__":
    unittest.main()
