"""Regression checks for the ManaRegenPercent quick rest recovery (CompanionRest.inc)."""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SRC = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")
REST = (ROOT / "src" / "CompanionRest.inc").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")
DOCS = (ROOT / "docs" / "companion-mana-recovery.md").read_text(encoding="utf-8")
README = (ROOT / "README.md").read_text(encoding="utf-8")


class ManaRegenContract(unittest.TestCase):
    def test_conf_key_read_clamped_and_documented(self):
        self.assertIn("CompanionQuestSync.ManaRegenPercent = 0", CONF)
        self.assertIn('GetOption<uint32>("CompanionQuestSync.ManaRegenPercent", 0)', SRC)
        self.assertIn("0u, 100u", SRC)
        self.assertIn("ManaRegenPercent", README)
        self.assertIn("CompanionQuestSync.ManaRegenPercent", DOCS)
        self.assertIn('#include "CompanionRest.inc"', SRC)

    def test_tick_runs_on_its_own_clock_before_the_sync_pass(self):
        onupdate = SRC.split("void OnUpdate(uint32 diff) override", 1)[1]
        block = onupdate.split("_restAccumulator += diff;", 1)[0]
        self.assertIn("SweepIntegrity();", block)
        self.assertLess(onupdate.index("UpdateRestRecovery()"), onupdate.index("if (!g_cfg.autoSync)"))
        self.assertIn("kRestTickMs = 1000", SRC)

    def test_recovery_only_touches_resting_bound_mana_companions(self):
        for gate in (
            "!g_cfg.enable || !g_tableReady || g_cfg.manaRegenPercent == 0",
            "IsBotSession(session)",
            "!owner || !owner->IsInWorld() || !owner->IsAlive() || owner->IsInCombat() || owner->InBattleground()",
            "FindCompanions(owner->GetGUID().GetCounter(), bots)",
            "!IsControlledCompanion(bot, owner)",
            "!bot->IsAlive() || bot->IsInCombat() || bot->getPowerType() != POWER_MANA",
            "bot->InBattleground() || IsOnTaxi(bot) || bot->IsBeingTeleported() || bot->GetVehicle()",
            "bot->IsNonMeleeSpellCast(false)",
            "if (!seated && (bot->isMoving() || !nearOwner))",
            "bot->GetMapId() == owner->GetMapId() && bot->IsWithinDistInMap(owner, 40.0f)",
            "maxMana == 0",
        ):
            self.assertIn(gate, REST)

    def test_gain_is_a_fraction_of_max_mana_and_clamped(self):
        self.assertIn("static_cast<uint64>(maxMana) * g_cfg.manaRegenPercent + 99", REST)
        self.assertIn("std::max<uint64>(1, step)", REST)
        self.assertIn("std::min(maxMana, mana + gain)", REST)
        self.assertIn("bot->SetPower(POWER_MANA, next)", REST)

    def test_full_pools_end_a_real_rest_only(self):
        for check in (
            "SPELL_AURA_OBS_MOD_POWER",
            "SPELL_AURA_MOD_POWER_REGEN",
            "AURA_INTERRUPT_FLAG_NOT_SEATED",
            "bot->IsSitState()",
            "bot->GetHealth() < bot->GetMaxHealth()",
            "bot->SetStandState(UNIT_STAND_STATE_STAND)",
            "ai->ResetActionDuration()",
        ):
            self.assertIn(check, REST)
        # Mirroring the owner's own sit carries no rest aura and must not flicker.
        self.assertIn("if (!HasRestAura(bot))", REST)
        # Nothing here changes Playerbots' own cheats or config.
        self.assertNotIn("SetCheat", REST)
        self.assertNotIn("BotCheatMask", REST)


if __name__ == "__main__":
    unittest.main()
