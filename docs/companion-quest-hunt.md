# Quest hunt

A companion's quest log is its own. Its AI fights what *it* is fighting, and its objectives
only advance from fights it actually took part in - so a companion that follows a player who
has already finished a zone will stand in the middle of wolves it still needs credit for and
watch. Quest hunt is the narrow answer: a companion may start the fight its own log asks for,
instead of waiting for the player to pull one.

It is the one place the module chooses a target on its own, and it is deliberately the
smallest version of that idea.

## What it is allowed to fight

Two questions, and either the companion's own quest log or the owner's unfinished quests answers them (both logs count: a companion whose own copy is complete still fights for a player who is short):

| Question | Where the answer comes from |
| --- | --- |
| Does it still owe kill credit for this creature? | Unfinished quests' `RequiredNpcOrGo` entries, compared against the companion's or the owner's credit count |
| Is it short of a quest item this creature drops? | The quest's `RequiredItemId` list, matched against `ObjectMgr::GetCreatureQuestItemList` |

Being one of those two is necessary but not sufficient. The creature also has to be alive,
not already fighting, not in evade, hostile to the companion, on the companion's phase, inside
the reach, in line of sight, and not:

- a critter,
- a civilian,
- a world boss,
- a quest giver (unless the quest genuinely asks for that body),
- more than four levels above the companion.

Four levels is the module's own floor, not a suggestion to tune per fight: a skull is not a
quest, it is a corpse, and a companion that dies on its own errand is worse company than one
that waited.

## When it may hunt at all

Every one of these is a reason *not* to start a fight, and all of them must pass:

- the companion is summoned, alive, and in the world,
- it is on the player's map, outdoors - never an instance, battleground or arena,
- both of them are in the same group,
- neither is in combat, flying, on a taxi, teleporting, on a transport or in a vehicle,
- neither has a trade window open,
- it is not set to **Engage: never**,
- it is within the reach plus ten yards of the player.

The last one is the leash: absent a player, a hunt is just a bot grinding alone, and a
companion that walks off to the far side of the camp is a companion the player has to go and
find.

## The switch and the reach

Two values, stored per companion in `cq_companion_custody`:

| Column | Meaning |
| --- | --- |
| `quest_hunt` | `0` inherit the realm setting, `1` off, `2` on |
| `quest_hunt_radius` | yards the hunt may reach (`10`-`60`), or `0` to inherit the realm's reach |

Realm answers live in the config: `CompanionQuestSync.QuestHunt` (default off) and
`CompanionQuestSync.QuestHuntRadius` (default 30 yards). Both arrive in
[`sql/companion-quest-hunt.sql`](../sql/companion-quest-hunt.sql); the module probes for the
columns and falls back to the realm default without them, so an un-migrated realm keeps
working - it just cannot store a per-companion answer, and the two card buttons show
**Unavailable**.

On the card, **Hunt** cycles `Default → Off → On` and **Reach** steps through
`Realm → 15 → 25 → 30 → 40 → 50 → Realm`. Both are drawn from the last payload the server
sent, never from the click, so a save that failed leaves the button where it was rather than
lying about it.

From chat:

```
.companionsync hunt <name> default|off|on
.companionsync hunt reach <name> 0|15|25|30|40|50
.companionsync hunt                      # re-send the card's values
.companionsync inspect <name>            # what the server actually believes, in words
```

## How it starts the fight

It asks the AI, it does not drive the bot:

1. the creature is put into the AI's own **current target** value,
2. `attack` is requested once through `DoSpecificAction`,
3. if that is unavailable it falls back to `Player::Attack`.

There is no `MoveChase`, no pathfinding, no strategy edit beyond lifting the module's own
passive hold. Everything after "engage that one" - approach, rotation, healing, retreat - is
playerbots' job, which is why this stays compatible with every role and every combat tactic.

One consequence is worth knowing: **Engage: mine/joined** holds a companion passive while the
player is idle, which would cancel a hunt a tick after it started. The hunt therefore takes a
short lease (20 seconds, renewed each time it lands a fresh target **and every pass while the
companion is still in that fight**), and the engagement policy leaves a leased companion alone.
Without the renewal the hunt went passive twenty seconds in - mid-kill - because the hunt's own
gates refuse to look for new prey while a fight is running, so nothing re-armed the lease. A
released companion's lease and its "already said" stamps are purged with the bot guid, because
guids are pooled.

An explicit order from the player outranks the hunt: when `Engage: mine` pins a target, the
lease is released so the automatic hunt cannot re-target the companion a second later.

## What the player sees

One line, once per kind of prey per ten minutes, in the companion's own voice, naming the quest
and how much of it is left:

> I still need 3 more 'Razormane Scout' to finish 'Dissent Among the Ranks' - taking that one.

The need is the **union of both logs**, and the wording says whose it is. A companion working its
own copy says `I still need 3 more ...`; one fighting for a player who is short says
`for you - you still need 3 more ...`. Both directions matter, because quest items are per player:
a player can still need six Scavenger Paws for "The Damned" long after the companion's copy of it
is complete, and a companion's own copy can still be short after the player has finished and
handed in. Whichever log is short, the body in front of it is prey.

A body the quest asks for is prey **even when the creature is flagged civilian**. That flag is
also set on plainly hostile beasts - the Young and Ragged Scavengers that drop Scavenger Paws are
type-1 beasts on faction 32 with `flags_extra = 2` - so an unconditional civilian veto refused the
exact mobs a companion was standing next to. The flag now only vetoes a body no log is asking for.

A quest item also reaches a player through the **loot table**, not only the creature's quest-item
list: `creature_questitem` is empty for the Scavengers that carry Scavenger Paws. Asking that list
alone is why a companion stood next to the very mobs the player needed and did nothing. The hunt
asks `LootTemplates_Creature.HaveQuestLootForPlayer` as well, which follows loot references and
knows both logs.

Nothing about the fight itself, no per-tick narration. `Debug 1` logs the choice, `Debug 2`
adds the reach and target distance.

## What it is not

- **Not an aggressive stance.** It will not fight anything the log does not ask for; that is
  what the companion's own strategies and the player's pull are for.
- **Not a levelling or grinding tool.** Elites, dungeons and battlegrounds are out.
- **Not a substitute for playing together.** Reach beyond about 30 yards means fights the
  player is not part of, which is fine for trash and bad for anything that adds.
- **Not a completion mechanism.** The companion earns its own credit by fighting; nothing is
  granted, copied or force-completed.

## Related

- [Roles](companion-roles.md) - what each role runs, and why passive is a stance and not a
  damage setting.
- [Strategy map](companion-strategy-map.md) - every strategy the module may touch.
- [Behaviour review](companion-behaviour-review.md) - the lever hierarchy that put this at
  "one input, then hands off".
- [Distance review](companion-distance-review.md) - why the module does not move companions
  itself, which the leash above still respects.
