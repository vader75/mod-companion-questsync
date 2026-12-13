"""The player's own starter bags: a once-ever grant, never a top-up.

The rule that matters here is that "has no bags" is not the trigger. A character's
grant is recorded in `cq_owner_starter_bags` and spent by a token read-back, exactly
like the companion award, so a player who empties their bags on purpose is not
refilled on every login and a relog cannot double up.
"""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")
SQL = (ROOT / "sql" / "companion-owner-starter-bags.sql").read_text(encoding="utf-8")
README = (ROOT / "README.md").read_text(encoding="utf-8")


class Configuration(unittest.TestCase):
    def test_the_key_is_parsed_and_off_by_default(self):
        self.assertIn('sConfigMgr->GetOption<bool>("CompanionQuestSync.OwnerStarterBags", false)', SOURCE)
        self.assertIn("bool   ownerBags       = false;", SOURCE)

    def test_the_dist_ships_the_key_documented(self):
        self.assertIn("CompanionQuestSync.OwnerStarterBags = 0", CONF)
        self.assertIn("once, ever", CONF.split("CompanionQuestSync.OwnerStarterBags")[0][-700:])


class TheGrant(unittest.TestCase):
    def test_it_runs_on_login_and_skips_pool_bodies(self):
        hook = SOURCE.split("void OnPlayerLogin(Player* player) override", 1)[1]
        self.assertIn("HandleOwnerStarterBags(player);", hook[:800])

        body = SOURCE.split("void HandleOwnerStarterBags(Player* player)", 1)[1].split("/// Give the companion somewhere", 1)[0]
        self.assertIn("IsBotSession(player->GetSession())", body)

    def test_a_pool_body_is_not_a_person(self):
        # Regression: a bot's PlayerbotAI is attached after LoginPlayer, so IsBotSession is
        # still false inside OnPlayerLogin and 139 RNDBOT characters got the grant.
        body = SOURCE.split("void HandleOwnerStarterBags(Player* player)", 1)[1].split("/// Give the companion somewhere", 1)[0]
        self.assertIn("IsPoolAccount(player->GetSession()->GetAccountId())", body)
        helper = SOURCE.split("bool IsPoolAccount(uint32 accountId)", 1)[1].split("/// Give the player's own character", 1)[0]
        self.assertIn("FROM playerbots_account_type WHERE account_id = {}", helper)
        self.assertIn("PlayerbotsDatabase.Query", helper)

    def test_it_only_fills_empty_slots(self):
        body = SOURCE.split("void HandleOwnerStarterBags(Player* player)", 1)[1].split("/// Give the companion somewhere", 1)[0]
        self.assertIn("if (player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))", body)
        self.assertIn("if (player->GetItemByPos(INVENTORY_SLOT_BAG_0, slot))", body)
        self.assertIn("player->CanEquipNewItem(slot, dest, kStarterBagItem, false) == EQUIP_ERR_OK", body)
        self.assertIn("dest == expected", body)
        self.assertIn("player->EquipNewItem(dest, kStarterBagItem, true)", body)

    def test_the_item_must_be_a_plain_twenty_four_slot_bag(self):
        body = SOURCE.split("void HandleOwnerStarterBags(Player* player)", 1)[1].split("/// Give the companion somewhere", 1)[0]
        self.assertIn("proto->ContainerSlots != 24", body)
        self.assertIn("proto->BagFamily != 0", body)

    def test_the_award_is_claimed_not_inferred(self):
        claim = SOURCE.split("bool ClaimOwnerStarterBags(uint32 guid)", 1)[1].split("// True means do not run", 1)[0]
        self.assertIn("SELECT UUID()", claim)
        self.assertIn("ON DUPLICATE KEY UPDATE token = token", claim)
        self.assertIn("AND token = '{}'", claim)
        # The read-back must be scoped to this attempt's token, never bare existence.
        select = [ln for ln in claim.splitlines() if "SELECT 1 FROM cq_owner_starter_bags" in ln]
        self.assertEqual(len(select), 1)
        self.assertIn("AND token = '{}'", select[0])

    def test_the_inventory_is_saved_before_the_grant_is_reported(self):
        body = SOURCE.split("void HandleOwnerStarterBags(Player* player)", 1)[1].split("/// Give the companion somewhere", 1)[0]
        save = body.index("SaveInventoryAndGoldToDB")
        log = body.index("starter bag(s)")
        self.assertLess(save, log)


class Storage(unittest.TestCase):
    def test_the_table_is_ones_row_per_character(self):
        self.assertIn("cq_owner_starter_bags", SQL)
        self.assertIn("PRIMARY KEY (`owner_guid`)", SQL)
        self.assertIn("awarded_at", SQL)

    def test_boot_says_what_is_missing_instead_of_failing_later(self):
        self.assertIn("AND table_name = 'cq_owner_starter_bags'", SOURCE)
        self.assertIn("owner starter bags off: apply sql/companion-owner-starter-bags.sql", SOURCE)

    def test_the_readiness_flag_is_reset_on_reload(self):
        refresh = SOURCE.split("void Refresh(bool reload)", 1)[1].split("g_custodyReady = g_tableReady", 1)[0]
        self.assertIn("g_ownerBagTable = false;", refresh)


class Documentation(unittest.TestCase):
    def test_readme_names_the_feature(self):
        self.assertIn("OwnerStarterBags", README)


if __name__ == "__main__":
    unittest.main()
