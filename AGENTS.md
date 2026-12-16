# Working on mod-companion-questsync

**Project of record: this repository.** `docs/state-of-play.md` is the handover page — read it
first; `README.md` carries install, command reference, the config table and the test commands.
Roles/gear/talents/strategies are described in `docs/companion-roles.md`.

## Where to edit

- Edit **here**. Never in a clone that lives inside a realm tree (git-ignored there) and never
  in the build tree (`<acore-root>/modules/mod-companion-questsync`). Pull those two; do not
  copy files between them.
- Refresh the build tree from this clone:
  `scripts/install-to-server.sh <acore-root>`

## Tests — all must pass before a commit

```sh
python -B -m unittest discover -s tests      # all green; the count lives in the runs, do not trust prose counts
python -B addon/CompanionSync/test_parse.py  # payload parsing, 15 cases
python -B tests/lua_sandbox.py               # both Lua files load and answer
```

The Lua-backed tests (`lua_sandbox.py`, cards, layout, pins, sandbox, transport) need the `lupa`
module in the interpreter that runs the tests: `python -m pip install lupa`. The realm's
`D:/Applications/Tools/python` ships without pip, so use the harness python for the suite.

Most of the suite is **source-contract** tests: they read `src/mod_companion_questsync.cpp` as
text and assert the shape of a function. A behaviour change needs the matching assertion updated
in the same commit, and a new rule needs a new test in the file that already covers that area.

## SQL — never assume a schema

A bad column name is not a failed lookup in AzerothCore: `DatabaseWorkerPool::Query` treats a
query error as fatal and aborts the process, so one wrong join takes the realm down with players
online (`Unknown column 'c.id1' in 'on clause'`, 18 Dec 2026, mid-session). Probe
`information_schema` once for anything a core version could rename - `CreatureEntryColumn()` is
the pattern, `id` on current cores and `id1` on the older pooled-spawn layout - and pick the
column from the answer. `tests/test_creature_entry_column.py` forbids the literal coming back.

## Playerbots API notes

Two that cost a build: `PlayerbotAI::HandleCommand` returns **void** here (call it, then report
handled yourself - `x && ai->HandleCommand(...)` will not compile), and
`Player::GetReqKillOrCastCurrentCount` returns **uint16** (use `std::min<uint32>`). When a build
fails, read `logs/build-<stamp>.log` in the realm project: the pipeline prints only the project
name, never the error.

## Build, stage, deploy

Full ladder, including the `rc.exe` `MSB6003` trap and the "prove the change is in the binary"
step: `docs/state-of-play.md` → *Flows, in the order they run*. In short: install-to-server →
`touch` the changed `.cpp` → `cmake --build <build-dir>` → grep the built exe for a string the
change emits → stage a copy in `<staging-dir>/builds/`. Deploying needs the user's word;
the worldserver is started and stopped through the portal, never by signalling it.

## Docs ship with the code

A behaviour change updates the README tables and the matching `docs/*.md` in the same commit —
commands from the `ChatCommandTable`, defaults from the shipped `.conf.dist`, never an argument
shape a handler does not accept.
