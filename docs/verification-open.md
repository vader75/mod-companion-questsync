# Verification still owed

Behaviour that is implemented and reviewed but not yet *observed* in a live session. Each
entry says what to look for, because "I tested it" without a log line is how a regression
survives three builds.

## 1. One whisper per pass, under contention

**Claim.** When two conditions want a whisper in the same pass, only the higher-priority one
is sent (3 = hand-in ready, 2 = work owed, 1 = chatter), and the loser is dropped rather
than queued.

**Why it is unproven.** It has been seen sending the right single line many times, but never
in a pass where a *second, lower-priority* candidate also existed, so the drop path has not
fired in front of a log.

**How to prove it.**

1. Set `CompanionQuestSync.Debug = 3` and `reload config` (live, no restart).
2. Create the state: one companion quest **complete and awaiting hand-in** (that produces a
   priority-3 note) while the same companion still **owes items** on another quest (the nudge
   half of `NudgeForHelp`, priority 2, throttled to 300 s — so allow five minutes).
3. Read `Server.log` for:

   ```
   note for Pally: priority 2 dropped, 3 outranks it ('Could we help each other finish …')
   note for Pally: sending priority 3
   Ilyrin whispered: When we get a chance, could we stop by …
   ```

   Two candidates, one whisper. That trio is the proof.
4. Put `Debug` back to `2`; at 3 the log is chatty by design.

**If the drop line never appears** while both conditions are known to hold, the fault is in
`NudgeForHelp`'s 300-second throttle (it may be suppressing the second candidate before
`Note()` ever sees it) rather than in the selection rule — check the nudge throttle first.

## 2. Quest hunt starts a fight, and the stance does not take it back

**Claim.** With `QuestHunt` on (realm or per companion), a companion whose own log still owes a
kill or a drop-only quest item picks that creature up within the reach, says so once, fights it,
and is not pulled back to passive by the engagement policy mid-fight.

**Why it is unproven.** The gates and the AI hand-off are covered by source contracts, but the
lease that protects a hunt from `Engage: mine` has never been watched across a real two-second
pass boundary.

**How to prove it.**

1. `CompanionQuestSync.Debug = 1`, `reload config`, and set the companion's **Hunt** to `On`
   with **Reach: 25**.
2. Park the player out of combat, grouped, at 20-25 yards from a creature the companion still
   owes credit for, with **Engage** set to `mine`.
3. Read `Server.log` for one line per engagement:

   ```
   [CompanionQuestSync] Vorrin hunts Razormane Scout (3242) for a quest, 19 yd
   ```

   and the companion's one whisper: `'Razormane Scout' is carrying what my quest asks for - I am
   going to take it.`
4. Confirm the companion is *not* dropped back to passive: it should keep fighting until the mob
   dies or the owner moves out of leash. A hunt cancelled within ~2 s points at
   `HuntHoldsEngage`/`g_huntLease`, not at the targeting.
5. Negative cases worth one attempt each: a quest giver that is not a required kill (must be
   ignored), an instance (nothing hunted), `Engage: never` (nothing hunted), and a creature more
   than four levels up (ignored).

## 3. Chain lookahead names a step the player can walk to

**Claim.** After a hand-in whose chain continues, the companion names the next quest, its giver
and the direction, and the distance it gives matches the giver's real position.

**Why it is unproven.** `starter_quests` lookups and the ahead/behind maths are covered by source
contracts and a unit-level check of the chain pick, but the whisper has never been read next to a
map pin for the same giver.

**How to prove it.**

1. `CompanionQuestSync.Debug = 1` and hand a mid-chain quest in with the companion.
2. Expect one whisper of the form `That closes '<done>'. '<next>' waits with <giver>, about 40
   yards behind us. Shall we?`, and no second line for the same hand-in.
3. Stand still, open the map: the next quest's giver should be in the direction named. Direction
   is only ahead/behind on purpose - a left/right answer was removed because one axis reads
   backwards, so do not file "it said behind but the NPC is to my left" as a defect.
4. `ChainLookahead = 0` must silence it without a restart.

## Note on other whispers

`Finished '<quest>' - that pin can go`, the gather/catch-up lines and the quest hunt's "I am
going to take it" bypass the note queue on purpose: they are one-off events tied to something the player just caused, not standing
conditions that would repeat every pass. If chat ever feels noisy again, the place to look is
this list of direct `SayToOwner` call sites, not the queue.
