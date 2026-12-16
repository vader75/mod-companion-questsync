# Module audit — logic, ease of play, handling (16 Dec 2026)

A full read of `src/` (main `.cpp` + all `.inc`) and both Lua addons, checked against the
tests and the shipped README/conf. Findings are ranked by player impact; each was verified
in source before it was written down.

## P0 — verified bugs

| # | Where | Today | Fix | Effort |
|---|---|---|---|---|
| 1 | `src/mod_companion_questsync.cpp:11867-11876` | `.companionsync inspect` dereferences `bot` (`bot->getClass()`) in the "gap closers missing" branch, but `bot` is null for a bound companion that is not summoned (`name = bot ? … : "(not summoned)"` at 11803). Inspect with any offline companion crashes the worldserver. | Guard the spellbook check with `if (bot)`; report the line as unavailable when offline. | S |
| 2 | `src/mod_companion_questsync.cpp:14043-14101` | `OnPlayerQuestAccept` calls `SyncQuestToBot` for every controlled companion without the `RequireGrouped` test the sweep uses (`8716`), so a quest accepted while the companion is out of the party is copied at once — contradicting the setting and the inspect line "skipped until it is [in your group]". | Apply the same group test (and the same report wording) in the hook; keep `PullPartyClose` as is. | S |
| 3 | `README.md:88-102`, `tests/test_inventory_audit.py:65,81`, `tests/test_trade_safety_contract.py:51` | README and two contract tests name `patches/azerothcore-trade-offer-guard.patch` and `patches/azerothcore-trade-offer-commit.patch`, but the repo ships a single combined `patches/azerothcore-trade-offer.patch` (defines both `AC_TRADE_OFFER_GUARD` and `AC_TRADE_OFFER_COMMIT`). A fresh installer following the README hits "No such file"; the two tests error on master. | Either split the patch into the two documented files or point README + tests at the single file and rewrite the Guard-only / Guard+receipt table to match what one patch gives. | S/M |
| 4 | `tests/test_strategy_contract.py:128,136`, `tests/test_worldport_probe.py:30`, `tests/test_specific_delivery.py` | Suite is red on master (4 fail, 2 error independent of `lupa`): GapClosers assertions still expect `AddSpellCooldown` / `RemoveSpellCooldown(entity)` while the code now uses `GetSpellHistory()->AddCooldown/ResetCooldown`; worldport probe and specific-delivery tests still expect `GetSession()->IsBot()` where the code uses `IsBotSession(...)`. | Update the assertions to the current implementation (both changes were deliberate: cooldown muting, `IsBotSession`). | S |
| 5 | `src/SupplyPicker.inc:171-187, 196-202` | A named **Craft** order calls `GrantCraftReagents` *before* `SupplyCraftReady`, cast/movement and `PreflightSupplyCraft` checks. Any failure after the grant leaves the granted reagents in the companion's bags (no craft, no delivery), so repeated failed orders accumulate free stock. | Preflight readiness, station, movement, bag room and authority first; grant only when all pass — or track what was granted and return exactly that on abort. | M |

## P1 — robustness and docs that mislead

| # | Where | Today | Fix | Effort |
|---|---|---|---|---|
| 6 | `src/mod_companion_questsync.cpp:3761-3780` | `LoadWorldMapAreas` checks `rowSize >= fieldCount * 4` but then reads `rowSize` bytes into `char row[512]` and never checks `in.read` succeeded. A malformed or truncated `WorldMapArea.dbc` overflows the stack buffer or parses garbage. | Reject `rowSize > sizeof(row)` (and absurd `rows`), check `in.read(...).gcount() == rowSize` per row. | S |
| 7 | `conf/mod_companion_questsync.conf.dist:469-476` | A second duplicate Formation comment block says `Default: off`, while the active value at :317 and the code default are `auto`. | Delete the duplicate block or correct the default line. | S |
| 8 | `src/CompanionVoice.inc:308-313` | HTTP timeout is set on the Beast stream, but `resolver.resolve(url.host, url.port)` is synchronous with no deadline. A stalled DNS lookup parks the single voice worker indefinitely (later jobs queue until dropped). | Bound resolution (async resolve with the same timeout, or resolve once with a deadline); localhost/127.0.0.1 is instant, so impact is low. | M |
| 9 | `src/CompanionRest.inc:98-101` | Standing rest recovery triggers for any stationary companion regardless of distance to the owner; the comment and docs say "standing still beside the owner". A companion left behind regenerates at range. | Require same map and a sensible owner distance for the standing path (keep the seated drink path as is). | S |
| 10 | `src/QuestHunt.inc:210-268`, `README.md:28` | `CollectHuntNeed` deliberately unions the owner's log ("Both logs count… a body whose own copy is complete still fights for the player"), but the README says a companion only takes a creature owed "for one of its unfinished quests". Read literally, players expect own-quest-only. | Keep the behaviour (it is the useful one) and say "or one your own log still owes" in the README; or gate the owner's log behind its own switch if strict own-quest hunting is wanted. | S |

## P2 — ease of play / client authority

| # | Where | Today | Fix | Effort |
|---|---|---|---|---|
| 11 | `addon/CompanionSync/UI.lua:1813-1816` | Clicking a Formation preset sets `G.Formation` locally before the server answers and refreshes the highlight immediately; a refused or late command shows the unconfirmed value. | Only send the command; let the server's `Formation` line drive the highlight (optionally show "asking…" until it arrives). | S |
| 12 | `addon/CompanionSync/Core.lua:943-945`, `UI.lua:1688` | Release is blocked client-side unless the roster snapshot is `ready` and the name is in it, and the button is disabled whenever the roster is stale — the one action that tells the player why is the server's own refusal. | Let the confirmed release reach the server with the selected name and render its refusal. | S |
| 13 | `addon/CompanionSync/Core.lua:929-936` | `G.Run` refuses to send anything while `ServerAlive()` is false. Deliberate (a leaked `/say` would broadcast the dot-command), but a late heartbeat makes buttons look ignored. | Keep the guard, but lengthen the patience window or show a "server has not answered yet — retrying" state so it is not mistaken for a broken button. | S |
| 14 | tooling | `lupa` is not installed for the realm Python, so 7 tests (card/layout/pins/UI sandbox/supply picker/sync transport) and `tests/lua_sandbox.py` error at import on this box. | Document the dev dependency (`pip install lupa`) in AGENTS.md, or skip when missing. | S |

## Verified and not a defect

- `MapCoords` / `PoiCoords` `(map X, Y)` hints in whispers (`3574-3576`, `4424-4427`,
  `6886-6890`) are the one documented exception to "no coordinates in player text": the
  addons never parse whispers (CompanionPins reads `CSYNC|` system lines only), so the hint is
  for a quest not in the player's own log where no pin can draw. Keep.

## Proposed build order

1. **Train A — safety (S).** Items 1, 2, 6, 7: the inspect crash, RequireGrouped in the accept
   hook, DBC bounds, conf comment. One build, one deploy.
2. **Train B — supplies (M).** Item 5: preflight before reagent grant.
3. **Train C — docs and tests (S).** Items 3, 4, 10: reconcile the trade patch files with
   README/tests, refresh the three stale contract tests, fix the Hunt wording.
4. **Train D — polish (S–M).** Items 8, 9, 11, 12, 13, 14.

Deferred on purpose: nothing else from the read; no new feature is proposed until the
above land.

## Resolution — 16 Dec 2026 (all 14 items fixed)

| # | Fixed as | Where |
|---|---|---|
| 1 | `if (bot)` guards the spellbook probe; offline companions print no gap-closer line | `src/mod_companion_questsync.cpp` inspect |
| 2 | Shared `GroupedForQuestSync(owner, bot)` predicate; the sweep and both instant hooks (accept, abandon) use it, so `RequireGrouped` cannot be bypassed by an instant accept | `src/mod_companion_questsync.cpp`, `ResolveCompanion` + hooks |
| 3 | ONE patch documented: `patches/azerothcore-trade-offer.patch` (guard + receipt); Guard-only row dropped; the two tests read that file and the accept assertion matches the armed-token guard | `README.md`, `tests/test_inventory_audit.py`, `tests/test_trade_safety_contract.py` |
| 4 | Contract tests refreshed to current source (`GetSpellHistory()->AddCooldown/ResetCooldown`, `IsBotSession(...)`, new `GrantCraftReagents` signature, `worldport-probe` hooks) | `tests/test_*` |
| 5 | Preflight (readiness on grant-aware reagents, cast/movement, bag room, trade start) runs before `GrantCraftReagents`; `GrantCraftReagents` records what it stored and `RevokeGrantedReagents` removes exactly that on a failed re-check, then the trade is cancelled | `src/mod_companion_questsync.cpp`, `src/SupplyPicker.inc` |
| 6 | `rowSize > 512`, `rows > 10000`, header read state and per-row `gcount()` are checked; truncation logs and stops | `src/mod_companion_questsync.cpp` `LoadWorldMapAreas` |
| 7 | Duplicate comment now says `Default: auto` | `conf/mod_companion_questsync.conf.dist` |
| 8 | Name lookup is async with a `steady_timer` deadline of the same `timeoutMs`; a stalled DNS answer fails the job instead of parking the worker | `src/CompanionVoice.inc` |
| 9 | Standing rest requires same map and `IsWithinDistInMap(owner, 40)`; seated drink/eat path unchanged | `src/CompanionRest.inc` |
| 10 | Behaviour kept; README + `docs/companion-quest-hunt.md` now say the owner's log counts too | `README.md`, `docs/companion-quest-hunt.md` |
| 11 | Formation click only sends; the server's `Formation` line drives the highlight | `addon/CompanionSync/UI.lua` |
| 12 | Release sends with the selected name even when the roster is stale; duplicate-click window kept; release button stays enabled | `Core.lua`, `UI.lua` |
| 13 | `G.CanSendCommand()` / `G.CommandWindow()` (90 s floor) gate outgoing commands; message says "has not answered yet - try again in a moment." | `addon/CompanionSync/Core.lua` |
| 14 | `lupa` documented in AGENTS.md and installed for the test interpreter | `AGENTS.md` |

Verification: `python -B -m unittest discover -s tests` = 493 tests, 13 skipped, OK;
`addon/CompanionSync/test_parse.py` 15/15; `tests/lua_sandbox.py` PASS; contract tests added
for each new rule (inspect null guard, grouped hooks, supply preflight/revoke, formation click,
command window, rest range). Worldserver rebuilt and the new DBC messages found in the exe.
