"""Pool auto-stock: a provisioned realm should not need hand-written custody rows.

The pool only serves bodies an operator has reserved as `free` in
cq_companion_custody, which is the right default for a shared realm and the wrong one
for a realm that was just built - it has 450 level-one AddClass bodies and an empty
pool card. PoolAutoStock reserves the eligible ones itself.

These tests pin the parts that would quietly turn that into a hazard: which bodies are
eligible, that the pass only ever inserts, and that it leaves rows an operator already
wrote alone.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")
STOCK = (ROOT / "src" / "PoolStock.inc").read_text(encoding="utf-8")
README = (ROOT / "README.md").read_text(encoding="utf-8")
CUSTODY = (ROOT / "docs" / "companion-custody.md").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")


class PoolAutoStockSettings(unittest.TestCase):
    def test_off_by_default_and_read_from_config(self):
        self.assertIn('GetOption<bool>("CompanionQuestSync.PoolAutoStock", false)', SOURCE)
        self.assertIn("CompanionQuestSync.PoolAutoStock = 0", CONF)
        self.assertIn("g_cfg.poolAutoStock", SOURCE)

    def test_documented_for_operators(self):
        self.assertIn("PoolAutoStock", README)
        self.assertIn("PoolAutoStock", CUSTODY)
        self.assertIn("reviewed_by", CUSTODY)


class PoolAutoStockEligibility(unittest.TestCase):
    def test_only_fresh_level_one_bodies_on_addclass_accounts(self):
        clause = STOCK
        self.assertIn("c.account IN (", clause)          # the AddClass list, as configured
        self.assertIn("c.level = 1", clause)
        self.assertIn("c.online = 0", clause)
        self.assertIn("c.at_login = 0", clause)

    def test_death_knights_and_the_auction_house_bot_are_never_stock(self):
        self.assertIn("CLASS_DEATH_KNIGHT", STOCK)
        self.assertIn("AuctionHouseBot.GUID", STOCK)
        self.assertIn("AuctionHouseBot.Account", STOCK)

    def test_a_body_with_history_is_never_taken(self):
        # binding, guild, group, legacy tables, and any existing custody row in any state
        for guard in ("FROM cq_bindings b WHERE b.bot_guid = c.guid",
                      "FROM guild_member gm WHERE gm.guid = c.guid",
                      "FROM group_member gr WHERE gr.memberGuid = c.guid",
                      "FROM cq_companion_custody x WHERE x.bot_guid = c.guid"):
            self.assertIn(guard, STOCK)
        self.assertIn('ForeignCustodyClause("c.guid")', STOCK)

    def test_an_existing_row_is_never_rewritten(self):
        # The row is the authority once it exists: no state may be changed by this pass.
        for forbidden in ("UPDATE cq_companion_custody", "DELETE FROM", "REPLACE INTO",
                          "TRUNCATE"):
            self.assertNotIn(forbidden, STOCK)
        self.assertEqual(STOCK.count("INSERT INTO cq_companion_custody"), 1)

    def test_written_rows_are_marked_as_automatic(self):
        self.assertIn("kAutoStockReviewedBy", STOCK)
        self.assertIn("auto-stock", STOCK)
        self.assertIn("'free', 0, '", STOCK)  # state free, owner 0



class EmptyPoolDiagnosis(unittest.TestCase):
    """Off by default means a new realm has to be told what is missing, not just refused."""

    def test_off_by_default_still_explains_itself(self):
        self.assertIn("PoolAdvice", STOCK)
        self.assertIn("PoolAutoStock = 1", STOCK)
        boot = SOURCE.split("StockPool(true);", 1)[1]
        self.assertIn("empty companion pool: {}", boot.split("g_bindingCache.clear();", 1)[0])
        self.assertIn("LOG_WARN", boot.split("g_bindingCache.clear();", 1)[0])

    def test_the_pool_command_names_the_fix_not_just_the_symptom(self):
        command = SOURCE.split("static bool HandlePoolCommand", 1)[1]
        body = command.split("return true;", 1)[0]
        self.assertIn("the pool is empty right now", body)
        self.assertIn("PoolAdvice()", body)

    def test_it_stays_quiet_when_there_is_nothing_to_stock(self):
        advice = STOCK.split("std::string PoolAdvice()", 1)[1].split("uint32 StockPool", 1)[0]
        self.assertIn("!g_custodyReady", advice)
        self.assertIn("g_cfg.poolAutoStock", advice)
        self.assertIn("FreeStockCount()", advice)
        self.assertIn("if (!eligible)", advice)
        self.assertIn("nothing to stock", advice)

    def test_the_default_is_still_off(self):
        self.assertIn("CompanionQuestSync.PoolAutoStock = 0", CONF)

class PoolAutoStockHooks(unittest.TestCase):
    def test_a_new_realm_reserves_stock_at_boot(self):
        boot = SOURCE.split("EnsurePoolLedger();", 1)[1]
        self.assertIn("StockPool(true);", boot.split("g_bindingCache.clear();", 1)[0])

    def test_a_drained_pool_refills_when_the_card_is_built(self):
        send = SOURCE.split("void SendPoolStock(Player* owner, bool force = false)", 1)[1]
        self.assertIn("StockPool(false);", send.split("SendChunkedPayload", 1)[0])

    def test_the_pool_command_answers_after_a_forced_pass(self):
        command = SOURCE.split("static bool HandlePoolCommand", 1)[1]
        body = command.split("return true;", 1)[0]
        self.assertIn("StockPool(true);", body)

    def test_a_refused_claim_gets_one_forced_pass_and_one_retry(self):
        create = SOURCE.split("bool CreateCompanion(", 1)[1].split("PickPoolBody(race, clazz)", 2)
        self.assertEqual(len(create), 3, "the picker should be asked twice at most")
        self.assertIn("StockPool(true)", create[1])

    def test_the_pass_is_declared_before_the_paths_that_call_it(self):
        # PoolStock.inc is included near the end of the helper namespace, after the pool
        # card and the claim path, so those callers need the forward declaration first -
        # without it MSVC reports "'StockPool': identifier not found" and nothing builds.
        decl = SOURCE.index("uint32 StockPool(bool force);")
        self.assertLess(decl, SOURCE.index("void SendPoolStock(Player* owner"))
        self.assertLess(decl, SOURCE.index("bool CreateCompanion("))

    def test_the_pass_is_throttled_but_forceable(self):
        self.assertIn("g_stockNextTry", STOCK)
        self.assertIn("if (!force && now < g_stockNextTry)", STOCK)


if __name__ == "__main__":
    unittest.main()
