-- Quest hunt: may a companion start a fight its own quest ledger still needs?
--
-- Run once against the characters database, with worldserver stopped. The module probes for
-- both columns and falls back to the realm default (CompanionQuestSync.QuestHunt) without them,
-- so an un-migrated realm keeps working - it just cannot store a per-companion answer.
--
-- quest_hunt          0 inherits the realm setting, 1 off, 2 on
-- quest_hunt_radius   the reach in yards (10-60); 0 inherits CompanionQuestSync.QuestHuntRadius

ALTER TABLE cq_companion_custody
    ADD COLUMN quest_hunt TINYINT UNSIGNED NOT NULL DEFAULT 0;

ALTER TABLE cq_companion_custody
    ADD COLUMN quest_hunt_radius SMALLINT UNSIGNED NOT NULL DEFAULT 0;
