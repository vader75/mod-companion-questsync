# Which realm settings belong on a companion's card

The module ships **61** `CompanionQuestSync.*` keys. Most are realm policy and should stay
there. This page asks one question: which of them should a player be able to change **per
companion, in game**, without editing the conf or restarting the world?

A conf change is not live until the world restarts. A per-companion setting is live the moment
the command lands, because the module reads it on the next pass.

## What the card controls today

Five controls already prove the pattern end to end: the value sits in a column on
`cq_companion_custody`, a command writes it, the module reads it per pass, and one protocol
line tells the addon what it is.

| Control | Stored as | Migration |
| --- | --- | --- |
| Role + **Apply** | `role VARCHAR(16)` | `companion-roles.sql` |
| Engage | `engage VARCHAR(8)` | `companion-engage.sql` |
| Quiet | `quiet TINYINT` | `companion-quiet.sql` |
| Tank First / Gap Closers / Guard Flanks | `combat_tactics TINYINT`, one digit each | `companion-combat-tactics.sql` |
| Hunt + Reach | `quest_hunt TINYINT`, `quest_hunt_radius SMALLINT` | `companion-quest-hunt.sql` |

Every one of them answers **Default** when unset, and Default means "do what the conf says".
That is what lets an existing realm adopt a control without changing behaviour.

## The rule

An option may leave the conf only when all four hold:

1. **It is read at point of use**, not baked into behaviour at boot. Every behaviour flag in
   this module already qualifies - `notifySkipped` at `:3156`, `handInMode` at `:6688`,
   `requireGrouped` at `:8548`, `levelMode` at `:13294`, `autoProduce` at `:8592`.
2. **It genuinely varies per companion**, not per realm.
3. **Default can inherit the realm value**, so nothing changes for a realm that ignores it.
4. **One click cannot destroy or strand anything.**

## What can move

| Option | Card control | Why it is per companion |
| --- | --- | --- |
| `Formation` | Auto / Close / Tight / Loose / Spread / Lead / Off | Today one spacing per **owner**, held in RAM (`g_formation`, `:681`) and reset to the conf at login (`:5053`). A tank that leads and a healer that holds range cannot both be right. |
| `HandInMode` | Hand in: Auto / Lead me / Off | "Turn in for yourself" for the companion you fight beside, "wait for me" for the one you are levelling. |
| `NotifySkippedQuests` + `ChainLookahead` | Whispers: All / Refusals / Quiet | Pure noise preference, and noise tolerance is per companion. Also the most requested kind of switch. |
| `AutoProduce` / `AutoTrade` / `MailHome` | Upkeep: Full / No mail / Manual | Three booleans that read as one idea: how much does this one do by itself. |
| `RequireGrouped` | Sync while grouped: on/off | The honest shape is "sync the ones in the party, upkeep the rest". |
| `DropExtraBotQuests` | Keep own quests: on/off | Realm default is `1` (destructive). A per-companion **Off** is only ever the protective direction, so it needs no confirmation. |
| `LevelMode` | Keep at my level: on/off | One companion kept at your level, a lowbie companion left alone. Raise-only, so it cannot demote. |
| `FollowThroughTeleport`, `LevelGear`, `SellJunk` / `TrimSurplus` / `KeepFreeSlots` | second tier | Real, but lower frequency. The bag switches interact with the trim ladder and the mail fallback, so they need their own pass. |

## What stays in the conf

| Group | Keys | Reason |
| --- | --- | --- |
| Lifecycle | `Enable`, `AutoSync`, `IntervalSeconds`, `HeartbeatSeconds`, `AnnounceAtStartup`, `AnnounceOnLogin` | Realm runtime, not a companion's business. |
| Diagnostics | `Debug`, `PinSync`, `PinSyncSeconds`, `MapPins` | Operator and transport. |
| Policy that grants | `ForceAccept`, `CatchUpGroundItems`, `CatchUpIdleSeconds`, `DropFailedBotQuests`, `SyncCompletion`, `SkipInCombat`, `SkipTimedQuests`, `DropExtraGraceSeconds` | These hand a companion something it did not earn, or loosen eligibility. Operator decision. |
| Custody and schema | `AllowCreate`, `PoolAccountType`, `PoolAutoStock`, `PoolTable`, `BindingTable`, `ExtraBagItem`, `ExtraBags`, `OwnerStarterBags` | Accounts, tables, grants. |
| Anti-abuse | `RoleChangeCooldown` | Per companion it would just be a way around the window. |
| Loadout policy | `SpecFollowRole`, `SpecMinLevel`, `ProfessionNoGather`, `GatherCatchUp`, `ExtraArmourSlots` | A structural flip - skills, strategies, tools and reagents at once. |
| Defaults for controls that already exist | `TankFirst`, `TankFirstDistance`, `GuardFlankAggro`, `QuestHunt`, `QuestHuntRadius`, `SuppressGapClosers` | These are the realm row of a per-companion control. That is the pattern; keep them. |

## Client-only work

Three things need no server change at all:

- **Pin filtering by kind and distance** in CompanionPins: hand-ins only, or hide anything past
  N yards. The addon already owns `show`/`hide` for its legend, so this is the same class of
  preference.
- **Card view state** in `CompanionSyncDB`: pinned favourite, collapsed cards, order. The
  database currently holds only position and launcher.
- **A staged choice that survives a silent server**: keep the press in `SavedVariables` and
  re-send on next login. The role button already models staging, so this is a small extension
  of it, not a new idea.

## The one thing that cannot be per companion

Per-companion **pin** filtering. The wire is `43,65,h=Kobold Candles|64,59,g=Gold Dust
Exchange` - a zone position and a pin kind, with no companion name. Filtering by owner needs
one new field on that line, so it is a protocol change, not a Lua preference.

## How to build it

Two column shapes already exist here, and the seven candidates do not all fit the same one:

| Column | Shape | Holds |
| --- | --- | --- |
| `formation VARCHAR(8) NOT NULL DEFAULT ''` | mirrors `role` / `engage` | `''` inherits, otherwise one of the seven presets |
| `handin_mode TINYINT UNSIGNED NOT NULL DEFAULT 0` | mirrors `quiet` / `quest_hunt` | `0` inherit, `1` off, `2` native, `3` reminder |
| `options TINYINT UNSIGNED NOT NULL DEFAULT 0` | mirrors `combat_tactics` | base-3 digits at 1, 3, 9, 27, 81 - five tri-states (3^5 = 243) |

Why not one packed number for all seven: hand-in needs **four** states and formation is a
string. Forcing either into a base-3 pack makes the control worse for no saving.

Then, per the existing precedents:

1. **Migration** `sql/companion-options.sql`, additive, plus a `ColumnPresent` probe per column
   (`g_tacticsColumn` at `src/CombatTactics.inc:16`). Without the migration the control shows
   **Unavailable** rather than pretending - that is what the hunt buttons do today.
2. **Writer** `SetCompanionOption(owner, bot, place, choice)`, with the same digit arithmetic
   `SetCombatTactic` uses (`src/CombatTactics.inc:47`) so concurrent edits to other digits
   survive, and the same read-back verification.
3. **Commands**: `options <name> <key> default|off|on`, beside `quiet` and `hunt` in the table
   at `:11937`.
4. **One protocol line** beside `Tactics`: `Options Healy=10120|Soak=00000`. Defaults travel as
   `0`, so the addon never has to know the realm's values.
5. **One `Options ▾` flyout per card**, reusing the supply-picker popup. The card is 680 x 310
   and already carries Role/Apply, Engage, Quiet, three tactics, Hunt, Reach, the three supply
   controls, Train and Teach skills - a fourth button row would overflow it.
6. **Name the chat control Whispers, not Quiet.** `Quiet` on this card already means the threat
   strategy, and a second Quiet would read as the same switch.
7. **Tests** in the files that already cover these areas: `tests/test_companion_cards.py`,
   `tests/test_combat_tactics_contract.py`, the payload cases in
   `addon/CompanionSync/test_parse.py`, and `tests/lua_sandbox.py`.

## Cost

The first control pays for the migration, the probe, the payload line and the flyout. After
that each control is a digit, a command branch, a button and two tests. Roughly 250 lines of
server, 120 of Lua, one SQL file and the doc rows - about a day for four controls, and the
marginal cost of the next one is small.

## Recommendation

Land the four highest-value controls in one pass, because they share the migration and the
payload:

1. **Formation** - the only one that changes behaviour you can see, and it fixes a value that
   currently resets at login.
2. **Hand-in** - the clearest split between two companions.
3. **Whispers** - the cheapest good control, and the one that removes the most chat.
4. **Upkeep** - one switch over three booleans that already belong together.

Everything else on the candidate list can wait for its own migration; nothing here requires a
conf key to be removed, and every control defaults to the realm's value.

## What was built

The review proposed three columns; two were enough, because a base-4 pack holds hand-in's four
states as well as the tri-states, and formation stayed a string:

| Column | Holds |
| --- | --- |
| `formation VARCHAR(8) NOT NULL DEFAULT ''` | `''` follows the party preset, otherwise one of the seven |
| `options SMALLINT UNSIGNED NOT NULL DEFAULT 0` | five base-4 digits at 1, 4, 16, 64 and 256 |

Digit `0` is "inherit the realm", otherwise the conf's own value + 1 - so a companion can always
reproduce exactly what the realm says. That is what lets the card name a Default rather than
assume one: the line carries the realm's row beside the digits,
`Options realm=2,1,1,1,0|Vorrin=0,0,3,0,1,loose`.

Shipped: [sql/companion-options.sql](../sql/companion-options.sql), `src/CompanionOptions.inc`
(store, effective getters, payload, inspect summary), the call sites that used to read `g_cfg`
directly - the distance preset, hand-in's two gates, the three whisper gates, quiet craft, both
auto-trade gates and mail home - plus `.companionsync options`, the **Options** flyout on the card
with a hover explanation per row, and the payload case in `tests/lua_sandbox.py`.

Two things the review got wrong, settled by the code:

- **One pack, not three columns.** Base 3 could not hold hand-in's `0-2` *and* inherit; base 4
  holds both ranges, so the second migration was never needed.
- **The getters need a memo.** They sit inside the quest loop, so the custody row is read once
  per 30 seconds per companion, and every write through this module clears the entry. A row
  edited by hand in the database waits out that window; nothing the addon does can.

