#include "NaturalVoice.h"
#include "Config.h"
#include "WinUtil.h"

#include <windows.h>

#include <sherpa-onnx/c-api/c-api.h>

using namespace WinUtil;

namespace {
    std::filesystem::path PluginFolder() {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&PluginFolder), &self);
        wchar_t buf[MAX_PATH * 4]{};
        const DWORD n = GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
        return std::filesystem::path(std::wstring(buf, n)).parent_path();
    }

    // sherpa-onnx opens files with narrow (ANSI) paths: use the short 8.3 form, which is plain ASCII,
    // so folders with accents (C:\Users\Jérôme) still work.
    std::string AnsiPath(const std::filesystem::path& a_path) {
        if (a_path.empty()) return {};
        wchar_t shortPath[MAX_PATH * 4]{};
        const DWORD n = GetShortPathNameW(a_path.c_str(), shortPath, static_cast<DWORD>(std::size(shortPath)));
        const std::wstring w = (n > 0 && n < std::size(shortPath)) ? std::wstring(shortPath, n) : a_path.wstring();
        const int len = WideCharToMultiByte(CP_ACP, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<std::size_t>(len), '\0');
        WideCharToMultiByte(CP_ACP, 0, w.c_str(), static_cast<int>(w.size()), s.data(), len, nullptr, nullptr);
        return s;
    }

    std::string AnsiPathList(const std::string& a_utf8List) {
        std::string out;
        std::size_t start = 0;
        while (start <= a_utf8List.size()) {
            const auto end = a_utf8List.find(',', start);
            const std::string one = a_utf8List.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!one.empty()) {
                if (!out.empty()) out += ",";
                out += AnsiPath(std::filesystem::path(std::u8string(one.begin(), one.end())));
            }
            if (end == std::string::npos) break;
            start = end + 1;
        }
        return out;
    }

    // Why a model failed to load: sherpa-onnx only returns "nothing", so check each file it was given.
    // Writes one line per file to Sage.log and returns the first problem in plain words ("" if every file looks fine).
    std::string ExplainLoadFailure(const VoiceCatalog::NaturalModel& a_model) {
        std::vector<std::pair<const char*, std::filesystem::path>> files{ { "model", a_model.model }, { "tokens", a_model.tokens } };
        if (!a_model.voices.empty()) files.push_back({ "voices", a_model.voices });
        std::string lex = a_model.lexicons;
        for (std::size_t start = 0; start <= lex.size();) {
            const auto end = lex.find(',', start);
            const std::string one = lex.substr(start, end == std::string::npos ? std::string::npos : end - start);
            if (!one.empty()) files.push_back({ "lexicon", std::filesystem::path(std::u8string(one.begin(), one.end())) });
            if (end == std::string::npos) break;
            start = end + 1;
        }
        std::string problem;
        for (const auto& [what, path] : files) {
            std::error_code ec;
            const bool exists = std::filesystem::is_regular_file(path, ec);
            const auto size = exists ? std::filesystem::file_size(path, ec) : 0;
            const std::string ansi = AnsiPath(path);
            const bool badChars = ansi.find('?') != std::string::npos;
            logger::warn("NaturalVoice:   {} file {}: {}{}", what, Narrow(path.wstring()), exists ? std::format("{} bytes", size) : std::string("MISSING"),
                badChars ? " (path has characters the voice engine cannot read)" : "");
            if (!problem.empty()) continue;
            if (!exists) problem = std::format("the {} file is missing: {}", what, Narrow(path.wstring()));
            else if (size == 0) problem = std::format("the {} file is empty (download cut?): {}", what, Narrow(path.wstring()));
            else if (badChars)
                problem = std::format("the path of the {} file has characters the voice engine cannot read; move the voices to a folder with plain letters: {}",
                    what, Narrow(path.wstring()));
        }
        if (!a_model.dataDir.empty()) {
            std::error_code ec;
            const bool ok = std::filesystem::is_directory(a_model.dataDir, ec);
            logger::warn("NaturalVoice:   espeak data folder {}: {}", Narrow(a_model.dataDir.wstring()), ok ? "found" : "MISSING");
            if (problem.empty() && !ok) problem = "the espeak-ng-data folder is missing: " + Narrow(a_model.dataDir.wstring());
        }
        return problem;
    }

    struct Api {
        HMODULE dll = nullptr;
        decltype(&SherpaOnnxCreateOfflineTts) create = nullptr;
        decltype(&SherpaOnnxDestroyOfflineTts) destroy = nullptr;
        decltype(&SherpaOnnxOfflineTtsGenerateWithConfig) generate = nullptr;
        decltype(&SherpaOnnxDestroyOfflineTtsGeneratedAudio) freeAudio = nullptr;
        decltype(&SherpaOnnxOfflineTtsNumSpeakers) numSpeakers = nullptr;
    };

    std::mutex g_lock;   // one synthesis at a time; guards the runtime and the loaded model
    Api g_api;
    bool g_apiTried = false;
    std::string g_apiError;
    const SherpaOnnxOfflineTts* g_tts = nullptr;
    std::string g_loadedKey;   // model folder + threads
    std::mutex g_modelsLock;   // the model list (read by the Settings page every frame: never held during synthesis)
    std::vector<VoiceCatalog::NaturalModel> g_models;
    bool g_scanned = false;

    std::filesystem::path FindRuntime() {
        for (const auto& folder : NaturalVoice::SearchFolders()) {
            for (const auto& sub : { folder / "runtime", folder }) {
                if (FileExists(sub / "sherpa-onnx-c-api.dll")) return sub / "sherpa-onnx-c-api.dll";
            }
        }
        return {};
    }

    bool LoadApi(std::string& a_error) {
        if (g_api.dll) return true;
        if (g_apiTried) {
            a_error = g_apiError;
            return false;
        }
        g_apiTried = true;
        const auto dllPath = FindRuntime();
        if (dllPath.empty()) {
            g_apiError = "The natural voices are not installed. Install the optional \"Sage - Natural Voices\" download with your mod manager.";
            a_error = g_apiError;
            return false;
        }
        // LOAD_WITH_ALTERED_SEARCH_PATH: its onnxruntime.dll is taken from the same folder.
        g_api.dll = LoadLibraryExW(dllPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        if (!g_api.dll) {
            g_apiError = std::format("Could not load {} (Windows error {}).", Narrow(dllPath.wstring()), GetLastError());
            a_error = g_apiError;
            return false;
        }
        auto get = [](const char* a_name) { return GetProcAddress(g_api.dll, a_name); };
        g_api.create = reinterpret_cast<decltype(g_api.create)>(get("SherpaOnnxCreateOfflineTts"));
        g_api.destroy = reinterpret_cast<decltype(g_api.destroy)>(get("SherpaOnnxDestroyOfflineTts"));
        g_api.generate = reinterpret_cast<decltype(g_api.generate)>(get("SherpaOnnxOfflineTtsGenerateWithConfig"));
        g_api.freeAudio = reinterpret_cast<decltype(g_api.freeAudio)>(get("SherpaOnnxDestroyOfflineTtsGeneratedAudio"));
        g_api.numSpeakers = reinterpret_cast<decltype(g_api.numSpeakers)>(get("SherpaOnnxOfflineTtsNumSpeakers"));
        if (!g_api.create || !g_api.destroy || !g_api.generate || !g_api.freeAudio) {
            FreeLibrary(g_api.dll);
            g_api = {};
            g_apiError = "The natural voice files are from another version. Reinstall \"Sage - Natural Voices\".";
            a_error = g_apiError;
            return false;
        }
        logger::info("NaturalVoice: loaded {}", Narrow(dllPath.wstring()));
        return true;
    }

    void ScanLocked() {
        g_models.clear();
        std::error_code ec;
        for (const auto& folder : NaturalVoice::SearchFolders()) {
            for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code ec2;
                if (!it->is_directory(ec2)) continue;
                auto m = VoiceCatalog::DetectNaturalModel(it->path());
                if (m.kind == VoiceCatalog::NaturalKind::None) continue;
                const bool dup = std::any_of(g_models.begin(), g_models.end(), [&](const auto& o) { return o.Name() == m.Name(); });
                if (!dup) g_models.push_back(std::move(m));
            }
            ec.clear();
        }
        g_scanned = true;
    }

    std::optional<VoiceCatalog::NaturalModel> FindModel(const std::string& a_name) {
        std::lock_guard l(g_modelsLock);
        if (!g_scanned) ScanLocked();
        for (const auto& m : g_models)
            if (m.Name() == a_name) return m;
        if (g_models.empty()) return std::nullopt;
        return g_models.front();
    }

    struct CancelArg {
        const std::function<bool()>* cancel;
    };

    int32_t ProgressCallback(const float*, int32_t, float, void* a_arg) {
        const auto* c = static_cast<CancelArg*>(a_arg);
        return (c && c->cancel && *c->cancel && (*c->cancel)()) ? 0 : 1;   // 0 stops
    }
}

std::vector<std::filesystem::path> NaturalVoice::SearchFolders() {
    return { PluginFolder() / "Sage" / "Voices", Config::SageFolder() / "voices" };
}

bool NaturalVoice::RuntimeInstalled() {
    return !FindRuntime().empty();
}

std::vector<VoiceCatalog::NaturalModel> NaturalVoice::Models() {
    std::lock_guard l(g_modelsLock);
    if (!g_scanned) ScanLocked();
    return g_models;
}

void NaturalVoice::Rescan() {
    std::lock_guard l(g_modelsLock);
    ScanLocked();
}

bool NaturalVoice::Synthesize(const std::string& a_modelName, const std::string& a_speaker, const std::string& a_text, float a_speed,
    int a_threads, TtsProtocol::Pcm& a_out, std::string& a_error, const std::function<bool()>& a_cancel) {
    std::lock_guard l(g_lock);
    if (!LoadApi(a_error)) return false;
    const auto model = FindModel(a_modelName);
    if (!model) {
        a_error = "No natural voice model was found. Install \"Sage - Natural Voices\", or put a Kokoro or Piper model folder in " +
                  Narrow((Config::SageFolder() / "voices").wstring()) + ".";
        return false;
    }
    a_threads = std::clamp(a_threads, 1, 8);
    const std::string key = Narrow(model->folder.wstring()) + "|" + std::to_string(a_threads);
    if (!g_tts || key != g_loadedKey) {
        if (g_tts) g_api.destroy(g_tts);
        g_tts = nullptr;
        // Every string must stay alive while the config is in use.
        const std::string modelPath = AnsiPath(model->model), tokens = AnsiPath(model->tokens), dataDir = AnsiPath(model->dataDir),
                          voices = AnsiPath(model->voices), lexicons = AnsiPathList(model->lexicons);
        SherpaOnnxOfflineTtsConfig cfg;
        std::memset(&cfg, 0, sizeof(cfg));
        cfg.model.num_threads = a_threads;
        cfg.model.provider = "cpu";
        if (model->kind == VoiceCatalog::NaturalKind::Kokoro) {
            cfg.model.kokoro.model = modelPath.c_str();
            cfg.model.kokoro.voices = voices.c_str();
            cfg.model.kokoro.tokens = tokens.c_str();
            cfg.model.kokoro.data_dir = dataDir.c_str();
            cfg.model.kokoro.length_scale = 1.0f;
            if (!lexicons.empty()) cfg.model.kokoro.lexicon = lexicons.c_str();
        } else {
            cfg.model.vits.model = modelPath.c_str();
            cfg.model.vits.tokens = tokens.c_str();
            cfg.model.vits.data_dir = dataDir.c_str();
            cfg.model.vits.noise_scale = 0.667f;
            cfg.model.vits.noise_scale_w = 0.8f;
            cfg.model.vits.length_scale = 1.0f;
        }
        cfg.max_num_sentences = 1;
        cfg.silence_scale = 0.2f;
        const auto t0 = std::chrono::steady_clock::now();
        g_tts = g_api.create(&cfg);
        if (!g_tts) {
            logger::warn("NaturalVoice: sherpa-onnx could not load {} ({}) from {}", model->Name(), model->Describe(), Narrow(model->folder.wstring()));
            const auto why = ExplainLoadFailure(*model);
            logger::warn("NaturalVoice: reason: {}", why.empty() ? std::string("every file is present; the files may be damaged or from another model version (re-download the voices)") : why);
            a_error = "The natural voice model " + model->Name() + " could not be loaded: " +
                      (why.empty() ? std::string("its files may be damaged or from another version, try downloading the voices again.") : why) +
                      " (details in Sage.log)";
            g_loadedKey.clear();
            return false;
        }
        g_loadedKey = key;
        logger::info("NaturalVoice: loaded {} in {} ms", model->Describe(),
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    }

    int sid = 0;
    for (std::size_t i = 0; i < model->speakers.size(); ++i)
        if (model->speakers[i] == a_speaker) sid = static_cast<int>(i);
    std::string lang;
    if (model->kind == VoiceCatalog::NaturalKind::Kokoro && !model->speakers.empty())
        lang = VoiceCatalog::KokoroLanguage(model->speakers[static_cast<std::size_t>(sid)]);
    const std::string extra = lang.empty() ? std::string() : "{\"lang\":\"" + lang + "\"}";

    SherpaOnnxGenerationConfig gen;
    std::memset(&gen, 0, sizeof(gen));
    gen.silence_scale = 0.2f;
    gen.speed = std::clamp(a_speed, 0.5f, 2.0f);
    gen.sid = sid;
    if (!extra.empty()) gen.extra = extra.c_str();
    CancelArg arg{ &a_cancel };
    const auto* audio = g_api.generate(g_tts, a_text.c_str(), &gen, &ProgressCallback, &arg);
    if (!audio) {
        a_error = "The natural voice could not read this text.";
        return false;
    }
    a_out = TtsProtocol::FromFloat(audio->samples, audio->n > 0 ? static_cast<std::size_t>(audio->n) : 0, audio->sample_rate);
    g_api.freeAudio(audio);
    return !a_out.samples.empty() || (a_cancel && a_cancel());
}

void NaturalVoice::Unload() {
    std::lock_guard l(g_lock);
    if (g_tts && g_api.destroy) g_api.destroy(g_tts);
    g_tts = nullptr;
    g_loadedKey.clear();
}
