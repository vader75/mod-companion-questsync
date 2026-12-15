# Companion voice

An optional language-model layer that rewords a companion's whisper in its own voice before
the player hears it. It is **display-only**: the model is handed the sentence the module has
already built from game state, and may only reword it. Every failure falls back to the original
sentence untouched.

## What it changes

Nothing about quest sync, hand-ins, roles, trades or map pins. The only change is the wording
of the whispers that already go through `SayToOwner` (`src/mod_companion_questsync.cpp`):

```
say -> SayToOwner -> voice queue -> worker thread (Ollama /api/generate) -> world tick ->
       SayToOwner(voiced=true) -> the same 45 s rate limit, fairness queue and staleness checks
```

The whisper is held for the model's reply (usually well under the 45-second per-owner gap) and
then continues through the normal path. If the model is unreachable, slow (`Voice.TimeoutMs`)
or produces something unacceptable, the original sentence is spoken instead.

## What the model never sees or changes

| Line | Why |
|---|---|
| `Finished '<quest>' - that pin can go.` | Clears the CompanionPins map pin; matched by prefix |
| `CSYNC|...` system lines | Addon wire protocol; never passed through `SayToOwner` |
| Live trade-window instructions (`tradeNoticeId`) | The player is looking at a trade window and needs the exact next action |
| Replies to explicit `.companionsync` commands | Already the answer the player asked for |
| `I caught my ...` / `I took up ...` | Profession catch-up news that rides the vital lane |

A reply is rejected (and the original spoken) when it is empty, has a newline, is over 320
characters, begins with a protected prefix, loses or renames any single-quoted quest/item
name the original had, invents a new single-quoted name, drops any number the original had,
or is less than a quarter of the original's length. `Voice.Style` picks the voice:

- `lively` (default) keeps the module's own sentence almost intact and appends one short
  playful tail after a dash, so whispers read like friendly reminders with a bit of cheek.
  Each companion gets a steady manner - one of twelve characters (dry wit, playful, dramatic,
  fussy worrywart, sassy smart-aleck, long-suffering martyr, and so on) plus one race or
  class quirk (a grumbling dwarf, a theatrical blood elf, a pet-obsessed hunter, a morally
  dubious warlock) - all chosen from its name and guid so it stays the same companion from
  session to session. The nudge flavour rotates per whisper through twelve shape-and-tone
  prompts (playful reminder, mock-serious nudge, stage-whisper aside, mock-dramatic epic
  narration, pretend-betrayed complaint, sly sassy roast, victory speech, ...). The model is
  told never to insult or demean the player (an affectionate roast of their habits - getting
  lost, taking their time, hoarding loot - is allowed), never to mention the manner or the
  instructions, and never to add a fact - no creature, place, item, quest, number, reward or
  promise that is not already in the message. A reply that contains an outright insult
  (idiot, stupid, useless, and similar) is rejected and the original sentence is spoken.
- `loyal` is the original straight, considerate reword with no tail.

Ambient adventure quips (`docs/companion-banter.md`) use a separate banter prompt: the same
manner and a short reword with no tail, because the quip itself is already the joke.

The prompt includes one worked example and, for lines that carry them, a `MUST KEEP` line
listing the quoted names and numbers. Measured against `qwen2.5:3b` on the build machine:
free rewording with jokes kept only 2 of 5 samples fact-true, while the lively pattern
(factual part intact + quip tail) kept 8 of 8, which is why the lively style does not let
the model rewrite the facts interactively.

## Running without Ollama

The voice layer is entirely optional. The module ships with `CompanionQuestSync.Voice.Enable = 0`,
so a realm that never installs Ollama never starts a worker thread, never opens a socket and
never waits on the model - companions speak the module's own sentences and every other feature
(quest sync, hand-ins, pins, trades) is untouched. Building worldserver needs nothing from
Ollama either: the HTTP client is Boost.Beast, already part of the core build.

If the layer is switched on but Ollama is absent, stopped, or the model is not pulled, the
worker's request fails (connection refused) or times out and the original sentence is delivered
instead - the world thread is never blocked and nothing errors out. The portal reports the
situation as its own state (`off`, `down`, `missing`, `unconfigured`) with a one-line advice
telling the operator to start Ollama, pull the model, or leave the voice layer off; the dashboard
keeps the realm's online ring untouched by the optional AI service, and `Start all` logs a skip
reason instead of failing or waiting on the model. The realm's own `ci/tools/write-confs.py`
only pins `Voice.Enable = 1` when Ollama answers with the configured model at deploy time,
otherwise it leaves the voice off so a machine without AI runs exactly like one with it.

## Configuration

All keys live in `configs/modules/mod_companion_questsync.conf` and are read on boot and
`.reload config`.

| Key | Default | What it does |
| --- | --- | --- |
| `CompanionQuestSync.Voice.Enable` | `0` | Turns the layer on. Off by default. |
| `CompanionQuestSync.Voice.Endpoint` | `http://127.0.0.1:11434` | Ollama base URL (plain HTTP only). |
| `CompanionQuestSync.Voice.Model` | `qwen2.5:3b` | Model tag Ollama serves. |
| `CompanionQuestSync.Voice.TimeoutMs` | `3000` | Per-request timeout, 250-15000 ms. |
| `CompanionQuestSync.Voice.KeepAlive` | `30m` | `keep_alive` sent to Ollama with each request; keeps the model resident while the realm runs. |
| `CompanionQuestSync.Voice.MaxPending` | `4` | Cap on queued + in-flight rewrites (1-16). |
| `CompanionQuestSync.Voice.Style` | `lively` | `lively` = reminder wording with one playful tail (per-companion manner, rotating nudge); `loyal` = straight reword. |

`CompanionQuestSync.Debug = 2` logs each accepted rewrite (`... says: <new> (was: <old>)`) and
each rejected reply.

## Threading and failure rules

- The HTTP call runs on one detached worker thread, started on the first rewrite. It is never
  called on the world thread.
- A rewrite that has not come back within the timeout plus two seconds is abandoned and the
  original is spoken; a late answer is discarded.
- Identical in-flight work for the same companion is not requested twice.
- The portal can load the model with worldserver, warm it and unload it on stop; the module
  itself only sends requests and `keep_alive`. If nothing is loaded, Ollama loads the model on
  the first request, which is why warming it matters for the first whisper.

Measured on the build machine (RTX 2080 Ti, `qwen2.5:3b`): a cold load takes 45-105 s
(portal `Start all` warms it after logins open), a warm rewrite 0.1-0.2 s, and the loaded
model holds 2164 MB of VRAM - released again when the realm stops. A whisper that arrives
while the model is still cold times out at `Voice.TimeoutMs` and keeps the module's own
wording, which is the intended behaviour rather than a stall.

## Portal integration

The portal's **Companion AI** page (admin) shows Ollama reachability and loaded models, edits
the Voice keys, and can load, warm up or unload the model. Portal options control whether the
model is loaded when the realm starts, warmed with a tiny request, and unloaded when the realm
stops.
