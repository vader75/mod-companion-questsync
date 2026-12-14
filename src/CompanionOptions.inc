// Included by the world module after the companion/ownership helpers.
//
// Per-companion options: the four switches the Options panel on a companion's card writes,
// plus that companion's own distance preset. They exist because these settings vary between
// companions on one realm - a tank that leads and a healer that keeps its distance, a
// companion you want to hand its quests in on its own and one you want to walk to the ender
// yourself - while the realm still needs one default for everyone.
//
// The rule that keeps the card honest: every value here is **0 = inherit the realm setting**,
// otherwise the config's own value + 1. So a companion can always reproduce exactly what the
// conf says, and the addon never has to guess what "Default" means - the payload carries the
// realm row beside the stored digits.
//
// One migration: sql/companion-options.sql. Without it the realm default still governs every
// companion and the card shows "Options unavailable" rather than a control that does nothing.
namespace
{
    // Digit places in cq_companion_custody.options. Base 4, so a value can hold the config's
    // whole range (0-2) plus "inherit".
    enum : uint16
    {
        kWhisperPlace = 1,
        kHandInPlace  = 4,
        kProducePlace = 16,
        kTradePlace   = 64,
        kMailPlace    = 256,
    };

    std::atomic<int> g_optionsColumn{ 0 };

    bool CompanionOptionColumnsPresent()
    {
        int state = g_optionsColumn.load();
        if (state)
            return state > 0;

        QueryResult row = CharacterDatabase.Query(
            "SELECT COUNT(*) FROM information_schema.columns WHERE table_schema = DATABASE() "
            "AND table_name = 'cq_companion_custody' AND column_name IN ('formation', 'options')");
        state = row && row->Fetch()[0].Get<uint64>() >= 2 ? 1 : -1;
        g_optionsColumn = state;
        if (state < 0)
            LOG_WARN("server.loading", "[CompanionQuestSync] cq_companion_custody has no formation/options "
                                       "column; every companion stays on the realm default until "
                                       "sql/companion-options.sql is imported");
        return state > 0;
    }

    struct CompanionOptionRule
    {
        std::string formation;   // "" inherits the party preset (and through it the conf)
        uint16 packed = 0;       // five base-4 digits, 0 = inherit
    };

    uint16 OptionDigit(uint16 packed, uint16 place)
    {
        return packed / place % 4;
    }

    /// Reading the custody row on every whisper decision would put a query in the quest loop -
    /// NotifyRefusal alone runs per quest per pass - so the rule is memoised briefly. Every write
    /// through this module clears it, so the card and the next pass cannot disagree; only a row
    /// edited by hand elsewhere waits out the window.
    struct CachedCompanionOptions
    {
        CompanionOptionRule rule;
        uint32 expires = 0;
    };

    std::unordered_map<uint32, CachedCompanionOptions> g_optionsCache;
    uint32 constexpr kOptionsCacheSeconds = 30;

    void ForgetCompanionOptions(uint32 botGuid)
    {
        g_optionsCache.erase(botGuid);
    }

    CompanionOptionRule CompanionOptionsFor(uint32 botGuid)
    {
        CompanionOptionRule rule;
        if (!CompanionOptionColumnsPresent())
            return rule;

        uint32 const now = static_cast<uint32>(time(nullptr));
        auto const cached = g_optionsCache.find(botGuid);
        if (cached != g_optionsCache.end() && now < cached->second.expires)
            return cached->second.rule;

        QueryResult row = CharacterDatabase.Query(
            "SELECT formation, options FROM cq_companion_custody WHERE bot_guid = {} AND module = 'cq' LIMIT 1",
            botGuid);
        if (row)
        {
            Field* field = row->Fetch();
            if (!field[0].IsNull())
                rule.formation = field[0].Get<std::string>();
            if (!field[1].IsNull())
                rule.packed = field[1].Get<uint16>();
        }

        g_optionsCache[botGuid] = { rule, now + kOptionsCacheSeconds };
        return rule;
    }

    /// A stored digit, resolved against the realm setting. The clamp is not decoration: a conf
    /// value outside the documented range would otherwise read as "every other refusal".
    uint8 ResolvedLevel(uint16 packed, uint16 place, uint32 realm, uint8 maxValue)
    {
        uint16 const digit = OptionDigit(packed, place);
        if (digit)
            return uint8(std::min<uint16>(digit - 1, maxValue));
        return uint8(std::min<uint32>(realm, maxValue));
    }

    uint8 EffectiveWhisperLevel(uint32 botGuid)
    {
        return ResolvedLevel(CompanionOptionsFor(botGuid).packed, kWhisperPlace, g_cfg.notifySkipped, 2);
    }

    uint8 EffectiveHandInMode(uint32 botGuid)
    {
        return ResolvedLevel(CompanionOptionsFor(botGuid).packed, kHandInPlace, g_cfg.handInMode, 2);
    }

    bool ResolvedSwitch(uint16 packed, uint16 place, bool realm)
    {
        uint16 const digit = OptionDigit(packed, place);
        return digit ? digit == 2 : realm;
    }

    bool EffectiveAutoProduce(uint32 botGuid)
    {
        return ResolvedSwitch(CompanionOptionsFor(botGuid).packed, kProducePlace, g_cfg.autoProduce);
    }

    bool EffectiveAutoTrade(uint32 botGuid)
    {
        return ResolvedSwitch(CompanionOptionsFor(botGuid).packed, kTradePlace, g_cfg.autoTrade);
    }

    bool EffectiveMailHome(uint32 botGuid)
    {
        return ResolvedSwitch(CompanionOptionsFor(botGuid).packed, kMailPlace, g_cfg.mailHome);
    }

    /// Distance: a companion's own preset wins, then the party preset the header sets, then the
    /// conf. An unreadable stored value is simply ignored rather than obeyed.
    std::string CompanionFormation(Player* owner, Player* bot)
    {
        if (bot)
        {
            std::string const stored = FormationPreset(FormationLower(CompanionOptionsFor(bot->GetGUID().GetCounter())
                                                                          .formation));
            if (!stored.empty())
                return stored;
        }
        return owner ? FormationFor(owner) : std::string("auto");
    }

    /// Writes one digit. The arithmetic form leaves the other digits alone, so two cards edited
    /// in the same second cannot overwrite each other's choices.
    bool SetCompanionOption(uint32 ownerGuid, uint32 botGuid, uint16 place, uint8 digit)
    {
        if (!CompanionOptionColumnsPresent() || !HasCurrentCustody(ownerGuid, botGuid, false) || digit > 3)
            return false;

        CharacterDatabase.DirectExecute(
            "UPDATE cq_companion_custody SET options = options - MOD(FLOOR(options / {}), 4) * {} + {} * {} "
            "WHERE bot_guid = {} AND owner_guid = {} AND module = 'cq' AND state = 'owned'",
            place, place, digit, place, botGuid, ownerGuid);
        ForgetCompanionOptions(botGuid);

        QueryResult row = CharacterDatabase.Query(
            "SELECT options FROM cq_companion_custody WHERE bot_guid = {} AND owner_guid = {} "
            "AND module = 'cq' AND state = 'owned'", botGuid, ownerGuid);
        return row && OptionDigit(row->Fetch()[0].Get<uint16>(), place) == digit;
    }

    /// An empty preset clears the companion's own choice; the party preset takes over again.
    bool SetCompanionFormation(uint32 ownerGuid, uint32 botGuid, std::string const& preset)
    {
        if (!CompanionOptionColumnsPresent() || !HasCurrentCustody(ownerGuid, botGuid, false))
            return false;

        CharacterDatabase.DirectExecute(
            "UPDATE cq_companion_custody SET formation = '{}' WHERE bot_guid = {} AND owner_guid = {} "
            "AND module = 'cq' AND state = 'owned'", preset, botGuid, ownerGuid);
        ForgetCompanionOptions(botGuid);

        QueryResult row = CharacterDatabase.Query(
            "SELECT formation FROM cq_companion_custody WHERE bot_guid = {} AND owner_guid = {} "
            "AND module = 'cq' AND state = 'owned'", botGuid, ownerGuid);
        if (!row)
            return false;

        Field* field = row->Fetch();
        std::string const stored = field[0].IsNull() ? std::string() : field[0].Get<std::string>();
        return stored == preset;
    }

    /// The stored digit a word asks for, or -1 when this key does not take that word. `default`
    /// is the same answer everywhere, so it is handled first and always means "inherit".
    int OptionDigitFromWord(uint16 place, std::string const& word)
    {
        if (word == "default")
            return 0;

        if (place == kWhisperPlace)
        {
            if (word == "quiet")
                return 1;
            if (word == "structural" || word == "locks")
                return 2;
            if (word == "every" || word == "all")
                return 3;
            return -1;
        }

        if (place == kHandInPlace)
        {
            if (word == "off")
                return 1;
            if (word == "native")
                return 2;
            if (word == "reminder" || word == "lead")
                return 3;
            return -1;
        }

        if (word == "off")
            return 1;
        if (word == "on")
            return 2;
        return -1;
    }

    /// What this key accepts, for the command's own refusal message.
    char const* OptionWords(uint16 place)
    {
        if (place == kWhisperPlace)
            return "default|quiet|structural|every";
        if (place == kHandInPlace)
            return "default|off|native|reminder";
        return "default|off|on";
    }

    /// `Options realm=2,1,1,1,0|Vorrin=0,0,0,0,0,-` - the realm's own values first, because that
    /// is what every digit of 0 resolves to. The last field is the distance preset, `-` meaning
    /// "follows the party preset".
    void SendCompanionOptions(Player* owner, uint32 ownerGuid)
    {
        if (!owner || !owner->GetSession())
            return;

        if (!CompanionOptionColumnsPresent())
        {
            SendProtocolLine(owner, "Options unavailable");
            return;
        }

        std::string const realm = fmt::format("{},{},{},{},{}", std::min<uint32>(g_cfg.notifySkipped, 2),
                                              std::min<uint32>(g_cfg.handInMode, 2), g_cfg.autoProduce ? 1 : 0,
                                              g_cfg.autoTrade ? 1 : 0, g_cfg.mailHome ? 1 : 0);
        std::string payload = "realm=" + realm;

        std::vector<uint32> bots;
        if (!FindCompanions(ownerGuid, bots) || bots.empty())
        {
            SendProtocolLine(owner, "Options " + payload + "|none");
            return;
        }

        for (uint32 const guid : bots)
        {
            std::string const name = CompanionNameFor(guid);
            if (name.empty() || name.find_first_of("|=") != std::string::npos)
                continue;

            CompanionOptionRule const rule = CompanionOptionsFor(guid);
            payload += fmt::format("|{}={},{},{},{},{},{}", name, OptionDigit(rule.packed, kWhisperPlace),
                                   OptionDigit(rule.packed, kHandInPlace), OptionDigit(rule.packed, kProducePlace),
                                   OptionDigit(rule.packed, kTradePlace), OptionDigit(rule.packed, kMailPlace),
                                   rule.formation.empty() ? std::string("-") : rule.formation);
        }

        SendProtocolLine(owner, "Options " + payload);
    }

    /// One line for `.companionsync inspect`: which answer a companion is actually governed by,
    /// and whether it came from the companion or the realm.
    std::string CompanionOptionsSummary(uint32 ownerGuid, uint32 botGuid)
    {
        CompanionOptionRule const rule = CompanionOptionsFor(botGuid);
        auto const word = [](bool on, char const* when) { return on ? std::string(when) : std::string("off"); };

        static char const* kWhisperWords[] = { "quiet", "class locks", "every refusal" };
        static char const* kHandInWords[] = { "off", "native", "native+lead" };

        std::string const whispers = kWhisperWords[std::min<uint8>(EffectiveWhisperLevel(botGuid), 2)];
        std::string const handin = kHandInWords[std::min<uint8>(EffectiveHandInMode(botGuid), 2)];

        std::string out = fmt::format("options: whispers {}, hand-in {}, produce {}, trades {}, mail {}, formation {}",
                                      whispers, handin, word(EffectiveAutoProduce(botGuid), "on"),
                                      word(EffectiveAutoTrade(botGuid), "on"), word(EffectiveMailHome(botGuid), "on"),
                                      CompanionFormation(FindCompanionPlayer(ownerGuid), FindCompanionPlayer(botGuid)));

        // say which of them the player chose, since a card that inherited everything looks
        // exactly like a card somebody set to match the realm
        uint8 mine = 0;
        for (uint16 const place : { kWhisperPlace, kHandInPlace, kProducePlace, kTradePlace, kMailPlace })
            if (OptionDigit(rule.packed, place))
                ++mine;
        if (!mine && rule.formation.empty())
            out += " (all realm)";
        else
            out += fmt::format(" ({} chosen here{})", mine ? std::to_string(mine) : std::string("0"),
                               rule.formation.empty() ? "" : ", formation");
        return out;
    }
}
