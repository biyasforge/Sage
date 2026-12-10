#include "Voice.h"
#include "Chat.h"
#include "Config.h"

#include <windows.h>
#include <mmsystem.h>
#include <sapi.h>

#include <whisper.h>

namespace {
    // ======================================================================= helpers
    std::wstring Widen(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring w(static_cast<std::size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        return w;
    }
    std::string Narrow(const wchar_t* w) {
        if (!w || !*w) return {};
        const int len = static_cast<int>(wcslen(w));
        const int n = WideCharToMultiByte(CP_UTF8, 0, w, len, nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<std::size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w, len, s.data(), n, nullptr, nullptr);
        return s;
    }
    std::string LowerAscii(std::string s) {
        for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    // ======================================================================= microphone
    constexpr DWORD kSampleRate = 16000;           // what Whisper expects
    constexpr std::size_t kBufferSamples = 1600;   // 100 ms per buffer
    constexpr int kBufferCount = 6;
    constexpr std::size_t kMaxSamples = kSampleRate * 30;   // 30 s max per question

    std::mutex g_micLock;
    std::atomic<bool> g_listening{ false };
    std::atomic<bool> g_micRunning{ false };
    std::vector<std::int16_t> g_recorded;

    void MicThread() {
        HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
        WAVEFORMATEX fmt{};
        fmt.wFormatTag = WAVE_FORMAT_PCM;
        fmt.nChannels = 1;
        fmt.nSamplesPerSec = kSampleRate;
        fmt.wBitsPerSample = 16;
        fmt.nBlockAlign = 2;
        fmt.nAvgBytesPerSec = kSampleRate * 2;
        HWAVEIN wi = nullptr;
        if (waveInOpen(&wi, WAVE_MAPPER, &fmt, reinterpret_cast<DWORD_PTR>(event), 0, CALLBACK_EVENT) != MMSYSERR_NOERROR) {
            Chat::Get().Add(Chat::Role::System, "Could not open the microphone. Check that a microphone is connected and allowed in Windows privacy settings.");
            g_listening = false;
            CloseHandle(event);
            g_micRunning = false;
            return;
        }
        std::vector<std::vector<std::int16_t>> buffers(kBufferCount, std::vector<std::int16_t>(kBufferSamples));
        std::vector<WAVEHDR> headers(kBufferCount);
        for (int i = 0; i < kBufferCount; ++i) {
            headers[i] = {};
            headers[i].lpData = reinterpret_cast<LPSTR>(buffers[i].data());
            headers[i].dwBufferLength = static_cast<DWORD>(kBufferSamples * sizeof(std::int16_t));
            waveInPrepareHeader(wi, &headers[i], sizeof(WAVEHDR));
            waveInAddBuffer(wi, &headers[i], sizeof(WAVEHDR));
        }
        waveInStart(wi);

        auto collect = [&](bool a_requeue) {
            for (auto& h : headers) {
                if (!(h.dwFlags & WHDR_DONE)) continue;
                const std::size_t n = h.dwBytesRecorded / sizeof(std::int16_t);
                {
                    std::lock_guard l(g_micLock);
                    if (g_recorded.size() + n <= kMaxSamples)
                        g_recorded.insert(g_recorded.end(), reinterpret_cast<std::int16_t*>(h.lpData), reinterpret_cast<std::int16_t*>(h.lpData) + n);
                }
                h.dwFlags &= ~WHDR_DONE;
                h.dwBytesRecorded = 0;
                if (a_requeue) waveInAddBuffer(wi, &h, sizeof(WAVEHDR));
            }
        };

        while (g_listening) {
            WaitForSingleObject(event, 50);
            collect(true);
            std::lock_guard l(g_micLock);
            if (g_recorded.size() >= kMaxSamples) g_listening = false;
        }
        waveInStop(wi);
        waveInReset(wi);   // returns the partly filled buffers
        collect(false);
        for (auto& h : headers) waveInUnprepareHeader(wi, &h, sizeof(WAVEHDR));
        waveInClose(wi);
        CloseHandle(event);
        g_micRunning = false;
    }

    // ======================================================================= whisper
    std::mutex g_whisperLock;
    whisper_context* g_whisper = nullptr;
    std::atomic<bool> g_modelLoading{ false };
    std::mutex g_statusLock;
    std::string g_modelStatus = "not loaded";

    void SetModelStatus(std::string s) {
        std::lock_guard l(g_statusLock);
        g_modelStatus = std::move(s);
    }
    std::string GetModelStatus() {
        std::lock_guard l(g_statusLock);
        return g_modelStatus;
    }

    bool EnsureModel() {
        std::lock_guard l(g_whisperLock);
        if (g_whisper) return true;
        const auto path = Config::Snapshot().WhisperModelPath();
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            SetModelStatus("model file missing: " + path.string());
            return false;
        }
        auto cparams = whisper_context_default_params();
        cparams.use_gpu = false;   // the GPU is busy drawing Skyrim
        g_whisper = whisper_init_from_file_with_params(path.string().c_str(), cparams);
        if (!g_whisper) {
            SetModelStatus("could not load " + path.filename().string());
            return false;
        }
        SetModelStatus("ready (" + path.filename().string() + ")");
        logger::info("Voice: Whisper model loaded from {}", path.string());
        return true;
    }

    bool IsJunkTranscript(const std::string& t) {
        // Whisper sometimes "hears" these in silence or noise.
        std::string l = LowerAscii(t);
        l.erase(std::remove_if(l.begin(), l.end(), [](char c) { return c == '.' || c == '!' || c == ',' || c == ' '; }), l.end());
        if (l.empty()) return true;
        if (t.front() == '[' || t.front() == '(') return true;   // [BLANK_AUDIO], (music)
        static const char* junk[] = { "thankyou", "thanksforwatching", "thankyouforwatching", "you", "bye", "merci", "soustitrage", "sous-titrage" };
        for (auto* j : junk)
            if (l == j) return true;
        return false;
    }

    void Transcribe(std::vector<std::int16_t> a_pcm) {
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
        if (a_pcm.size() < kSampleRate / 3) {   // shorter than 0.33 s: a tap, not speech
            Chat::Get().SetStatus("");
            return;
        }
        double energy = 0;
        for (auto s : a_pcm) energy += static_cast<double>(s) * s;
        const double rms = std::sqrt(energy / static_cast<double>(a_pcm.size()));
        if (rms < 80.0) {
            Chat::Get().SetStatus("");
            Chat::Get().Add(Chat::Role::System, "I heard only silence. Is the right microphone selected in Windows?");
            return;
        }
        Chat::Get().SetStatus("Transcribing...");
        if (!EnsureModel()) {
            Chat::Get().SetStatus("");
            Chat::Get().Add(Chat::Role::System, "Voice input needs a Whisper model: " + GetModelStatus());
            return;
        }
        std::vector<float> pcm(a_pcm.size());
        for (std::size_t i = 0; i < a_pcm.size(); ++i) pcm[i] = static_cast<float>(a_pcm[i]) / 32768.0f;

        const auto cfg = Config::Snapshot();
        auto params = whisper_full_default_params(WHISPER_SAMPLING_GREEDY);
        params.n_threads = cfg.whisperThreads;
        params.print_progress = false;
        params.print_realtime = false;
        params.print_special = false;
        params.print_timestamps = false;
        params.no_timestamps = true;
        params.translate = false;
        params.suppress_blank = true;
        params.temperature_inc = 0.0f;   // faster, and avoids rambling fallbacks
        const std::string lang = cfg.language.empty() ? std::string("auto") : cfg.language;
        params.language = lang.c_str();
        params.detect_language = false;
        static const char* kPrompt = "Skyrim. Whiterun, Solitude, Riften, Windhelm, Markarth, Dragonborn, Jarl, Thu'um, Daedra, Dwemer, Draugr, septims, magicka.";
        params.initial_prompt = kPrompt;

        std::string text;
        {
            std::lock_guard l(g_whisperLock);
            const auto t0 = std::chrono::steady_clock::now();
            if (whisper_full(g_whisper, params, pcm.data(), static_cast<int>(pcm.size())) != 0) {
                Chat::Get().SetStatus("");
                Chat::Get().Add(Chat::Role::System, "Speech recognition failed.");
                return;
            }
            const int n = whisper_full_n_segments(g_whisper);
            for (int i = 0; i < n; ++i) text += whisper_full_get_segment_text(g_whisper, i);
            logger::info("Voice: transcribed {:.1f}s of audio in {} ms", static_cast<double>(a_pcm.size()) / kSampleRate,
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
        }
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.erase(text.begin());
        while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.pop_back();
        Chat::Get().SetStatus("");
        if (IsJunkTranscript(text)) {
            Chat::Get().Add(Chat::Role::System, "I could not make out any words. Hold the talk key while you speak.");
            return;
        }
        if (Voice::onTranscript) Voice::onTranscript(text);
    }

    // ======================================================================= text-to-speech
    std::mutex g_ttsLock;
    std::condition_variable g_ttsCv;
    std::deque<std::wstring> g_ttsQueue;
    std::atomic<bool> g_ttsStop{ false };
    std::atomic<bool> g_ttsApply{ true };
    std::atomic<bool> g_ttsQuit{ false };
    std::vector<std::pair<std::string, std::wstring>> g_voices;   // display name, token id

    const wchar_t* kVoiceCategories[] = {
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices",
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices",   // newer, more natural Windows voices
    };

    void EnumerateVoices() {
        std::vector<std::pair<std::string, std::wstring>> found;
        for (auto* cat : kVoiceCategories) {
            ISpObjectTokenCategory* category = nullptr;
            if (FAILED(CoCreateInstance(CLSID_SpObjectTokenCategory, nullptr, CLSCTX_ALL, IID_ISpObjectTokenCategory, reinterpret_cast<void**>(&category))) || !category) continue;
            IEnumSpObjectTokens* tokens = nullptr;
            if (SUCCEEDED(category->SetId(cat, FALSE)) && SUCCEEDED(category->EnumTokens(nullptr, nullptr, &tokens)) && tokens) {
                ISpObjectToken* token = nullptr;
                while (tokens->Next(1, &token, nullptr) == S_OK && token) {
                    LPWSTR id = nullptr;
                    LPWSTR desc = nullptr;
                    token->GetId(&id);
                    token->GetStringValue(nullptr, &desc);
                    if (id) {
                        std::string name = Narrow(desc ? desc : id);
                        bool dup = false;
                        for (auto& v : found) dup = dup || v.first == name;
                        if (!dup) found.emplace_back(name, id);
                    }
                    if (id) CoTaskMemFree(id);
                    if (desc) CoTaskMemFree(desc);
                    token->Release();
                    token = nullptr;
                }
                tokens->Release();
            }
            category->Release();
        }
        std::lock_guard l(g_ttsLock);
        g_voices = std::move(found);
    }

    void ApplySettings(ISpVoice* voice) {
        const auto cfg = Config::Snapshot();
        voice->SetRate(cfg.ttsRate);
        voice->SetVolume(static_cast<USHORT>(cfg.ttsVolume));
        if (cfg.ttsVoice.empty()) return;
        std::wstring tokenId;
        {
            std::lock_guard l(g_ttsLock);
            const std::string want = LowerAscii(cfg.ttsVoice);
            for (auto& [name, id] : g_voices)
                if (LowerAscii(name).find(want) != std::string::npos) {
                    tokenId = id;
                    break;
                }
        }
        if (tokenId.empty()) return;
        ISpObjectToken* token = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectToken, nullptr, CLSCTX_ALL, IID_ISpObjectToken, reinterpret_cast<void**>(&token))) && token) {
            if (SUCCEEDED(token->SetId(nullptr, tokenId.c_str(), FALSE)))
                voice->SetVoice(token);
            token->Release();
        }
    }

    void TtsThread() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        EnumerateVoices();
        ISpVoice* voice = nullptr;
        if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void**>(&voice))) || !voice) {
            logger::warn("Voice: Windows text-to-speech is not available");
            CoUninitialize();
            return;
        }
        while (!g_ttsQuit) {
            std::wstring text;
            {
                std::unique_lock l(g_ttsLock);
                g_ttsCv.wait_for(l, 200ms, [] { return g_ttsQuit || !g_ttsQueue.empty() || g_ttsStop || g_ttsApply; });
                if (!g_ttsQueue.empty()) {
                    text = std::move(g_ttsQueue.front());
                    g_ttsQueue.pop_front();
                }
            }
            if (g_ttsApply.exchange(false)) ApplySettings(voice);
            if (g_ttsStop.exchange(false)) voice->Speak(nullptr, SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
            if (!text.empty()) voice->Speak(text.c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, nullptr);
        }
        voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
        voice->Release();
        CoUninitialize();
    }
}

namespace Voice {
    void Init() {
        std::thread(TtsThread).detach();
        if (Config::Get().voiceInput) LoadModelAsync();
    }

    void LoadModelAsync() {
        if (g_modelLoading.exchange(true)) return;
        std::thread([] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            SetModelStatus("loading...");
            EnsureModel();
            g_modelLoading = false;
        }).detach();
    }

    std::string ModelStatus() { return GetModelStatus(); }

    void StartListening() {
        if (!Config::Get().voiceInput || g_listening || g_micRunning) return;
        {
            std::lock_guard l(g_micLock);
            g_recorded.clear();
        }
        StopSpeaking();   // don't record Sage's own voice
        g_listening = true;
        g_micRunning = true;
        Chat::Get().SetStatus("Listening...");
        std::thread(MicThread).detach();
        if (onListenStart) onListenStart();
    }

    void StopListening() {
        if (!g_listening) return;
        g_listening = false;
        // Called from the game's input thread: finish on a worker so the game never waits.
        std::thread([] {
            for (int i = 0; i < 300 && g_micRunning; ++i) std::this_thread::sleep_for(10ms);
            std::vector<std::int16_t> pcm;
            {
                std::lock_guard l(g_micLock);
                pcm.swap(g_recorded);
            }
            Transcribe(std::move(pcm));
        }).detach();
    }

    bool IsListening() { return g_listening; }

    void Speak(const std::string& a_text) {
        if (!Config::Get().speakAnswers || a_text.empty()) return;
        {
            std::lock_guard l(g_ttsLock);
            g_ttsQueue.clear();
            g_ttsQueue.push_back(Widen(a_text));
        }
        g_ttsCv.notify_all();
    }

    void StopSpeaking() {
        {
            std::lock_guard l(g_ttsLock);
            g_ttsQueue.clear();
        }
        g_ttsStop = true;
        g_ttsCv.notify_all();
    }

    void ApplyVoiceSettings() {
        g_ttsApply = true;
        g_ttsCv.notify_all();
    }

    std::vector<std::string> ListVoices() {
        std::lock_guard l(g_ttsLock);
        std::vector<std::string> names;
        for (auto& v : g_voices) names.push_back(v.first);
        return names;
    }

    void Shutdown() {
        g_listening = false;
        g_ttsQuit = true;
        g_ttsCv.notify_all();
    }
}
