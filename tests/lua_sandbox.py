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
            if k == "SetScript" then return function(self, kind, fn) self._scripts[kind] = fn; _FRAME_SCRIPTS[kind] = fn end end
            if k == "GetScript" then return function(self, kind) return self._scripts[kind] end end
            if k == "GetFontString" then
                return function(self) local font = rawget(self, "_font"); if not font then font = make_stub(); rawset(self, "_font", font) end; return font end
            end
            if k == "SetFrameStrata" then return function(self, value) self._strata = value end end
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

    for name in ("Core.lua", "UI.lua"):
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
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Comp sync 2: Angren,1,1,32,4,og,110|Bryn,9,2,32,2,o,105")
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
                role = ".companionsync role Angren healer",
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
                local click = chip:GetScript("OnClick")
                assert(click, "chip has no click handler: " .. chip.rowId)
                click(chip, "LeftButton")
                assert(CHAT_COMMANDS[#CHAT_COMMANDS] == expected[chip.rowId],
                       chip.rowId .. " emitted " .. tostring(CHAT_COMMANDS[#CHAT_COMMANDS]))
                for _, f in ipairs(_CREATED) do
                    assert(not (f._strata == "FULLSCREEN_DIALOG" and f:IsShown()),
                           "chip opened a popup: " .. tostring(chip.rowId))
                end
            end
            assert(#CHAT_COMMANDS == 12)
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
            assert(huntChip:GetText():find("Hunt  Off", 1, true), huntChip:GetText())
            assert(reachChip:GetText():find("Reach  40y", 1, true), reachChip:GetText())
            assert(gapChip:GetText():find("Gap Closers  When safe", 1, true), gapChip:GetText())
            -- An older server may omit realm rows; stored values still paint.
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Hunt Angren=2,40,40")
            event(nil, "CHAT_MSG_SYSTEM", "CSYNC|Tactics Angren=020")
            G.Refresh()
            assert(huntChip:GetText():find("Hunt  On", 1, true), huntChip:GetText())
            assert(gapChip:GetText():find("Gap Closers  When safe", 1, true), gapChip:GetText())
            G.Toggle()
        """)
        print("PASS  two cards paint from payloads; all 12 chip commands exact; no popup opened")
        print("PASS  protocol refresh repaints Hunt, Reach and Gap; legacy no-realm payload paints")
        return 0
    print("FAIL  the addon loads but does not finish registering")
    return 1


if __name__ == "__main__":
    sys.exit(main())
