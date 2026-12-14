# Companion card settings

Twelve chips in two captioned zones. **One left-click advances one step and sends its command
immediately**; no flyout, no submenu, no apply step. Every value printed on the card comes from
the latest server protocol line, never from the click - a click the server refused leaves the old
answer on screen, which is the truth about what is in force. The role chip is protected by a
five-second per-companion lock.

## What a chip can say

A chip shows two lines and nothing else: the name in 10px, the answer at 12px underneath. Each
line is measured after it is set and its font steps down a point at a time until the whole string
is inside the chip (floors: 8px for the name, 9px for the answer); a `realm` tag takes its width
out of the name's room first. Nothing on a chip is clipped mid-word any more. It is
either usable or it is not, and **the reason lives in one sentence under the rows**, not in a flag
on every chip:

| State | Value line | Colour | Click |
| --- | --- | --- | --- |
| Usable, the companion's own answer | the value (`On`, `tank`, `40y`) | gold | sends the next step |
| Usable, inheriting the realm's answer | the realm's value, `realm` at the chip's right edge | grey | sends the next step |
| Not usable here | the answer stays visible | dim | disabled |
| Nothing yet | `waiting for the <x> line` | dim | disabled until the server sends it |

Under the two rows sits the signpost, at most two lines:

- `Worth knowing: Role - no tank tree for a Priest.` - a chip that works but is in the wrong
  state for this companion, or carries a caveat (a role below level 10 is behaviour only).
- `Not for this companion: Tank First, Guard Flanks - melee only; Gap Closers - a warrior's
  Charge only.` - chips this class can never use, **grouped by reason**, so three dead levers cost
  one clause, not three flags.
- `Waiting on the server: Hunt, Reach - waiting for the hunt line.` - answers that have not
  arrived.
- `Releasing - no order is in force until the server confirms.` / `Showing the last answer the
  server sent - press Refresh to ask again.`

Hovering any chip still gives that chip's own sentence - **including while it is disabled**, which
is when the explanation matters. A disabled `Button` cannot be relied on for mouse events on 3.3.5,
so each chip carries an overlay frame that takes the pointer exactly while the chip is unusable
and hands it straight back once the chip can be clicked. The tooltip for a disabled chip always
leads with `Disabled - <reason>` and then names the way out: apply the migration, leave combat,
set Hunt first, click once to move the role, or `Nothing to set here` when the class simply has no
such action.

Chips are not flagged, coloured amber or explained one by one: a row of `n/a` marks was the
confusing part.

## The role ladder is per class

The server accepts all five roles for any class - it queues the switch, respecs, and then reports
`:na` (could not establish) when there is no tree behind the role. A priest put on tank lands on
shadow and behaves like it, which reads as a bug. So the Role chip only offers what the class can
carry:

| Class | Ladder |
| --- | --- |
| Warrior | auto → tank → dps → support |
| Paladin | auto → tank → healer → dps → support |
| Hunter | auto → dps → support |
| Rogue | auto → dps → support |
| Priest | auto → healer → dps → support (no tank tree at all) |
| Death knight | auto → tank → dps → support |
| Shaman | auto → healer → dps → support |
| Mage | auto → dps → support |
| Warlock | auto → dps → support |
| Druid | auto → tank → healer → dps → support |

A stored role the class cannot carry (a priest already left on tank) is still shown - it is what
the companion is on - flagged `n/a`, and the first click lands on the first role the class can
actually do.

## The twelve chips

Row one, **WHAT IT SHOULD DO**:

| Chip | Command | Click cycle | Repainted by |
| --- | --- | --- | --- |
| Role | `.companionsync role <name> <role>` | the class ladder above | `Roles` |
| Hunt | `.companionsync hunt <name> <default\|off\|on>` | Default → Off → On → Default | `Hunt` |
| Reach | `.companionsync hunt reach <name> <0\|15\|25\|30\|40\|50>` | Realm → 15y → 25y → 30y → 40y → 50y → Realm | `Hunt` |
| Hand-in | `.companionsync options <name> handin <word>` | Default → Native → Reminder → Off | `Options` |
| Mail | `.companionsync options <name> mail <word>` | Default → On → Off | `Options` |
| Craft | `.companionsync options <name> produce <word>` | Default → On → Off | `Options` |

Row two, **HOW IT BEHAVES**:

| Chip | Command | Click cycle | Repainted by |
| --- | --- | --- | --- |
| Engage | `.companionsync engage <name> <auto\|mine\|joined\|never>` | auto → mine → joined → never | `Roles` |
| Whispers | `.companionsync options <name> whispers <word>` | Default → Quiet → Class locks → Every refusal | `Options` |
| Formation | `.companionsync options <name> formation <word>` | Default → Auto → Close → Tight → Loose → Spread → Lead → Off | `Options` |
| Tank First | `.companionsync tactics <name> tank <default\|off\|on>` | Default → Off → On → Default | `Tactics` |
| Gap Closers | `.companionsync tactics <name> gap <default\|off\|safe>` | Default → Off → When safe → Default | `Tactics` |
| Guard Flanks | `.companionsync tactics <name> flank <default\|off\|on>` | Default → Off → On → Default | `Tactics` |

## What gates a chip

| Chip | Depends on | Reason in the signpost |
| --- | --- | --- |
| Role | the `Roles` line | `waiting for the roles line` |
| Role | five seconds since the last change | `the last change is settling` |
| Role | the class's ladder | `no tank tree for a Priest` (advisory - one click fixes it) |
| Role | `CompanionQuestSync.SpecMinLevel` (10) | `behaviour only - the Holy tree needs level 10` - the role applies, the tree does not |
| Hunt | the `Hunt` line | `waiting for the hunt line` |
| Reach | the `Hunt` line **and Hunt not being off** - a radius only shapes a hunt | `hunt is off` |
| Hand-in, Mail, Craft, Whispers, Formation | the `Options` line (`sql/companion-options.sql`) | `no options migration` |
| Engage | the `Roles` line - a missing `/policy` segment means auto | `waiting for the roles line` |
| Tank First | a melee class (`PlayerbotAI::IsMelee`) and a tank or auto role - the server reads it nowhere else | `melee only` / `tank or auto role only` |
| Guard Flanks | a melee class | `melee only` |
| Gap Closers | warrior - the spell family is Charge and its ranks | `a warrior's Charge only` |

The `Roles` line carries no `/policy` segment for a companion that was never given one, and that
absence *is* auto. Reading it as "unknown" greyed the Engage chip out for every untouched
companion.

## Deliberately not on the card

- **Threat quiet** (`.companionsync quiet <name> on|off`) only takes effect for `dps` and
  `support` roles, needs `sql/companion-quiet.sql`, and has no read-back on any protocol line. A
  chip could not show its state, and a blind toggle does not belong on a card that otherwise never
  lies. Command only until a line carries it.
- **Training**, **level**, **untrack** and **release** live behind the `⋯` corner: housekeeping,
  not orders.
- **Summon**, **Dismiss** and the supplies errand stay on the bottom strip, where they belong to
  the whole card rather than to one companion.

The header keeps quest/bag status, profession tracks, supplies and Collect delivery; the roster
tabs keep their state dots; the six chips in each row fit inside the 616px padded card width.

## Verification

| Contract | Pinned by |
| --- | --- |
| Twelve chips in two rows inside the card; nothing overlaps | `test_layout_contract.py` |
| Per-class ladders, the unfit-role advisory, the `Roles` line shape, and no `fits and nil or text` trap | `test_roles_contract.py` |
| A disabled chip's hover surface takes the pointer, a usable one hands it back | `lua_sandbox.py` |
| Gap-closer and tank-first gates as the server applies them | `test_combat_tactics_contract.py` |
| Hunt/Reach realm row and legacy fallback | `test_quest_hunt_contract.py` |
| Exact command per click, repaint from payload, gated chips disabled with their answer still visible, the signpost sentence naming them, a valid role producing no sentence at all, a priest's Role stepping to `healer` | `lua_sandbox.py` |

### A dismissed companion still knows what it is

The roster line carries class, race and level only for a companion that is in the world; for one
that is dismissed it used to write `0` for all three, because the name was assumed to be all there
was. The card then could not tell what class it was looking at, so the Role chip fell back to the
safe ladder every class can hold (`auto, dps, support`) and a priest's list came back with no
healer in it at all - which reads as the option being missing rather than unknown.

Two changes:

- the server fills those three fields from the character cache when the body is offline
  (`sCharacterCache->GetCharacterCacheByGuid`), so a dismissed companion's card is complete
- the addon treats class `0` as *not known* rather than as a class: the Role chip says
  "class not known yet - press Refresh" instead of quietly offering a shorter list


### The Role chip opens a list

Every other chip answers on the spot, and a click that steps a value is honest: the server applies
it immediately. Role is the exception - it waits for the companion to leave combat - so a cycling
chip was guessing which of five answers the player meant, and the guess was invisible. That is how
a priest came to be asked for `tank`, refused as unsupported.

The Role chip now opens a short list under the card:

- every role **this class can carry** (`ROLES_BY_CLASS`), with one line of what each does
- the current answer marked `- current`, in green
- a stored role the class cannot carry still listed - the player must be able to see what the
  companion is on - but greyed, reading "not a Priest role - the server refuses it", and not sendable
- the header says "Applies when it is out of combat", so the wait is expected rather than read as
  a broken click
- each row is a plain `Button` with its own label, not a `UIPanelButtonTemplate`: inside the popup
  the template's centred label did not draw at all, so the list came up as an empty box the right
  height with a header and nothing under it. Rows draw the way the chips do - own font string,
  left-justified, 2px mark on the left for the role the companion is on
- the list is parented to `UIParent` at `TOOLTIP` strata, not to the card: a child of the card was
  drawn *underneath* the chips beside it, so a click on a row landed on the chip behind and the
  list stayed open. A full-screen click catcher sits under it and closes it on any click outside -
  and swallows that click, so a click meant to dismiss the list cannot also press a chip

Choosing a row sends exactly that role once, marks the chip settling for 5s, and answers
"asked for healer - a role settles out of combat" in the window's notice line. The server's own
answer still arrives as a chat line and repaints the card, so the card never claims a role the
server has not stored.


## How a role switch runs, in order

One sequence, the same for every role. Nothing is guessed and nothing is retried to hide a fault:

1. **Queue** - `role <name> <role>` stores the wish and answers "will switch to X when ready". The
   card shows the new role only once the server has actually applied it.
2. **Gate** - it waits for both sides to be out of combat and for the role-change cooldown (60s).
   Two bag slots must be free before any kit is built. Refusals here name the reason and change
   nothing: `it is fighting - a role settles out of combat`, `N s to go`, `free two bag slots`.
3. **Class check** - `RoleSpecTab` decides whether the class can hold the role at all: no tank for
   a priest, no healer for a warrior or rogue. Refused with `unsupported role` before anything moves.
4. **Spec** - the talent tree for the role is applied (a priest healer is Discipline, a druid tank
   is Feral). It is level-gated: below the tree's minimum the tree stays put and the switch is
   *behaviour only* - the card says so on the Role chip instead of pretending.
5. **Hands** - the kit the role needs is equipped (shield for tanking, one-hander for healing) and
   verified; the previous hands are saved first so nothing is lost.
6. **Strategies** - the role's AI strategies are applied and each one verified **by the name the
   engine actually stores**. This is the step that used to fail in silence: the engine keeps a
   strategy under its own name, and the alias differs per class - `+heal` on a priest installs
   `disc`, `+tank` on a warrior installs `prot`, `+tank` on a druid installs `bear`. Verifying the
   alias reported a miss on a switch that had worked, rolled the loadout back, and reverted a name
   that was never there. The module now asks the engine for the stored name once and applies,
   verifies and records *that*, so Auto can take it back later.
7. **Store** - the previous role's hands and talents are kept under the old role, so switching back
   restores them.
8. **Publish** - one `Comp` line tells the card what happened, and the player gets one line in chat.

If a strategy still will not stick, the switch is *not* refused on the first miss: a companion
summoned a moment earlier may have no combat engine to write into, and playerbots drops an edit
that lands while it rebuilds as the spec changes. The loadout is put back exactly as it was, the
engine is rebuilt once, and the attempt repeats at 3s and 6s; only after 3 attempts or 15s does the
role refuse, and then the refusal names the strategy and the set the engine holds instead.


## Which build is running

The client builds its addon list - and the TOC version it reports - when it enumerates addons at
login. A `/reload` re-reads Lua but can keep reporting the version the client saw then, which is
how a shipped 2.19.0 went on announcing 2.14.0.

So `Version.lua` carries the build string the addon reports about itself, written from the TOC by
`tools/ship_addon.py` (never by hand - `tests/test_roles_contract.py` fails if the two drift, and if
`Version.lua` is not the first file the TOC lists). The login line prints that build, and appends
`(the client's addon list still says X - restart the client to refresh it)` when the two disagree.
`/csversion` answers the same question at any time.
