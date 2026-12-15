# Companion banter

Occasional unprompted whispers about the adventure the player and the companion are having
together - "that's 5 quests finished together", "from Westfall to Redridge, my feet have
opinions", "you've stood still for 6 minutes, planning something grand or lost again?". The
point is that companions notice things and remember them, so they read as intelligent
company rather than a quest log with a mouth.

## How a line is made

Every line is built in the module (`src/CompanionBanter.inc`) from facts the module already
knows. No model invents a placement, creature, count or promise:

| Fact | Where it comes from |
| --- | --- |
| Quests finished together | the sync pass's completed count (`report.completed`) |
| Zones seen, current and previous zone | `GetZoneId()` sampled every 5 s, with `ZoneName()` |
| Deaths, idle minutes, yards travelled | owner state sampled every 5 s (teleports ignored) |
| Times lost and rejoined | companion separated >120 yd or another map |
| Level and level-ups | owner level high-water mark since the session started |
| Minutes together, hour of day | session start time and local time |

Templates carry placeholders (`{quests}`, `{zone}`, `{mins}`, ...) and requirements
(`BQ_QUESTS2`, `BQ_MINS45`, ...) so a line only appears when its facts are true. There are
six categories - milestones, geography, habits, self, time, callbacks - and the last six
templates and last three categories are remembered so a session never loops on one joke.

Companion voice (`CompanionQuestSync.Voice.Enable = 1`) rewords a banter line with a
dedicated *banter prompt*: the companion's steady manner and race/class quirk, one short
in-character line, no "fact - quip" tail (the line is already the quip), the same
"no new facts / no insults" rules and the same reply validator. On any failure the template
sentence is spoken instead. Banter works fully with the voice layer off.

## When it speaks

- Only when the lane is clear: owner and speaker alive, neither in combat, not in a trade,
  same map within 80 yards, no pass note, no waiting whisper, no voice rewrite in flight,
  and no whisper to that owner in the last 90 seconds.
- A per-owner slot every 4-9 minutes by default (`Banter.MinGapSeconds` /
  `Banter.MaxGapSeconds`), with a 70 % chance to speak (`Banter.ChancePercent`) so skipped
  slots keep the rhythm irregular.
- At most two lines per owner in any rolling fifteen minutes (`Banter.MaxPer15Min`).
- With several companions the speaker rotates, so each keeps its own manner.
- The line goes through `SayToOwner` like every other whisper, so the 45-second lane, the
  repeat latch, the multi-companion name prefix and the `Debug = 2` log
  (`... banter: <name> quips: <line>`) all apply.

## Configuration

| Key | Default | What it does |
| --- | --- | --- |
| `CompanionQuestSync.Banter.Enable` | `1` | Turns ambient banter on. |
| `CompanionQuestSync.Banter.MinGapSeconds` | `240` | Shortest gap between slots (120-3600). |
| `CompanionQuestSync.Banter.MaxGapSeconds` | `540` | Longest gap between slots (min-7200). |
| `CompanionQuestSync.Banter.ChancePercent` | `70` | Chance a due slot speaks (0-100). |
| `CompanionQuestSync.Banter.MaxPer15Min` | `2` | Most lines per owner per rolling 15 minutes (1-8). |

All keys are read on boot and `.reload config`. The ledger is session-scoped in memory and
is erased when the owner logs out.
