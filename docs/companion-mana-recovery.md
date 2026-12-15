# Companion mana recovery

A companion that uses mana sits down to drink as soon as it drops below the
Playerbots high-mana threshold (65%), and stays seated for the whole recovery.
On a questing companion that reads as endless sitting between pulls.

## Why the sit is long

`mod-playerbots` handles food and drink for bots in
`src/Ai/Base/Actions/FoodActions.cpp`. With the `food` bot cheat on - the
shipped `Playerbots.BotCheats = "food,taxi,raid"` - both Eat and Drink skip
items and run `StartFoodCheatRecovery()`:

- It stops the bot, sits it and adds Graccu's Mince Meat Fruitcake (spell
  25990): 5% health and mana per second, 20 seconds.
- It computes the wait from the missing pools (2 s ticks, plus a 2 s buffer,
  capped at 20 s) and returns that as the action duration. Playerbots' AI is
  blocked for that whole duration, so the companion is not just seated, it is
  also not following or acting until the timer lapses.

The scheduled amount is honest against the aura, but on a caster companion
that is a 10-20 second idle after many fights, every fight. The ordinary
remedy inside Playerbots is realm-wide (`Playerbots.BotCheats` adding `mana`,
or moving the thresholds) and would change every bot on the realm, random
bots included.

## The option

`CompanionQuestSync.ManaRegenPercent` (default `0`, clamped 0-100) lets the
module do the rest recovery for its own bound companions:

- Each second, while a bound companion is alive, out of combat (owner too),
  not in a battleground, not on a taxi, not teleporting, not in a vehicle,
  not casting, and using **mana** as its active power, the module restores
  that percentage of its maximum mana - while it sits or stands still beside
  the owner. A companion running along with its owner is left alone.
- When mana and health are both full, and the companion is seated on a
  food/drink aura (a real rest, not merely mirroring the owner's own sit), the
  module stands it up and clears the leftover action duration, so it follows
  and fights again at once instead of waiting out the timer.
- `0` disables the option completely: nothing is touched and Playerbots'
  drink-and-wait behaviour is exactly as before.

The food cheat aura still runs alongside the boost (5%/s on top of the
option), and the companion still sits briefly before the rest ends. At `10`
(a recommended starting point for a realm) a companion seated at 65% mana is
full in a couple of seconds instead of sitting 7-20 seconds.

This is a realm balance choice, so it stays a `CompanionQuestSync.*` conf key
rather than a per-companion card chip (see
[the options review](companion-options-review.md)): it changes how quickly a
companion regains a resource, which belongs to the operator, not to the
companion's card. It is read on boot and on `.reload config`.

## Notes

- The module never touches Playerbots' conf and never removes or adds cheat
  bits. With `Playerbots.BotCheats` missing `food`, companions have no drink
  sit to shorten, but a standing-still companion still recovers at this rate.
- Healing is not boosted; health keeps following the game and Playerbots' own
  recovery. A companion that is still eating for health is not stood up early.
- Only companions bound to an online owner are considered; random bots are
  untouched.
- The mana is applied with `SetPower(POWER_MANA, ...)` in one-second steps and
  clamped to the pool maximum, so it cannot exceed the body's own mana cap.
