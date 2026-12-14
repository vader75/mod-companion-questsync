-- Per-companion options: the switches CompanionSync's Options panel writes.
--
-- Run once against the characters database, with worldserver stopped. The module probes for
-- both columns and falls back to the realm default without them, so an un-migrated realm keeps
-- working - the card then shows "Options unavailable" instead of inventing a state.
--
-- formation  a preset name (auto, close, tight, loose, spread, lead, off), or '' to follow the
--            party preset the header buttons set, which in turn follows
--            CompanionQuestSync.Formation
--
-- options    five base-4 digits, each 0 = inherit the realm setting, otherwise the config value
--            + 1, so a per-companion answer can always reproduce exactly what the realm says:
--
--              place 1    Whispers    CompanionQuestSync.NotifySkippedQuests   1 quiet, 2 structural, 3 every
--              place 4    Hand-in     CompanionQuestSync.HandInMode            1 off, 2 native, 3 reminder
--              place 16   Quiet craft CompanionQuestSync.AutoProduce           1 off, 2 on
--              place 64   Town trades CompanionQuestSync.AutoTrade             1 off, 2 on
--              place 256  Mail home   CompanionQuestSync.MailHome              1 off, 2 on
--
-- The digit is read back after every write and the card is re-sent from the database, so what a
-- player sees is what the module will actually do on its next pass.

ALTER TABLE cq_companion_custody
    ADD COLUMN formation VARCHAR(8) NOT NULL DEFAULT '';

ALTER TABLE cq_companion_custody
    ADD COLUMN options SMALLINT UNSIGNED NOT NULL DEFAULT 0;
