#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// Spoken answers beyond Windows text-to-speech: audio helpers and the request formats of the
// cloud voices. No game or Windows headers (unit-tested).
namespace TtsProtocol {
    // Which engine reads Sage's answers aloud (Sage.ini [Voice] sTtsEngine).
    enum class Engine { Windows, Natural, OpenAI, ElevenLabs };
    const char* EngineId(Engine a_engine);           // "windows", "natural", "openai", "elevenlabs"
    Engine EngineFrom(std::string_view a_id);        // unknown -> Windows

    // 16-bit mono audio.
    struct Pcm {
        int sampleRate = 0;
        std::vector<std::int16_t> samples;
        double Seconds() const { return sampleRate > 0 ? static_cast<double>(samples.size()) / sampleRate : 0.0; }
    };

    // Reads a 16-bit PCM WAV file (mono or stereo, stereo is mixed down). Tolerates the "unknown length"
    // headers streaming servers write. Returns false if it is not 16-bit PCM WAV.
    bool ParseWav(std::string_view a_bytes, Pcm& a_out);
    std::string BuildWav(const Pcm& a_pcm);
    Pcm FromPcm16(std::string_view a_littleEndianBytes, int a_sampleRate);
    Pcm FromFloat(const float* a_samples, std::size_t a_count, int a_sampleRate);   // -1..1
    void ApplyVolume(Pcm& a_pcm, int a_percent);                                     // 0..100

    // Sage's speed setting (-10..10) as a speed factor: 0 = 1.0, 10 = 2.0, -10 = 0.5.
    float SpeedFromRate(int a_rate);

    // Removes what should not be read aloud (markdown marks, emoji-like symbols) and turns line breaks
    // into plain sentence ends, so voices do not make long pauses between paragraphs.
    std::string CleanForSpeech(const std::string& a_text);
    // Splits an answer into sentences (merging very short ones, splitting very long ones at commas)
    // so the first sentence can play while the next is being made.
    // a_firstChars > 0: the first piece stays about that short (so speech starts quickly) and each next
    // piece may be twice as long as the one before, up to a_maxChars.
    std::vector<std::string> SplitSentences(const std::string& a_text, std::size_t a_maxChars = 220, std::size_t a_firstChars = 0);

    // The first persona voice hint that is in a_available (case-insensitive), or "".
    std::string PickHint(const std::vector<std::string>& a_hints, const std::vector<std::string>& a_available);
    // A Kokoro-style voice name ("bm_george"): what local OpenAI-compatible Kokoro servers accept.
    bool LooksLikeKokoroVoice(const std::string& a_name);
    // "eleven:<id>" hint -> "<id>", else "".
    std::string ElevenHint(const std::vector<std::string>& a_hints);

    // ---- OpenAI-compatible speech (OpenAI itself, or a local server such as Kokoro-FastAPI)
    inline constexpr const char* kOpenAiDefaultBase = "https://api.openai.com/v1";
    // "<base>/audio/speech". a_base empty = OpenAI. A base without /v1 gets it added.
    std::string OpenAiSpeechUrl(const std::string& a_base);
    // a_instructions is sent only to models that accept it (not tts-1 / tts-1-hd).
    std::string OpenAiSpeechBody(const std::string& a_model, const std::string& a_voice, const std::string& a_text, float a_speed,
        const std::string& a_instructions);
    const std::vector<std::string>& OpenAiVoices();

    // ---- ElevenLabs
    inline constexpr int kElevenSampleRate = 24000;   // we ask for raw 16-bit PCM at this rate
    std::string ElevenLabsUrl(const std::string& a_voiceId);
    std::string ElevenLabsBody(const std::string& a_text, const std::string& a_modelId, float a_speed);

    // A short, readable reason for an HTTP error from a voice service.
    std::string DescribeHttpError(int a_status, const std::string& a_body, const std::string& a_service);
}
