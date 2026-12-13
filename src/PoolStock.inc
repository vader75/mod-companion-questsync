// Included by the world module after the pool picker and the custody helpers.
//
// Pool stock: the bodies a player may claim are AddClass characters an operator has
// explicitly reserved as `free` in cq_companion_custody. That reservation is the whole
// point - the account type deliberately means nothing on its own, because an AddClass
// character can also be an ordinary alt, and a claim must never rest on a guess.
//
// The consequence, on a realm that was just provisioned, is a pool that is full of
// bodies and empty of stock: the addon reports nothing available and every claim is
// refused with "no verified free body for that race and class". Filling that in by hand
// is a SQL exercise per body, so with CompanionQuestSync.PoolAutoStock on the module
// writes the reservations itself - from the same eligibility rules the picker already
// applies, and only for bodies nothing else has touched.
//
// What it will never do:
//
//   - touch a body that already has a custody row, in any state, including one an
//     operator reserved by hand (the row is the authority once it exists);
//   - take a body with a binding, a guild or a group, or one that is online or sitting
//     in a login prompt;
//   - take a Death Knight, or anything above level one (a levelled body has a history);
//   - strike a body listed by the legacy allocator's tables, the AuctionHouseBot
//     account or guid.
//
// Every row it writes says so in reviewed_by, so an audit years later can still tell
// automatic stock from stock somebody checked.
namespace
{
    /// The audit trail is the row: `reviewed_by` names the rule that admitted the body.
    char const* const kAutoStockReviewedBy = "auto-stock: AddClass level-1 body, offline, unbound";

    std::chrono::steady_clock::time_point g_stockNextTry;

    bool AutoStockOn()
    {
        return g_cfg.poolAutoStock && g_custodyReady;
    }

    /// The bodies this pass would reserve, as a WHERE clause over `characters c`. Built
    /// once so the count and the insert cannot drift apart.
    std::string AutoStockEligibleClause(std::string const& accounts)
    {
        return " FROM characters c WHERE c.account IN (" + accounts + ") "
            "AND c.level = 1 AND c.class <> " + std::to_string(uint32(CLASS_DEATH_KNIGHT)) + " "
            "AND c.online = 0 AND c.at_login = 0 "
            "AND NOT EXISTS (SELECT 1 FROM cq_companion_custody x WHERE x.bot_guid = c.guid) "
            "AND NOT EXISTS (SELECT 1 FROM cq_bindings b WHERE b.bot_guid = c.guid) "
            "AND NOT EXISTS (SELECT 1 FROM guild_member gm WHERE gm.guid = c.guid) "
            "AND NOT EXISTS (SELECT 1 FROM group_member gr WHERE gr.memberGuid = c.guid) " +
            ForeignCustodyClause("c.guid") +
            fmt::format(" AND c.guid <> {} AND c.account <> {}",
                sConfigMgr->GetOption<uint32>("AuctionHouseBot.GUID", 0),
                sConfigMgr->GetOption<uint32>("AuctionHouseBot.Account", 0));
    }

    /// Free stock the picker would offer right now.
    uint32 FreeStockCount()
    {
        if (QueryResult row = CharacterDatabase.Query(
                "SELECT COUNT(*) FROM cq_companion_custody WHERE module = 'cq' AND state = 'free' "
                "AND owner_guid = 0"))
            return row->Fetch()[0].Get<uint32>();

        return 0;
    }

    /// What a realm with an empty pool should do about it, or nothing at all.
    ///
    /// The first thing a new realm hits is an empty pool with hundreds of bodies behind it,
    /// and "the pool is empty" is not an answer - it is the start of one. So: when automatic
    /// stocking is off and there is free stock nowhere, name the eligible count and the one
    /// line that fixes it, once at boot and again wherever a player is told the pool is
    /// empty. It stays silent when there is genuinely nothing to stock, because a hint that
    /// fires on a realm with no AddClass bodies is noise, not help.
    std::string PoolAdvice()
    {
        if (!g_custodyReady || g_cfg.poolAutoStock || FreeStockCount())
            return {};

        std::string const accounts = AddClassAccountCsv();
        if (accounts.empty())
            return "no AddClass accounts are registered in playerbots_account_type, so there is nothing to stock";

        uint32 eligible = 0;
        if (QueryResult row = CharacterDatabase.Query("SELECT COUNT(*)" + AutoStockEligibleClause(accounts)))
            eligible = row->Fetch()[0].Get<uint32>();

        if (!eligible)
            return {};

        return fmt::format("{} eligible level-one body(ies) are waiting to be reserved - set "
                           "CompanionQuestSync.PoolAutoStock = 1 to stock them automatically, or insert their "
                           "cq_companion_custody rows by hand (docs/companion-custody.md)", eligible);
    }

    /// Reserve every eligible body that nothing has reserved yet. Idempotent: a second
    /// call reserves nothing, because its own rows now exist.
    ///
    /// Throttled because it is called from the paths a player can hammer (the pool card,
    /// a refused claim); `force` is for the boot pass and the pool command, where the
    /// answer is about to be shown to somebody.
    uint32 StockPool(bool force)
    {
        if (!AutoStockOn())
            return 0;

        auto const now = std::chrono::steady_clock::now();
        if (!force && now < g_stockNextTry)
            return 0;

        g_stockNextTry = now + std::chrono::seconds(30);

        std::string const accounts = AddClassAccountCsv();
        if (accounts.empty())
            return 0;

        std::string const clause = AutoStockEligibleClause(accounts);
        uint32 eligible = 0;
        if (QueryResult row = CharacterDatabase.Query("SELECT COUNT(*)" + clause))
            eligible = row->Fetch()[0].Get<uint32>();

        if (!eligible)
            return 0;

        std::string reviewed = kAutoStockReviewedBy;
        CharacterDatabase.EscapeString(reviewed);

        CharacterDatabase.DirectExecute(
            "INSERT INTO cq_companion_custody "
            "(bot_guid, module, body_account, body_name, owner_guid, state, tracking, reviewed_by) "
            "SELECT c.guid, 'cq', c.account, c.name, 0, 'free', 0, '" + reviewed + "'" + clause);

        // Read back rather than trust the statement: the table's CHECK constraint is the
        // only thing standing between a bad rule and stock a player can claim.
        uint32 stocked = 0;
        if (QueryResult row = CharacterDatabase.Query(
                fmt::format("SELECT COUNT(*) FROM cq_companion_custody WHERE module = 'cq' "
                            "AND state = 'free' AND owner_guid = 0 AND reviewed_by = '{}'", reviewed)))
            stocked = row->Fetch()[0].Get<uint32>();

        LOG_INFO("server.loading", "[CompanionQuestSync] pool auto-stock: reserved {} free body(ies); {} automatic row(s) now in stock",
                 eligible, stocked);
        return eligible;
    }
}
