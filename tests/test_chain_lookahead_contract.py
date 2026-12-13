"""Chain lookahead: after a hand-in, name the next step in the chain.

The module already walks prerequisite chains backwards (it credits the ancestors a companion
never walked). This is the same chain read forwards, and it is a whisper only: nothing is
accepted, completed or rewarded on the player's behalf.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")


def lookahead():
    return SOURCE.split("void NoteNextInChain", 1)[1].split("/// \"map 52, 34\"", 1)[0]


class ChainLookahead(unittest.TestCase):
    def test_realm_default(self):
        self.assertIn('GetOption<bool>("CompanionQuestSync.ChainLookahead", true)', SOURCE)
        conf = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")
        self.assertIn("CompanionQuestSync.ChainLookahead = 1", conf)

    def test_reads_the_chain_forwards(self):
        body = lookahead()
        self.assertIn("GetNextQuestInChain()", body)
        self.assertIn("GetNextQuestId()", body)
        self.assertIn("IsRepeatable()", body)

    def test_names_a_place_the_player_can_walk_to(self):
        # the starter spawns come from the world database, both kinds of giver, read once
        self.assertIn("creature_queststarter", SOURCE)
        self.assertIn("gameobject_queststarter", SOURCE)
        self.assertIn("std::vector<EnderSpot> const& StarterSpawns(uint32 questId)", SOURCE)
        self.assertIn("FindQuestStarter(bot, nextId)", lookahead())

    def test_direction_is_ahead_or_behind_only(self):
        helper = SOURCE.split("std::string WhereFromOwner", 1)[1].split("void NoteNextInChain", 1)[0]
        self.assertIn("ahead of us", helper)
        self.assertIn("behind us", helper)
        # no left or right: one axis reads backwards, and a wrong direction is worse than none
        self.assertNotIn('+= " to your left"', helper)
        self.assertNotIn('+= " to your right"', helper)

    def test_it_is_a_note_and_never_an_acceptance(self):
        body = lookahead()
        self.assertIn("Note(owner, 1,", body)          # chatter priority: a hand-in invite outranks it
        self.assertNotIn("AddQuest", body)
        self.assertNotIn("CompleteQuest", body)
        self.assertNotIn("SetRewardedQuest", body)

    def test_fires_after_a_server_side_hand_in(self):
        handin = SOURCE.split("HandleQuestgiverChooseRewardOpcode", 1)[1]
        self.assertIn("NoteNextInChain(owner, bot, quest);", handin.split("for (Invite const& invite", 1)[0])
        self.assertIn("g_cfg.chainLookahead", lookahead())


if __name__ == "__main__":
    unittest.main()
