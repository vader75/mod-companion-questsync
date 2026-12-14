# Companion card settings

Every setting is a chip on the card. One left-click advances one step and sends its command immediately; chips repaint only from the latest server protocol line. No flyout or apply step is used. The role chip is protected by a five-second per-companion lock.

| Chip | Command | What changes |
| --- | --- | --- |
| Role | `.companionsync role <name> <auto|tank|healer|dps|support>` | Role |
| Hunt | `.companionsync hunt <name> <default|off|on>` | Quest hunting |
| Reach | `.companionsync hunt reach <name> <0|15|25|30|40|50>` | Hunt radius; 0 inherits realm reach |
| Hand-in | `.companionsync options <name> <option.key> <word>` | Hand-in policy |
| Mail | `.companionsync options <name> <option.key> <word>` | Mail policy |
| Craft | `.companionsync options <name> <option.key> <word>` | Quiet craft |
| Engage | `.companionsync engage <name> <auto|mine|joined|never>` | Engagement policy |
| Whispers | `.companionsync options <name> <option.key> <word>` | Message policy |
| Formation | `.companionsync options <name> <option.key> <word>` | Formation preset when supported |
| Tank First | `.companionsync tactics <name> tank <default|off|on>` | Wait for the tank |
| Gap Closers | `.companionsync tactics <name> gap <default|off|safe>` | Warrior gap closers |
| Guard Flanks | `.companionsync tactics <name> flank <default|off|on>` | Flank behaviour |

The six chips in each captioned row fit inside the 616px padded card width. Inherited answers show the realm's actual value with a small `realm` tag; own answers are brighter; unavailable answers are disabled. Old servers without realm rows still paint the stored answer and use the legacy fallback.

The bottom strip holds status, Choose supply, Take / Craft, Refresh, the housekeeping `⋯` menu (Map, Train, Teach skills, Level, Untrack, Release), and Summon/Dismiss. The roster tabs retain their state dots. The header retains quest/bag status, profession tracks, supplies, and Collect delivery.

| Verification | Contract |
| --- | --- |
| `test_layout_contract.py` | Twelve chips, two rows, within card bounds; no All orders panel |
| `test_roles_contract.py` | Role sends immediately and locks for five seconds; panel wiring is absent |
| `lua_sandbox.py` | Exact click commands, server-confirmed repaint, hidden popups, legacy no-realm fallback |
