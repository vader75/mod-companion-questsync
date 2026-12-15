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
        for key, value in (
            ("CompanionQuestSync.Voice.Enable", "0"),
            ("CompanionQuestSync.Voice.Endpoint", '"http://127.0.0.1:11434"'),
            ("CompanionQuestSync.Voice.Model", '"qwen2.5:3b"'),
            ("CompanionQuestSync.Voice.TimeoutMs", "3000"),
            ("CompanionQuestSync.Voice.KeepAlive", '"30m"'),
            ("CompanionQuestSync.Voice.MaxPending", "4"),
        ):
            self.assertIn(f"{key} = {value}", CONF)
        docs = (ROOT / "docs" / "companion-voice.md").read_text(encoding="utf-8")
        for key in ("Voice.Enable", "Voice.Endpoint", "Voice.Model", "Voice.TimeoutMs",
                    "Voice.KeepAlive", "Voice.MaxPending"):
            self.assertIn(key, docs)

    def test_say_to_owner_is_the_only_gate(self):
        body = SOURCE.split("bool SayToOwner(Player* bot, Player* owner, std::string const& text, uint32 minGap,", 1)[1][:1400]
        self.assertIn("!voiced && VoiceEligible(", body)
        self.assertIn("QueueVoiceRewrite(", body)
        # The delivery re-enters SayToOwner with voiced=true, so no whisper bypasses the rate
        # limit, the queue or the stale-quest checks.
        self.assertIn("SayToOwner(bot, owner, text, pending.minGap, pending.validWhileMissing, pending.handIn,",
                      VOICE)
        self.assertIn("pending.tradeNoticeId, pending.readyGiver, voiced);", VOICE)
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
        self.assertIn("num_predict", VOICE)
        self.assertIn("temperature", VOICE)
        self.assertIn("keep_alive", VOICE)
        self.assertIn("http::verb::post", VOICE)
        self.assertIn("http://", VOICE)           # plain HTTP only
        self.assertNotIn("https://", VOICE)

    def test_replies_are_checked_and_fall_back_to_the_original(self):
        for guard in ("text.size() > 320", "VoiceStartsWith(text, \"Finished '\")",
                      "VoiceStartsWith(text, \"CSYNC\")",
                      "originalQuotes >= 2 && replyQuotes < 2",
                      "text.size() * 4 < original.size()"):
            self.assertIn(guard, VOICE)
        self.assertIn("std::string text = pending.original;", VOICE)
        self.assertIn("DeliverVoiceLine(pending, pending.original, false);", VOICE)  # timeout fallback
        self.assertIn("if (result.ok && g_cfg.voiceEnable)", VOICE)

    def test_backlog_is_capped_and_duplicates_are_not_requested_twice(self):
        self.assertIn("g_voicePending.size() + worker.jobs.size() >= g_cfg.voiceMaxPending", VOICE)
        self.assertIn("pending.second.botGuid == botGuid && pending.second.original == text", VOICE)
        self.assertIn("if (worker.results.size() < 32)", VOICE)


if __name__ == "__main__":
    unittest.main()
