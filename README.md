# Companion Quest Sync for AzerothCore

A general-purpose companion and quest-sync module for any **AzerothCore 3.3.5a** realm running **[mod-playerbots](https://github.com/mod-playerbots/mod-playerbots)**. It binds up to four persistent Playerbots companions per player and keeps them questing with their owner: eligible quests are picked up, levels keep pace, and each companion turns in its own completed quests. Nothing here is realm-specific - the module, its SQL and its addons drop into any AzerothCore + mod-playerbots tree.

**CompanionSync** is the in-game control panel; **CompanionPins** adds the companions' quest markers to the world map. Both addons are optional.

**Prerequisites:** a buildable AzerothCore 3.3.5a source tree with a compatible mod-playerbots checkout, access to the **characters** database, and a 3.3.5a client. **Install in short:** clone this repository into `modules/`, apply the core and Playerbots patches you need from `patches/`, rebuild worldserver, import the `sql/*.sql` files into the characters database, copy `conf/mod_companion_questsync.conf.dist` to `configs/modules/mod_companion_questsync.conf`, and copy `addon/CompanionSync` and `addon/CompanionPins` into `Interface/AddOns/`. The sections below give each step in order.

[Play with companions](#play-with-companions) · [Install the server module](#install-the-server-module) · [Configure the realm](#configure-the-realm) · [Upgrade or roll back](#upgrade-or-roll-back) · [Troubleshooting](#troubleshooting) · [Command reference](#command-reference) · [Documentation](docs/README.md)

## Play with companions

1. On a realm running this module, download the matching revision (on GitHub, **Code → Download ZIP** downloads the current branch). Copy `addon/CompanionSync` and `addon/CompanionPins` into your WoW **3.3.5a** client's `Interface/AddOns/` folder. Each `.toc` must be directly inside its named addon folder. Enable the addons on the character screen and log in. If you're replacing an already loaded copy, use `/reload`; restart the client if it doesn't list a newly installed addon.
2. Click the CompanionSync minimap button or type `/csync`. Select an existing companion and click **Summon**. To claim one, click **+ Add companion**, choose an available race and class, enter a name, and click **Create**. If no combinations are available, ask your realm operator about reviewed stock. Death Knights aren't available for new claims.
3. Accept a quest and play normally. The selected companion's **Quests** section shows their active quest count. Use **Group quests** for a comparison or **Map** for locations. With CompanionPins enabled, hover a green `!` for objective details or a gold `?` for a ready hand-in. These markers are separate from your own quest markers. Bring the companion within interaction range of the actual NPC or object to turn in; a location hint alone does not mean the giver is usable.
4. Use **Dismiss** to send a companion away without giving it up. **Untrack** pauses tracking but keeps ownership and the occupied roster slot. **Release** requests retirement: it does not wipe the character, free its name, or make it available to other players. An operator must finish retirement offline to free the slot.

Both addons are optional: the module can be used with in-game commands alone. Use the addons from the same checkout as the server module where possible. The checked-in versions are CompanionSync **2.13.0** and CompanionPins **1.2.3**; the [CompanionSync TOC](addon/CompanionSync/CompanionSync.toc) and [CompanionPins TOC](addon/CompanionPins/CompanionPins.toc) are the version sources. DragonUI is optional; see the [CompanionSync guide](addon/CompanionSync/README.md) and [CompanionPins guide](addon/CompanionPins/README.md).

### Set combat tactics

On a companion's card, below **Engage**, use **Tank First** to keep melee DPS from rushing a distant pull, **Gap Closers** to limit warrior Charge and Intercept, and **Guard Flanks** to skip optional rear flanking near idle enemies outdoors. **Default** inherits realm policy. For a DPS warrior that runs ahead of the tank, start with **Tank First: On** and **Gap Closers: When safe**. These are action checks, not pathfinding around idle packs. See the [corner-pull test](docs/companion-test-plan.md#t10--combat-tactics).

### Let a companion hunt its own quest

Below **Engage**, **Hunt** decides whether a companion may start a fight its own quest log still needs, and **Reach** says how far it will look. **Default** inherits the realm's `QuestHunt` setting; **Reach: Realm** inherits `QuestHuntRadius`.

The rule is narrow on purpose. A companion only takes a creature that is still owed kill credit for one of its unfinished quests, or one that drops a quest item it is still short of - and only outdoors, on your map, with both of you alive, grouped and out of combat. Bosses, critters, civilians and quest givers are never hunted, nothing is pulled in an instance, and **Engage: never** overrides the switch entirely. The reach is also a leash: the companion has to stay within it plus ten yards of you, so it cannot wander off alone. When it finds something it says so once per kind of prey and goes, rather than narrating the fight.

This is the one case where a companion chooses a target you did not: it is the answer to "finish your own quests while I stand here", not a broader aggressive stance. `.companionsync hunt <name> on` and `.companionsync hunt reach <name> 25` do the same thing from chat, and `.companionsync inspect <name>` prints which answer a companion is actually governed by.

### Set one companion's own options

Every per-companion setting is a chip on the card. One click advances a value and sends it immediately; the card repaints only from the server response. The role chip has a five-second per-companion click lock. The chips are Role, Hunt, Reach, Hand-in, Mail, Craft, Engage, Whispers, Formation, Tank First, Gap Closers and Guard Flanks. Inherited values display the realm's effective value with a `realm` tag. Option chips are disabled until the options protocol is available.

| Option chip | What it changes | Cycle |
| --- | --- | --- |
| Whispers | Quest refusal messages | Default, Quiet, Class locks, Every refusal |
| Hand-in | Automatic turn-in and reminder | Default, Native, Reminder, Off |
| Craft | Quiet craft | Default, On, Off |
| Mail | Mail home | Default, On, Off |
| Formation | Per-companion formation preset | Default, Auto, Close, Tight, Loose, Spread, Lead, Off |

The shared **Town trades** option remains settable with `.companionsync options <name> trade <value>`; it has no per-companion chip. `.companionsync options` re-sends the stored option values.

### Ask for supplies

Select a summoned companion, open **Supplies**, then choose the handoff you want:

| Button | What it does |
| --- | --- |
| **Choose supply → Take** | Ask for a specific item the companion can spare from its bags. |
| **Choose supply → Craft** | Ask for one standard batch of a supported recipe. The companion uses its own reagents - in `ProfessionNoGather 2` any missing ones are granted for the craft - and keeps any specialization bonus. |
| **Collect delivery** | Ask for curated deliveries, such as clear armor upgrades or previously requested supplies, without choosing a specific stack. |

Stand near the companion with both of you out of combat and no other trade open. Check the items and click **Accept** in the normal trade window. An open or filled window is not a completed trade. If the addon reports an incomplete or unconfirmed transfer, check your bags before trying again. A named **Take** or **Craft** order never substitutes another item, charges trade gold, or falls back to mail. If an item says **Not ready**, use **Refresh supplies** after conditions change.

Keeper stock stays with the companion. The server can offer curated trades automatically at rested stops and, if configured, send eligible curated parcels at a reachable mailbox. It does not mail general bag overflow or vendor junk. The named picker requires both core patches described below.

### What companions do on their own

- **Quests:** The accept hook copies eligible quests; a periodic pass catches missed accepts. Companions earn their own objective credit. Completion rechecks their own objectives, and hand-ins use native reward handling. Class and race locks still apply. Timed quests are skipped by default. After a hand-in the companion names the next quest in that chain once - its title, whose it is and how far away the giver stands (`ChainLookahead`); it is a whisper, never an accept on your behalf.
- **Ground objectives:** Companions can loot spawned ground objects. **Ground quests** manually fills missing items that the server indexes as ground loot for summoned companions; it does not grant kill credit. Automatic synthetic catch-up is off by default. If enabled, that background fallback waits for stalled progress and requires the owner to have received the quest reward.
- **Progression:** Companions can receive starter gear, equip upgrades, learn spells on level-up, and spend new talent points. A role switch can move the whole kit at once (next bullet). The **Professions** section shows gathering and crafting skill. Use **Train** for spells and talents or **Teach skills** for professions.
- **A role is a loadout, not just a label:** applying a role moves hands, talents and strategies together. It restores that role's saved weapon and offhand by item, or fits a one-hander and shield for a shield-capable tank, then (at or above `SpecMinLevel` with `SpecFollowRole = 2`) restores or builds that role's talent tree and applies its Playerbots strategies. Hands, talents and strategies are all verified before the role is stored; a step that does not verify restores the previous loadout and says why. It needs the companion online, neither of you in combat or trading, the `RoleChangeCooldown` window elapsed, two free bag slots for a hand swap, and no pet, charm or summon while talents are being reconciled. Anything it puts down stays in the bags, reserved and unsellable, until that role is removed; saved loadouts live in memory, so they survive a dismissal but not a worldserver restart. Details: [roles → switching loadouts](docs/companion-roles.md#switching-loadouts).
- **Starter bags:** On realms with starter-bag support installed, newly claimed companions get one chance to equip up to four **Portable Holes** (24 slots each) on their first verified summon. Only empty bag slots are filled; existing bags and their contents stay put. Existing companions aren't upgraded, and removed Portable Holes aren't replaced.
- **Your own bags:** With `OwnerStarterBags = 1` the player's character is handed the same four **Portable Holes** once, ever, on its next login — the companion grant covers companions, this covers you. Only empty bag slots are filled and a bag you already have is never replaced; the award is recorded per character in `cq_owner_starter_bags`, so a character that empties its bags on purpose is not topped up on every login. It is off by default: handing containers to players is a policy choice, so a realm opts in.
- **Professions:** Warriors, paladins and death knights use Mining/Blacksmithing; hunters, rogues and shamans use Skinning/Leatherworking; druids, mages, priests and warlocks use Herbalism/Alchemy. Supported recipes depend on attained skill and aren't a full profession-leveling route. Crafting consumes reagents; trade or repair vendors can restock shop supplies or repair gear. Bag cleanup sells only eligible grey vendor junk and does not delete items. With `ProfessionNoGather = 2` the pairing is established without gathering: both skills sit at the level's tier ceiling, every recipe reagent is granted in small stacks at craft time (the quiet craft runs on the `ProduceIntervalSeconds` cadence, combat-useful goods first), and leftover raw gathering stock is sold when the pack runs tight - the addon marks such companions with an **auto** chip beside the gathering track.
- **Behaviour you direct:** Each companion has a **role** — `auto`, `tank`, `healer`, `dps` or `support` — that decides which Playerbots strategies it runs; `support` heals without ever off-healing, and `healer` is the switch that does. **Engagement** says when it joins a fight (`auto`, `mine`, `joined`, `never`). **Quiet** trades damage for less threat on a `dps`/`support` companion; it is off by default because it costs damage. Distance is the companion's own formation, not a follow ring: `auto` gives each role a sensible shape, and `close`/`tight`/`loose`/`spread`/`lead`/`off` override it. Out of combat an open trade window or gossip menu, or standing still for a few seconds, brings everyone to arm's length; a companion that is not tanking also has its gap closer withheld, so a `dps` warrior walks to the target instead of charging it. The panel exposes all four; `.companionsync inspect` says what the server believes. See [roles](docs/companion-roles.md) and [distance](docs/companion-formation.md).
- **Travel:** Companions can follow actual teleports, not simply blink when you walk away. The normal retry window is one minute. After you exit a dungeon to the open world, grouped companions still in that same instance have up to five minutes to catch up once alive and out of combat; a companion still held past the first minute says so once, and asks you not to summon it. A bot clears its fall flag only when its own client reports a landing, so a companion stuck on that flag is held at most five seconds and then follows anyway. Use **Summon** to recall a companion that misses the window. The module does not auto-teleport companions into instances. Use **Revive** on a fallen companion nearby; a distant companion can release and recover as a ghost instead.

## Install the server module

### Requirements

- A buildable AzerothCore 3.3.5a source tree with compatible [mod-playerbots](https://github.com/mod-playerbots/mod-playerbots), working realm databases, and extracted client data. Follow the Playerbots installation guide for its required AzerothCore fork and branch; do not assume stock AzerothCore is interchangeable. Test the combination on a staging realm. QuestSync is part of the worldserver build, not a plug-in for a prebuilt executable.
- Access to the **characters** database and permission to configure and rebuild worldserver. Basic QuestSync does not require a Playerbots patch. Starter bags require the Playerbots initialization patch and characters migration below.
- The legacy companion allocator (`mod-wowlegends`, a separate module) is **not** required. If your realm also runs it, apply the [legacy custody guard](patches/mod-wowlegends-companion-custody.patch) (verified base `523563e`), and deploy both custody-aware modules together before allowing claims. Do not leave an old allocator running against shared stock.

### Build

1. From the AzerothCore source root, clone this repository. For an existing clone, update it with Git rather than copying files over it.

   ```sh
   git clone https://github.com/vader75/mod-companion-questsync.git modules/mod-companion-questsync
   ```

2. For companion trade offers, check and apply the [trade acceptance guard](patches/azerothcore-trade-offer-guard.patch) first, then the [trade commit receipt](patches/azerothcore-trade-offer-commit.patch). The optional [loot reserve patch](patches/azerothcore-companion-loot-reserve.patch) keeps the last eight slots from being used by new stacks of anything the companion's own AI would only vendor or auction (grey junk, unwanted white/green gear and trade goods) from non-skinnable corpses when `SellJunk` is on; quest items, upgrades, consumables, profession reagents and always-loot entries still land. It does not change existing inventory or vendor sales. From the AzerothCore source root, in a shell such as Bash or Git Bash:

   ```sh
   git apply --check modules/mod-companion-questsync/patches/azerothcore-trade-offer-guard.patch &&
     git apply modules/mod-companion-questsync/patches/azerothcore-trade-offer-guard.patch
   ```

   Once the guard is in place:

   ```sh
   git apply --check modules/mod-companion-questsync/patches/azerothcore-trade-offer-commit.patch &&
     git apply modules/mod-companion-questsync/patches/azerothcore-trade-offer-commit.patch
   ```

   Skip an already applied patch. If a check fails, reconcile your core revision or existing changes before proceeding; don't force the patch. The receipt patch expects a guard-only baseline and must not be layered over an earlier receipt implementation.

   | Build | Companion delivery support |
   | --- | --- |
   | Neither patch | Quest sync, roster and map pins still work. Companion trade offers are disabled; ordinary player trades and separately configured curated mail do not need the patches. |
   | Guard only | Guarded automatic and manual surplus offers work. **Collect delivery** falls back to the older trade flow without addon receipts. Named picker requests are unavailable. |
   | Guard and receipt | Adds named **Take/Craft** requests and addon delivery status. Completion requires a confirmed save, not just a closed trade window. |

3. For starter bags, apply the [Playerbots initialization patch](patches/mod-playerbots-companion-initialization.patch) from the **mod-playerbots** directory, not the AzerothCore root. Skip it if already applied; if the check fails, reconcile your Playerbots revision rather than forcing it.

   ```sh
   cd modules/mod-playerbots
   git -c core.autocrlf=false apply --check ../mod-companion-questsync/patches/mod-playerbots-companion-initialization.patch &&
     git -c core.autocrlf=false apply ../mod-companion-questsync/patches/mod-playerbots-companion-initialization.patch
   cd ../..
   ```

4. Re-run CMake so it discovers the new module, then build and install worldserver using your usual AzerothCore procedure. For example, from the core root on Windows with Visual Studio 2022:

   ```sh
   cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DSCRIPTS=static -DMODULES=static
   cmake --build build --config RelWithDebInfo --target worldserver
   ```

   Reuse the generator and settings of your existing build if they differ. The [copy helper](scripts/install-to-server.sh) is for staging files into a non-Git module folder and can copy both addons. It does not apply core patches, build the executable, or complete the database setup.

### Prepare the database and start

1. Stop worldserver cleanly, wait for character database writes to drain, and take a restorable backup. For an existing realm, follow the [upgrade checklist](#upgrade-or-roll-back) before changing anything.
2. From the QuestSync repository root, import the SQL files below. Replace `acore_characters` and `your_db_user` with your realm's actual database and user. Do not import into the world, auth, or Playerbots database.

   ```sh
   for f in companion-questsync companion-custody companion-roles companion-engage companion-quiet \n         companion-role-lock companion-combat-tactics companion-quest-hunt companion-options; do
     mysql -u your_db_user -p acore_characters < "sql/$f.sql" || break
   done
   ```

   The custody files are additive: `companion-roles`, `companion-engage` and `companion-quiet`
   add the `role`, `engage` and `quiet` columns the behaviour controls read, and
   `companion-role-lock` adds `role_changed_at`, the timestamp the rate limit reads.
   `companion-combat-tactics` adds `combat_tactics` for the three per-companion combat controls,
   `companion-quest-hunt` adds `quest_hunt` and `quest_hunt_radius` for the **Hunt** switch and its
   reach, and `companion-options` adds `formation` and `options` for the six rows behind the card's
   **Options** button. Skip any migrations that are
   already applied — the module probes for each column and says so instead of pretending, and
   `.companionsync role` answers "roles are not set up yet on this realm" when the column is
   missing.

   The SQL adds tables if absent. It does not migrate old bindings, repair old indexes, or populate stock. `cq_bindings` is the roster, `cq_companion_custody` holds reviewed reservations and each companion's `role`, `engage` and `quiet`, and `cq_pool` is historical only. An empty custody table is a safe starting point, not a ready-to-use pool. Use the [custody guide](docs/companion-custody.md) to review and enroll existing owners or clean AddClass stock offline. AddClass account type alone is not proof that a character is safe to claim.

   If you built with the Playerbots initialization patch, apply the [starter-bag migration](sql/companion-starter-bags.sql) **once**, after the custody schema and before starting worldserver:

   ```sh
   mysql -u your_db_user -p acore_characters < sql/companion-starter-bags.sql
   ```

   Without both the working Playerbots hook and this migration, claims still work but don't qualify for the grant, even after a later upgrade. Leave `ExtraBagItem` on its normal fallback (default: Pumpkin Bag); do not set it to Portable Hole (`51809`). See the [custody guide](docs/companion-custody.md) for the grant's save and rollback limits.
3. Install the built binary and copy the [module config template](conf/mod_companion_questsync.conf.dist) to `configs/modules/mod_companion_questsync.conf` in your server config directory. If upgrading, merge settings rather than overwriting your live config. Review the settings below before you start.
4. Start worldserver and check `[CompanionQuestSync]` output for schema or custody errors. On a test character with reviewed custody, check the roster, summon and dismiss, accept an eligible quest, and verify the companion's progress. Walk to a live quest ender and verify the companion's reward separately from yours. If you enabled trade, test a manually accepted delivery and check the received items. The [acceptance checklist](docs/companion-audit-acceptance.md) covers negative cases as well.

## Configure the realm

All module keys below use the `CompanionQuestSync.` prefix. The [config template](conf/mod_companion_questsync.conf.dist) lists the rest.

| Setting | Shipped default | What to check |
| --- | --- | --- |
| `Enable` / `AutoSync` / `IntervalSeconds` | `1` / `1` / `30` | Enable the module and set how often it reconciles existing quests. |
| `LevelMode` | `1` | Raise only, in both modes: `0` leaves levels alone, `2` keeps the companion level with you by raising it. Neither demotes. |
| `LevelGear` | `1` | A pool body arrives at level 1; when its kit lags the level the module gave it by more than 4, Playerbots upgrades the equipment slots incrementally (upgrades only, bag and quest items untouched) at claim and again every 5 levels. `0` keeps whatever the body arrived in. This is separate from a role switch's own hands. |
| `SyncCompletion` / `ForceAccept` | `1` / `0` | Recheck companion completion. Leave `ForceAccept=0` to respect eligibility. |
| `DropExtraBotQuests` / `DropExtraGraceSeconds` | `1` / `120` | **Can remove companion-only quests** after the grace period. Set `DropExtraBotQuests=0` if you want to keep those quests. `DropFailedBotQuests` is off by default. |
| `RequireGrouped` | `0` | Set to `1` to limit quest sync to grouped companions, not general upkeep. |
| `HandInMode` / `HandInDelaySeconds` | `1` / `20` | `0` disables module hand-ins; `1` uses native interaction; `2` also gives a travel reminder. `HandInNearDistance` controls the reminder threshold, not native interaction range. |
| `MapPins` / `PinSync` | `1` / `1` | `MapPins` pushes the markers, `PinSync` governs the protocol; both must be on. Install CompanionPins on the client to see them. |
| `Formation` | `auto` | Distance: `auto` by role, or `close`/`tight`/`loose`/`spread`/`lead`/`off`. Presets map to Playerbots' own formations (`close`→`near`, `tight`→`queue`, `loose`→`circle`, `spread`→`far`, `lead`→`shield`), so combat movement stays Playerbots'. Out of combat a trade window, gossip menu or standing still gathers everyone at arm's length. |
| `SuppressGapClosers` | `1` | Realm policy when **Gap Closers** is `Default`: mutes warrior Charge for roles other than `tank` and `auto` without removing it from the spellbook. For grouped companions, `Off` blocks Charge and Intercept; `When safe` permits them only near a tank who has engaged the target. |
| `AllowCreate` / `PoolAccountType` | `1` / `2` | Player-side claims need reviewed stock on eligible AddClass accounts. Disabling player creation is not a substitute for guarding all allocators. |
| `OwnerStarterBags` | `0` | Give the player's own character four 24-slot Portable Holes (`51809`) once, ever: applied on login, empty slots only, recorded per character in `cq_owner_starter_bags` (apply `sql/companion-owner-starter-bags.sql`). Separate from the companion grant above, which is tracked per companion. Off by default - a server that gives containers to its players is making a policy choice. |
| `PoolAutoStock` | `0` | Reserve eligible AddClass bodies as free stock automatically: level one, not a Death Knight, offline, not in a login prompt, no custody row in any state, no binding, no guild, no group, not listed by the legacy allocator or the AuctionHouseBot. Rows written this way are marked in `reviewed_by` (`auto-stock: …`). Turn it on for a realm you provisioned yourself; leave it off where stock is reviewed by hand - it is off by default because on a shared realm an AddClass body can be somebody's own alt, and a claim renames the body. Left off, an empty pool logs the eligible count and the line that stocks it (and `.companionsync pool` says the same in game) instead of staying silent. |
| `GuardFlankAggro` | `0` | Default for **Guard Flanks**. Skip an optional rear-flank action outdoors if a visible idle hostile is within its current aggro range plus 8 yards. It is not a path check. |
| `TankFirst` / `TankFirstDistance` | `0` / `10.0` | Default for **Tank First**, and leash in yards (5–20). With a tank present, melee DPS waits before starting an attack, rush, or melee approach. The target must be fighting the tank and both the target and companion must be near the tank. |
| `QuestHunt` / `QuestHuntRadius` | `0` / `30.0` | Realm default and reach in yards (10–60) for the **Hunt** switch below **Engage**. A hunt only ever starts a fight the companion's own quest log still needs, outdoors, out of combat, with the owner grouped: a required kill or a creature that drops a quest item it is short of. It never touches bosses, critters, civilians, quest givers or instances, and a companion set to **Engage: never** never hunts. |
| `ChainLookahead` | `1` | After a hand-in, whisper the next quest in that chain once: its title, who or what starts it, and how far away that giver is. A whisper only — nothing is accepted on your behalf, and the companion still takes the follow-up through the normal sync. |
| `RoleChangeCooldown` | `60` | Seconds before one companion may be given a different role again (pending changes wait while the companion or the player is fighting or trading). The panel stages a role and an **Apply** button sends it; while the window is open the button counts down with the number the server reports. `0` disables the rate limit, never the out-of-combat rule. Needs `sql/companion-role-lock.sql`. |
| `AutoProduce` / `AutoTrade` / `MailHome` | `1` / `1` / `1` | Background crafting, guarded town trades, and curated mail are separate switches. `AutoTrade=0` leaves manual offers available on a patched build. |
| `ProfessionNoGather` | `0` | How professions are established: `0` the gathering half supplies the crafts (picks up what it passes), `1` logs what `2` would change (at `Debug 2`, only while a raise is pending; gathering continues as in `0`), `2` sets both skills to the level's tier ceiling without gathering — no gather strategy, no tools, gathering nodes are never a loot target for a no-gather companion (a per-companion gate inside playerbots' loot target check, shipped as `patches/mod-playerbots-companion-gather-policy.patch`), every recipe reagent granted in small stacks at craft time (on-demand supplies included); leftover raw gathering stock is sold at the vendor (or mailed home) when the pack runs tight; a flip into `2` takes effect at the level each companion already is, and a flip back to `0` restores gathering — strategy, tools, catch-up and loot lanes — within one pass. |
| `ProduceIntervalSeconds` / `ProduceMaxPerInterval` / `ProduceCombatFirst` | `180` / `4` / `1` | The quiet craft's cadence (floor 30s), the most items one pass may create (manual Produce is uncapped), and the combat-useful lane planned before raw stock where a profession splits across lanes. |
| `SpecFollowRole` | `2` | `0` leaves talents alone; `1` logs the intended tree on a role switch. `2` restores or builds and verifies the requested role's talents during the switch, when `SpecMinLevel` is met. `support` uses the damage tree. |
| `SpecMinLevel` | `10` | Below this level role switches change hands and strategies, not talents. |
| `ManaRegenPercent` | `0` | Fast out-of-combat rest recovery: while a mana-using companion sits or stands still out of combat, restore this percentage of its maximum mana per second; when mana and health are both full it stands up and resumes at once instead of sitting out Playerbots' drink timer (up to 20 s). `0` leaves Playerbots' drink-and-wait alone; clamped to 0-100. Stays a realm setting (balance policy), not a per-companion chip. See [mana recovery](docs/companion-mana-recovery.md). |
| `FollowThroughTeleport` | `1` | Take companions along on real teleports - a hearthstone, a portal, a summon - and run the catch-up windows described under **Travel**: one minute normally, five minutes after a dungeon exit. Walking away never teleports them, and never into an instance. |
| `NotifySkippedQuests` | `2` | How companions report a quest they refused: `0` silently, `1` only the structural class/race refusals, `2` every refusal with the reason. |
| `Debug` | `0` | Extra `[CompanionQuestSync]` detail in `Server.log`: `1` logs spoken whispers, teleport-follow holds and refusals, `2` adds rate-limit queue lines, `3` adds notice internals. Leave off in normal play. |
| `Voice.Enable` / `Voice.Endpoint` / `Voice.Model` | `0` / `http://127.0.0.1:11434` / `qwen2.5:3b` | Optional, off by default. When enabled, companion whispers are reworded in the companion's voice through a local Ollama model on a worker thread. Display-only - the model only rewords the sentence the module built; failures, timeouts and rejected replies fall back to the original, and a realm without Ollama runs exactly as before. Map-pin clears, `CSYNC` lines, live trade instructions and command replies are never sent. See [companion voice](docs/companion-voice.md). |
| `Voice.TimeoutMs` / `Voice.KeepAlive` / `Voice.MaxPending` | `3000` / `30m` / `4` | Per-request HTTP timeout (250-15000), the `keep_alive` sent to Ollama after each call, and the cap on queued plus in-flight rewrites (1-16). Past the cap the original line goes out immediately. |
| `Voice.Style` | `lively` | `lively` keeps the sentence and adds a short playful tail (one of twelve steady manners plus a race or class quirk per companion, rotating flavour from tease to sassy roast); `loyal` is a plain reword. Outright insults aimed at the player are rejected. Quoted names, numbers and the next step survive in both; a reply that loses them or invents a quoted name is rejected. |
| `Banter.Enable` / `Banter.MinGapSeconds` / `Banter.MaxGapSeconds` / `Banter.ChancePercent` / `Banter.MaxPer15Min` | `1` / `240` / `540` / `70` / `2` | Ambient adventure quips: every 4-9 minutes, when out of combat and the whisper lane is clear, a companion remarks on the run together (quests done, zones crossed, deaths survived, time on the road, a habit roast) using facts the module already knows. With the voice layer on, lines are reworded in the companion's manner; works without Ollama. See [companion banter](docs/companion-banter.md). |

In `playerbots.conf`, set `Playerbots.SyncQuestWithPlayer = 0` so Playerbots does not force-complete copies independently of QuestSync's objective checks; the module reads that setting at startup and on `.reload config`, and logs a warning when it is on. It also reads `Playerbots.DropObsoleteQuests` (with the cleaner off, grey quests are mirrored instead of refused) and notes `Playerbots.AutoPickReward` when it is not `yes` (module hand-ins choose the reward themselves, by the companion's stat weights). Older Playerbots revisions spell the prefix `AiPlayerbot.`; the module falls back to that name. Review `Playerbots.LootNeedRollLevel = 2`, `Playerbots.LootGreedRollLevel = 1`, and `Playerbots.AutoPickReward = yes` if you want the intended upgrade rolls and automatic reward choice. These settings affect Playerbots realm-wide. In `worldserver.conf`, point `DataDir` at your extracted server data; QuestSync uses `dbc/WorldMapArea.dbc` for pin coordinates.

## Upgrade or roll back

- Start with the [custody migration and retirement guide](docs/companion-custody.md) and [acceptance checklist](docs/companion-audit-acceptance.md). Record your current revisions, binary, config and addon versions. Rehearse the characters restore and startup on an isolated copy before touching production.
- Stop all world processes and confirm saves have drained before schema or custody changes. Preserve existing bindings and progress, review conflicting historical rows offline, and deploy both guarded allocators together if you use the legacy module. Never turn old release rows into free stock or rerun a destructive compatibility migration.
- For CompanionSync 2.12.0 and later (including the 2.25.0 chip card, where the row of dead levers is explained in one sentence under the chips)), apply [`sql/companion-options.sql`](sql/companion-options.sql) once while worldserver is stopped, then install the matching server build and addon. It adds the `formation` and `options` columns for per-companion option chips; no config key is added or changed, and every companion starts on **Default** for all six rows, so the realm's existing settings keep governing. Skip the migration and those option chips are disabled and `.companionsync options` declines: the realm default still applies everywhere, because there is nowhere to store a per-companion answer.
- For CompanionSync 2.11.0, apply [`sql/companion-quest-hunt.sql`](sql/companion-quest-hunt.sql) once while worldserver is stopped, merge `QuestHunt`, `QuestHuntRadius` and `ChainLookahead` into your config, and install the matching server build and addon. Existing companions start on **Hunt: Default** (off unless `QuestHunt = 1`) and the realm reach. Skip the migration and the realm default still applies: both hunt buttons show **Unavailable**, because there is nowhere to store a per-companion answer.
- For the CompanionSync 2.9.0 combat controls, back up the characters database and apply [`sql/companion-combat-tactics.sql`](sql/companion-combat-tactics.sql) once while worldserver is stopped. Merge the new module config keys without overwriting existing values. Install the matching server build and addon, then `/reload` in WoW. Existing companions start on **Default** for all three choices.
- Keep the previous compatible binary and a verified backup together. Do not start older, custody-unaware allocators against the migrated database. A pre-upgrade restore discards later progress; plan for that before cutover. Do not use `sql/companion-retirement-maintenance.sql` as a routine install step; it is an optional offline tool with the prerequisites in the custody guide.

## Troubleshooting

| Symptom | First check |
| --- | --- |
| No panel or empty roster | Confirm CompanionSync is enabled and the server is running the module, then click **Refresh**. `/csync test` checks the client parser; it does not prove the server is sending data. |
| No available race/class or an old companion won't summon | Check reviewed stock or ownership, current character identity, and custody/schema logs. Don't re-enroll an ambiguous body to bypass a refusal. A pool that is empty on a realm you built yourself is the missing step: set `PoolAutoStock = 1` (or run `.companionsync pool` after enabling it) and every eligible level-one body is reserved for you. |
| Released a companion but the slot is still taken | Automatic retirement finishes once the logout is confirmed; if it was not, the row stays `retiring` and `sql/companion-retirement-maintenance.sql` (plus the portal's maintenance preview) is the backup path. |
| My own character never got the starter bags | The companion grant is per companion; a player's own character needs `OwnerStarterBags = 1`, `sql/companion-owner-starter-bags.sql` applied, and a login after both. Boot says which half is missing. The grant is once per character - a row in `cq_owner_starter_bags` means it was already spent, even if you have thrown the bags away. |
| A companion stands still while I fight, or won't take a quest mob | Two different causes. `Engage: mine` used to swallow its first order of each fight - fixed: the pin now repeats while the companion is off-target, and an owner target releases the quest hunt's lease. A companion that *should* be hunting its own quest mobs cares about its own quest log, not yours: it announces what it still needs (`I still need 3 more 'X' to finish 'Y'`) and keeps at the fight it started, so a finished quest on your side does not silence it. |
| A new companion didn't receive Portable Holes | Confirm the patched build and starter-bag migration were in place before the claim. The grant only fills empty slots and will not retry after the attempt has been spent. |
| Quest missing or won't turn in | Check eligibility, quest-log and bag space, and the companion's own objectives. Summon it and bring it to a live, usable ender. Mode `0` disables the module's own hand-ins. |
| No pins | Open the matching **zone** map, check both server pin settings and the addon, then use `/cpins refresh` with the map open. Check `DataDir` if zone mapping looks wrong. |
| Talents follow the role but the companion is still in its old tree | Check `SpecFollowRole` is `2` (not `1`, which only logs), that the companion is at or above `SpecMinLevel`, and `.companionsync inspect <name>`: it prints `spec: fury role tank wants protection`. |
| A role click does not change the card | The server refused to store it or has not sent its refreshed Roles line; the chip continues to show the last stored value. |
| A warrior charges ahead of the tank | In CompanionSync, check **Tank First** and **Gap Closers** on that warrior's card. If they show **Unavailable**, verify the matching server build and `combat_tactics` migration. With **Gap Closers: Default**, `SuppressGapClosers=1` mutes Charge only for explicit roles other than `tank`; `.companionsync inspect <name>` lists a muted Charge. |
| Companions stand too far away, or too close | `.companionsync inspect <name>` prints the formation the server believes, the leash it implies and the realm's pitch-in radius. `Formation=off` leaves distance entirely to Playerbots, and a role's `auto` shape follows the role, not the last preset. |
| Supplies unavailable or trade cancels | Confirm server patch support, companion control, range, combat state, and free bag space. For Craft, also check materials - granted automatically in `ProfessionNoGather 2`, so the usual first suspects are the crafting station and bag room for the grant itself. Refresh the picker before retrying. |
| Whispers sound like the same canned lines even with Voice on | Check `CompanionQuestSync.Voice.Enable = 1` was reloaded (`.reload config`) and that `Debug = 2` logs `voice: asked the model to reword`. Confirm Ollama answers at `Voice.Endpoint` and the model in `Voice.Model` is installed (`ollama list`); the realm portal's Companion AI page shows both and can warm the model. A timeout or rejected reply logs `voice:` lines and speaks the original sentence, which is the intended fallback. |

For a bug report, include the core/Playerbots/module revisions, addon versions, relevant settings, exact steps, expected and actual behaviour, and a short log excerpt. Leave out credentials and connection strings.

## Command reference

Player commands run in game, not from the server console. Use the addon for the named supply picker; its catalog and request messages are an internal interface.

| Task | Commands |
| --- | --- |
| Sync and inspect | `.companionsync`, `.companionsync status`, `.companionsync quests`, `.companionsync list`, `.companionsync inspect [name]` |
| Direct behaviour | `.companionsync role <name> auto\|tank\|healer\|dps\|support` (the card sends the next role on click; the server applies its online/combat/trade/cooldown rules), `.companionsync engage <name> auto\|mine\|joined\|never`, `.companionsync quiet <name> on\|off`, `.companionsync formation [name] auto\|close\|tight\|loose\|spread\|lead\|off` |
| Combat tactics | `.companionsync tactics <name> tank\|flank default\|off\|on` or `.companionsync tactics <name> gap default\|off\|safe`. These are the per-companion choices shown below **Engage** in CompanionSync. |
| Quest hunting | `.companionsync hunt <name> default\|off\|on` and `.companionsync hunt reach <name> 0\|15\|25\|30\|40\|50`: the **Hunt** and **Reach** buttons on the card. `default` inherits the realm setting, `0` inherits its reach, and bare `.companionsync hunt` re-sends the card's values. |
| Per-companion options | `.companionsync options <name> whispers\|handin\|produce\|trade\|mail\|formation <value>`: per-companion option rows; Craft, Whispers, Hand-in, Mail and Formation are chips. `default` hands one answer back to the realm; bare `.companionsync options` re-sends the card's values. |
| Manage companions | `.companionsync pool`, `.companionsync create <race> <class> <name>`, `.companionsync summon <name>`, `.companionsync dismiss <name>`, `.companionsync release <name>` |
| Change tracking without transferring ownership | `.companionsync unbind <name>`, `.companionsync bind <bot>` |
| Progression and recovery | `.companionsync level`, `.companionsync learn [name]`, `.companionsync professions [name]`, `.companionsync revive <name>`, `.companionsync catchup` |
| Supplies | `.companionsync produce <name>`, `.companionsync trade <name>`, `.companionsync delivery preview`, `.companionsync delivery collect <name>` |
| Request a recurring top-up for this login | `.companionsync delivery request <item ID>`, `.companionsync delivery clear` |
| Refresh the addons | `.companionsync refresh`, `.companionsync pins`; see the addon guides for `/csync` and `/cpins` options. |

Administrator commands use `SEC_ADMINISTRATOR` and allow console use: `.companionadmin create <player> <race> <class> <name>`, `release <player> <name>`, `pool <player>`, `integrity [fix]`, `gear <player>`, `dress <player>`, and `catchup <player>` (each with the `.companionadmin` prefix). Some actions need a live player or summoned companion. Run `integrity` without `fix` first and review the findings; it does not prove ownership or replace offline custody review.

## Test and reference material

From the module repository root:

```sh
python -B -m unittest discover -s tests
python -B addon/CompanionSync/test_parse.py
python -B tests/lua_sandbox.py
```

Some integration cases skip unless their dependencies or disposable fixtures are available. These checks do not replace a build against your core or a gameplay test. `tests/worldport-probe/run.bat` (needs MSVC) compiles a standalone replay of the teleport-follow logic - nine scenarios, all must print PASS - and the suite fails if its source slices drift. When MSBuild reports `MSB6003` for `rc.exe` during the build, run `python scripts/fix-resource-includes.py` and rebuild. Use the [acceptance checklist](docs/companion-audit-acceptance.md) for staging and the [custody guide](docs/companion-custody.md#local-verification) for isolated SQL checks. Behaviour is documented apart from installation: [roles](docs/companion-roles.md) maps each role to the Playerbots strategies it turns on, [distance](docs/companion-formation.md) covers formations, the interaction and idle clamps and the leash, [the strategy map](docs/companion-strategy-map.md) lists every strategy the module may touch, [the distance review](docs/companion-distance-review.md) records why the module stopped moving companions itself, and [quest hunt](docs/companion-quest-hunt.md) covers the one fight a companion may start on its own, and [companion voice](docs/companion-voice.md) covers the optional LLM rewording layer, and [companion banter](docs/companion-banter.md) covers the ambient adventure quips. The addon guides describe the roster, supply and pin messages separately from companion whispers. Older realm-specific notes are in [the historical test plan](docs/companion-test-plan.md), [lifecycle report](docs/companion-lifecycle-report.md), and [state of play](docs/state-of-play.md); use the current acceptance checklist rather than treating those notes as installation steps.

## Licence

See the repository's [GPL version 2 licence file](LICENSE). AzerothCore, Playerbots, and other modules have their own terms. Check licence compatibility before redistributing a combined build; this README does not relicense any component.
