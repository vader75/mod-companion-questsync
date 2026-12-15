# Companion voice (experimental)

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
characters, begins with a protected prefix, loses the single-quoted quest/item names the
original had, or is less than a quarter of the original's length. The prompt includes one
worked example and asks for digits (`3`, not `three`): measured against `qwen2.5:3b` on the
build machine, the rules alone let the model drop quoted names and answer the line instead,
while the example kept the quoted names and the next action.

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
