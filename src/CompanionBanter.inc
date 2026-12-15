// Included by the world module after CompanionVoice.inc.
//
// Companion banter: the occasional unprompted remark about the adventure the player and
// the companion are having together. Every line is built in the module from facts it
// already knows (quests finished, zones crossed, deaths survived, time on the road, the
// hour, the level) and nothing else - the templates never invent a place, a creature or
// a number. Companion voice may reword a line in the companion's manner, but that is a
// pure display step and falls back to the template.
//
// The rules this file exists to keep:
//   - Considerate first: banter only speaks when the lane is clear (nobody in combat, no
//     news waiting in the pass note, whisper queue or voice queue, no whisper for 90 s,
//     both alive and within 80 yards) and goes through SayToOwner like every other line.
//   - Random but not noisy: one slot every 4-9 minutes by default, a chance to skip a
//     slot, at most two lines per fifteen minutes per owner, and the last few templates
//     and categories are remembered so a session never loops on one joke.
//   - Facts are the module's: {quests}, {zones}, {deaths}, {mins}, {zone} and the rest
//     are filled from the ledger sampled in the world tick, never from a model.
//   - Remembered per owner for the session and forgotten with the player's logout.
namespace
{
    constexpr uint32 kBanterTickMs = 5000;

    /// Small deterministic LCG for the slot roll - the world thread is the only caller.
    uint32 BanterRoll(uint32 lo, uint32 hi)
    {
        static uint32 state = 0;
        if (!state)
            state = static_cast<uint32>(time(nullptr)) ^ 0x9e3779b9u;
        state = state * 1664525u + 1013904223u;
        uint32 const span = hi >= lo ? hi - lo + 1 : 1;
        return lo + ((state >> 8) % span);
    }

    /// Everything the companions noticed about this run together, for one owner.
    struct BanterLedger
    {
        bool started = false;
        uint32 firstSeen = 0;
        uint32 lastZone = 0;
        uint32 prevZone = 0;
        uint32 newZone = 0;        // zone just entered; the first-entry line may still use it
        uint32 newZoneAt = 0;
        std::set<uint32> zones;
        uint8 startLevel = 0;
        uint8 bestLevel = 0;
        uint32 levelUps = 0;
        uint32 questsDone = 0;
        uint32 questsAtLast = 0;
        uint32 deaths = 0;
        uint32 deathsAtLast = 0;
        uint32 lost = 0;
        uint32 lostAtLast = 0;
        bool wasAlive = true;
        bool separated = false;
        uint32 lastMap = 0;
        float lastX = 0.0f;
        float lastY = 0.0f;
        float lastZ = 0.0f;
        uint32 movedAt = 0;
        uint32 yards = 0;
        uint32 nextQuip = 0;
        uint32 lastQuip = 0;
        std::deque<uint32> quipTimes;        // recent quip timestamps for the 15-minute cap
        std::deque<uint32> recentTemplates;  // template indexes already used recently
        std::deque<uint8> recentCats;        // categories used recently
        uint32 speakerTurn = 0;
    };

    std::map<uint32, BanterLedger> g_banterLedger;   // owner guid -> session ledger

    // The facts a template may cite. Anything not in here is not in a line.
    struct BanterContext
    {
        std::string owner;
        std::string zone;
        std::string prev;
        uint32 quests = 0;
        uint32 since = 0;
        uint32 zones = 0;
        uint32 deaths = 0;
        uint32 deathsSince = 0;
        uint32 lost = 0;
        uint32 mins = 0;
        uint32 idle = 0;
        uint32 yards = 0;
        uint32 hour = 0;
        uint8 level = 0;
        uint8 startLevel = 0;
        uint8 ups = 0;
        bool newZone = false;
    };

    enum : uint32
    {
        BQ_NONE      = 0,
        BQ_ZONE      = 1u << 0,
        BQ_PREV      = 1u << 1,
        BQ_NEWZONE   = 1u << 2,
        BQ_QUESTS2   = 1u << 3,
        BQ_QUESTS3   = 1u << 4,
        BQ_QUESTS5   = 1u << 5,
        BQ_SINCE1    = 1u << 6,
        BQ_ZONES2    = 1u << 7,
        BQ_ZONES3    = 1u << 8,
        BQ_ZONES5    = 1u << 9,
        BQ_DEATHS1   = 1u << 10,
        BQ_DEATHS2   = 1u << 11,
        BQ_LOST1     = 1u << 12,
        BQ_MINS20    = 1u << 13,
        BQ_MINS45    = 1u << 14,
        BQ_MINS90    = 1u << 15,
        BQ_IDLE5     = 1u << 16,
        BQ_IDLE10    = 1u << 17,
        BQ_LEVELUP   = 1u << 18,
        BQ_NIGHT     = 1u << 19,
        BQ_YARDS300  = 1u << 20,
        BQ_DEATHSSINCE = 1u << 21,
    };

    enum : uint8
    {
        BK_Milestone = 0,
        BK_Geography = 1,
        BK_Habits    = 2,
        BK_Self      = 3,
        BK_Time      = 4,
        BK_Callback  = 5,
        BK_Count     = 6,
    };

    struct BanterTemplate
    {
        uint8 cat;
        uint32 need;
        char const* text;
    };

    // All lines are written to survive being spoken by any companion of any race or class
    // (the personality comes from the voice layer's manner, or stands on its own without it).
    BanterTemplate const kBanterTemplates[] = {
        // Milestones - the count of quests finished together.
        { BK_Milestone, BQ_QUESTS2, "That's {quests} quests finished together. I'm keeping count - someone has to." },
        { BK_Milestone, BQ_SINCE1, "{since} more quests done since we last spoke. We make a decent team, {owner}." },
        { BK_Milestone, BQ_QUESTS3, "{quests} quests down together. At this rate I'll need a bigger trophy shelf." },
        { BK_Milestone, BQ_QUESTS5, "{quests} quests together now - I like our odds." },
        { BK_Milestone, BQ_LEVELUP, "Level {level} now. I remember when you were shorter - I'm glad we're doing this together." },
        { BK_Milestone, BQ_LEVELUP, "That's another level - {level} and climbing. You're welcome for the moral support." },
        // Geography - where we are and where we have been.
        { BK_Geography, BQ_NEWZONE, "First time in {zone} together, isn't it? I'll pretend I know the way." },
        { BK_Geography, BQ_NEWZONE, "New place, {zone} - same boots, same excellent company." },
        { BK_Geography, BQ_PREV | BQ_ZONE, "From {prev} to {zone}. My feet have opinions about this route." },
        { BK_Geography, BQ_ZONE, "{zone} again. Nice place - try not to get us lost in it." },
        { BK_Geography, BQ_ZONES2, "We've been through {zones} zones together. I've started ranking them." },
        { BK_Geography, BQ_ZONES5, "{zones} zones so far and I still don't have a favourite - don't tell the others." },
        { BK_Geography, BQ_YARDS300, "We've covered about {yards} yards together today. My boots want a medal." },
        // Habits - affectionate observations about the play, never an insult.
        { BK_Habits, BQ_IDLE5, "You've stood still for {idle} minutes. Planning something grand, or lost again?" },
        { BK_Habits, BQ_IDLE10, "You've been quiet for {idle} minutes - I'm starting to think you're reading the quest log." },
        { BK_Habits, BQ_IDLE5, "I see we're stopping again. I'll guard the scenery." },
        { BK_Habits, BQ_DEATHS1, "That's {deaths} deaths today. The spirit healer knows us by name." },
        { BK_Habits, BQ_DEATHS2, "{deaths} deaths and still charging back. I'll keep the bandages handy." },
        { BK_Habits, BQ_DEATHSSINCE, "Back from the spirit healer again - you can't get rid of me that easily, partner." },
        { BK_Habits, BQ_YARDS300, "We've covered about {yards} yards together - you set a generous pace, {owner}." },
        // Self - the companion's own account of the trip.
        { BK_Self, BQ_LOST1, "I lost you {lost} times today and never once complained. Out loud." },
        { BK_Self, BQ_MINS20, "I'll have you know I've been keeping up this whole time. Mostly." },
        { BK_Self, BQ_MINS20, "We've been at this {mins} minutes. I've decided you're a good influence." },
        { BK_Self, BQ_MINS45, "{mins} minutes adventuring together and I haven't once questioned your directions. Out loud, anyway." },
        { BK_Self, BQ_MINS45, "{mins} minutes on the road with you, {owner} - I'd do it again, and I've been told I'm hard to impress." },
        { BK_Self, BQ_MINS90, "We're {mins} minutes deep into this adventure. I hope you brought snacks - I didn't." },
        // Time - the hour and the length of the session.
        { BK_Time, BQ_NIGHT, "It's {hour}:00 and we're still out here. I respect the commitment." },
        { BK_Time, BQ_NIGHT, "Late-night adventuring - my favourite kind. Keeps the crowds away." },
        { BK_Time, BQ_MINS90, "{mins} minutes together tonight. One more quest, then I'm knitting you a blanket." },
        { BK_Time, BQ_MINS45 | BQ_NIGHT, "{mins} minutes together tonight and still going. I admire the stamina, if not the plan." },
        // Callbacks - the shared history of this run.
        { BK_Callback, BQ_SINCE1, "{since} quests since our last chat. I had almost finished composing a speech." },
        { BK_Callback, BQ_ZONES3, "{zones} zones in one session - I should start writing this down." },
        { BK_Callback, BQ_LEVELUP, "We started this run at level {start}. Look at us now." },
        { BK_Callback, BQ_QUESTS5, "{quests} quests together - I used to think you were just guessing where to go." },
        { BK_Callback, BQ_DEATHS1, "{deaths} deaths later and we're still at it. That's not stubbornness, that's a lifestyle." },
        { BK_Callback, BQ_LOST1, "{lost} times lost and you always found me again - or I found you. Details." },
    };

    /// Replace {token} placeholders from the context. Unknown tokens are left alone (a test
    /// catches them before they ship).
    std::string BanterFormat(std::string const& tmpl, BanterContext const& c)
    {
        std::string out;
        size_t i = 0;
        while (i < tmpl.size())
        {
            if (tmpl[i] != '{')
            {
                out.push_back(tmpl[i++]);
                continue;
            }
            size_t const close = tmpl.find('}', i + 1);
            if (close == std::string::npos)
            {
                out.append(tmpl.substr(i));
                break;
            }
            std::string const token = tmpl.substr(i + 1, close - i - 1);
            std::string value;
            if (token == "owner") value = c.owner;
            else if (token == "zone") value = c.zone;
            else if (token == "prev") value = c.prev;
            else if (token == "quests") value = std::to_string(c.quests);
            else if (token == "since") value = std::to_string(c.since);
            else if (token == "zones") value = std::to_string(c.zones);
            else if (token == "deaths") value = std::to_string(c.deaths);
            else if (token == "lost") value = std::to_string(c.lost);
            else if (token == "mins") value = std::to_string(c.mins);
            else if (token == "idle") value = std::to_string(c.idle);
            else if (token == "yards") value = std::to_string(c.yards);
            else if (token == "hour") value = std::to_string(c.hour);
            else if (token == "level") value = std::to_string(uint32(c.level));
            else if (token == "start") value = std::to_string(uint32(c.startLevel));
            else
            {
                out.append(tmpl.substr(i, close - i + 1));
                i = close + 1;
                continue;
            }
            out += value;
            i = close + 1;
        }
        return out;
    }

    bool BanterNeedsMet(uint32 need, BanterContext const& c)
    {
        if ((need & BQ_ZONE) && c.zone.empty()) return false;
        if ((need & BQ_PREV) && c.prev.empty()) return false;
        if ((need & BQ_NEWZONE) && !c.newZone) return false;
        if ((need & BQ_QUESTS2) && c.quests < 2) return false;
        if ((need & BQ_QUESTS3) && c.quests < 3) return false;
        if ((need & BQ_QUESTS5) && c.quests < 5) return false;
        if ((need & BQ_SINCE1) && c.since < 1) return false;
        if ((need & BQ_ZONES2) && c.zones < 2) return false;
        if ((need & BQ_ZONES3) && c.zones < 3) return false;
        if ((need & BQ_ZONES5) && c.zones < 5) return false;
        if ((need & BQ_DEATHS1) && c.deaths < 1) return false;
        if ((need & BQ_DEATHS2) && c.deaths < 2) return false;
        if ((need & BQ_DEATHSSINCE) && c.deathsSince < 1) return false;
        if ((need & BQ_LOST1) && c.lost < 1) return false;
        if ((need & BQ_MINS20) && c.mins < 20) return false;
        if ((need & BQ_MINS45) && c.mins < 45) return false;
        if ((need & BQ_MINS90) && c.mins < 90) return false;
        if ((need & BQ_IDLE5) && c.idle < 5) return false;
        if ((need & BQ_IDLE10) && c.idle < 10) return false;
        if ((need & BQ_LEVELUP) && c.ups < 1) return false;
        if ((need & BQ_NIGHT) && c.hour < 22 && c.hour >= 5) return false;
        if ((need & BQ_YARDS300) && c.yards < 300) return false;
        return true;
    }

    /// Sample the world every banter tick: this is where the shared history comes from.
    /// Only facts observable from the player and an online companion are recorded.
    void BanterSample(Player* owner, Player* bot, BanterLedger& L, uint32 now)
    {
        uint32 const ownerGuid = owner->GetGUID().GetCounter();
        uint32 const zone = owner->GetZoneId();
        uint8 const level = owner->GetLevel();

        if (!L.started)
        {
            L.started = true;
            L.firstSeen = now;
            L.lastZone = zone;
            L.prevZone = 0;
            if (zone)
                L.zones.insert(zone);
            L.startLevel = level;
            L.bestLevel = level;
            L.wasAlive = owner->IsAlive();
            L.movedAt = now;
            L.lastMap = owner->GetMapId();
            owner->GetPosition(L.lastX, L.lastY, L.lastZ);
            L.nextQuip = now + BanterRoll(g_cfg.banterMinGap, g_cfg.banterMaxGap);
            return;
        }

        if (level > L.bestLevel)
        {
            L.levelUps += uint32(level - L.bestLevel);
            L.bestLevel = level;
        }

        if (zone && zone != L.lastZone)
        {
            L.prevZone = L.lastZone;
            L.lastZone = zone;
            L.newZone = zone;
            L.newZoneAt = now;
            L.zones.insert(zone);
        }

        bool const alive = owner->IsAlive();
        if (!alive && L.wasAlive)
        {
            ++L.deaths;
        }
        L.wasAlive = alive;

        float x = 0.0f, y = 0.0f, z = 0.0f;
        owner->GetPosition(x, y, z);
        uint32 const map = owner->GetMapId();
        if (map == L.lastMap && alive)
        {
            float const dx = x - L.lastX;
            float const dy = y - L.lastY;
            float const dz = z - L.lastZ;
            float const moved = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (moved > 1.0f)
                L.movedAt = now;
            // Coarse yardage: ignore teleports and tiny jitter, count real travel.
            if (moved > 0.5f && moved < 60.0f)
                L.yards += static_cast<uint32>(moved + 0.5f);
        }
        L.lastMap = map;
        L.lastX = x;
        L.lastY = y;
        L.lastZ = z;

        if (bot && bot->IsInWorld() && IsControlledCompanion(bot, owner))
        {
            bool const samePlace = bot->GetMapId() == owner->GetMapId() && owner->GetDistance(bot) <= 120.0f;
            if (!samePlace && !L.separated)
            {
                L.separated = true;
                ++L.lost;
            }
            else if (samePlace && L.separated)
                L.separated = false;
        }

        (void)ownerGuid;
    }

    void BanterOnQuestsCompleted(uint32 ownerGuid, uint32 count)
    {
        if (!count)
            return;
        auto itr = g_banterLedger.find(ownerGuid);
        if (itr != g_banterLedger.end())
            itr->second.questsDone += count;
    }

    void ForgetBanterForOwner(uint32 ownerGuid)
    {
        g_banterLedger.erase(ownerGuid);
    }

    /// Called every world tick from OnUpdate; samples on its own 5 s clock.
    void UpdateCompanionBanter(uint32 diff)
    {
        static uint32 accumulator = 0;
        if (!g_cfg.enable || !g_tableReady || !g_cfg.banterEnable)
        {
            accumulator = 0;
            return;
        }
        accumulator += diff;
        if (accumulator < kBanterTickMs)
            return;
        accumulator = 0;

        uint32 const now = static_cast<uint32>(time(nullptr));
        std::time_t const wall = static_cast<std::time_t>(now);
        std::tm local{};
#ifdef _WIN32
        localtime_s(&local, &wall);
#else
        localtime_r(&wall, &local);
#endif

        for (auto const& pair : sWorldSessionMgr->GetAllSessions())
        {
            WorldSession* session = pair.second;
            if (!session || IsBotSession(session))
                continue;
            Player* owner = session->GetPlayer();
            if (!owner || !owner->IsInWorld())
                continue;

            uint32 const ownerGuid = owner->GetGUID().GetCounter();
            std::vector<uint32> bots;
            if (!FindCompanions(ownerGuid, bots))
            {
                g_banterLedger.erase(ownerGuid);
                continue;
            }

            std::vector<Player*> online;
            for (uint32 const botGuid : bots)
            {
                Player* bot = FindCompanionPlayer(botGuid);
                if (bot && bot->IsInWorld() && IsControlledCompanion(bot, owner))
                    online.push_back(bot);
            }
            if (online.empty())
                continue;

            BanterLedger& L = g_banterLedger[ownerGuid];
            BanterSample(owner, online.front(), L, now);

            if (now < L.nextQuip)
                continue;

            // Never step on real news: a pending pass note, a waiting whisper, a voice
            // rewrite in flight or a whisper sent in the last 90 seconds all win.
            if (g_passNotes.count(ownerGuid) || (g_whisperQueue.count(ownerGuid) && !g_whisperQueue[ownerGuid].empty()))
            {
                L.nextQuip = now + 20;
                continue;
            }
            bool voiceBusy = false;
            for (auto const& pending : g_voicePending)
                if (pending.second.ownerGuid == ownerGuid)
                    voiceBusy = true;
            uint32 const lastWhisper = g_lastWhisperAt[ownerGuid];
            if (voiceBusy || (lastWhisper && now - lastWhisper < 90))
            {
                L.nextQuip = now + 20;
                continue;
            }

            // Prune the rolling cap and honour it before rolling a new slot.
            while (!L.quipTimes.empty() && now - L.quipTimes.front() >= 900)
                L.quipTimes.pop_front();
            if (L.quipTimes.size() >= g_cfg.banterMaxPerQuarter)
            {
                L.nextQuip = L.quipTimes.front() + 900;
                continue;
            }

            // Pick an eligible speaker: alive, out of combat, near the owner, not trading.
            std::vector<Player*> eligible;
            if (owner->IsAlive() && !owner->IsInCombat() && !owner->GetTradeData())
            {
                for (Player* bot : online)
                {
                    if (!bot->IsAlive() || bot->IsInCombat())
                        continue;
                    if (bot->GetMapId() != owner->GetMapId() || owner->GetDistance(bot) > 80.0f)
                        continue;
                    eligible.push_back(bot);
                }
            }
            if (eligible.empty())
            {
                L.nextQuip = now + 20;
                continue;
            }

            if (BanterRoll(1, 100) > g_cfg.banterChance)
            {
                L.nextQuip = now + BanterRoll(g_cfg.banterMinGap, g_cfg.banterMaxGap);
                continue;
            }

            BanterContext ctx;
            ctx.owner = owner->GetName();
            ctx.zone = ZoneName(owner->GetZoneId(), "");
            ctx.prev = L.prevZone ? ZoneName(L.prevZone, "") : "";
            ctx.quests = L.questsDone;
            ctx.since = L.questsDone > L.questsAtLast ? L.questsDone - L.questsAtLast : 0;
            ctx.zones = static_cast<uint32>(L.zones.size());
            ctx.deaths = L.deaths;
            ctx.deathsSince = L.deaths > L.deathsAtLast ? L.deaths - L.deathsAtLast : 0;
            ctx.lost = L.lost;
            ctx.mins = now > L.firstSeen ? (now - L.firstSeen) / 60 : 0;
            ctx.idle = now > L.movedAt ? (now - L.movedAt) / 60 : 0;
            ctx.yards = L.yards;
            ctx.hour = static_cast<uint32>(local.tm_hour);
            ctx.level = owner->GetLevel();
            ctx.startLevel = L.startLevel;
            ctx.ups = static_cast<uint8>(std::min<uint32>(L.levelUps, 255));
            ctx.newZone = L.newZone != 0 && L.newZone == owner->GetZoneId() && now - L.newZoneAt <= 300;

            // Candidates not used recently; prefer a category that has not just spoken.
            std::vector<uint32> pool;
            std::vector<uint32> fresh;
            size_t const count = sizeof(kBanterTemplates) / sizeof(kBanterTemplates[0]);
            for (uint32 i = 0; i < count; ++i)
            {
                if (!BanterNeedsMet(kBanterTemplates[i].need, ctx))
                    continue;
                if (std::find(L.recentTemplates.begin(), L.recentTemplates.end(), i) != L.recentTemplates.end())
                    continue;
                pool.push_back(i);
                if (std::find(L.recentCats.begin(), L.recentCats.end(), kBanterTemplates[i].cat) == L.recentCats.end())
                    fresh.push_back(i);
            }
            if (fresh.empty())
                fresh = pool;
            if (fresh.empty())
            {
                L.nextQuip = now + BanterRoll(g_cfg.banterMinGap, g_cfg.banterMaxGap);
                continue;
            }

            uint32 const pick = fresh[BanterRoll(0, static_cast<uint32>(fresh.size() - 1))];
            std::string const line = BanterFormat(kBanterTemplates[pick].text, ctx);
            if (line.empty())
            {
                L.nextQuip = now + 20;
                continue;
            }

            L.nextQuip = now + BanterRoll(g_cfg.banterMinGap, g_cfg.banterMaxGap);
            L.lastQuip = now;
            L.quipTimes.push_back(now);
            L.questsAtLast = L.questsDone;
            L.deathsAtLast = L.deaths;
            L.lostAtLast = L.lost;
            L.newZone = 0;
            L.recentTemplates.push_back(pick);
            while (L.recentTemplates.size() > 6)
                L.recentTemplates.pop_front();
            L.recentCats.push_back(kBanterTemplates[pick].cat);
            while (L.recentCats.size() > 3)
                L.recentCats.pop_front();

            Player* speaker = eligible[L.speakerTurn++ % eligible.size()];
            if (g_cfg.debug >= 2)
                LOG_INFO("server.loading", "[CompanionQuestSync] banter: {} quips: {}", speaker->GetName(), line);
            SayToOwner(speaker, owner, line, Timing::WhisperGap, 0, false, 0, ObjectGuid::Empty, false, true);
        }
    }
}
