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
//   - Every reply is checked: length, one line, no protocol prefix, every single-quoted name of
//     the original sentence still present verbatim (and no new quoted name invented), and every
//     original number still present as a digit. Anything else falls back to the original.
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
        body += "\"options\":{\"temperature\":0.7,\"top_p\":0.9,\"num_predict\":96},";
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

            // Bound the name lookup with the same deadline as the request: a synchronous
            // resolve has no timeout, and a stalled DNS answer would park the single voice
            // worker indefinitely.
            asio::steady_timer resolveTimer(ioc, expires);
            boost::system::error_code resolveError = asio::error::would_block;
            asio::ip::tcp::resolver::results_type endpoints;
            bool resolved = false;
            resolveTimer.async_wait([&](boost::system::error_code ec)
            {
                if (!ec)
                    resolver.cancel();
            });
            resolver.async_resolve(url.host, url.port,
                [&](boost::system::error_code ec, asio::ip::tcp::resolver::results_type results)
                {
                    resolveError = ec;
                    endpoints = std::move(results);
                    resolved = true;
                    resolveTimer.cancel();
                });
            ioc.run();
            if (!resolved || resolveError)
                return false;

            stream.expires_after(expires);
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
            // A local generate reply is a few hundred bytes; cap the parser so a broken or
            // hostile endpoint cannot make the worker allocate the 8 MB Beast default.
            http::response_parser<http::string_body> parser;
            parser.body_limit(16384);
            stream.expires_after(expires);
            http::read(stream, buffer, parser);

            beast::error_code ec;
            stream.socket().shutdown(asio::ip::tcp::socket::shutdown_both, ec);

            http::response<http::string_body> const& res = parser.get();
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

    bool EnsureVoiceWorker()
    {
        CompanionVoiceWorker& worker = VoiceWorker();
        std::lock_guard<std::mutex> guard(worker.lock);
        if (!worker.running)
        {
            worker.running = true;
            try
            {
                std::thread(VoiceWorkerLoop, std::ref(worker)).detach();
            }
            catch (...)
            {
                // Thread creation can fail under resource exhaustion; never let that escape
                // into a world tick. The queued job has no worker and times out to its
                // original line, and a later whisper tries again.
                worker.running = false;
                return false;
            }
        }
        return true;
    }

    // ------------------------------------------------------------ prompt -----

    char const* VoiceRaceName(uint8 race)
    {
        switch (race)
        {
            case 1:  return "human";
            case 2:  return "orc";
            case 3:  return "dwarf";
            case 4:  return "night elf";
            case 5:  return "undead";
            case 6:  return "tauren";
            case 7:  return "gnome";
            case 8:  return "troll";
            case 10: return "blood elf";
            case 11: return "draenei";
            default: return "";
        }
    }

    char const* VoiceClassName(uint8 cls)
    {
        switch (cls)
        {
            case 1:  return "warrior";
            case 2:  return "paladin";
            case 3:  return "hunter";
            case 4:  return "rogue";
            case 5:  return "priest";
            case 6:  return "death knight";
            case 7:  return "shaman";
            case 8:  return "mage";
            case 9:  return "warlock";
            case 11: return "druid";
            default: return "";
        }
    }

    uint32 VoiceHash(std::string const& s)
    {
        uint32 h = 2166136261u;
        for (unsigned char const c : s)
        {
            h ^= c;
            h *= 16777619u;
        }
        return h;
    }

    // The lively style gives each companion a steady manner (picked once from its name and
    // guid) and rotates a nudge flavour per whisper, so the voice feels like a person and does
    // not repeat the same joke shape every time. Measured with qwen2.5:3b: a free reword with
    // jokes loses quoted names and invents facts; keeping the module's sentence almost intact
    // and appending one short tail kept 8 of 8 samples fact-true.
    char const* VoiceRaceQuirk(uint8 race)
    {
        switch (race)
        {
            case 1:  return "as a human you sound worldly and a little too pleased with yourself";
            case 2:  return "as an orc you are blunt and happily bloodthirsty, with a soft spot for your partner";
            case 3:  return "as a dwarf you grumble about grudges, ale and long memories";
            case 4:  return "as a night elf you are serene and lofty, with a dry edge";
            case 5:  return "as undead you find everything morbidly amusing";
            case 6:  return "as a tauren you are a gentle, patient giant with a slow chuckle";
            case 7:  return "as a gnome you over-explain with gleeful, over-engineered comparisons";
            case 8:  return "as a troll you are laid-back and cheeky, with a taste for mischief";
            case 10: return "as a blood elf you are theatrical and vain, and you play it up";
            case 11: return "as a draenei you are earnest and slightly pompous";
            default: return "";
        }
    }

    char const* VoiceClassQuirk(uint8 cls)
    {
        switch (cls)
        {
            case 1:  return "as a warrior you settle everything with a grunt and a shrug";
            case 2:  return "as a paladin you moralise cheerfully about the Light";
            case 3:  return "as a hunter you talk about your pet like it is your smarter half";
            case 4:  return "as a rogue you joke about pickpocketing asides and shortcuts";
            case 5:  return "as a priest you offer blessings with a knowing smirk";
            case 6:  return "as a death knight you are grim and deadpan about the whole business";
            case 7:  return "as a shaman you credit the elements for everything, loudly";
            case 8:  return "as a mage you are a know-it-all with a fondness for dramatic explanations";
            case 9:  return "as a warlock you make ethically dubious offers in a cheerful singsong";
            case 11: return "as a druid you are mellow and a little smug about nature";
            default: return "";
        }
    }

    std::string VoiceTrait(std::string const& botName, uint32 botGuid, uint8 race, uint8 cls)
    {
        static char const* const kTraits[] = {
            "dry, deadpan wit - you understate everything and let the joke land quietly",
            "cheerful and playful - you tease your partner warmly and love a bit of mischief",
            "a touch dramatic - you narrate small errands like epic quests",
            "a fussy worrywart - you fret over your partner and make it funny",
            "a sassy smart-aleck - you add a cheeky remark to everything, always fond of your partner",
            "a long-suffering martyr - you sigh about all you do and secretly enjoy it",
            "a shameless opportunist - every errand is a chance for a snack or an extra tip",
            "an old soul with a dry grumble - you have seen it all and are mildly unimpressed",
            "bubbly and overly enthusiastic - small progress is the best news of the day",
            "a mock-villain - you deliver ordinary errands like dastardly schemes",
            "a gossipy storyteller - you cannot resist adding a little commentary",
            "a brave-but-easily-distracted hero - you joke about your own wandering attention",
        };
        uint32 const h = VoiceHash(botName + ":" + std::to_string(botGuid));
        std::string out = kTraits[h % (sizeof(kTraits) / sizeof(kTraits[0]))];
        // One cultural quirk, chosen stably from the same hash: race or class, never both, so
        // the private manner stays short and does not crowd out the tail instruction.
        char const* const raceQuirk = VoiceRaceQuirk(race);
        char const* const classQuirk = VoiceClassQuirk(cls);
        char const* const quirk = ((h >> 12) % 2 == 0 || classQuirk[0] == '\0') ? raceQuirk : classQuirk;
        if (quirk[0] != '\0')
        {
            out += " - ";
            out += quirk;
        }
        return out;
    }

    char const* VoiceFlavour(std::string const& text, uint32 now)
    {
        static char const* const kFlavours[] = {
            "a playful reminder",
            "a mock-serious nudge",
            "a gentle tease",
            "a pep talk with a wink",
            "a long-suffering 'I do everything around here' sigh",
            "an over-the-top heroic oath",
            "a stage-whisper aside",
            "a mock-dramatic epic narration",
            "a pretend-betrayed complaint about being overworked",
            "a rousing cheer that is a little too much",
            "a sly, sassy roast of your partner's habits",
            "a delighted little victory speech",
        };
        uint32 const idx = (VoiceHash(text) + now) % (sizeof(kFlavours) / sizeof(kFlavours[0]));
        return kFlavours[idx];
    }

    bool VoiceIsAlnumChar(char c)
    {
        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
    }

    /// Single-quoted names in a sentence. A quote opens only where it is not inside a word
    /// ("can't", "Stormpike's") and closes only where it is not followed by a letter or digit,
    /// so 'Stormpike's Orders' comes out whole while its own apostrophe is not an opener.
    std::vector<std::string> VoiceQuotedNames(std::string const& s)
    {
        std::vector<std::string> out;
        size_t i = 0;
        while (i < s.size())
        {
            if (s[i] != '\'')
            {
                ++i;
                continue;
            }
            if (i > 0 && VoiceIsAlnumChar(s[i - 1]))
            {
                ++i;
                continue;
            }
            size_t j = i + 1;
            for (; j < s.size(); ++j)
                if (s[j] == '\'' && (j + 1 >= s.size() || !VoiceIsAlnumChar(s[j + 1])))
                    break;
            if (j < s.size() && j > i + 1)
            {
                out.push_back(s.substr(i + 1, j - i - 1));
                i = j + 1;
            }
            else
                ++i;
        }
        return out;
    }

    std::vector<std::string> VoiceNumbers(std::string const& s)
    {
        std::vector<std::string> out;
        size_t i = 0;
        while (i < s.size())
        {
            if (s[i] < '0' || s[i] > '9')
            {
                ++i;
                continue;
            }
            size_t j = i;
            while (j < s.size() && s[j] >= '0' && s[j] <= '9')
                ++j;
            out.push_back(s.substr(i, j - i));
            i = j;
        }
        return out;
    }

    bool VoiceHasStandaloneNumber(std::string const& text, std::string const& number)
    {
        size_t pos = text.find(number);
        while (pos != std::string::npos)
        {
            bool const leftOk = pos == 0 || text[pos - 1] < '0' || text[pos - 1] > '9';
            size_t const end = pos + number.size();
            bool const rightOk = end >= text.size() || text[end] < '0' || text[end] > '9';
            if (leftOk && rightOk)
                return true;
            pos = text.find(number, pos + 1);
        }
        return false;
    }

    std::string VoiceMustKeepLine(std::string const& text)
    {
        std::vector<std::string> const names = VoiceQuotedNames(text);
        std::vector<std::string> const numbers = VoiceNumbers(text);
        if (names.empty() && numbers.empty())
            return "";
        std::string line = "MUST KEEP - ";
        bool first = true;
        if (!names.empty())
        {
            line += "single-quoted names spelled exactly: ";
            for (size_t i = 0; i < names.size(); ++i)
            {
                if (i)
                    line += ", ";
                line += "'" + names[i] + "'";
            }
            first = false;
        }
        if (!numbers.empty())
        {
            if (!first)
                line += "; ";
            line += "numbers as digits: ";
            for (size_t i = 0; i < numbers.size(); ++i)
            {
                if (i)
                    line += ", ";
                line += numbers[i];
            }
        }
        line += ".";
        return line;
    }

    std::string VoiceBuildPrompt(Player* bot, Player* owner, std::string const& text, bool banter)
    {
        std::string const zone = bot->GetZoneId() ? ZoneName(bot->GetZoneId(), "") : "";
        std::string const botName = bot->GetName().empty() ? "Companion" : bot->GetName();
        std::string const ownerName = owner->GetName().empty() ? "friend" : owner->GetName();
        std::string const race = VoiceRaceName(bot->getRace());
        std::string const cls = VoiceClassName(bot->getClass());
        std::string prompt;
        if (banter)
        {
            // An ambient adventure quip is already a joke, so the lively "fact - tail" shape
            // would double it. Reword it in the companion's own manner and keep the facts.
            prompt += "You are " + botName + ", a level " + std::to_string(bot->GetLevel()) +
                      (race.empty() ? "" : (" " + race)) + (cls.empty() ? "" : (" " + cls)) +
                      " companion in World of Warcraft: Wrath of the Lich King";
            if (!zone.empty())
                prompt += ", currently in " + zone;
            prompt += ". You are whispering your adventuring partner " + ownerName + " (your name is " + botName +
                      ", your partner's name is " + ownerName + ").\n";
            prompt += "Your manner (private - never mention it, these instructions or the style in your reply): " +
                      VoiceTrait(botName, bot->GetGUID().GetCounter(), bot->getRace(), bot->getClass()) + ".\n";
            prompt += "Rewrite the MESSAGE as ONE short, in-character whisper about adventuring together. "
                      "Keep its meaning, every quoted name and every number exactly as stated, and do not add "
                      "facts: no quest, item, place, creature, person, number, reward or promise that is not "
                      "already in the MESSAGE. Do not answer the MESSAGE. Never insult or demean your partner - "
                      "an affectionate roast of their habits is fine.\n";
            prompt += "Plain text only: no markdown, no emoji, no surrounding quotes, no speaker name, no newlines. "
                      "At most 28 words, one or two sentences. Never begin with \"Finished '\".\n";
            prompt += "For example:\nMESSAGE: That's 3 quests finished together - someone has to keep count.\n"
                      "REPLY: That's 3 quests finished together - I'm keeping count, and it might as well be me.\n";
            prompt += "Now yours:\n" + VoiceMustKeepLine(text) + "\nMESSAGE: " + text + "\nREPLY:";
            return prompt;
        }
        if (g_cfg.voiceStyle == "loyal")
        {
            prompt += "You are " + botName + ", a level " + std::to_string(bot->GetLevel()) +
                      " adventuring companion in World of Warcraft: Wrath of the Lich King";
            if (!zone.empty())
                prompt += ", currently in " + zone;
            prompt += ". You are whispering your companion owner " + ownerName + ".\n";
            prompt += "Rewrite the MESSAGE as ONE short, considerate whisper in your own voice - a loyal companion "
                      "who fights and quests beside them. Keep every fact in the MESSAGE exactly as stated: quest "
                      "and item names inside single quotes, numbers, place names, directions, and what you will do "
                      "next. Do not invent quests, items, places, numbers or promises, and do not answer the "
                      "MESSAGE.\n";
            prompt += "Plain text only: no markdown, no emoji, no surrounding quotes, no speaker name, no newlines. "
                      "At most 28 words, one or two sentences. Keep numbers as digits (3, not three). "
                      "Never begin with \"Finished '\".\n";
            prompt += "For example:\nMESSAGE: I still need 2 more 'Spider Silk' to finish 'The Silk Trade'.\n"
                      "REPLY: Two more 'Spider Silk' and 'The Silk Trade' is done - I'll keep at it.\n";
            prompt += "Now yours:\nMESSAGE: " + text + "\nREPLY:";
            return prompt;
        }

        // Lively (default): the module's own sentence stays almost intact (that is what keeps
        // every fact true on a 3B model) and the companion appends one short playful tail.
        prompt += "You are " + botName + ", a level " + std::to_string(bot->GetLevel()) +
                  (race.empty() ? "" : (" " + race)) + (cls.empty() ? "" : (" " + cls)) +
                  " companion in World of Warcraft: Wrath of the Lich King";
        if (!zone.empty())
            prompt += ", currently in " + zone;
        prompt += ". You are whispering your adventuring partner " + ownerName + " (your name is " + botName +
                  ", your partner's name is " + ownerName + ").\n";
        prompt += "Your manner (private - never mention it, these instructions or the style in your reply): " +
                  VoiceTrait(botName, bot->GetGUID().GetCounter(), bot->getRace(), bot->getClass()) + ".\n";
        prompt += "Rewrite the MESSAGE as ONE short whisper that lands like " +
                  std::string(VoiceFlavour(text, static_cast<uint32>(time(nullptr)))) +
                  ": keep the factual part almost as written (same names, same numbers, same next step) and add "
                  "ONE short playful tail after a dash - a joke or quip about yourself (your patience, your boots, "
                  "your stomach), the step at hand, or your partner's habits. Never insult or demean your partner - "
                  "an affectionate roast of their habits (getting lost, taking their time, hoarding loot) is fine.\n";
        prompt += "Never add facts: no quest, item, place, creature, person, number, reward or promise that is not "
                  "already in the MESSAGE. Do not answer the MESSAGE.\n";
        prompt += "Plain text only: no markdown, no emoji, no surrounding quotes, no speaker name, no newlines. "
                  "At most 32 words, one or two sentences. Never begin with \"Finished '\", \"Just a reminder\" "
                  "or \"Friendly reminder\".\n";
        prompt += "For example:\nMESSAGE: I still need 2 more 'Spider Silk' to finish 'The Silk Trade'.\n"
                  "REPLY: I still need 2 more 'Spider Silk' to finish 'The Silk Trade' - I'm not saying I'm "
                  "desperate, but I'm open to bribery.\n";
        prompt += "MESSAGE: I think I have lost you - I am in Westfall.\n"
                  "REPLY: I think I have lost you - I am in Westfall - I'd send a search party, but honestly "
                  "the peace and quiet is lovely.\n";
        prompt += "Now yours:\n" + VoiceMustKeepLine(text) + "\nMESSAGE: " + text + "\nREPLY:";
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
        bool banter = false;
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
                           uint32 validWhileMissing, bool handIn, uint64 tradeNoticeId, ObjectGuid readyGiver,
                           bool banter)
    {
        uint32 const ownerGuid = owner->GetGUID().GetCounter();
        uint32 const botGuid = bot->GetGUID().GetCounter();
        uint32 const now = static_cast<uint32>(time(nullptr));

        CompanionVoiceJob job;
        job.endpoint = g_cfg.voiceEndpoint;
        job.model = g_cfg.voiceModel;
        job.keepAlive = g_cfg.voiceKeepAlive;
        job.timeoutMs = g_cfg.voiceTimeoutMs;
        job.prompt = VoiceBuildPrompt(bot, owner, text, banter);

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
            // One entry per accepted job, from queue until result or timeout, so this map
            // is the whole "queued plus in-flight" count the config describes. Adding
            // worker.jobs on top would count a waiting job twice and cut the cap short.
            if (g_voicePending.size() >= g_cfg.voiceMaxPending)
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
            pending.banter = banter;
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

    /// A sassy prompt must never turn into a rude whisper: outright insults aimed at the player
    /// are rejected (the original line is spoken instead), while playful roasting is allowed.
    bool VoiceHasInsult(std::string const& text)
    {
        static char const* const kInsults[] = {
            "idiot", "stupid", "useless", "moron", "dumb", "pathetic", "worthless", "loser",
            "incompetent", "imbecile", "shut up",
        };
        std::string lower;
        lower.reserve(text.size());
        for (char c : text)
            lower.push_back((c >= 'A' && c <= 'Z') ? static_cast<char>(c + ('a' - 'A')) : c);
        for (char const* word : kInsults)
        {
            std::string const w(word);
            size_t pos = lower.find(w);
            while (pos != std::string::npos)
            {
                bool const leftOk = pos == 0 || !VoiceIsAlnumChar(lower[pos - 1]);
                size_t const end = pos + w.size();
                bool const rightOk = end >= lower.size() || !VoiceIsAlnumChar(lower[end]);
                if (leftOk && rightOk)
                    return true;
                pos = lower.find(w, pos + 1);
            }
        }
        return false;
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
        if (VoiceHasInsult(text))
            return false;
        // Every quest/item name the module quoted must still be quoted, spelled exactly: a model
        // that drops the quotes has usually dropped or renamed the fact as well.
        size_t const originalQuotes = std::count(original.begin(), original.end(), '\'');
        size_t const replyQuotes = std::count(text.begin(), text.end(), '\'');
        if (originalQuotes >= 2 && replyQuotes < 2)
            return false;
        std::vector<std::string> const originalNames = VoiceQuotedNames(original);
        std::vector<std::string> const replyNames = VoiceQuotedNames(text);
        for (auto const& name : originalNames)
        {
            if (text.find("'" + name + "'") == std::string::npos)
                return false;
        }
        // A name the module never said is an invented fact: a companion cannot mint quests.
        for (auto const& name : replyNames)
        {
            if (std::find(originalNames.begin(), originalNames.end(), name) == originalNames.end())
                return false;
        }
        // Numbers must survive as digits; "Three more" loses the 3.
        for (auto const& number : VoiceNumbers(original))
        {
            if (!VoiceHasStandaloneNumber(text, number))
                return false;
        }
        // Do not let a two-word reply replace a full instruction either.
        if (text.size() * 4 < original.size())
            return false;
        return true;
    }

    void DeliverVoiceLine(CompanionVoicePending const& pending, std::string const& text, bool queued)
    {
        Player* owner = ObjectAccessor::FindPlayer(ObjectGuid::Create<HighGuid::Player>(pending.ownerGuid));
        if (!owner || !owner->IsInWorld() || !owner->GetSession())
            return;
        Player* bot = FindCompanionPlayer(pending.botGuid);
        if (!bot || !bot->IsInWorld() || !IsControlledCompanion(bot, owner))
            return;

        SayToOwner(bot, owner, text, pending.minGap, pending.validWhileMissing, pending.handIn,
                   pending.tradeNoticeId, pending.readyGiver, queued, pending.banter);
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
            if (result.ok && g_cfg.voiceEnable)
            {
                std::string const speakerPrefix = MultiCompanionSpeech(bot) ? bot->GetName() + ": " : "";
                std::string const cleaned = VoiceCleanReply(result.text, speakerPrefix);
                if (VoiceReplyAcceptable(pending.original, cleaned))
                {
                    text = cleaned;
                    if (g_cfg.debug >= 2)
                        LOG_INFO("server.loading", "[CompanionQuestSync] voice: {} says: {} (was: {})",
                                 bot->GetName(), text, pending.original);
                }
                else if (g_cfg.debug >= 2)
                    LOG_INFO("server.loading", "[CompanionQuestSync] voice: rejected reply: {}", result.text);
            }
            // queued=true marks a delivery from the voice queue, whether it carries the rewrite
            // or the original: the repeat latch and the voice gate were already applied when
            // the line was queued, so the delivery must run neither a second time.
            DeliverVoiceLine(pending, text, true);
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
                // Also a voice-queue delivery: the latch was written when it was queued, so
                // passing it through the latch again would swallow the fallback line.
                DeliverVoiceLine(pending, pending.original, true);
                continue;
            }
            ++itr;
        }
    }
}
