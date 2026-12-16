# Documentation

Index of the module's documents. The repository [README](../README.md) carries the install
steps, the command reference and the config table; these pages go deeper. Nothing here assumes a
particular realm: `mod-companion-questsync` runs on any AzerothCore 3.3.5a tree with
[mod-playerbots](https://github.com/mod-playerbots/mod-playerbots) checked out beside it.

## Start here

| Document | What it covers |
| --- | --- |
| [README](../README.md) | Prerequisites, build and core patches, SQL and config steps, config table, commands, troubleshooting |
| [companion-audit-acceptance.md](companion-audit-acceptance.md) | Acceptance checklist for a staging realm, negative cases included |
| [companion-custody.md](companion-custody.md) | Reviewed companion custody: reservations, migration, retirement, isolated local verification |

## Behaviour

| Document | What it covers |
| --- | --- |
| [companion-roles.md](companion-roles.md) | Roles as loadouts: hands, talents and strategies move together |
| [companion-formation.md](companion-formation.md) | Distance: presets, the interaction and idle clamps, the leash |
| [companion-strategy-map.md](companion-strategy-map.md) | Every Playerbots strategy the module may touch, and what it must not |
| [companion-distance-review.md](companion-distance-review.md) | Why the module stopped moving companions itself |
| [companion-bags.md](companion-bags.md) | The companion bag policy: what is kept, sold and reserved |
| [companion-behaviour-review.md](companion-behaviour-review.md) | Where the module relies on Playerbots rather than re-implementing it |
| [companion-quest-hunt.md](companion-quest-hunt.md) | Quest hunt: the one fight a companion may start on its own, its gates and its reach |
| [companion-mana-recovery.md](companion-mana-recovery.md) | Why a mana companion sits so long, and the `ManaRegenPercent` rest recovery option |
| [companion-options-review.md](companion-options-review.md) | Which realm settings belong on a companion's card, and which stay in the conf |
| [companion-audit-review.md](companion-audit-review.md) | 16 Dec 2026 audit: verified bugs, robustness and ease-of-play findings, proposed build order |

## Operations and history

| Document | What it covers |
| --- | --- |
| [state-of-play.md](state-of-play.md) | Where the code lives, the build and deploy ladder, checking a live realm |
| [companion-test-plan.md](companion-test-plan.md) | A dated walk-through test schedule (T1 to T10) |
| [companion-lifecycle-report.md](companion-lifecycle-report.md) | Dated snapshot of lifecycle work on one realm - history, not design |
| [verification-open.md](verification-open.md) | Behaviour implemented and reviewed but not yet observed in a live session |

## Addons

| Document | What it covers |
| --- | --- |
| [CompanionSync](../addon/CompanionSync/README.md) | The in-game panel: roster, supplies, role staging, payload grammar |
| [CompanionPins](../addon/CompanionPins/README.md) | Map markers for each companion's quest state |

## Server-side patches and SQL

- `patches/` holds the AzerothCore and Playerbots patches named in the README install steps.
- `sql/` holds the characters-database migrations, in the order the README lists them.
