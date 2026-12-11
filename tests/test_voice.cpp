#include "doctest.h"
#include "TtsProtocol.h"
#include "VoiceCatalog.h"

#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

using namespace TtsProtocol;

TEST_CASE("voice engine ids round-trip") {
    for (auto e : { Engine::Windows, Engine::Natural, Engine::OpenAI, Engine::ElevenLabs }) CHECK(EngineFrom(EngineId(e)) == e);
    CHECK(EngineFrom("nonsense") == Engine::Windows);
}

TEST_CASE("WAV build and parse round-trip") {
    Pcm p;
    p.sampleRate = 24000;
    p.samples = { 0, 1000, -1000, 32767, -32768 };
    const auto wav = BuildWav(p);
    CHECK(wav.size() == 44 + 10);
    Pcm q;
    REQUIRE(ParseWav(wav, q));
    CHECK(q.sampleRate == 24000);
    CHECK(q.samples == p.samples);
}

TEST_CASE("WAV from a streaming server with an unknown length, stereo mixed down") {
    std::string w = "RIFF\xFF\xFF\xFF\xFFWAVEfmt ";
    auto put32 = [&](std::uint32_t v) { for (int i = 0; i < 4; ++i) w.push_back(static_cast<char>((v >> (8 * i)) & 0xFF)); };
    auto put16 = [&](std::uint16_t v) { w.push_back(static_cast<char>(v & 0xFF)); w.push_back(static_cast<char>(v >> 8)); };
    put32(16); put16(1); put16(2); put32(22050); put32(22050 * 4); put16(4); put16(16);
    w += "LIST"; put32(4); w += "abcd";   // an extra chunk to skip
    w += "data"; put32(0xFFFFFFFF);
    put16(100); put16(300); put16(static_cast<std::uint16_t>(-100)); put16(static_cast<std::uint16_t>(-300));
    Pcm q;
    REQUIRE(ParseWav(w, q));
    CHECK(q.sampleRate == 22050);
    REQUIRE(q.samples.size() == 2);
    CHECK(q.samples[0] == 200);
    CHECK(q.samples[1] == -200);
    CHECK_FALSE(ParseWav("not a wav file at all", q));
}

TEST_CASE("raw PCM, float samples and volume") {
    const std::string raw = std::string("\x10\x00\xF0\xFF", 4);
    auto p = FromPcm16(raw, 24000);
    REQUIRE(p.samples.size() == 2);
    CHECK(p.samples[0] == 16);
    CHECK(p.samples[1] == -16);
    const float f[] = { 0.0f, 1.0f, -1.0f, 2.0f };
    auto q = FromFloat(f, 4, 16000);
    CHECK(q.samples[1] == 32767);
    CHECK(q.samples[2] == -32767);
    CHECK(q.samples[3] == 32767);
    ApplyVolume(q, 50);
    CHECK(q.samples[1] == 16383);
    CHECK(q.Seconds() == doctest::Approx(4.0 / 16000));
}

TEST_CASE("speed from Sage's -10..10 rate") {
    CHECK(SpeedFromRate(0) == doctest::Approx(1.0f));
    CHECK(SpeedFromRate(10) == doctest::Approx(2.0f));
    CHECK(SpeedFromRate(-10) == doctest::Approx(0.5f));
    CHECK(SpeedFromRate(99) == doctest::Approx(2.0f));
}

TEST_CASE("text is cleaned and split for speech") {
    CHECK(CleanForSpeech("**Answer:** the `draugr`  is   weak to fire \xF0\x9F\x94\xA5.") == "Answer: the draugr is weak to fire .");
    const auto s = SplitSentences("Answer: Yes. The draugr deathlord is level 40 and uses Unrelenting Force. Keep your distance! Use fire, it has 1.5 times weakness.");
    REQUIRE(s.size() == 1);   // short answers are read in one go
    CHECK(s[0] == "Answer: Yes. The draugr deathlord is level 40 and uses Unrelenting Force. Keep your distance! Use fire, it has 1.5 times weakness.");
    const auto g = SplitSentences("Hello Master. The bandit chief ahead is level 30 and carries a two-handed axe of fire damage. "
                                  "He is weak to frost, so use your Ice Spike, and keep the archers in sight on the left tower above you.");
    REQUIRE(g.size() == 1);
    const auto f = SplitSentences("Hello Master. The bandit chief ahead is level 30 and carries a two-handed axe of fire damage. "
                                  "He is weak to frost, so use your Ice Spike. Keep the archers in sight on the left tower above you. "
                                  "Then loot the chest behind the throne, it holds the key to the cellar where the prisoners are kept.", 260, 90);
    REQUIRE(f.size() >= 2);
    CHECK(f[0].rfind("Hello Master. The bandit chief", 0) == 0);   // the greeting is never read alone
    CHECK(f[0].size() < 110);                                       // the first piece is short: speech starts quickly
    CHECK(f[1].size() > f[0].size());                               // later pieces are longer
    for (auto& p : f) CHECK(p.size() <= 260);
}

TEST_CASE("line breaks do not make long pauses") {
    CHECK(CleanForSpeech("Hello Master\n\nThe road is clear.\nGo north") == "Hello Master. The road is clear. Go north");
    CHECK(CleanForSpeech("Report:\n- Health 80.") == "Report: - Health 80.");
}

TEST_CASE("persona voice hints") {
    CHECK(PickHint({ "bm_george", "onyx", "male" }, { "alloy", "Onyx" }) == "Onyx");
    CHECK(PickHint({ "bm_george" }, { "alloy" }) == "");
    CHECK(LooksLikeKokoroVoice("bm_george"));
    CHECK_FALSE(LooksLikeKokoroVoice("onyx"));
    CHECK(ElevenHint({ "male", "eleven:abc123" }) == "abc123");
    CHECK(ElevenHint({ "eleven:" }) == "");
}

TEST_CASE("sentence splitting: long sentences, short tails, empty text") {
    CHECK(SplitSentences("").empty());
    CHECK(SplitSentences("Ok.") == std::vector<std::string>{ "Ok." });
    std::string longText;
    for (int i = 0; i < 30; ++i) longText += "word" + std::to_string(i) + ", ";
    longText += "end.";
    const auto parts = SplitSentences(longText, 60);
    CHECK(parts.size() > 3);
    for (auto& p : parts) CHECK(p.size() <= 60);
    const auto tail = SplitSentences("This is a sentence that is long enough to stand on its own, really. Yes.");
    CHECK(tail == std::vector<std::string>{ "This is a sentence that is long enough to stand on its own, really. Yes." });
}

TEST_CASE("OpenAI-compatible speech requests") {
    CHECK(OpenAiSpeechUrl("") == "https://api.openai.com/v1/audio/speech");
    CHECK(OpenAiSpeechUrl("http://localhost:8880/v1/") == "http://localhost:8880/v1/audio/speech");
    CHECK(OpenAiSpeechUrl("http://localhost:8880") == "http://localhost:8880/v1/audio/speech");
    CHECK(OpenAiSpeechUrl("http://x/v1/audio/speech") == "http://x/v1/audio/speech");
    auto j = nlohmann::json::parse(OpenAiSpeechBody("gpt-4o-mini-tts", "onyx", "Hello", 9.0f, "Speak like an old wizard."));
    CHECK(j["model"] == "gpt-4o-mini-tts");
    CHECK(j["voice"] == "onyx");
    CHECK(j["input"] == "Hello");
    CHECK(j["response_format"] == "wav");
    CHECK(j["speed"].get<float>() == doctest::Approx(4.0f));
    CHECK(j["instructions"] == "Speak like an old wizard.");
    j = nlohmann::json::parse(OpenAiSpeechBody("tts-1", "", "Hi", 1.0f, "ignored"));
    CHECK_FALSE(j.contains("instructions"));
    CHECK(j["voice"] == "onyx");
    CHECK(!OpenAiVoices().empty());
}

TEST_CASE("ElevenLabs requests") {
    CHECK(ElevenLabsUrl("JBFqnCBsd6RMkjVDRZzb") == "https://api.elevenlabs.io/v1/text-to-speech/JBFqnCBsd6RMkjVDRZzb?output_format=pcm_24000");
    CHECK(ElevenLabsUrl("../../evil?x=1") == "https://api.elevenlabs.io/v1/text-to-speech/evilx1?output_format=pcm_24000");
    auto j = nlohmann::json::parse(ElevenLabsBody("Hi", "", 2.0f));
    CHECK(j["model_id"] == "eleven_flash_v2_5");
    CHECK(j["voice_settings"]["speed"].get<float>() == doctest::Approx(1.2f));
}

TEST_CASE("voice service errors are readable") {
    CHECK(DescribeHttpError(401, R"({"error":{"message":"Incorrect API key"}})", "OpenAI").find("refused the API key") != std::string::npos);
    CHECK(DescribeHttpError(422, R"({"detail":[{"msg":"bad voice"}]})", "ElevenLabs").find("bad voice") != std::string::npos);
    CHECK(DescribeHttpError(404, "not json", "X").find("does not know") != std::string::npos);
}

TEST_CASE("whisper catalog") {
    const auto& m = VoiceCatalog::WhisperModels();
    REQUIRE(m.size() >= 4);
    int recommended = 0;
    for (auto& w : m) recommended += w.recommended ? 1 : 0;
    CHECK(recommended == 1);
    CHECK(VoiceCatalog::FindWhisperModel("ggml-base.bin") != nullptr);
    CHECK(VoiceCatalog::FindWhisperModel("nope.bin") == nullptr);
    CHECK(VoiceCatalog::WhisperUrl("ggml-base.bin") == "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/ggml-base.bin");
}

TEST_CASE("natural voice folders are recognised") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "sage_voice_test";
    fs::remove_all(dir);
    // Kokoro 1.0: 54 voices in voices.bin
    const fs::path k = dir / "kokoro-multi-lang-v1_0";
    fs::create_directories(k / "espeak-ng-data");
    { std::ofstream(k / "model.onnx") << "x"; }
    { std::ofstream(k / "tokens.txt") << "x"; }
    { std::ofstream(k / "lexicon-us-en.txt") << "x"; }
    { std::ofstream(k / "lexicon-zh.txt") << "x"; }
    fs::resize_file((std::ofstream(k / "voices.bin"), k / "voices.bin"), 54ull * 510 * 256 * 4);
    auto m = VoiceCatalog::DetectNaturalModel(k);
    CHECK(m.kind == VoiceCatalog::NaturalKind::Kokoro);
    REQUIRE(m.speakers.size() == 54);
    CHECK(m.speakers[3] == "af_heart");
    CHECK(m.speakers[30] == "ff_siwis");
    CHECK(m.lexicons.find("lexicon-us-en.txt") != std::string::npos);
    CHECK(m.lexicons.find(",") != std::string::npos);
    CHECK(m.Describe() == "kokoro-multi-lang-v1_0 (Kokoro, 54 voices)");

    // Piper: <voice>.onnx + tokens.txt + espeak-ng-data, names from speakers.txt
    const fs::path p = dir / "vits-piper-en_GB-alan-medium";
    fs::create_directories(p / "espeak-ng-data");
    { std::ofstream(p / "en_GB-alan-medium.onnx") << "x"; }
    { std::ofstream(p / "tokens.txt") << "x"; }
    { std::ofstream(p / "speakers.txt") << "Alan\r\n\r\n"; }
    m = VoiceCatalog::DetectNaturalModel(p);
    CHECK(m.kind == VoiceCatalog::NaturalKind::Piper);
    CHECK(m.speakers == std::vector<std::string>{ "Alan" });

    // not a model
    const fs::path n = dir / "runtime";
    fs::create_directories(n);
    { std::ofstream(n / "onnxruntime.dll") << "x"; }
    CHECK(VoiceCatalog::DetectNaturalModel(n).kind == VoiceCatalog::NaturalKind::None);
    CHECK(VoiceCatalog::DetectNaturalModel(dir / "missing").kind == VoiceCatalog::NaturalKind::None);
    fs::remove_all(dir);
}

TEST_CASE("Kokoro voice languages and labels") {
    CHECK(VoiceCatalog::KokoroLanguage("ff_siwis") == "fr");
    CHECK(VoiceCatalog::KokoroLanguage("af_heart") == "");
    CHECK(VoiceCatalog::KokoroLanguage("bm_george") == "");
    CHECK(VoiceCatalog::KokoroLanguage("Voice 1") == "");
    CHECK(VoiceCatalog::SpeakerLabel("bm_george") == "bm_george (British English, male)");
    CHECK(VoiceCatalog::SpeakerLabel("Alan") == "Alan");
}
