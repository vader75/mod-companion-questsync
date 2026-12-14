# The companion card, regrouped

2.13.0 re-lays the card around one question - *what will this companion do?* - instead of growing a
button per feature. The options work in 2.12.0 added six per-companion answers to a card that was
already a grid of fifteen controls; six more would have been a wall of small buttons whose current
value you had to hover to read.

## What changed

| Before | Now | Why |
| --- | --- | --- |
| One button per setting, spread over three rows | Two **captioned** rows of chips - *What it should do*, *How it behaves* - that report the value and open the panel on that row | A setting you cannot read is a setting you have to click to discover; the captions say what the two rows have in common |
| Six-row **Options** flyout, separate from the rest | **All orders** panel: thirteen answers in three groups (what it should do / how it behaves / how it fights) | One place for every answer; a new setting costs a row, not a button and 22px of card |
| `Tank First`, `Gap Closers`, `Guard Flanks` as three buttons | The same three rows inside the panel, under *In a fight* | Same answers, one group |
| `Map`, `Train`, `Teach skills`, `Level`, `Untrack`, `Release`: six buttons | One **⋯** menu in the bottom-right corner | These are clicked monthly; the card is for what changes while you play |
| Role chosen then applied by an adjacent **Apply** button | Role row stages it (`tank > dps`), **Apply role** sits in the panel footer with the window countdown | The two-step decision stays two-step, without a second button on the card |
| No roster-level status | A dot on each roster tab: class colour in the world, amber for attention, red for dead | Four companions are readable without opening four cards |
| `Options ·N` | **All orders ·N ›** | The badge counts every answer the companion owns, not just the six options |
| `SUPPLIES` dropdown, `Take / Craft`, `Refresh supplies` stacked over two loose lines, `Summon` up in the header | One **errands strip** along the bottom: the status line, then `Choose supply - Take / Craft - Refresh`, with **⋯** and **Summon / Dismiss** at its right end | The bottom of the card is where the errand lives; the header belongs to who the companion is |

## The rule underneath

Every setting is read and written through one table (`ORDER_ROWS` + `OrderState` in `UI.lua`), so the
chip and the panel row cannot drift: a chip is not a second implementation, it is the same question
asked in less space. Every value comes from the last protocol line the server sent - never from the
click - so a value that failed to store shows what is actually in force on the next refresh.

Colour is the inheritance signal: grey = the realm answers, a small slate `realm` word on the chip
says so outright, gold/white = this companion's own answer, dimmed = not available yet. Each chip
prints the value that is actually in force - the realm's, when it inherits - so nothing on the card
reads as "Default" and stops there.

## What the tests pin

| Test | Pins |
| --- | --- |
| `test_layout_contract.py::test_the_chip_rows_fit_the_card` | Both chip rows fit the card's padding, and the `All orders` anchor agrees with the arithmetic |
| `test_roles_contract.py::test_choosing_a_role_only_stages_it` | `StageRole` never sends; `ApplyRole` sends and refuses in combat |
| `test_roles_contract.py::test_the_apply_row_counts_the_window_down` | The panel footer names the staged role, the seconds left and disables itself |
| `test_quest_hunt_contract.py::test_the_card_reports_hunt_and_its_reach` | Hunt and reach are rows in the one table; the label comes from the payload |
| `test_strategy_contract.py::test_the_card_offers_quiet` | Quiet is a cycle helper, not a button of its own |
| `lua_sandbox.py` | Two live cards paint twice over from payloads alone - chips, badge, dots, panel |
| `test_companion_layout.py` | Reorder the roster, click `⋯` then `Train`, and the command still names the selected companion |

## Uniform, to the last row

2.13.0 first left two asymmetries. Both are closed in the same release:

| Gap | Closed by |
| --- | --- |
| `Tank First`, `Gap Closers`, `Guard Flanks` and the two hunt rows could say **Default** without naming what the realm runs - their payload carried no realm row | The `Tactics` line now leads with `realm=On,Off,Off` and the `Hunt` line with `realm=On,30`, so all thirteen rows name the realm when they inherit |
| The chips printed the word **Default**, which reads as "no answer" | A chip prints what the companion will actually do - the realm's own value when it inherits, in grey - while the panel keeps the answer itself and names the realm beside it |

Words, not digits, in the two new realm rows: the realm's gap answer has a fourth state - charge
left alone, when `SuppressGapClosers` is off - that no companion digit expresses. An older server
sends no realm row and the card falls back to the bare word rather than inventing one.

## What the card says, in one place

| Row | Inherited shows | Named realm |
| --- | --- | --- |
| Role | `auto` | - |
| Hunt / Hunt reach | `Default` / `Realm` | `On`/`Off`, `30y` |
| Hand-in, Mail, Whispers, Craft, Trades, Formation | `Default` | the realm's value for that key |
| Engage | `auto` | - |
| Tank First, Gap Closers, Guard Flanks | `Default` | `On`/`Off`, `Off`/`Free`/`When safe` |
