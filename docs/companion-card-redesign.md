# Companion card settings

Twelve chips in two captioned zones. **One left-click advances one step and sends its command
immediately**; no flyout, no submenu, no apply step. Every value printed on the card comes from
the latest server protocol line, never from the click - a click the server refused leaves the old
answer on screen, which is the truth about what is in force. The role chip is protected by a
five-second per-companion lock.

## What a chip can say

Four states, each distinguishable without hovering:

| State | Value line | Label line | Colour | Click |
| --- | --- | --- | --- | --- |
| Usable, the companion's own answer | the value (`On`, `tank`, `40y`) | label | gold | sends the next step |
| Usable, inheriting the realm's answer | the realm's value | label + `realm` tag | grey | sends the next step |
| Cannot apply to this companion | the stored value | label + `n/a` | dim | disabled; the tooltip names the reason |
| Nothing to show yet | `waiting for the <x> line` | label | dim | disabled until the server sends it |

Two card-level states sit on top of those:

- **releasing** - the companion is being released, so no answer is in force; every chip reads
  `releasing` and is disabled.
- **stale roster** - the values are old, not wrong. They stay readable, dimmed, and the header
  says `Last seen`; nothing is overwritten with "out of date".

`n/a` exists because "greyed out" alone is a puzzle: a priest cannot tank, a warrior cannot heal,
a caster has no Charge and no flanks. The chip says so on its own label line, in amber, and
repeats the sentence in the tooltip.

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

## When a chip is not offered

| Chip | Gate | Reason shown |
| --- | --- | --- |
| Role | `Roles` line arrived | `waiting for the roles line` |
| Role | inside the five-second lock | `the last change is settling` |
| Hunt, Reach | `Hunt` line arrived | `waiting for the hunt line` |
| Hand-in, Mail, Craft, Whispers, Formation | `Options` line arrived (needs `sql/companion-options.sql`) | `the server has no options migration` |
| Engage | `Roles` line arrived - a missing `/policy` segment means auto | `waiting for the roles line` |
| Tank First, Guard Flanks | the class swings in melee (the server gates both on `PlayerbotAI::IsMelee`) | `only a class that swings leads the pull` / `... guards a flank` |
| Gap Closers | warrior - the spell family is Charge and its ranks | `gap closers are a warrior's Charge` |

The `Roles` line carries no `/policy` segment for a companion that was never given one, and that
absence *is* auto. Reading it as "unknown" greyed the Engage chip out for every untouched
companion; the parser now defaults to `auto`.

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
| Per-class ladders, the unfit-role `n/a` flag, the `Roles` line shape | `test_roles_contract.py` |
| Gap-closer and tank-first gates as the server applies them | `test_combat_tactics_contract.py` |
| Hunt/Reach realm row and legacy fallback | `test_quest_hunt_contract.py` |
| Exact command per click, repaint from payload, class-gated chips disabled with their value still shown, a priest's Role stepping to `healer` | `lua_sandbox.py` |
