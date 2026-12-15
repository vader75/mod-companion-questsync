"""Setting a formation must not be a conversation.

`formation <name>` is a playerbots chat command, and SetFormationAction answers every one
of them with "Formation set to: X" to the master. The module re-asserts spacing as the
owner moves and fights - `near` when standing still, the role's shape in combat - so the
command form whispered at every transition, which players read as spam.

The value itself is the same store the command writes, so the module writes it directly.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")


class SilentFormation(unittest.TestCase):
    def test_the_setter_writes_the_value(self):
        body = SOURCE.split("bool SetCompanionFormation(PlayerbotAI* ai, Player* owner", 1)[1].split("void ApplyFormation", 1)[0]
        self.assertIn('context->GetValue<Formation*>("formation")', body)
        self.assertIn("value->Load(name)", body)

    def test_the_command_is_only_a_fallback_for_a_bad_name(self):
        body = SOURCE.split("bool SetCompanionFormation(PlayerbotAI* ai, Player* owner", 1)[1].split("void ApplyFormation", 1)[0]
        load = body.index("value->Load(name)")
        fallback = body.index('"formation " + name')
        self.assertLess(load, fallback, "the command must not be the main path")
        # HandleCommand is void here, so the fallback reports itself as handled.
        self.assertIn("ai->HandleCommand(CHAT_MSG_WHISPER, \"formation \" + name, owner);", body)

    def test_the_pass_uses_the_silent_setter(self):
        body = SOURCE.split("void ApplyFormation(Player* owner)", 1)[1].split('#include "CombatTactics.inc"', 1)[0]
        self.assertIn("SetCompanionFormation(ai, owner, target)", body)
        self.assertNotIn('"formation " + target', body)

    def test_the_header_that_defines_the_value_is_included(self):
        self.assertIn('#include "Formations.h"', SOURCE)

    def test_the_change_guard_is_still_there(self):
        # Silence must not turn into re-asserting every pass: Load on a bot already in that
        # formation still costs a strategy reconcile.
        body = SOURCE.split("void ApplyFormation(Player* owner)", 1)[1].split('#include "CombatTactics.inc"', 1)[0]
        self.assertIn("g_formationApplied", body)
        self.assertIn("continue;", body)


if __name__ == "__main__":
    unittest.main()
