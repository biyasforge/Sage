#include "TtsProtocol.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include <nlohmann/json.hpp>

using json = nlohmann::json;

namespace {
    std::uint32_t Read32(std::string_view a_b, std::size_t a_pos) {
        return static_cast<std::uint32_t>(static_cast<unsigned char>(a_b[a_pos])) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(a_b[a_pos + 1])) << 8) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(a_b[a_pos + 2])) << 16) |
               (static_cast<std::uint32_t>(static_cast<unsigned char>(a_b[a_pos + 3])) << 24);
    }
    std::uint16_t Read16(std::string_view a_b, std::size_t a_pos) {
        return static_cast<std::uint16_t>(static_cast<unsigned char>(a_b[a_pos]) | (static_cast<unsigned char>(a_b[a_pos + 1]) << 8));
    }
    void Put32(std::string& a_s, std::uint32_t a_v) {
        for (int i = 0; i < 4; ++i) a_s.push_back(static_cast<char>((a_v >> (8 * i)) & 0xFF));
    }
    void Put16(std::string& a_s, std::uint16_t a_v) {
        a_s.push_back(static_cast<char>(a_v & 0xFF));
        a_s.push_back(static_cast<char>((a_v >> 8) & 0xFF));
    }

    std::string Trim(std::string s) {
        const auto notSpace = [](unsigned char c) { return !std::isspace(c); };
        s.erase(s.begin(), std::find_if(s.begin(), s.end(), notSpace));
        s.erase(std::find_if(s.rbegin(), s.rend(), notSpace).base(), s.end());
        return s;
    }

    bool EndsSentence(const std::string& a_s, std::size_t a_i) {
        const char c = a_s[a_i];
        if (c == '\n') return true;
        if (c != '.' && c != '!' && c != '?' && c != ';') {
            // "…" (U+2026) and the CJK full stop "。" (U+3002)
            if (a_i >= 2 && a_s.compare(a_i - 2, 3, "\xE2\x80\xA6") == 0) return true;
            if (a_i >= 2 && a_s.compare(a_i - 2, 3, "\xE3\x80\x82") == 0) return true;
            return false;
        }
        if (a_i + 1 >= a_s.size()) return true;
        const char next = a_s[a_i + 1];
        if (c == '.' && a_i > 0 && std::isdigit(static_cast<unsigned char>(a_s[a_i - 1])) && std::isdigit(static_cast<unsigned char>(next)))
            return false;   // 1.5
        return next == ' ' || next == '\n' || next == '"' || next == '\'' || next == ')';
    }

    // Splits a too-long piece at a comma, or at a space, before a_max.
    void AddLong(std::vector<std::string>& a_out, std::string a_piece, std::size_t a_max) {
        while (a_piece.size() > a_max) {
            std::size_t cut = a_piece.rfind(", ", a_max - 2);   // keep the comma, cut after it
            if (cut == std::string::npos || cut < a_max / 3) cut = a_piece.rfind(' ', a_max - 1);
            if (cut == std::string::npos || cut == 0) cut = a_max;
            else ++cut;
            a_out.push_back(Trim(a_piece.substr(0, cut)));
            a_piece = Trim(a_piece.substr(cut));
        }
        if (!a_piece.empty()) a_out.push_back(a_piece);
    }

    std::string Shorten(std::string a_s, std::size_t a_max) {
        if (a_s.size() > a_max) a_s = a_s.substr(0, a_max) + "...";
        return a_s;
    }
}

const char* TtsProtocol::EngineId(Engine a_engine) {
    switch (a_engine) {
    case Engine::Natural: return "natural";
    case Engine::OpenAI: return "openai";
    case Engine::ElevenLabs: return "elevenlabs";
    default: return "windows";
    }
}

TtsProtocol::Engine TtsProtocol::EngineFrom(std::string_view a_id) {
    if (a_id == "natural") return Engine::Natural;
    if (a_id == "openai") return Engine::OpenAI;
    if (a_id == "elevenlabs") return Engine::ElevenLabs;
    return Engine::Windows;
}

bool TtsProtocol::ParseWav(std::string_view a_b, Pcm& a_out) {
    a_out = {};
    if (a_b.size() < 12 || a_b.substr(0, 4) != "RIFF" || a_b.substr(8, 4) != "WAVE") return false;
    std::size_t pos = 12;
    int channels = 0, bits = 0, format = 0, rate = 0;
    while (pos + 8 <= a_b.size()) {
        const auto id = a_b.substr(pos, 4);
        std::uint64_t size = Read32(a_b, pos + 4);
        pos += 8;
        if (id == "fmt ") {
            if (size < 16 || pos + 16 > a_b.size()) return false;
            format = Read16(a_b, pos);
            channels = Read16(a_b, pos + 2);
            rate = static_cast<int>(Read32(a_b, pos + 4));
            bits = Read16(a_b, pos + 14);
            if (format == 0xFFFE && size >= 26 && pos + 26 <= a_b.size()) format = Read16(a_b, pos + 24);   // WAVE_FORMAT_EXTENSIBLE
        } else if (id == "data") {
            if (format != 1 || bits != 16 || channels < 1 || channels > 2 || rate <= 0) return false;
            const std::size_t avail = a_b.size() - pos;
            if (size == 0 || size > avail) size = avail;   // streamed files often say 0 or 0xFFFFFFFF
            const std::size_t frames = static_cast<std::size_t>(size) / (2u * static_cast<std::size_t>(channels));
            a_out.sampleRate = rate;
            a_out.samples.resize(frames);
            for (std::size_t f = 0; f < frames; ++f) {
                if (channels == 1) {
                    a_out.samples[f] = static_cast<std::int16_t>(Read16(a_b, pos + f * 2));
                } else {
                    const int l = static_cast<std::int16_t>(Read16(a_b, pos + f * 4));
                    const int r = static_cast<std::int16_t>(Read16(a_b, pos + f * 4 + 2));
                    a_out.samples[f] = static_cast<std::int16_t>((l + r) / 2);
                }
            }
            return true;
        }
        if (size > a_b.size() - std::min(pos, a_b.size())) return false;
        pos += static_cast<std::size_t>(size) + (size & 1);
    }
    return false;
}

std::string TtsProtocol::BuildWav(const Pcm& a_pcm) {
    const auto dataBytes = static_cast<std::uint32_t>(a_pcm.samples.size() * 2);
    std::string s;
    s.reserve(44 + dataBytes);
    s += "RIFF";
    Put32(s, 36 + dataBytes);
    s += "WAVEfmt ";
    Put32(s, 16);
    Put16(s, 1);   // PCM
    Put16(s, 1);   // mono
    Put32(s, static_cast<std::uint32_t>(a_pcm.sampleRate));
    Put32(s, static_cast<std::uint32_t>(a_pcm.sampleRate) * 2);
    Put16(s, 2);
    Put16(s, 16);
    s += "data";
    Put32(s, dataBytes);
    for (auto v : a_pcm.samples) Put16(s, static_cast<std::uint16_t>(v));
    return s;
}

TtsProtocol::Pcm TtsProtocol::FromPcm16(std::string_view a_b, int a_sampleRate) {
    Pcm p;
    p.sampleRate = a_sampleRate;
    p.samples.resize(a_b.size() / 2);
    for (std::size_t i = 0; i < p.samples.size(); ++i) p.samples[i] = static_cast<std::int16_t>(Read16(a_b, i * 2));
    return p;
}

TtsProtocol::Pcm TtsProtocol::FromFloat(const float* a_samples, std::size_t a_count, int a_sampleRate) {
    Pcm p;
    p.sampleRate = a_sampleRate;
    p.samples.resize(a_count);
    for (std::size_t i = 0; i < a_count; ++i) {
        const float v = std::clamp(a_samples[i], -1.0f, 1.0f);
        p.samples[i] = static_cast<std::int16_t>(std::lround(v * 32767.0f));
    }
    return p;
}

void TtsProtocol::ApplyVolume(Pcm& a_pcm, int a_percent) {
    a_percent = std::clamp(a_percent, 0, 100);
    if (a_percent == 100) return;
    for (auto& v : a_pcm.samples) v = static_cast<std::int16_t>(static_cast<int>(v) * a_percent / 100);
}

float TtsProtocol::SpeedFromRate(int a_rate) {
    return std::pow(2.0f, static_cast<float>(std::clamp(a_rate, -10, 10)) / 10.0f);
}

std::string TtsProtocol::CleanForSpeech(const std::string& a_text) {
    std::string out;
    out.reserve(a_text.size());
    for (std::size_t i = 0; i < a_text.size(); ++i) {
        const auto c = static_cast<unsigned char>(a_text[i]);
        if (c >= 0xF0) {   // 4-byte UTF-8: emoji and other symbols voices read badly
            i += 3;
            continue;
        }
        if (c == '*' || c == '#' || c == '`' || c == '~' || c == '|' || c == '\r') continue;
        if (c == '\n') {
            // a paragraph break: end the sentence if needed, then just a space (no long pause)
            std::size_t k = out.size();
            while (k > 0 && out[k - 1] == ' ') --k;
            if (k > 0 && std::string_view(".!?:;,").find(out[k - 1]) == std::string_view::npos) out.insert(k, ".");
            out.push_back(' ');
            continue;
        }
        if (c == '_') {
            out.push_back(' ');
            continue;
        }
        out.push_back(static_cast<char>(c));
    }
    // collapse runs of spaces, keep line breaks (they end sentences)
    std::string collapsed;
    for (const char ch : out) {
        if (ch == ' ' && !collapsed.empty() && collapsed.back() == ' ') continue;
        collapsed.push_back(ch);
    }
    return Trim(collapsed);
}

std::vector<std::string> TtsProtocol::SplitSentences(const std::string& a_text, std::size_t a_maxChars, std::size_t a_firstChars) {
    std::vector<std::string> raw;
    std::string cur;
    for (std::size_t i = 0; i < a_text.size(); ++i) {
        cur.push_back(a_text[i]);
        if (EndsSentence(a_text, i)) {
            if (auto t = Trim(cur); !t.empty()) raw.push_back(t);
            cur.clear();
        }
    }
    if (auto t = Trim(cur); !t.empty()) raw.push_back(t);

    // Pieces grow: the first one is short so the voice starts at once, each next one may be twice
    // as long (it is made while the one before plays). Very short pieces ("Hello Master.", "Answer:")
    // are never read alone, so the voice does not stop after a greeting.
    constexpr std::size_t kMinPiece = 30;
    const std::size_t maxChars = std::max<std::size_t>(a_maxChars, 40);
    std::size_t budget = a_firstChars ? std::min(a_firstChars, maxChars) : maxChars;
    std::vector<std::string> out;
    std::string carry;
    auto flush = [&] {
        AddLong(out, carry, maxChars);
        carry.clear();
        budget = std::min(maxChars, budget * 2);
    };
    for (auto& r : raw) {
        if (carry.size() >= kMinPiece && carry.size() + 1 + r.size() > budget) flush();
        carry = carry.empty() ? r : carry + " " + r;
    }
    if (!carry.empty()) {
        if (carry.size() < kMinPiece && !out.empty() && out.back().size() + 1 + carry.size() <= maxChars) out.back() += " " + carry;
        else flush();
    }
    return out;
}

std::string TtsProtocol::PickHint(const std::vector<std::string>& a_hints, const std::vector<std::string>& a_available) {
    auto lower = [](std::string x) {
        std::transform(x.begin(), x.end(), x.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return x;
    };
    for (const auto& h : a_hints)
        for (const auto& a : a_available)
            if (lower(h) == lower(a)) return a;
    return {};
}

bool TtsProtocol::LooksLikeKokoroVoice(const std::string& a_name) {
    return a_name.size() > 3 && std::islower(static_cast<unsigned char>(a_name[0])) && std::islower(static_cast<unsigned char>(a_name[1])) &&
           a_name[2] == '_';
}

std::string TtsProtocol::ElevenHint(const std::vector<std::string>& a_hints) {
    for (const auto& h : a_hints)
        if (h.rfind("eleven:", 0) == 0 && h.size() > 7) return h.substr(7);
    return {};
}

std::string TtsProtocol::OpenAiSpeechUrl(const std::string& a_base) {
    std::string base = Trim(a_base);
    if (base.empty()) base = kOpenAiDefaultBase;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (base.size() >= 13 && base.compare(base.size() - 13, 13, "/audio/speech") == 0) return base;
    if (base.find("/v1") == std::string::npos) base += "/v1";
    return base + "/audio/speech";
}

std::string TtsProtocol::OpenAiSpeechBody(const std::string& a_model, const std::string& a_voice, const std::string& a_text, float a_speed,
    const std::string& a_instructions) {
    json j;
    j["model"] = a_model.empty() ? std::string("gpt-4o-mini-tts") : a_model;
    j["voice"] = a_voice.empty() ? std::string("onyx") : a_voice;
    j["input"] = a_text.size() > 4000 ? a_text.substr(0, 4000) : a_text;
    j["response_format"] = "wav";
    j["speed"] = std::clamp(a_speed, 0.25f, 4.0f);
    const bool oldModel = j["model"] == "tts-1" || j["model"] == "tts-1-hd";
    if (!a_instructions.empty() && !oldModel) j["instructions"] = a_instructions;
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

const std::vector<std::string>& TtsProtocol::OpenAiVoices() {
    static const std::vector<std::string> v = { "onyx", "ash", "ballad", "cedar", "coral", "echo", "fable", "marin", "nova", "sage",
        "shimmer", "verse", "alloy" };
    return v;
}

std::string TtsProtocol::ElevenLabsUrl(const std::string& a_voiceId) {
    std::string id;
    for (const char c : a_voiceId)
        if (std::isalnum(static_cast<unsigned char>(c))) id.push_back(c);   // voice ids are letters and digits
    if (id.empty()) id = "JBFqnCBsd6RMkjVDRZzb";
    return "https://api.elevenlabs.io/v1/text-to-speech/" + id + "?output_format=pcm_" + std::to_string(kElevenSampleRate);
}

std::string TtsProtocol::ElevenLabsBody(const std::string& a_text, const std::string& a_modelId, float a_speed) {
    json j;
    j["text"] = a_text;
    j["model_id"] = a_modelId.empty() ? std::string("eleven_flash_v2_5") : a_modelId;
    j["voice_settings"] = { { "speed", std::clamp(a_speed, 0.7f, 1.2f) } };   // the range ElevenLabs accepts
    return j.dump(-1, ' ', false, json::error_handler_t::replace);
}

std::string TtsProtocol::DescribeHttpError(int a_status, const std::string& a_body, const std::string& a_service) {
    std::string detail;
    try {
        const auto j = json::parse(a_body);
        if (j.contains("error") && j["error"].is_object() && j["error"].contains("message")) detail = j["error"]["message"].get<std::string>();
        else if (j.contains("detail") && j["detail"].is_object() && j["detail"].contains("message")) detail = j["detail"]["message"].get<std::string>();
        else if (j.contains("detail") && j["detail"].is_string()) detail = j["detail"].get<std::string>();
        else if (j.contains("detail") && j["detail"].is_array() && !j["detail"].empty() && j["detail"][0].contains("msg"))
            detail = j["detail"][0]["msg"].get<std::string>();
    } catch (...) {
    }
    std::string why;
    switch (a_status) {
    case 401:
    case 403: why = a_service + " refused the API key. Check the key in Settings > Voice output."; break;
    case 402:
    case 429: why = a_service + " says you are out of credit or sending too fast."; break;
    case 404: why = a_service + " does not know this model or voice. Check the names in Settings > Voice output."; break;
    default: why = a_service + " could not make the voice (error " + std::to_string(a_status) + ")."; break;
    }
    if (!detail.empty()) why += " " + Shorten(detail, 200);
    return why;
}
