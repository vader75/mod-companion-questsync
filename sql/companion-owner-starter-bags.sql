-- Owner starter bags, characters DB. Apply once with companion-custody.sql.
-- One row per character means "this character has had its one-off bag grant",
-- whether or not the bags survived. No backfill: existing characters get theirs
-- on their next login, which is the point of the feature.
CREATE TABLE IF NOT EXISTS `cq_owner_starter_bags` (
    `owner_guid`  INT UNSIGNED                  NOT NULL,
    `token`       CHAR(36) CHARACTER SET ascii  NOT NULL DEFAULT '' COLLATE ascii_bin,
    `awarded_at`  TIMESTAMP                     NOT NULL DEFAULT CURRENT_TIMESTAMP,
    PRIMARY KEY (`owner_guid`)
) ENGINE = InnoDB DEFAULT CHARSET = utf8mb4 COLLATE = utf8mb4_unicode_ci
  COMMENT = 'CompanionQuestSync: characters that already received their own starter bags';
