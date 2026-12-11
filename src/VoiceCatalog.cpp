#include "VoiceCatalog.h"

#include <algorithm>
#include <cctype>
#include <fstream>

namespace {
    const std::vector<VoiceCatalog::WhisperModel> kWhisper = {
        { "ggml-tiny.bin", "Tiny", 78,
            "Fastest and smallest, but often mishears names and accents. Only for slow PCs.", false },
        { "ggml-base.bin", "Base", 148,
            "Fast (about a second), good with clear English or French. The best place to start.", true },
        { "ggml-small-q5_1.bin", "Small", 190,
            "More accurate, better with accents and other languages. About twice as slow as Base.", false },
        { "ggml-medium-q5_0.bin", "Medium", 539,
            "Much more accurate, but several seconds per question on the processor. Needs a strong CPU.", false },
        { "ggml-large-v3-turbo-q5_0.bin", "Large v3 Turbo", 574,
            "The most accurate, in every language. Slow on the processor (several seconds): for 8+ core CPUs.", false },
    };

    // Kokoro voice lists, in speaker-id order. Each voice in voices.bin is 510 x 256 floats.
    constexpr std::uintmax_t kKokoroVoiceBytes = 510ull * 256ull * 4ull;
    const std::vector<std::string> kKokoroV1 = { "af_alloy", "af_aoede", "af_bella", "af_heart", "af_jessica", "af_kore", "af_nicole",
        "af_nova", "af_river", "af_sarah", "af_sky", "am_adam", "am_echo", "am_eric", "am_fenrir", "am_liam", "am_michael", "am_onyx",
        "am_puck", "am_santa", "bf_alice", "bf_emma", "bf_isabella", "bf_lily", "bm_daniel", "bm_fable", "bm_george", "bm_lewis",
        "ef_dora", "em_alex", "ff_siwis", "hf_alpha", "hf_beta", "hm_omega", "hm_psi", "if_sara", "im_nicola", "jf_alpha",
        "jf_gongitsune", "jf_nezumi", "jf_tebukuro", "jm_kumo", "pf_dora", "pm_alex", "pm_santa", "zf_xiaobei", "zf_xiaoni",
        "zf_xiaoxiao", "zf_xiaoyi", "zm_yunjian", "zm_yunxi", "zm_yunxia", "zm_yunyang", "em_santa" };
    const std::vector<std::string> kKokoroV019 = { "af", "af_bella", "af_nicole", "af_sarah", "af_sky", "am_adam", "am_michael",
        "bf_emma", "bf_isabella", "bm_george", "bm_lewis" };

    bool Exists(const std::filesystem::path& a_p) {
        std::error_code ec;
        return std::filesystem::exists(a_p, ec);
    }

    std::string Lower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    std::string ToUtf8(const std::filesystem::path& a_p) {
        const auto u = a_p.u8string();
        return std::string(u.begin(), u.end());
    }
}

const std::vector<VoiceCatalog::WhisperModel>& VoiceCatalog::WhisperModels() {
    return kWhisper;
}

const VoiceCatalog::WhisperModel* VoiceCatalog::FindWhisperModel(const std::string& a_file) {
    for (const auto& m : kWhisper)
        if (Lower(a_file) == m.file) return &m;
    return nullptr;
}

std::string VoiceCatalog::WhisperUrl(const std::string& a_file) {
    return "https://huggingface.co/ggerganov/whisper.cpp/resolve/main/" + a_file;
}

std::string VoiceCatalog::NaturalModel::Name() const {
    return ToUtf8(folder.filename());
}

std::string VoiceCatalog::NaturalModel::Describe() const {
    const char* k = kind == NaturalKind::Kokoro ? "Kokoro" : kind == NaturalKind::Piper ? "Piper" : "unknown";
    return Name() + " (" + k + ", " + std::to_string(speakers.size()) + (speakers.size() == 1 ? " voice)" : " voices)");
}

VoiceCatalog::NaturalModel VoiceCatalog::DetectNaturalModel(const std::filesystem::path& a_folder) {
    NaturalModel m;
    m.folder = a_folder;
    std::error_code ec;
    std::vector<std::filesystem::path> onnx;
    for (std::filesystem::directory_iterator it(a_folder, ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (it->is_regular_file(ec2) && Lower(it->path().extension().string()) == ".onnx") onnx.push_back(it->path());
    }
    if (onnx.empty() || !Exists(a_folder / "tokens.txt")) return m;
    std::sort(onnx.begin(), onnx.end());
    // Kokoro folders hold model.onnx or model.int8.onnx; Piper folders hold <voice>.onnx.
    auto pick = std::find_if(onnx.begin(), onnx.end(), [](const auto& p) { return Lower(p.filename().string()).rfind("model", 0) == 0; });
    m.model = pick != onnx.end() ? *pick : onnx.front();
    m.tokens = a_folder / "tokens.txt";
    if (Exists(a_folder / "espeak-ng-data")) m.dataDir = a_folder / "espeak-ng-data";

    if (Exists(a_folder / "voices.bin")) {
        m.kind = NaturalKind::Kokoro;
        m.voices = a_folder / "voices.bin";
        // The lexicons the sherpa-onnx Kokoro 1.0 example uses.
        for (const char* lex : { "lexicon-us-en.txt", "lexicon-zh.txt" }) {
            if (!Exists(a_folder / lex)) continue;
            if (!m.lexicons.empty()) m.lexicons += ",";
            m.lexicons += ToUtf8(a_folder / lex);
        }
        const auto size = std::filesystem::file_size(m.voices, ec);
        m.speakers = SpeakerNames(m, ec ? 0 : static_cast<int>(size / kKokoroVoiceBytes));
    } else {
        if (m.dataDir.empty()) return NaturalModel{};   // Piper voices need espeak-ng-data
        m.kind = NaturalKind::Piper;
        m.speakers = SpeakerNames(m, 1);
    }
    return m;
}

std::vector<std::string> VoiceCatalog::SpeakerNames(const NaturalModel& a_model, int a_countHint) {
    std::vector<std::string> names;
    if (std::ifstream in(a_model.folder / "speakers.txt"); in) {
        std::string line;
        while (std::getline(in, line)) {
            while (!line.empty() && std::isspace(static_cast<unsigned char>(line.back()))) line.pop_back();
            if (!line.empty()) names.push_back(line);
        }
        if (!names.empty()) return names;
    }
    if (a_model.kind == NaturalKind::Kokoro) {
        if (a_countHint == static_cast<int>(kKokoroV1.size())) return kKokoroV1;
        if (a_countHint == static_cast<int>(kKokoroV019.size())) return kKokoroV019;
    }
    for (int i = 1; i <= std::max(1, a_countHint); ++i) names.push_back("Voice " + std::to_string(i));
    return names;
}

std::string VoiceCatalog::KokoroLanguage(const std::string& a_speaker) {
    if (a_speaker.size() < 3 || a_speaker[2] != '_') return {};
    switch (a_speaker[0]) {
    case 'e': return "es";
    case 'f': return "fr";
    case 'h': return "hi";
    case 'i': return "it";
    case 'j': return "ja";
    case 'p': return "pt-br";
    case 'z': return "zh";
    default: return {};   // a (US) and b (British) English
    }
}

std::string VoiceCatalog::SpeakerLabel(const std::string& a_speaker) {
    if (a_speaker.size() < 3 || a_speaker[2] != '_') return a_speaker;
    const char* lang = nullptr;
    switch (a_speaker[0]) {
    case 'a': lang = "US English"; break;
    case 'b': lang = "British English"; break;
    case 'e': lang = "Spanish"; break;
    case 'f': lang = "French"; break;
    case 'h': lang = "Hindi"; break;
    case 'i': lang = "Italian"; break;
    case 'j': lang = "Japanese"; break;
    case 'p': lang = "Portuguese"; break;
    case 'z': lang = "Chinese"; break;
    default: return a_speaker;
    }
    const char* gender = a_speaker[1] == 'f' ? "female" : a_speaker[1] == 'm' ? "male" : nullptr;
    if (!gender) return a_speaker;
    return a_speaker + " (" + lang + ", " + gender + ")";
}
