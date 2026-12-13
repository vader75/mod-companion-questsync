// Included by the world module after the companion/ownership helpers.
//
// Quest hunt: a companion may start a fight its own quest log still needs instead of
// waiting for the owner to pull. The idea is narrow on purpose - the module only ever
// answers two questions:
//
//   1. What does the log still owe? Creature entries that still need credit, and quest
//      items the companion still lacks (which some creature drops).
//   2. What is close enough to take? A live, unengaged, hostile creature within the
//      hunt's reach, on the companion's own map, holding one of those.
//
// It then makes one AI-shaped request (the AI's own "current target", then its own attack
// action) and leaves everything after "engage that one" to playerbots. It never moves the
// bot, never edits a strategy except to lift the module's own passive hold, and never
// starts a fight in an instance - a pulled pack there is a wipe, not a quest.
namespace
{
    enum class HuntChoice : uint8 { Default, Off, On };

    std::atomic<int> g_huntColumn{ 0 };

    /// Both columns arrive in sql/companion-quest-hunt.sql. Without them the realm default
    /// still works; only the per-companion switch has nothing to read.
    bool QuestHuntColumnsPresent()
    {
        int state = g_huntColumn.load();
        if (state)
            return state > 0;

        QueryResult row = CharacterDatabase.Query(
            "SELECT COUNT(*) FROM information_schema.columns WHERE table_schema = DATABASE() "
            "AND table_name = 'cq_companion_custody' AND column_name IN ('quest_hunt', 'quest_hunt_radius')");
        state = row && row->Fetch()[0].Get<uint64>() >= 2 ? 1 : -1;
        g_huntColumn = state;
        if (state < 0)
            LOG_WARN("server.loading", "[CompanionQuestSync] cq_companion_custody has no quest_hunt column; "
                                       "the per-companion hunt switch stays on the realm default until "
                                       "sql/companion-quest-hunt.sql is imported");
        return state > 0;
    }

    struct HuntRule
    {
        uint8 mode = uint8(HuntChoice::Default);   // 0 inherit the realm setting, 1 off, 2 on
        uint32 radius = 0;                         // 0 inherit the realm reach, else yards
    };

    std::unordered_map<uint32, HuntRule> QuestHuntForOwner(uint32 owner)
    {
        std::unordered_map<uint32, HuntRule> rules;
        if (!QuestHuntColumnsPresent())
            return rules;

        if (auto rows = CharacterDatabase.Query("SELECT bot_guid, quest_hunt, quest_hunt_radius "
                                                "FROM cq_companion_custody WHERE owner_guid = {} AND module = 'cq' "
                                                "AND state = 'owned'", owner))
            do
            {
                Field* row = rows->Fetch();
                rules.emplace(row[0].Get<uint32>(), HuntRule{ row[1].Get<uint8>(), row[2].Get<uint32>() });
            } while (rows->NextRow());

        return rules;
    }

    bool SetCompanionHunt(uint32 owner, uint32 bot, HuntChoice choice)
    {
        if (!QuestHuntColumnsPresent() || !HasCurrentCustody(owner, bot, false))
            return false;

        CharacterDatabase.DirectExecute("UPDATE cq_companion_custody SET quest_hunt = {} "
                                        "WHERE bot_guid = {} AND owner_guid = {} AND module = 'cq' AND state = 'owned'",
                                        uint8(choice), bot, owner);
        auto row = CharacterDatabase.Query("SELECT quest_hunt FROM cq_companion_custody "
                                           "WHERE bot_guid = {} AND owner_guid = {} AND module = 'cq' "
                                           "AND state = 'owned'", bot, owner);
        return row && uint8(row->Fetch()[0].Get<uint8>()) == uint8(choice);
    }

    /// 0 puts the companion back on the realm reach.
    bool SetCompanionHuntRadius(uint32 owner, uint32 bot, uint32 yards)
    {
        if (!QuestHuntColumnsPresent() || !HasCurrentCustody(owner, bot, false))
            return false;
        if (yards && (yards < kQuestHuntRadiusMin || yards > kQuestHuntRadiusMax))
            return false;

        CharacterDatabase.DirectExecute("UPDATE cq_companion_custody SET quest_hunt_radius = {} "
                                        "WHERE bot_guid = {} AND owner_guid = {} AND module = 'cq' AND state = 'owned'",
                                        yards, bot, owner);
        auto row = CharacterDatabase.Query("SELECT quest_hunt_radius FROM cq_companion_custody "
                                           "WHERE bot_guid = {} AND owner_guid = {} AND module = 'cq' "
                                           "AND state = 'owned'", bot, owner);
        return row && row->Fetch()[0].Get<uint32>() == yards;
    }

    uint32 HuntReach(HuntRule const& rule)
    {
        return rule.radius ? std::clamp(rule.radius, kQuestHuntRadiusMin, kQuestHuntRadiusMax)
                           : uint32(g_cfg.questHuntRadius);
    }

    bool HuntWanted(HuntRule const& rule)
    {
        return rule.mode == uint8(HuntChoice::Default) ? g_cfg.questHunt : rule.mode == uint8(HuntChoice::On);
    }

    /// `Hunt Vorrin=2,30|Branros=0` - mode, then the reach in yards that actually applies,
    /// then the stored value so the card can say "realm" instead of inventing a number.
    void SendQuestHunt(Player* owner, uint32 ownerGuid);

    /// The feature exists whenever it is switched on anywhere: per companion, or by the
    /// realm default with no migration imported.
    bool QuestHuntable()
    {
        return QuestHuntColumnsPresent() || g_cfg.questHunt;
    }

    void SendQuestHunt(Player* owner, uint32 ownerGuid)
    {
        if (!owner || !owner->GetSession())
            return;

        if (!QuestHuntable())
        {
            SendProtocolLine(owner, "Hunt unavailable");
            return;
        }

        std::vector<uint32> bots;
        if (!FindCompanions(ownerGuid, bots))
        {
            SendProtocolLine(owner, "Hunt none");
            return;
        }

        auto rules = QuestHuntForOwner(ownerGuid);
        std::string payload;
        for (uint32 guid : bots)
        {
            std::string const name = CompanionNameFor(guid);
            if (name.empty() || name.find_first_of("|=") != std::string::npos)
                continue;

            HuntRule const rule = rules.count(guid) ? rules.at(guid) : HuntRule{};

            if (!payload.empty())
                payload += '|';
            payload += fmt::format("{}={},{},{}", name, uint32(rule.mode), HuntReach(rule), rule.radius);
        }

        SendProtocolLine(owner, "Hunt " + (payload.empty() ? "none" : payload));
    }

    /// A companion's live hunt, so the engagement policy does not smother it a tick later.
    std::unordered_map<uint32, uint32> g_huntLease;   // bot guid -> unix time the hunt is armed until
    std::unordered_map<uint32, uint32> g_huntNextTry; // bot guid -> unix time it may look again
    std::unordered_map<uint64, uint32> g_huntSaid;    // (bot guid << 32 | entry) -> unix time it spoke

    /// Companions come from a pool and guids are reused: a lease or a "already said" stamp
    /// left behind by a released body would silence the next companion that inherits it.
    void PurgeHuntState(uint32 botGuid)
    {
        g_huntLease.erase(botGuid);
        g_huntNextTry.erase(botGuid);

        for (auto it = g_huntSaid.begin(); it != g_huntSaid.end();)
        {
            if (uint32(it->first >> 32) == botGuid)
                it = g_huntSaid.erase(it);
            else
                ++it;
        }
    }

    /// The owner has named a target, so the automatic hunt stands down for this companion.
    /// Its lease is what keeps ApplyEngagement from putting the passive stance straight back.
    void ReleaseHuntLease(uint32 botGuid)
    {
        g_huntLease.erase(botGuid);
    }

    bool HuntHoldsEngage(Player* bot)
    {
        if (!bot)
            return false;

        auto const found = g_huntLease.find(bot->GetGUID().GetCounter());
        if (found == g_huntLease.end())
            return false;

        if (static_cast<uint32>(time(nullptr)) >= found->second)
        {
            g_huntLease.erase(found);
            return false;
        }

        return true;
    }

    /// What one companion's log still owes, in the two shapes a creature can answer.
    struct HuntNeed
    {
        std::unordered_set<uint32> entries;   // creature entries still owed kill credit
        std::unordered_set<uint32> items;     // quest items still short
    };

    HuntNeed CollectHuntNeed(Player* bot)
    {
        HuntNeed need;

        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        {
            uint32 const questId = bot->GetQuestSlotQuestId(slot);
            if (!questId)
                continue;

            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            if (!quest || bot->GetQuestStatus(questId) != QUEST_STATUS_INCOMPLETE)
                continue;

            for (uint8 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
            {
                int32 const entry = quest->RequiredNpcOrGo[i];
                uint32 const count = quest->RequiredNpcOrGoCount[i];
                if (entry <= 0 || !count)
                    continue;                       // game objects and casts are not a fight

                if (bot->GetReqKillOrCastCurrentCount(questId, entry) < count)
                    need.entries.insert(uint32(entry));
            }

            for (uint8 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
            {
                uint32 const item = quest->RequiredItemId[i];
                uint32 const count = quest->RequiredItemCount[i];
                if (!item || !count)
                    continue;

                if (bot->GetItemCount(item) < count)
                    need.items.insert(item);
            }
        }

        return need;
    }

    /// Does this creature answer one of the two questions? Credit is by entry; an item is
    /// answered by whatever the creature's own quest-item list says it can drop.
    bool HuntAnswers(HuntNeed const& need, uint32 entry)
    {
        if (need.entries.count(entry))
            return true;

        if (need.items.empty())
            return false;

        CreatureQuestItemList const* drops = sObjectMgr->GetCreatureQuestItemList(entry);
        if (!drops)
            return false;

        for (uint32 const item : *drops)
            if (need.items.count(item))
                return true;

        return false;
    }

    /// Where the module may start a fight on its own: with the owner, out of combat, in the
    /// open world. Every one of these is a reason not to, not a permission to.
    /// Keep the lease alive while the companion is still fighting what it started.
    ///
    /// The lease is what stops ApplyEngagement from putting the passive stance back. It is
    /// twenty seconds, and the hunt's own gates refuse to look for new prey while a fight is
    /// running - so without this a hunt ended up passive twenty seconds in, mid-kill, and
    /// stood there. That is the "companion will not attack" a player sees.
    void RenewHuntLeaseWhileFighting(Player* bot)
    {
        if (!bot || !bot->IsInCombat())
            return;

        auto const lease = g_huntLease.find(bot->GetGUID().GetCounter());
        if (lease != g_huntLease.end())
            lease->second = static_cast<uint32>(time(nullptr)) + 20;
    }

    bool HuntGatesOpen(Player* owner, Player* bot, float reach)
    {
        if (!owner || !bot || !owner->IsInWorld() || !bot->IsInWorld())
            return false;
        if (!owner->IsAlive() || !bot->IsAlive())
            return false;
        if (bot->GetMap() != owner->GetMap() || !bot->GetMap() || bot->GetMap()->Instanceable() ||
            bot->GetMap()->IsBattlegroundOrArena())
            return false;
        if (!bot->GetGroup() || owner->GetGroup() != bot->GetGroup())
            return false;                        // grouped with the player, or no hunt
        if (bot->IsInCombat() || owner->IsInCombat())
            return false;                        // the fight in front of them comes first
        if (bot->IsInFlight() || bot->IsBeingTeleported() || bot->GetTransport() || bot->GetVehicle())
            return false;
        if (bot->GetTradeData() || owner->GetTradeData() || g_pendingTrade.count(bot->GetGUID().GetCounter()))
            return false;
        if (CompanionEngage(bot->GetGUID().GetCounter()) == "never")
            return false;                        // "never" is the player's answer, not a suggestion
        if (GET_PLAYERBOT_AI(bot) == nullptr)
            return false;

        // It has to stay with the group: a hunt that walks off alone is a lost companion.
        return bot->IsWithinDistInMap(owner, reach + 10.0f);
    }

    bool HuntTargetUsable(Player* owner, Player* bot, HuntNeed const& need, Creature* mob, float reach)
    {
        if (!mob || !mob->IsInWorld() || !mob->IsAlive() || mob->IsInCombat() || mob->IsEngaged() ||
            mob->IsInEvadeMode())
            return false;
        if (!(mob->GetPhaseMask() & bot->GetPhaseMask()))
            return false;
        if (!bot->IsValidAttackTarget(mob) || mob->IsCivilian())
            return false;

        CreatureTemplate const* proto = mob->GetCreatureTemplate();
        if (!proto || proto->type == CREATURE_TYPE_CRITTER || proto->rank == CREATURE_ELITE_WORLDBOSS)
            return false;

        // A giver is not prey - unless the quest genuinely asks for this body, either by
        // credit for the kill or by an item it drops. Testing the entry list alone skipped
        // every giver that also carries a collection item.
        if (mob->IsQuestGiver() && !HuntAnswers(need, mob->GetEntry()))
            return false;

        // Keep to what the companion can actually fight: a skull is not a quest, it is a
        // corpse. The reach is the player's number; this is the module's floor.
        if (mob->GetLevel() > bot->GetLevel() + 4)
            return false;

        return mob->IsWithinDistInMap(bot, reach, true, false, false) && bot->IsWithinLOSInMap(mob);
    }

    /// Why this creature matters to this companion: the quest, and how much of it is left.
    ///
    /// The companion's need is its *own* log, which is what makes it speak up even when the
    /// player has finished the same quest and collected everything - it is saying where its
    /// own copy stands, not second-guessing the player's.
    std::string HuntReason(Player* bot, Creature* mob)
    {
        uint32 const entry = mob->GetEntry();
        std::string const name = mob->GetName();

        for (uint16 slot = 0; slot < MAX_QUEST_LOG_SIZE; ++slot)
        {
            uint32 const questId = bot->GetQuestSlotQuestId(slot);
            if (!questId)
                continue;

            Quest const* quest = sObjectMgr->GetQuestTemplate(questId);
            if (!quest || bot->GetQuestStatus(questId) != QUEST_STATUS_INCOMPLETE)
                continue;

            for (uint8 i = 0; i < QUEST_OBJECTIVES_COUNT; ++i)
            {
                int32 const required = quest->RequiredNpcOrGo[i];
                uint32 const count = quest->RequiredNpcOrGoCount[i];
                if (required <= 0 || !count || uint32(required) != entry)
                    continue;

                // GetReqKillOrCastCurrentCount is uint16 in this core; ask for the wider min.
                uint32 const have = std::min<uint32>(bot->GetReqKillOrCastCurrentCount(questId, entry), count);
                if (have >= count)
                    continue;

                return fmt::format("I still need {} more '{}' to finish '{}'", count - have, name,
                                   quest->GetTitle());
            }

            for (uint8 i = 0; i < QUEST_ITEM_OBJECTIVES_COUNT; ++i)
            {
                uint32 const item = quest->RequiredItemId[i];
                uint32 const count = quest->RequiredItemCount[i];
                if (!item || !count || bot->GetItemCount(item) >= count)
                    continue;

                // it only counts if this creature is one that carries it
                CreatureQuestItemList const* drops = sObjectMgr->GetCreatureQuestItemList(entry);
                if (!drops || std::find(drops->begin(), drops->end(), item) == drops->end())
                    continue;

                return fmt::format("'{}' carries what '{}' still wants from me", name, quest->GetTitle());
            }
        }

        return fmt::format("'{}' still owes my quest log something", name);
    }

    /// One companion, one hunt: pick the nearest creature its log needs and hand it to the
    /// AI. Returns the creature it engaged, or null.
    Creature* HuntFor(Player* owner, Player* bot, float reach)
    {
        uint32 const botGuid = bot->GetGUID().GetCounter();

        uint32 const now = static_cast<uint32>(time(nullptr));
        if (auto const gate = g_huntNextTry.find(botGuid); gate != g_huntNextTry.end() && now < gate->second)
            return nullptr;

        HuntNeed const need = CollectHuntNeed(bot);
        if (need.entries.empty() && need.items.empty())
            return nullptr;

        std::vector<Creature*> candidates;
        auto worthwhile = [&](Creature* mob)
        {
            return HuntTargetUsable(owner, bot, need, mob, reach) && HuntAnswers(need, mob->GetEntry());
        };
        Acore::CreatureListSearcher<decltype(worthwhile)> searcher(bot, candidates, worthwhile);
        Cell::VisitObjects(bot, searcher, reach);

        Creature* prey = nullptr;
        float best = 0.0f;
        for (Creature* mob : candidates)
        {
            float const dist = bot->GetDistance(mob);
            if (!prey || dist < best)
            {
                prey = mob;
                best = dist;
            }
        }

        if (!prey)
        {
            g_huntNextTry[botGuid] = now + 5;      // nothing to answer: do not rescan every tick
            return nullptr;
        }

        PlayerbotAI* ai = GET_PLAYERBOT_AI(bot);
        if (!ai)
            return nullptr;

        // The hunt is a fight the player's engagement policy would otherwise call idle, so
        // the module lifts only the passive hold it put there itself, and leases the answer
        // so ApplyEngagement does not put it straight back.
        ReleasePassive(bot);
        g_huntLease[botGuid] = now + 20;

        ai->GetAiObjectContext()->GetValue<Unit*>("current target")->Set(prey);
        bool ordered = ai->DoSpecificAction("attack", Event(), true);
        if (!ordered)
            ordered = bot->Attack(prey, PlayerbotAI::IsMelee(bot));

        if (!ordered)
        {
            g_huntNextTry[botGuid] = now + 5;
            return nullptr;
        }

        g_huntNextTry[botGuid] = now + 8;

        // One line per kind of prey per ten minutes: it is company, not a combat log.
        uint64 const key = (uint64(botGuid) << 32) | prey->GetEntry();
        auto const memory = g_huntSaid.find(key);
        if (memory == g_huntSaid.end() || now - memory->second >= 600)
        {
            g_huntSaid[key] = now;
            SayToOwner(bot, owner, HuntReason(bot, prey) + " - taking that one.", 60);
        }

        if (g_cfg.debug >= 1)
            LOG_INFO("server.loading", "[CompanionQuestSync] {} hunts {} ({}) for a quest, {:.0f} yd",
                     bot->GetName(), prey->GetName(), prey->GetEntry(), best);

        return prey;
    }

    /// One companion's hunt in words, for `.companionsync inspect`: the card shows the
    /// switch, the inspect line says which answer a companion is actually governed by.
    std::string HuntSummary(uint32 ownerGuid, uint32 botGuid)
    {
        auto rules = QuestHuntForOwner(ownerGuid);
        HuntRule const rule = rules.count(botGuid) ? rules.at(botGuid) : HuntRule{};

        std::string out = HuntWanted(rule) ? "on" : "off";
        if (rule.mode == uint8(HuntChoice::Default))
            out += " (realm)";
        out += ", reach " + std::to_string(HuntReach(rule)) + " yd";
        if (!rule.radius)
            out += " (realm)";
        return out;
    }

    /// The pass, on the same two-second clock as formation and engagement: it reads each
    /// owner's rules once, then every summoned companion that is allowed to hunt.
    void RunQuestHunt(Player* owner)
    {
        if (!owner || !g_cfg.enable || !QuestHuntable() || !owner->IsInWorld())
            return;

        uint32 const ownerGuid = owner->GetGUID().GetCounter();
        std::vector<uint32> bots;
        if (!FindCompanions(ownerGuid, bots))
            return;

        auto rules = QuestHuntForOwner(ownerGuid);

        for (uint32 const botGuid : bots)
        {
            Player* bot = FindCompanionPlayer(botGuid);
            if (!IsControlledCompanion(bot, owner))
                continue;

            HuntRule const rule = rules.count(botGuid) ? rules.at(botGuid) : HuntRule{};
            if (!HuntWanted(rule))
                continue;

            RenewHuntLeaseWhileFighting(bot);

            float const reach = float(HuntReach(rule));
            if (!HuntGatesOpen(owner, bot, reach))
                continue;

            HuntFor(owner, bot, reach);
        }
    }
}
