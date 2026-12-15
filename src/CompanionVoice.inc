// Included by the world module after SayToOwner and the companion helpers.
//
// Companion voice: an optional language-model layer that rewrites a whisper in the companion's
// own voice before it is spoken. It is display-only. Every fact (quest title, item names,
// numbers, places, what the companion will do next) comes from the module's own sentence, the
// model only rewords it, and every failure falls back to the original sentence untouched.
//
// The rules this file exists to keep:
//   - The model is NEVER called on the world thread. Queue jobs from the world thread, generate
//     on one dedicated worker thread, deliver on the world tick.
//   - Protocol strings are never fed to the model. `Finished '<quest>' - that pin can go.` clears
//     a map pin, `CSYNC|` lines are the addon wire protocol, and answers to an explicit player
//     command or a live trade window are already the right words.
//   - Every reply is checked: length, one line, no protocol prefix, and the single-quoted names
//     of the original sentence still present. Anything else falls back to the original.
//   - The message still goes through SayToOwner at delivery, so the 45-second per-owner gap, the
//     fairness queue, the stale-quest revalidation and the per-companion Whispers option all
//     keep working exactly as before.
namespace
{
    struct CompanionVoiceJob
    {
        uint64 id = 0;
        std::string endpoint;
        std::string model;
        std::string keepAlive;
        uint32 timeoutMs = 3000;
        std::string prompt;
    };

    struct CompanionVoiceResult
    {
        uint64 id = 0;
        bool ok = false;
        std::string text;
    };

    /// Worker-side shared state. Heap-allocated and intentionally never freed: the detached
    /// worker thread must not outlive its own mutex into static destruction at process exit.
    struct CompanionVoiceWorker
    {
        std::mutex lock;
        std::condition_variable wake;
        std::deque<CompanionVoiceJob> jobs;
        std::deque<CompanionVoiceResult> results;
        uint64 nextId = 0;
        bool running = false;
    };

    CompanionVoiceWorker& VoiceWorker()
    {
        static CompanionVoiceWorker* worker = new CompanionVoiceWorker();
        return *worker;
    }

    // --------------------------------------------------------------- JSON ----

    std::string VoiceJsonEscape(std::string const& in)
    {
        std::string out;
        out.reserve(in.size() + 16);
        for (unsigned char const c : in)
        {
            switch (c)
            {
                case '"':  out += "\\\""; break;
                case '\\': out += "\\\\"; break;
                case '\b': out += "\\b"; break;
                case '\f': out += "\\f"; break;
                case '\n': out += "\\n"; break;
                case '\r': out += "\\r"; break;
                case '\t': out += "\\t"; break;
                default:
                    if (c < 0x20)
                    {
                        char hex[8];
                        snprintf(hex, sizeof(hex), "\\u%04x", c);
                        out += hex;
                    }
                    else
                        out.push_back(char(c));
                    break;
            }
        }
        return out;
    }

    std::string VoiceRequestBody(CompanionVoiceJob const& job)
    {
        std::string body;
        body.reserve(job.prompt.size() + 160);
        body += "{\"model\":\"" + VoiceJsonEscape(job.model) + "\",";
        body += "\"prompt\":\"" + VoiceJsonEscape(job.prompt) + "\",";
        body += "\"stream\":false,";
        body += "\"options\":{\"temperature\":0.7,\"top_p\":0.9,\"num_predict\":64},";
        body += "\"keep_alive\":\"" + VoiceJsonEscape(job.keepAlive) + "\"}";
        return body;
    }

    void VoiceSkipSpace(std::string const& s, size_t& i)
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r'))
            ++i;
    }

    bool VoiceParseString(std::string const& s, size_t& i, std::string& out)
    {
        if (i >= s.size() || s[i] != '"')
            return false;
        ++i;
        out.clear();
        while (i < s.size())
        {
            char const c = s[i++];
            if (c == '"')
                return true;
            if (c != '\\')
            {
                out.push_back(c);
                continue;
            }
            if (i >= s.size())
                return false;
            char const e = s[i++];
            switch (e)
            {
                case '"':  out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/':  out.push_back('/'); break;
                case 'b':  out.push_back('\b'); break;
                case 'f':  out.push_back('\f'); break;
                case 'n':  out.push_back('\n'); break;
                case 'r':  out.push_back('\r'); break;
                case 't':  out.push_back('\t'); break;
                case 'u':
                {
                    if (i + 4 > s.size())
                        return false;
                    unsigned code = 0;
                    for (int d = 0; d < 4; ++d)
                    {
                        char const h = s[i + d];
                        code <<= 4;
                        if (h >= '0' && h <= '9') code |= unsigned(h - '0');
                        else if (h >= 'a' && h <= 'f') code |= unsigned(h - 'a' + 10);
                        else if (h >= 'A' && h <= 'F') code |= unsigned(h - 'A' + 10);
                        else return false;
                    }
                    i += 4;
                    // Ollama sends UTF-8; a lone BMP escape is rare. Encode the code point
                    // simply (surrogate pairs are skipped rather than mangled into ASCII).
                    if (code < 0x80)
                        out.push_back(char(code));
                    else if (code < 0x800)
                    {
                        out.push_back(char(0xC0 | (code >> 6)));
                        out.push_back(char(0x80 | (code & 0x3F)));
                    }
                    else if (code < 0xD800 || code > 0xDFFF)
                    {
                        out.push_back(char(0xE0 | (code >> 12)));
                        out.push_back(char(0x80 | ((code >> 6) & 0x3F)));
                        out.push_back(char(0x80 | (code & 0x3F)));
                    }
                    break;
                }
                default:
                    out.push_back(e);
                    break;
            }
        }
        return false;
    }

    bool VoiceSkipValue(std::string const& s, size_t& i)
    {
        VoiceSkipSpace(s, i);
        if (i >= s.size())
            return false;
        char const c = s[i];
        if (c == '"')
        {
            std::string ignored;
            return VoiceParseString(s, i, ignored);
        }
        if (c == '{' || c == '[')
        {
            char const open = c;
            char const close = c == '{' ? '}' : ']';
            int depth = 0;
            while (i < s.size())
            {
                char const d = s[i];
                if (d == '"')
                {
                    std::string ignored;
                    if (!VoiceParseString(s, i, ignored))
                        return false;
                    continue;
                }
                if (d == open)
                    ++depth;
                else if (d == close && --depth == 0)
                {
                    ++i;
                    return true;
                }
                ++i;
            }
            return false;
        }
        while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' && s[i] != ' ' && s[i] != '\t' &&
               s[i] != '\n' && s[i] != '\r')
            ++i;
        return i < s.size();
    }

    /// Pull the top-level "response" string out of an Ollama /api/generate body.
    bool VoiceExtractResponse(std::string const& body, std::string& out)
    {
        size_t i = 0;
        VoiceSkipSpace(body, i);
        if (i >= body.size() || body[i] != '{')
            return false;
        ++i;
        while (i < body.size())
        {
            VoiceSkipSpace(body, i);
            if (i >= body.size() || body[i] == '}')
                return false;
            if (body[i] == ',')
            {
                ++i;
                continue;
            }
            std::string key;
            if (!VoiceParseString(body, i, key))
                return false;
            VoiceSkipSpace(body, i);
            if (i >= body.size() || body[i] != ':')
                return false;
            ++i;
            VoiceSkipSpace(body, i);
            if (key == "response")
            {
                if (i >= body.size() || body[i] != '"')
                    return false;
                return VoiceParseString(body, i, out);
            }
            if (!VoiceSkipValue(body, i))
                return false;
        }
        return false;
    }

    // --------------------------------------------------------------- HTTP ----

    struct CompanionVoiceUrl
    {
        std::string host;
        std::string port = "80";
        std::string target = "/api/generate";
        bool ok = false;
    };

    CompanionVoiceUrl VoiceParseEndpoint(std::string endpoint)
    {
        CompanionVoiceUrl url;
        static std::string const scheme = "http://";
        if (endpoint.compare(0, scheme.size(), scheme) != 0)
            return url;
        endpoint.erase(0, scheme.size());
        std::string base;
        size_t const slash = endpoint.find('/');
        if (slash != std::string::npos)
        {
            base = endpoint.substr(slash);
            endpoint.erase(slash);
        }
        while (!base.empty() && base.back() == '/')
            base.pop_back();
        url.target = base + "/api/generate";
        size_t const colon = endpoint.rfind(':');
        if (colon != std::string::npos && colon == endpoint.find(':'))
        {
            url.host = endpoint.substr(0, colon);
            url.port = endpoint.substr(colon + 1);
        }
        else
            url.host = endpoint;
        url.ok = !url.host.empty() && !url.port.empty();
        return url;
    }

    bool VoiceHttpGenerate(CompanionVoiceJob const& job, std::string& out)
    {
        CompanionVoiceUrl const url = VoiceParseEndpoint(job.endpoint);
        if (!url.ok)
            return false;

        namespace beast = boost::beast;
        namespace http = beast::http;
        namespace asio = boost::asio;
        try
        {
            asio::io_context ioc;
            asio::ip::tcp::resolver resolver(ioc);
            beast::tcp_stream stream(ioc);
            auto const expires = std::chrono::milliseconds(job.timeoutMs ? job.timeoutMs : 3000);
            stream.expires_after(expires);
            auto const endpoints = resolver.resolve(url.host, url.port);
            stream.connect(endpoints);

            http::request<http::string_body> req{ http::verb::post, url.target, 11 };
            req.set(http::field::host, url.host + ":" + url.port);
            req.set(http::field::user_agent, "mod-companion-questsync/voice");
            req.set(http::field::content_type, "application/json");
            req.keep_alive(false);
            req.body() = VoiceRequestBody(job);
            req.prepare_payload();
            http::write(stream, req);

            beast::flat_buffer buffer;
            http::response<http::string_body> res;
            stream.expires_after(expires);
            http::read(stream, buffer, res);

            beast::error_code ec;
            stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);

            if (res.result() != http::status::ok)
                return false;
            return VoiceExtractResponse(res.body(), out);
        }
        catch (...)
        {
            return false;
        }
    }

    void VoiceWorkerLoop(CompanionVoiceWorker& worker)
    {
        for (;;)
        {
            CompanionVoiceJob job;
            {
                std::unique_lock<std::mutex> guard(worker.lock);
                worker.wake.wait(guard, [&worker] { return !worker.jobs.empty(); });
                job = std::move(worker.jobs.front());
                worker.jobs.pop_front();
            }

            CompanionVoiceResult result;
            result.id = job.id;
            std::string text;
            result.ok = VoiceHttpGenerate(job, text);
            if (result.ok)
                result.text = std::move(text);

            std::lock_guard<std::mutex> guard(worker.lock);
            if (worker.results.size() < 32)
                worker.results.push_back(std::move(result));
        }
    }

    void EnsureVoiceWorker()
    {
        CompanionVoiceWorker& worker = VoiceWorker();
        std::lock_guard<std::mutex> guard(worker.lock);
        if (!worker.running)
        {
            worker.running = true;
            std::thread(VoiceWorkerLoop, std::ref(worker)).detach();
        }
    }

    // ------------------------------------------------------------ prompt -----

    std::string VoiceBuildPrompt(Player* bot, Player* owner, std::string const& text)
    {
        std::string const zone = bot->GetZoneId() ? ZoneName(bot->GetZoneId(), "") : "";
        std::string prompt;
        prompt += "You are " + std::string(bot->GetName()) + ", a level " + std::to_string(bot->GetLevel()) +
                  " adventuring companion in World of Warcraft: Wrath of the Lich King";
        if (!zone.empty())
            prompt += ", currently in " + zone;
        prompt += ". You are whispering your companion owner " + std::string(owner->GetName()) + ".\n";
        prompt += "Rewrite the MESSAGE as ONE short, considerate whisper in your own voice - a loyal companion "
                  "who fights and quests beside them. Keep every fact in the MESSAGE exactly as stated: quest "
                  "and item names inside single quotes, numbers, place names, directions, and what you will do "
                  "next. Do not invent quests, items, places, numbers or promises, and do not answer the "
                  "MESSAGE.\n";
        prompt += "Plain text only: no markdown, no emoji, no surrounding quotes, no speaker name, no newlines. "
                  "At most 28 words, one or two sentences. Keep numbers as digits (3, not three). "
                  "Never begin with \"Finished '\".\n";
        // One worked example anchors the format better than the rules alone: a small model
        // copies its shape (quoted names kept, same next action) where prose instructions drift.
        prompt += "For example:\nMESSAGE: I still need 2 more 'Spider Silk' to finish 'The Silk Trade'.\n"
                  "REPLY: Two more 'Spider Silk' and 'The Silk Trade' is done - I'll keep at it.\n";
        prompt += "Now yours:\nMESSAGE: " + text + "\nREPLY:";
        return prompt;
    }

    // ----------------------------------------------------------- delivery ----

    struct CompanionVoicePending
    {
        uint32 ownerGuid = 0;
        uint32 botGuid = 0;
        uint32 questId = 0;
        uint32 minGap = 45;
        uint32 validWhileMissing = 0;
        bool handIn = false;
        uint64 tradeNoticeId = 0;
        ObjectGuid readyGiver = ObjectGuid::Empty;
        uint32 submittedAt = 0;
        uint32 timeoutMs = 3000;
        std::string original;
    };

    std::map<uint64, CompanionVoicePending> g_voicePending;

    bool VoiceStartsWith(std::string const& text, char const* prefix)
    {
        return text.rfind(prefix, 0) == 0;
    }

    /// Only ordinary companion chatter may be reworded. Wire-protocol lines, map-pin clears,
    /// live trade instructions and answers to an explicit command stay verbatim.
    bool VoiceEligible(Player* bot, Player* owner, std::string const& text, uint32 ownerGuid, uint64 tradeNoticeId)
    {
        if (!g_cfg.voiceEnable || !bot || !owner || text.empty())
            return false;
        if (g_cfg.voiceModel.empty() || g_cfg.voiceEndpoint.empty())
            return false;
        // A live trade window needs the exact next action, not a reworded one.
        if (tradeNoticeId != 0)
            return false;
        if (text.size() > 500)
            return false;
        if (text.find('\n') != std::string::npos || text.find('\r') != std::string::npos)
            return false;
        if (text.find("CSYNC") != std::string::npos)
            return false;
        if (VoiceStartsWith(text, "Finished '") || VoiceStartsWith(text, "I caught my ") ||
            VoiceStartsWith(text, "I took up "))
            return false;
        if (g_commandReplyOwner == ownerGuid)
            return false;
        return true;
    }

    bool QueueVoiceRewrite(Player* bot, Player* owner, std::string const& text, uint32 minGap,
                           uint32 validWhileMissing, bool handIn, uint64 tradeNoticeId, ObjectGuid readyGiver)
    {
        uint32 const ownerGuid = owner->GetGUID().GetCounter();
        uint32 const botGuid = bot->GetGUID().GetCounter();
        uint32 const now = static_cast<uint32>(time(nullptr));

        CompanionVoiceJob job;
        job.endpoint = g_cfg.voiceEndpoint;
        job.model = g_cfg.voiceModel;
        job.keepAlive = g_cfg.voiceKeepAlive;
        job.timeoutMs = g_cfg.voiceTimeoutMs;
        job.prompt = VoiceBuildPrompt(bot, owner, text);

        CompanionVoiceWorker& worker = VoiceWorker();
        {
            std::lock_guard<std::mutex> guard(worker.lock);
            // The same companion asking the same thing while a request is already in flight is
            // the same whisper: let the first one finish instead of paying for it twice.
            for (auto const& pending : g_voicePending)
            {
                if (pending.second.botGuid == botGuid && pending.second.original == text)
                    return true;
            }
            if (g_voicePending.size() + worker.jobs.size() >= g_cfg.voiceMaxPending)
                return false;

            job.id = ++worker.nextId;
            worker.jobs.push_back(std::move(job));
            CompanionVoicePending pending;
            pending.ownerGuid = ownerGuid;
            pending.botGuid = botGuid;
            pending.minGap = minGap;
            pending.validWhileMissing = validWhileMissing;
            pending.handIn = handIn;
            pending.tradeNoticeId = tradeNoticeId;
            pending.readyGiver = readyGiver;
            pending.submittedAt = now;
            pending.timeoutMs = g_cfg.voiceTimeoutMs;
            pending.original = text;
            g_voicePending[worker.nextId] = std::move(pending);
        }
        EnsureVoiceWorker();
        worker.wake.notify_one();

        if (g_cfg.debug >= 2)
            LOG_INFO("server.loading", "[CompanionQuestSync] voice: asked the model to reword: {}", text);

        return true;
    }

    std::string VoiceCleanReply(std::string const& raw, std::string const& speakerPrefix)
    {
        std::string out;
        out.reserve(raw.size());
        bool gap = false;
        for (char c : raw)
        {
            if (c == '\n' || c == '\r' || c == '\t')
                c = ' ';
            if (c == ' ' || c == '\f' || c == '\v')
            {
                gap = !out.empty();
                continue;
            }
            if (gap)
            {
                out.push_back(' ');
                gap = false;
            }
            out.push_back(c);
        }
        while (!out.empty() && out.front() == ' ')
            out.erase(out.begin());
        while (!out.empty() && out.back() == ' ')
            out.pop_back();
        while (out.size() >= 2 && out.front() == '"' && out.back() == '"')
            out = out.substr(1, out.size() - 2);
        if (!speakerPrefix.empty() && out.compare(0, speakerPrefix.size(), speakerPrefix) == 0)
        {
            out.erase(0, speakerPrefix.size());
            while (!out.empty() && out.front() == ' ')
                out.erase(out.begin());
        }
        if (out.size() >= 2 && out.front() == '"' && out.back() == '"')
            out = out.substr(1, out.size() - 2);
        return out;
    }

    bool VoiceReplyAcceptable(std::string const& original, std::string const& text)
    {
        if (text.empty() || text.size() > 320)
            return false;
        if (text.find('\n') != std::string::npos || text.find('\r') != std::string::npos)
            return false;
        if (VoiceStartsWith(text, "Finished '") || VoiceStartsWith(text, "CSYNC") ||
            VoiceStartsWith(text, "I caught my ") || VoiceStartsWith(text, "I took up "))
            return false;
        // Every quest/item name the module quoted must still be quoted: a model that drops the
        // quotes has usually dropped or renamed the fact as well.
        size_t const originalQuotes = std::count(original.begin(), original.end(), '\'');
        size_t const replyQuotes = std::count(text.begin(), text.end(), '\'');
        if (originalQuotes >= 2 && replyQuotes < 2)
            return false;
        // Do not let a two-word reply replace a full instruction either.
        if (text.size() * 4 < original.size())
            return false;
        return true;
    }

    void DeliverVoiceLine(CompanionVoicePending const& pending, std::string const& text, bool voiced)
    {
        Player* owner = ObjectAccessor::FindPlayer(ObjectGuid::Create<HighGuid::Player>(pending.ownerGuid));
        if (!owner || !owner->IsInWorld() || !owner->GetSession())
            return;
        Player* bot = FindCompanionPlayer(pending.botGuid);
        if (!bot || !bot->IsInWorld() || !IsControlledCompanion(bot, owner))
            return;

        SayToOwner(bot, owner, text, pending.minGap, pending.validWhileMissing, pending.handIn,
                   pending.tradeNoticeId, pending.readyGiver, voiced);
    }

    /// Called every world tick: deliver finished rewrites and release anything that took too long.
    void UpdateCompanionVoice()
    {
        if (g_voicePending.empty())
        {
            // Drain results for jobs that were already abandoned (a reload or a removed companion),
            // so the worker's result queue cannot fill up and block it.
            CompanionVoiceWorker& worker = VoiceWorker();
            std::deque<CompanionVoiceResult> stale;
            {
                std::lock_guard<std::mutex> guard(worker.lock);
                stale.swap(worker.results);
            }
            return;
        }

        CompanionVoiceWorker& worker = VoiceWorker();
        std::deque<CompanionVoiceResult> results;
        {
            std::lock_guard<std::mutex> guard(worker.lock);
            results.swap(worker.results);
        }

        for (auto& result : results)
        {
            auto itr = g_voicePending.find(result.id);
            if (itr == g_voicePending.end())
                continue;
            CompanionVoicePending const pending = itr->second;
            g_voicePending.erase(itr);

            Player* bot = FindCompanionPlayer(pending.botGuid);
            Player* owner = ObjectAccessor::FindPlayer(ObjectGuid::Create<HighGuid::Player>(pending.ownerGuid));
            if (!bot || !owner || !bot->IsInWorld() || !owner->IsInWorld())
                continue;

            std::string text = pending.original;
            bool voiced = false;
            if (result.ok && g_cfg.voiceEnable)
            {
                std::string const speakerPrefix = MultiCompanionSpeech(bot) ? bot->GetName() + ": " : "";
                std::string const cleaned = VoiceCleanReply(result.text, speakerPrefix);
                if (VoiceReplyAcceptable(pending.original, cleaned))
                {
                    text = cleaned;
                    voiced = true;
                    if (g_cfg.debug >= 2)
                        LOG_INFO("server.loading", "[CompanionQuestSync] voice: {} says: {} (was: {})",
                                 bot->GetName(), text, pending.original);
                }
                else if (g_cfg.debug >= 2)
                    LOG_INFO("server.loading", "[CompanionQuestSync] voice: rejected reply: {}", result.text);
            }
            DeliverVoiceLine(pending, text, voiced);
        }

        uint32 const now = static_cast<uint32>(time(nullptr));
        for (auto itr = g_voicePending.begin(); itr != g_voicePending.end(); )
        {
            uint32 const timeoutSecs = std::max<uint32>(2, itr->second.timeoutMs / 1000 + 2);
            if (now - itr->second.submittedAt >= timeoutSecs)
            {
                CompanionVoicePending const pending = itr->second;
                itr = g_voicePending.erase(itr);
                if (g_cfg.debug >= 1)
                    LOG_INFO("server.loading", "[CompanionQuestSync] voice: timed out, speaking the original");
                DeliverVoiceLine(pending, pending.original, false);
                continue;
            }
            ++itr;
        }
    }
}
