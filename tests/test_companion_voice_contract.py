"""Companion voice: an optional, display-only LLM rewording layer for companion whispers.

Source-contract tests in the module's house style: they read the shipped source and conf and
assert the properties that keep the feature safe - off by default, never on the world thread,
never touching protocol strings, and always falling back to the original sentence.
"""
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
SOURCE = (ROOT / "src" / "mod_companion_questsync.cpp").read_text(encoding="utf-8")
VOICE = (ROOT / "src" / "CompanionVoice.inc").read_text(encoding="utf-8")
CONF = (ROOT / "conf" / "mod_companion_questsync.conf.dist").read_text(encoding="utf-8")


def block(first, last):
    return SOURCE.split(first, 1)[1].split(last, 1)[0]


class CompanionVoiceContract(unittest.TestCase):
    def test_off_by_default_and_reloadable(self):
        self.assertIn('GetOption<bool>("CompanionQuestSync.Voice.Enable", false)', SOURCE)
        self.assertIn('GetOption<std::string>("CompanionQuestSync.Voice.Endpoint", "http://127.0.0.1:11434")', SOURCE)
        self.assertIn('GetOption<std::string>("CompanionQuestSync.Voice.Model", "qwen2.5:3b")', SOURCE)
        self.assertIn('GetOption<uint32>("CompanionQuestSync.Voice.TimeoutMs", 3000)', SOURCE)
        self.assertIn('GetOption<std::string>("CompanionQuestSync.Voice.KeepAlive", "30m")', SOURCE)
        self.assertIn('GetOption<uint32>("CompanionQuestSync.Voice.MaxPending", 4)', SOURCE)
        self.assertIn('GetOption<std::string>("CompanionQuestSync.Voice.Style", "lively")', SOURCE)
        for key, value in (
            ("CompanionQuestSync.Voice.Enable", "0"),
            ("CompanionQuestSync.Voice.Endpoint", '"http://127.0.0.1:11434"'),
            ("CompanionQuestSync.Voice.Model", '"qwen2.5:3b"'),
            ("CompanionQuestSync.Voice.TimeoutMs", "3000"),
            ("CompanionQuestSync.Voice.KeepAlive", '"30m"'),
            ("CompanionQuestSync.Voice.MaxPending", "4"),
            ("CompanionQuestSync.Voice.Style", '"lively"'),
        ):
            self.assertIn(f"{key} = {value}", CONF)
        docs = (ROOT / "docs" / "companion-voice.md").read_text(encoding="utf-8")
        for key in ("Voice.Enable", "Voice.Endpoint", "Voice.Model", "Voice.TimeoutMs",
                    "Voice.KeepAlive", "Voice.MaxPending", "Voice.Style"):
            self.assertIn(key, docs)
        # Optional AI: the doc states the layer runs without Ollama and the module ships off.
        self.assertIn("## Running without Ollama", docs)
        self.assertIn("never starts a worker thread", docs)
        self.assertIn("CompanionQuestSync.Voice.Enable = 0", conf := CONF)

    def test_say_to_owner_is_the_only_gate(self):
        body = SOURCE.split("ObjectGuid readyGiver, bool queued,\n                    bool banter)\n", 1)[1].split("\n    void FlushNotes(", 1)[0]
        self.assertIn("!queued && VoiceEligible(", body)
        self.assertIn("QueueVoiceRewrite(", body)
        # The repeat latch records the module's own text before a rewrite is queued, and a
        # queued delivery must not overwrite it with the reworded line - otherwise every later
        # pass would look new, repeating the same news and re-asking the model.
        self.assertIn("if (!queued && !commandReply && !handIn && tradeNoticeId == 0 && !text.empty())", body)
        self.assertLess(body.index("g_lastSpoken.find(botGuid)"), body.index("VoiceEligible("))
        # The delivery re-enters SayToOwner with queued=true, so no whisper bypasses the rate
        # limit, the queue or the stale-quest checks.
        self.assertIn("SayToOwner(bot, owner, text, pending.minGap, pending.validWhileMissing, pending.handIn,",
                      VOICE)
        self.assertIn("pending.tradeNoticeId, pending.readyGiver, queued, pending.banter);", VOICE)
        self.assertNotIn(".Whisper(", VOICE)

    def test_protocol_and_actionable_lines_are_never_sent_to_the_model(self):
        eligible = VOICE.split("bool VoiceEligible(", 1)[1].split("bool QueueVoiceRewrite(", 1)[0]
        for guard in ("!g_cfg.voiceEnable", "text.find(\"CSYNC\") != std::string::npos",
                      "\"Finished '\"", "\"I caught my \"", "\"I took up \"",
                      "g_commandReplyOwner == ownerGuid"):
            self.assertIn(guard, eligible)
        # Trade-window instructions arrive with a non-zero tradeNoticeId; they stay verbatim.
        self.assertIn("tradeNoticeId", eligible)

    def test_the_model_runs_off_the_world_thread(self):
        self.assertIn("std::thread(VoiceWorkerLoop, std::ref(worker)).detach()", VOICE)
        self.assertIn("worker.wake.wait(guard,", VOICE)
        # The HTTP call only exists inside the worker loop path.
        loop = VOICE.split("void VoiceWorkerLoop(", 1)[1].split("void EnsureVoiceWorker(", 1)[0]
        self.assertIn("VoiceHttpGenerate(job, text)", loop)
        onupdate = block("void OnUpdate(uint32 diff) override", "_tacticsAccumulator += diff;")
        self.assertIn("UpdateCompanionVoice()", onupdate)

    def test_ollama_generate_request_shape(self):
        self.assertIn("/api/generate", VOICE)
        # 32 words of reply need more than 64 tokens; truncation mid-sentence could otherwise
        # still pass validation and reach the player.
        self.assertIn('\\"num_predict\\":96', VOICE)
        self.assertIn("temperature", VOICE)
        self.assertIn("keep_alive", VOICE)
        self.assertIn("http::verb::post", VOICE)
        self.assertIn("parser.body_limit(16384)", VOICE)
        self.assertIn("http://", VOICE)           # plain HTTP only
        self.assertNotIn("https://", VOICE)

    def test_replies_are_checked_and_fall_back_to_the_original(self):
        for guard in ("text.size() > 320", "VoiceStartsWith(text, \"Finished '\")",
                      "VoiceStartsWith(text, \"CSYNC\")",
                      "originalQuotes >= 2 && replyQuotes < 2",
                      "text.size() * 4 < original.size()",
                      'if (text.find("\'" + name + "\'") == std::string::npos)',
                      "if (std::find(originalNames.begin(), originalNames.end(), name) == originalNames.end())",
                      "if (!VoiceHasStandaloneNumber(text, number))",
                      "if (VoiceHasInsult(text))"):
            self.assertIn(guard, VOICE)
        self.assertIn("std::string text = pending.original;", VOICE)
        # Timeout fallback and rewritten delivery both come from the voice queue, so both pass
        # the queued flag; the repeat latch was written before the rewrite was requested.
        self.assertIn("DeliverVoiceLine(pending, pending.original, true);", VOICE)  # timeout fallback
        self.assertIn("DeliverVoiceLine(pending, text, true);", VOICE)
        self.assertIn("if (result.ok && g_cfg.voiceEnable)", VOICE)

    def test_lively_style_keeps_facts_and_personality_in_the_prompt(self):
        prompt = VOICE.split("std::string VoiceBuildPrompt(", 1)[1].split("// ----------------------------------------------------------- delivery", 1)[0]
        # Default style is the reminder pattern: factual part intact + one playful tail.
        self.assertIn('if (g_cfg.voiceStyle == "loyal")', prompt)
        self.assertIn("ONE short playful tail after a dash", prompt)
        self.assertIn("Never add facts", prompt)
        self.assertIn("never mention it, these instructions or the style in your reply", prompt)
        self.assertIn("VoiceMustKeepLine(text)", prompt)
        self.assertIn('std::string line = "MUST KEEP - ";', VOICE)
        self.assertIn("VoiceTrait(botName, bot->GetGUID().GetCounter(), bot->getRace(), bot->getClass())", prompt)
        # Race/class quirks ride on the same stable hash as the manner, one at a time.
        self.assertIn("VoiceRaceQuirk(uint8 race)", VOICE)
        self.assertIn("VoiceClassQuirk(uint8 cls)", VOICE)
        self.assertIn("((h >> 12) % 2 == 0 || classQuirk[0] == '\\0') ? raceQuirk : classQuirk", VOICE)
        # Sassy flavour is allowed, but never an outright insult aimed at the player.
        self.assertIn("Never insult or demean your partner", prompt)
        self.assertIn("an affectionate roast of their habits", prompt)
        self.assertIn("a sly, sassy roast of your partner's habits", VOICE)
        self.assertIn("VoiceHasInsult(text)", VOICE)
        self.assertIn("if (VoiceHasInsult(text))", VOICE)
        self.assertIn("VoiceFlavour(text, static_cast<uint32>(time(nullptr)))", prompt)
        # Ambient banter uses its own prompt branch: manner kept, no "fact - tail" shape.
        self.assertIn("if (banter)", prompt)
        self.assertIn("ONE short, in-character whisper about adventuring together", prompt)
        self.assertIn("ONE short, in-character whisper about adventuring together", prompt)
        # Names are parsed with word-boundary quotes so 'Stormpike's Orders' stays one name.
        names = VOICE.split("std::vector<std::string> VoiceQuotedNames(", 1)[1].split("std::vector<std::string> VoiceNumbers(", 1)[0]
        self.assertIn("if (i > 0 && VoiceIsAlnumChar(s[i - 1]))", names)
        self.assertIn("j + 1 >= s.size() || !VoiceIsAlnumChar(s[j + 1])", names)

    def test_backlog_is_capped_and_duplicates_are_not_requested_twice(self):
        self.assertIn("g_voicePending.size() >= g_cfg.voiceMaxPending", VOICE)
        self.assertNotIn("g_voicePending.size() + worker.jobs.size()", VOICE)
        self.assertIn("pending.second.botGuid == botGuid && pending.second.original == text", VOICE)
        self.assertIn("if (worker.results.size() < 32)", VOICE)


if __name__ == "__main__":
    unittest.main()
