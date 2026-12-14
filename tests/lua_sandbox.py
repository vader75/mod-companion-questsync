"""Run the addon's Lua outside the client, against a stub WoW API.

The client hides addon errors well enough that "the button is not there" cost hours.
This loads Core.lua then UI.lua exactly as the client does - same `...` arguments, same
shared G table - and reports the first runtime error with its line number.

    python tests/lua_sandbox.py
"""
from __future__ import annotations

import sys
from pathlib import Path

from lupa import LuaRuntime

ADDON = Path(__file__).resolve().parent.parent / "addon" / "CompanionSync"

STUB = r"""
local function make_stub()
    local stub = { _shown = false, _scripts = {} }
    local mt = {
        __index = function(t, k)
            if k == "IsShown" then return function(self) return self._shown end end
            if k == "Show" then return function(self) self._shown = true end end
            if k == "Hide" then return function(self) self._shown = false end end
            if k == "SetText" then return function(self, value) self._text = value end end
            if k == "GetText" then return function(self) return self._text end end
            -- width as the client would measure it: the height the string was set at, per character
            if k == "GetStringWidth" then
                return function(self)
                    local size = rawget(self, "fontSize") or 12
                    return #tostring(rawget(self, "_text") or "") * size * 0.55
                end
            end
            if k == "SetFont" then return function(self, _, size) rawset(self, "fontSize", size) end end
            if k == "GetFont" then return function(self) return "Fonts\\FRIZQT__.TTF", rawget(self, "fontSize") or 12, "" end end
            if k == "SetScript" then return function(self, kind, fn) self._scripts[kind] = fn; _FRAME_SCRIPTS[kind] = fn end end
            if k == "GetScript" then return function(self, kind) return self._scripts[kind] end end
            if k == "GetFontString" then
                return function(self) local font = rawget(self, "_font"); if not font then font = make_stub(); rawset(self, "_font", font) end; return font end
            end
            if k == "SetFrameStrata" then return function(self, value) self._strata = value end end
            -- enabled state is part of what the card promises, so the harness has to keep it.
            -- Stored in the "enabled" field itself, because that is how the tests read a control.
            if k == "Enable" then return function(self) rawset(self, "enabled", true) end end
            if k == "Disable" then return function(self) rawset(self, "enabled", false) end end
            if k == "IsEnabled" then return function(self) return rawget(self, "enabled") ~= false end end
            if k == "EnableMouse" then return function(self, on) rawset(self, "mouseEnabled", on and true or false) end end
            -- GetFrameLevel is a number in the client; a stub must not hand back a table where the
            -- addon does arithmetic
            if k == "GetFrameLevel" then return function(self) return rawget(self, "frameLevel") or 1 end end
            return function(...) return make_stub() end
        end,
        __newindex = function(t, k, v) rawset(t, k, v) end,
        __call = function(self, ...) return make_stub() end,
        __tostring = function() return "stub" end,
    }
    setmetatable(stub, mt)
    stub.UnregisterEvent = function() end
    stub.RegisterEvent = function() end
    stub.IsEventRegistered = function() return true end
    return stub
end

_CREATED = {}
_FRAME_SCRIPTS = {}
CHAT_COMMANDS = {}
unpack = table.unpack
UIParent = make_stub()
Minimap = make_stub()
DEFAULT_CHAT_FRAME = make_stub()
GameTooltip = make_stub()
GameTooltip.lines = {}
GameTooltip.AddLine = function(self, text) self.lines[#self.lines + 1] = text end
GameTooltip.SetOwner = function(self) self.lines = {} end
GameTooltip.Show = function(self) end
GameTooltip.Hide = function(self) self.lines = {} end
SlashCmdList = {}
StaticPopupDialogs = {}
StaticPopup_Show = function() return make_stub() end
UIParent.GetName = function() return "UIParent" end
Minimap.GetWidth = function() return 140 end
Minimap.GetHeight = function() return 140 end
GameFontNormal = make_stub()
GameFontNormalSmall = make_stub()
GameFontHighlightSmall = make_stub()
UIDropDownMenu_SetWidth = function() end
UIDropDownMenu_Initialize = function() end
UIDropDownMenu_AddButton = function() end
UIDropDownMenu_SetText = function() end
CreateFrame = function(kind, name, parent, template)
    local item = make_stub()
    item._kind, item._name, item._parent = kind, name, parent
    _CREATED[#_CREATED + 1] = item
    if name then _G[name] = item end
    return item
end
SendChatMessage = function(command, channel) CHAT_COMMANDS[#CHAT_COMMANDS + 1] = command end
GetLocale = function() return "enUS" end
UnitName = function() return "Pilot" end
UnitClass = function() return "Paladin", "PALADIN" end
GetRealmName = function() return "Test Realm - Local" end
time = function() return 100 end
GetTime = function() return 100 end
"""

CHAT_SINK = r"""
MESSAGES = {}
local real = DEFAULT_CHAT_FRAME
DEFAULT_CHAT_FRAME = {
    AddMessage = function(_, text) MESSAGES[#MESSAGES + 1] = tostring(text) end,
}
"""


def main() -> int:
    addon_name = "CompanionSync"
    lua = LuaRuntime(unpack_returned_tuples=True)
    lua.execute(STUB)
    lua.execute(CHAT_SINK)

    # the shared addon table every file in the TOC receives as the second vararg
    g = lua.table()
    lua.globals().G_SHARED = g

    for name in ("Version.lua", "Core.lua", "UI.lua"):
        source = (ADDON / name).read_text(encoding="utf-8")
        try:
            lua.execute(source, addon_name, g)
            if name == "Core.lua":
                lua.execute("CORE_SYSTEM_EVENT = _FRAME_SCRIPTS.OnEvent")
            print(f"PASS  {name} loaded")
        except Exception as exc:  # noqa: BLE001 - any Lua error is the point
            print(f"FAIL  {name}")
            print(f"      {exc}")
            return 1

    # what the file registered, measured rather than assumed
    report = lua.eval("""function()
        local out = {}
        out.launcher = CompanionSyncLauncher and "created" or "nil"
        out.slash = SlashCmdList["COMPANIONSYNC"] and "registered" or "missing"
        out.toggle = (G_SHARED and G_SHARED.Toggle) and "defined" or "missing"
        out.messages = #MESSAGES
        return out
    end""")
    r = report()
    print(f"launcher={r['launcher']} slash={r['slash']} toggle={r['toggle']} chat_lines={r['messages']}")
    if r["launcher"] == "created" and r["slash"] == "registered":
        print("PASS  the addon would build its button and answer /csync")
        # Exercise the real system-message handler from Core.lua. The rendering
        # callback is replaced here because the sandbox has no real client frames.
        lua.execute('''
            G_SHARED.OnCompanionsChanged, G_SHARED.OnReadinessChanged = nil, nil
            local event = CORE_SYSTEM_EVENT
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics Angren=201|Bryn=012|Invalid=290")
            local tactics = G_SHARED.CombatTactics
            assert(tactics.Angren.tank == 2 and tactics.Angren.gap == 0 and tactics.Angren.flank == 1)
            assert(tactics.Bryn.tank == 0 and tactics.Bryn.gap == 1 and tactics.Bryn.flank == 2)
            assert(tactics.Invalid == nil)
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics Angren=000")
            assert(G_SHARED.CombatTactics.Bryn == nil and G_SHARED.CombatTactics.Angren.tank == 0)
            -- the realm row leads the line: words, because the realm's gap answer has a state
            -- ("Free" - charge left alone) that no companion digit expresses
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics realm=On,Off,Free|Angren=000|Bryn=012")
            local realm = G_SHARED.CombatTacticsRealm
            assert(realm.tank == "On" and realm.gap == "Off" and realm.flank == "Free")
            assert(G_SHARED.CombatTactics.Bryn.gap == 1)
            -- an older server sends no realm row at all: the card falls back, it does not guess
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics Angren=012")
            assert(G_SHARED.CombatTacticsRealm == nil and G_SHARED.CombatTactics.Angren.flank == 2)
        ''')
        print("PASS  server-confirmed combat tactics payloads applied")
        # The hunt line carries the mode, the reach that applies and the stored value, so a
        # card can say "Default" and "Realm" instead of inventing numbers it did not receive.
        lua.execute("""
            local event = CORE_SYSTEM_EVENT
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt realm=On,40|Angren=2,25,25|Bryn=0,40,0")
            local hunt = G_SHARED.QuestHunt
            assert(hunt.Angren.mode == 2 and hunt.Angren.reach == 25 and hunt.Angren.stored == 25)
            assert(hunt.Bryn.mode == 0 and hunt.Bryn.reach == 40 and hunt.Bryn.stored == 0)
            assert(G_SHARED.QuestHuntRealm.mode == "On" and G_SHARED.QuestHuntRealm.reach == 40)
            assert(G_SHARED.QuestHuntAvailable == true)
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt none")
            assert(next(G_SHARED.QuestHunt) == nil and G_SHARED.QuestHuntRealm == nil)
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt unavailable")
            assert(next(G_SHARED.QuestHunt) == nil and G_SHARED.QuestHuntAvailable == false)
        """)
        print("PASS  quest hunt payloads applied, unavailable is not a list")
        # The Options line carries the realm's own values beside each companion's digits, so a
        # row can say "Default - the realm runs Every refusal" without guessing at it. A digit
        # of 0 is inheritance; anything else is that companion's own answer.
        lua.execute("""
            local event = CORE_SYSTEM_EVENT
            local G = G_SHARED
            event(nil, "CHAT_MSG_SYSTEM",
                  "CSYNC|Options realm=2,1,1,1,0|Angren=0,0,2,0,1,loose|Bryn=0,0,0,1,0,-")
            assert(G.OptionsAvailable == true)
            assert(G.OptionsRealm.whispers == 2 and G.OptionsRealm.handin == 1)
            assert(G.OptionsRealm.produce == 1 and G.OptionsRealm.mail == 0)

            local whispers, handin = G.OptionRows[1], G.OptionRows[2]
            local produce, formation = G.OptionRows[3], G.OptionRows[6]

            local value, inherited = G.OptionState("Angren", whispers)
            assert(value == nil and inherited == true)
            assert(G.OptionLabel(whispers, value) == "Default")
            assert(G.OptionRealmLabel(whispers) == "Every refusal")
            assert(G.OptionRealmLabel(handin) == "Native")

            local digit, own = G.OptionState("Angren", produce)
            assert(digit == 2 and own == false and G.OptionLabel(produce, digit) == "On")
            local mail = G.OptionRows[5]
            assert(G.OptionState("Angren", mail) == 1)
            assert(G.OptionRealmLabel(mail) == "Off")

            local preset, presetOwn = G.OptionState("Angren", formation)
            assert(preset == "loose" and presetOwn == false)
            local brynPreset, brynInherited = G.OptionState("Bryn", formation)
            assert(brynPreset == nil and brynInherited == true)

            -- the cycle runs through the table and wraps back to Default
            assert(G.OptionNext(handin, "Bryn").word == "native")
            assert(G.OptionNext(formation, "Angren").word == "spread")
            assert(G.OptionNext(produce, "Angren").word == "off")
            assert(G.OptionNext(whispers, "Bryn").word == "quiet")
            assert(G.OptionOverrides("Angren") == 3 and G.OptionOverrides("Bryn") == 1)

            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Options unavailable")
            assert(G.OptionsAvailable == false and next(G.Options) == nil)
        """)
        print("PASS  options payload applied, every Default names the realm value")
        # Build real card controls and exercise each chip through its registered OnClick handler.
        lua.execute("""
            local event = CORE_SYSTEM_EVENT
            local G = G_SHARED
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Comp sync 3: Angren,1,1,32,4,og,110|Bryn,9,2,32,2,o,105|Vesna,5,1,40,2,og,110")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Roles Angren=tank/joined|Bryn=healer/auto")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics realm=Off,Off,Free|Angren=201|Bryn=012")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt realm=On,30|Angren=2,25,25|Bryn=0,30,0")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Options realm=2,1,1,1,0|Angren=0,0,2,0,1,loose|Bryn=0,0,0,1,0,-")
            G.Toggle()
            G.Refresh()
            G.Refresh()
            assert(G.Roles.Angren == "tank" and G.Roles.Bryn == "healer")
            assert(G.QuestHunt.Angren.mode == 2)
            assert(G.Options.Angren.produce == 2)
            G.lastServerLineAt = time()
            local card = nil
            for _, f in ipairs(_CREATED) do
                if rawget(f, "chips") then card = f break end
            end
            assert(card and #card.chips == 12)
            local expected = {
                -- role is not here: it cannot be applied on the spot, so its chip opens a list
                hunt = ".companionsync hunt Angren default",
                reach = ".companionsync hunt reach Angren 30",
                handin = ".companionsync options Angren handin native",
                mail = ".companionsync options Angren mail default",
                produce = ".companionsync options Angren produce off",
                engage = ".companionsync engage Angren never",
                whispers = ".companionsync options Angren whispers quiet",
                formation = ".companionsync options Angren formation spread",
                tank = ".companionsync tactics Angren tank default",
                gap = ".companionsync tactics Angren gap off",
                flank = ".companionsync tactics Angren flank on",
            }
            for _, chip in ipairs(card.chips) do
                if chip.rowId ~= "role" then
                    local click = chip:GetScript("OnClick")
                    assert(click, "chip has no click handler: " .. chip.rowId)
                    click(chip, "LeftButton")
                    assert(CHAT_COMMANDS[#CHAT_COMMANDS] == expected[chip.rowId],
                           chip.rowId .. " emitted " .. tostring(CHAT_COMMANDS[#CHAT_COMMANDS]))
                    for _, f in ipairs(_CREATED) do
                        assert(not ((f._strata == "FULLSCREEN_DIALOG" or f._strata == "TOOLTIP") and f:IsShown()),
                               "chip opened a popup: " .. tostring(chip.rowId))
                    end
                end
            end
            assert(#CHAT_COMMANDS == 11)

            -- the one chip that must not answer on the spot: a role lands out of combat, so it
            -- offers the whole ladder instead of stepping to a guess
            local roleChip
            for _, chip in ipairs(card.chips) do if chip.rowId == "role" then roleChip = chip end end
            roleChip:GetScript("OnClick")(roleChip, "LeftButton")
            assert(#CHAT_COMMANDS == 11, "the role chip sent a command instead of opening its list")
            assert(card.roleMenu and card.roleMenu:IsShown(), "the role list did not open")
            local warriorRows = {}
            for _, row in ipairs(card.roleMenu.rows) do
                if row:IsShown() then warriorRows[row.slotRole] = row end
            end
            assert(warriorRows.tank and warriorRows.tank.enabled, "the warrior's list is wrong")
            assert(not warriorRows.healer, "a warrior was offered healer")
            card.roleMenu:Hide()
            -- Replacing protocol lines repaints stored values; clicks above did not mutate the displayed state.
            local huntChip, reachChip, gapChip
            for _, chip in ipairs(card.chips) do
                if chip.rowId == "hunt" then huntChip = chip end
                if chip.rowId == "reach" then reachChip = chip end
                if chip.rowId == "gap" then gapChip = chip end
            end
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt realm=On,40|Angren=1,40,40")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics realm=On,Off,Free|Angren=020")
            G.Refresh()
            assert(huntChip.caption:GetText():find("Hunt", 1, true), huntChip.caption:GetText())
            assert(huntChip.value:GetText() == "Off", huntChip.value:GetText())
            assert(reachChip.value:GetText() == "40y", reachChip.value:GetText())
            assert(gapChip.value:GetText() == "When safe", gapChip.value:GetText())
            -- An older server may omit realm rows; stored values still paint.
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt Angren=2,40,40")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics Angren=020")
            G.Refresh()
            assert(huntChip.value:GetText() == "On", huntChip.value:GetText())
            assert(gapChip.value:GetText() == "When safe", gapChip.value:GetText())

            -- A roles line with no "/policy" segment means auto: the chip must be usable and say so,
            -- not sit greyed out. That is the shape the server sends for every untouched companion.
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Roles Angren=tank|Bryn=healer")
            G.Refresh()
            local engageChip
            for _, chip in ipairs(card.chips) do
                if chip.rowId == "engage" then engageChip = chip end
            end
            assert(engageChip.enabled, "engage chip greyed out on a policy-less roles line")
            assert(engageChip.value:GetText() == "auto", engageChip.value:GetText())

            -- A chip with nothing behind it names the line it is waiting for instead of a bare
            -- "Unavailable", so a grey chip is a sentence, not a puzzle.
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt unavailable")
            G.Refresh()
            assert(huntChip.value:GetText():find("waiting for the hunt line", 1, true), huntChip.value:GetText())
            assert(huntChip.enabled == false, "hunt chip still enabled; value=" .. tostring(huntChip.value:GetText()))

            -- A priest cannot tank: the server would queue the switch and then report that it could
            -- not establish it. The chip must flag the stored role, offer the next role the class
            -- can carry, and mark the two melee tactics and the warrior's gap closers as unusable.
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Roles Vesna=tank")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics realm=On,Off,Free|Vesna=012")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt realm=On,30|Vesna=0,30,0")
            G.Refresh()
            local card2
            for _, f in ipairs(_CREATED) do
                local who = rawget(f, "companion")
                if rawget(f, "chips") and type(who) == "table" and who.name == "Vesna" then card2 = f end
            end
            assert(card2, "no card for the priest")
            local byId = {}
            for _, chip in ipairs(card2.chips) do byId[chip.rowId] = chip end

            assert(byId.role.value:GetText() == "tank", tostring(byId.role.value:GetText()))
            assert(byId.role.caption:GetText() == "Role", byId.role.caption:GetText())
            local why = card2.whyText:GetText()
            -- an unfit role is an advisory, not a refusal: it is fixable in one click
            assert(why:find("Worth knowing: Role - no tank tree for a Priest", 1, true), why)

            -- and a role the class CAN carry must produce no sentence at all. `fits and nil or text`
            -- always yields text in Lua, which is how every valid role got flagged n/a in 2.15.0.
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Roles Vesna=auto")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics realm=On,Off,Free|Vesna=012")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt realm=On,30|Vesna=0,30,0")
            G.Refresh()
            why = card2.whyText:GetText()
            assert(not why:find("Role -", 1, true), "a valid role was flagged: " .. why)
            assert(byId.role.enabled and byId.role.value:GetText() == "auto", byId.role.value:GetText())
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Roles Vesna=tank")
            assert(byId.role.enabled, "a role the player can move off must stay clickable")
            -- A role cannot be applied on the spot, so the chip opens the class's own ladder instead
            -- of cycling blind: one click, every answer it can carry visible, the current one marked.
            local roleChipOpen = byId.role
            local before = #CHAT_COMMANDS
            byId.role:GetScript("OnClick")(byId.role, "LeftButton")
            assert(#CHAT_COMMANDS == before, "opening the role list must not send anything")
            local menu = card2.roleMenu
            assert(menu and menu:IsShown(), "the role chip did not open its list")
            local offered = {}
            for _, row in ipairs(menu.rows) do
                if row:IsShown() then offered[row.slotRole] = row end
            end
            assert(offered.healer and offered.dps and offered.support and offered.auto,
                   "the priest's list is incomplete")
            for _, row in ipairs({ offered.auto, offered.healer, offered.dps, offered.support }) do
                local text = row.label and row.label:GetText() or ""
                assert(text ~= "", "a row drew no text - the list would show as an empty box")
            end
            assert(offered.healer.enabled and offered.healer.sendRole == "healer", "healer is not offerable")
            -- the stored role a priest cannot carry is shown, greyed, and cannot be sent
            assert(offered.tank, "the stored role must still be visible")
            assert(offered.tank.enabled == false, "a priest was offered tank again")
            assert(offered.tank.sendRole == "", "a refused role was made clickable")
            local quiet = #CHAT_COMMANDS
            offered.tank:GetScript("OnClick")(offered.tank, "LeftButton")
            assert(#CHAT_COMMANDS == quiet, "clicking the greyed role sent it anyway")

            -- every row sends exactly itself, once. A queued change has no business stepping, so
            -- each answer the list shows must be the answer the server is asked for.
            for _, role in ipairs({ "auto", "healer", "dps", "support" }) do
                G.RoleLockAt = {}          -- a choice holds the chip for 5s; the next pick clears it
                roleChipOpen:GetScript("OnClick")(roleChipOpen, "LeftButton")
                local row = nil
                for _, candidate in ipairs(menu.rows) do
                    if candidate:IsShown() and candidate.slotRole == role then row = candidate end
                end
                assert(row, "the priest was not offered " .. role)
                local sent = #CHAT_COMMANDS
                row:GetScript("OnClick")(row, "LeftButton")
                assert(#CHAT_COMMANDS == sent + 1, role .. " sent nothing")
                assert(CHAT_COMMANDS[#CHAT_COMMANDS] == ".companionsync role Vesna " .. role,
                       role .. " sent " .. tostring(CHAT_COMMANDS[#CHAT_COMMANDS]))
                assert(not menu:IsShown(), "the role list stayed open after choosing " .. role)
                assert(not menu.catcher:IsShown(), "the click catcher stayed up after a choice")
            end

            assert(byId.gap.enabled == false, "gap closers offered to a priest")
            assert(byId.gap.caption:GetText() == "Gap Closers", byId.gap.caption:GetText())
            assert(byId.gap.value:GetText() == "Off", "a chip that cannot apply keeps its answer: " .. byId.gap.value:GetText())
            assert(byId.tank.enabled == false and byId.flank.enabled == false)
            -- one sentence names the inert chips and the reason, and a chip's own label carries no
            -- flag at all - that was the part that made the row unreadable
            assert(why:find("Gap Closers", 1, true) and why:find("Charge", 1, true), why)
            assert(why:find("Tank First", 1, true) and why:find("Guard Flanks", 1, true), why)
            assert(not byId.tank.caption:GetText():find("n/a", 1, true), byId.tank.caption:GetText())

            -- dependencies, not just class gates: reach is a property of a hunt, so with Hunt off
            -- it is inert; tank-first is only read for a tank or auto role.
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt realm=On,30|Vesna=1,30,0")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Roles Vesna=healer")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics realm=On,Off,Free|Vesna=012")
            G.Refresh()
            assert(byId.reach.enabled == false, "reach is set while the hunt is off")
            assert(byId.reach.value:GetText() == "30y", byId.reach.value:GetText())
            assert(card2.whyText:GetText():find("hunt is off", 1, true), card2.whyText:GetText())
            assert(byId.tank.enabled == false, "tank first set for a healer")
            assert(card2.whyText:GetText():find("tank or auto role only", 1, true), card2.whyText:GetText())
            assert(byId.engage.enabled, "engage greyed out for a priest")
            -- options and hunt are class-independent and stay usable
            assert(byId.mail.enabled and byId.hunt.enabled)

            -- Every unusable chip must explain itself on hover, and a disabled Button cannot be
            -- relied on for mouse events: the overlay takes the pointer exactly while the chip is
            -- unusable and hands it back when the chip can be clicked.
            assert(byId.gap.hover and byId.gap.hover.mouseEnabled == true, "disabled chip has no hover surface")
            byId.gap.hover:GetScript("OnEnter")()
            local tip = table.concat(GameTooltip.lines, " | ")
            assert(tip:find("Disabled - a warrior's Charge only", 1, true), tip)
            assert(tip:find("Nothing to set here", 1, true), tip)
            assert(byId.mail.hover.mouseEnabled == false, "a usable chip kept the overlay's pointer")
            assert(byId.role.hover.mouseEnabled == false, "the flagged role chip should still be clickable")

            -- full labels, not clipped ones: the font steps down until the string is inside the
            -- chip, and "Every refusal" is the longest answer the rows have to carry
            -- the fit rule itself: a string too wide for its slot steps down until it fits, and
            -- stops at the legibility floor rather than vanishing
            local probe = CreateFrame("Frame"):CreateFontString(nil, "OVERLAY")
            G._FitText(probe, "Every refusal", 70, 12, 9)
            assert(probe.fontSize < 12, "the fit rule did not scale a long string")
            assert(probe:GetStringWidth() <= 70, "a scaled string still overflows")
            G._FitText(probe, "On", 70, 12, 9)
            assert(probe.fontSize == 12, "a short string was needlessly shrunk")

            -- and no chip carries text wider than the slot it sits in
            for _, chip in ipairs(card2.chips) do
                assert(chip.caption.fontSize >= 8 and chip.caption.fontSize <= 10, chip.rowLabel)
                assert(chip.value.fontSize >= 9 and chip.value.fontSize <= 12, chip.value:GetText())
                assert(chip.value:GetStringWidth() <= chip.rowWidth - 16 + 0.01,
                       chip.rowLabel .. ": " .. chip.value:GetText() .. " overflows its chip")
                assert(chip.caption:GetStringWidth() <= chip.rowWidth - 14 + 0.01,
                       chip.rowLabel .. " overflows its chip")
            end

            -- a role below the talent gate is behaviour only, and the card must say that rather
            -- than let a player read "nothing happened" as a refusal
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Specs Vesna=Shadow>Holy@10!low")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Roles Vesna=healer")
            G.Refresh()
            assert(card2.whyText:GetText():find("behaviour only - the Holy tree needs level 10", 1, true),
                   card2.whyText:GetText())

            -- a companion whose class the payload has not carried yet must never be cycled as a
            -- warrior: that is what walked a priest into "role Sellin tank", refused as unsupported
            local unknown = G._RolesFor({ classId = nil })
            assert(unknown[1] == "auto" and unknown[2] == "dps",
                   "an unknown class picked the ladder " .. tostring(unknown[2]))
            -- a dismissed companion used to arrive with class 0, so its card offered no healer at
            -- all; 0 has to read as "not known", never as a class
            local zero = G._RolesFor({ classId = 0 })
            assert(zero[1] == "auto" and zero[2] == "dps", "class 0 picked a class ladder")
            local priest = G._RolesFor({ classId = 5 })
            assert(priest[2] == "healer", "a priest's ladder starts on " .. tostring(priest[2]))
            local warrior = G._RolesFor({ classId = 1 })
            assert(warrior[2] == "tank", "a warrior's ladder starts on " .. tostring(warrior[2]))
            G.Toggle()
        """)
        print("PASS  two cards paint from payloads; 11 chips answer once, Role opens its list; no popup")
        print("PASS  protocol refresh repaints Hunt, Reach and Gap; legacy no-realm payload paints")
        return 0
    print("FAIL  the addon loads but does not finish registering")
    return 1


if __name__ == "__main__":
    sys.exit(main())
