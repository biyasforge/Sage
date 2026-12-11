#include "Voice.h"
#include "Chat.h"
#include "Config.h"
#include "HttpClient.h"
#include "NaturalVoice.h"
#include "Persona.h"
#include "SecretStore.h"
#include "TtsProtocol.h"
#include "VoiceCatalog.h"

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
    // Windows voices (SAPI) speak by themselves. The natural and cloud voices make audio that the
    // player thread plays, one sentence at a time, so the first sentence starts while the next is made.
    struct SpeechItem {
        std::string text;
        std::uint64_t generation = 0;
    };

    std::mutex g_ttsLock;
    std::condition_variable g_ttsCv;
    std::deque<SpeechItem> g_ttsQueue;
    std::atomic<bool> g_ttsStop{ false };
    std::atomic<bool> g_ttsApply{ true };
    std::atomic<bool> g_ttsQuit{ false };
    std::atomic<std::uint64_t> g_speechGen{ 0 };   // bumped by every new answer and by Stop: older audio is dropped
    struct WinVoice {
        std::string name;
        std::wstring tokenId;
        std::string gender;   // "male", "female" or ""
    };
    std::vector<WinVoice> g_voices;
    HttpCall g_ttsHttp;                                          // cloud voices (TTS thread only, Cancel from anywhere)

    std::mutex g_playLock;
    std::condition_variable g_playCv;
    std::deque<std::pair<TtsProtocol::Pcm, std::uint64_t>> g_playQueue;
    std::atomic<bool> g_playerBusy{ false };

    std::mutex g_ttsStatusLock;
    std::string g_ttsStatus;
    std::chrono::steady_clock::time_point g_lastTtsError{};

    void SetTtsStatus(std::string a_s) {
        std::lock_guard l(g_ttsStatusLock);
        g_ttsStatus = std::move(a_s);
    }

    // Tells the player once in a while (not after every answer) why the chosen voice did not work.
    void ReportTtsError(const std::string& a_error) {
        logger::warn("Voice output: {}", a_error);
        SetTtsStatus(a_error);
        const auto now = std::chrono::steady_clock::now();
        if (now - g_lastTtsError < std::chrono::minutes(2)) return;
        g_lastTtsError = now;
        Chat::Get().Add(Chat::Role::System, "Voice output: " + a_error + " Using the Windows voice for now.");
    }

    const wchar_t* kVoiceCategories[] = {
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech\\Voices",
        L"HKEY_LOCAL_MACHINE\\SOFTWARE\\Microsoft\\Speech_OneCore\\Voices",   // newer, more natural Windows voices
    };

    std::vector<std::string> PersonaVoiceHints(const Config& a_cfg) {
        if (!a_cfg.voiceFollowsPersona) return {};
        return Persona::VoiceHints(a_cfg.persona, Config::PersonasFolder());
    }

    void EnumerateVoices() {
        std::vector<WinVoice> found;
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
                        std::string gender;
                        ISpDataKey* attrs = nullptr;
                        if (SUCCEEDED(token->OpenKey(L"Attributes", &attrs)) && attrs) {
                            LPWSTR g = nullptr;
                            if (SUCCEEDED(attrs->GetStringValue(L"Gender", &g)) && g) {
                                gender = LowerAscii(Narrow(g));
                                CoTaskMemFree(g);
                            }
                            attrs->Release();
                        }
                        bool dup = false;
                        for (auto& v : found) dup = dup || v.name == name;
                        if (!dup) found.push_back({ name, id, gender });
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
        std::wstring tokenId;
        {
            std::lock_guard l(g_ttsLock);
            const std::string want = LowerAscii(cfg.ttsVoice);
            const WinVoice* chosen = nullptr;
            for (auto& v : g_voices)
                if (!want.empty() && LowerAscii(v.name).find(want) != std::string::npos) {
                    chosen = &v;
                    break;
                }
            // The persona's voice: a Windows voice named in its hints, or one of the right gender
            // (the voice chosen in Settings is kept when it already matches).
            for (const auto& hint : PersonaVoiceHints(cfg)) {
                const std::string h = LowerAscii(hint);
                const WinVoice* match = nullptr;
                if (h == "male" || h == "female") {
                    if (chosen && chosen->gender == h) break;
                    for (auto& v : g_voices)
                        if (v.gender == h) {
                            match = &v;
                            break;
                        }
                } else {
                    for (auto& v : g_voices)
                        if (LowerAscii(v.name).find(h) != std::string::npos) {
                            match = &v;
                            break;
                        }
                }
                if (match) {
                    chosen = match;
                    break;
                }
            }
            if (chosen) tokenId = chosen->tokenId;
        }
        // Changing the voice takes a moment, so only do it when it really changes.
        static std::wstring applied = L"?";
        if (tokenId == applied) return;
        applied = tokenId;
        if (tokenId.empty()) {
            voice->SetVoice(nullptr);   // the Windows default voice
            return;
        }
        ISpObjectToken* token = nullptr;
        if (SUCCEEDED(CoCreateInstance(CLSID_SpObjectToken, nullptr, CLSCTX_ALL, IID_ISpObjectToken, reinterpret_cast<void**>(&token))) && token) {
            if (SUCCEEDED(token->SetId(nullptr, tokenId.c_str(), FALSE)))
                voice->SetVoice(token);
            token->Release();
        }
    }

    // ---- player for generated audio (waveOut). The device stays open between sentences of one
    // answer, so they follow each other without a gap.
    struct Output {
        HWAVEOUT handle = nullptr;
        int rate = 0;
        void Close() {
            if (handle) {
                waveOutReset(handle);
                waveOutClose(handle);
            }
            handle = nullptr;
            rate = 0;
        }
        bool Open(int a_rate) {
            if (handle && rate == a_rate) return true;
            Close();
            WAVEFORMATEX fmt{};
            fmt.wFormatTag = WAVE_FORMAT_PCM;
            fmt.nChannels = 1;
            fmt.nSamplesPerSec = static_cast<DWORD>(a_rate);
            fmt.wBitsPerSample = 16;
            fmt.nBlockAlign = 2;
            fmt.nAvgBytesPerSec = fmt.nSamplesPerSec * 2;
            if (waveOutOpen(&handle, WAVE_MAPPER, &fmt, 0, 0, CALLBACK_NULL) != MMSYSERR_NOERROR) {
                handle = nullptr;
                logger::warn("Voice: could not open the audio output");
                return false;
            }
            rate = a_rate;
            return true;
        }
    };

    void PlayOne(Output& a_out, const TtsProtocol::Pcm& a_pcm, std::uint64_t a_gen) {
        if (a_pcm.samples.empty() || a_pcm.sampleRate <= 0 || !a_out.Open(a_pcm.sampleRate)) return;
        WAVEHDR hdr{};
        hdr.lpData = reinterpret_cast<LPSTR>(const_cast<std::int16_t*>(a_pcm.samples.data()));
        hdr.dwBufferLength = static_cast<DWORD>(a_pcm.samples.size() * sizeof(std::int16_t));
        waveOutPrepareHeader(a_out.handle, &hdr, sizeof(hdr));
        waveOutWrite(a_out.handle, &hdr, sizeof(hdr));
        while (!(hdr.dwFlags & WHDR_DONE)) {
            if (g_speechGen != a_gen || g_ttsQuit) {
                waveOutReset(a_out.handle);   // stops and marks the buffer done
                break;
            }
            std::this_thread::sleep_for(10ms);
        }
        waveOutUnprepareHeader(a_out.handle, &hdr, sizeof(hdr));
    }

    void PlayerThread() {
        Output out;
        auto idleSince = std::chrono::steady_clock::now();
        while (!g_ttsQuit) {
            std::pair<TtsProtocol::Pcm, std::uint64_t> item;
            bool got = false;
            {
                std::unique_lock l(g_playLock);
                g_playCv.wait_for(l, 100ms, [] { return g_ttsQuit || !g_playQueue.empty(); });
                if (!g_playQueue.empty()) {
                    item = std::move(g_playQueue.front());
                    g_playQueue.pop_front();
                    g_playerBusy = true;
                    got = true;
                }
            }
            if (!got) {
                if (out.handle && std::chrono::steady_clock::now() - idleSince > 2s) out.Close();   // free the device when idle
                continue;
            }
            if (item.second == g_speechGen) PlayOne(out, item.first, item.second);
            g_playerBusy = false;
            idleSince = std::chrono::steady_clock::now();
        }
        out.Close();
    }

    void QueueAudio(TtsProtocol::Pcm a_pcm, std::uint64_t a_gen) {
        if (a_gen != g_speechGen) return;
        {
            std::lock_guard l(g_playLock);
            g_playQueue.emplace_back(std::move(a_pcm), a_gen);
        }
        g_playCv.notify_all();
    }

    // ---- the natural and cloud voices: text -> audio for one sentence
    bool LooksLocal(const std::string& a_url) {
        return a_url.find("://localhost") != std::string::npos || a_url.find("://127.0.0.1") != std::string::npos;
    }

    bool MakeSpeech(const Config& a_cfg, TtsProtocol::Engine a_engine, const std::string& a_sentence, std::uint64_t a_gen,
        TtsProtocol::Pcm& a_out, std::string& a_error) {
        const float speed = TtsProtocol::SpeedFromRate(a_cfg.ttsRate);
        const auto hints = PersonaVoiceHints(a_cfg);
        switch (a_engine) {
        case TtsProtocol::Engine::Natural: {
            std::string speaker = a_cfg.naturalVoice;
            if (!hints.empty()) {
                for (const auto& m : NaturalVoice::Models()) {
                    if (!a_cfg.naturalModel.empty() && m.Name() != a_cfg.naturalModel) continue;
                    if (auto h = TtsProtocol::PickHint(hints, m.speakers); !h.empty()) speaker = h;
                    break;
                }
            }
            return NaturalVoice::Synthesize(a_cfg.naturalModel, speaker, a_sentence, speed, a_cfg.naturalThreads, a_out, a_error,
                [a_gen] { return g_speechGen != a_gen || g_ttsQuit; });
        }
        case TtsProtocol::Engine::OpenAI: {
            std::string key = SecretStore::Unprotect(a_cfg.openaiTtsKeyProtected);
            if (key.empty() && a_cfg.apiProvider == "OpenAI") key = SecretStore::Unprotect(a_cfg.apiKeyProtected);
            const std::string url = TtsProtocol::OpenAiSpeechUrl(a_cfg.openaiTtsUrl);
            if (key.empty() && !LooksLocal(url)) {
                a_error = "OpenAI voices need an API key (Settings > Voice output).";
                return false;
            }
            HttpCall::Headers h;
            if (!key.empty()) h.emplace_back("Authorization", "Bearer " + key);
            std::string voiceName = a_cfg.openaiTtsVoice;
            if (a_cfg.openaiTtsUrl.empty()) {
                if (auto v = TtsProtocol::PickHint(hints, TtsProtocol::OpenAiVoices()); !v.empty()) voiceName = v;
            } else if (TtsProtocol::LooksLikeKokoroVoice(voiceName)) {
                // a local Kokoro server: use the persona's Kokoro voice
                for (const auto& hint : hints)
                    if (TtsProtocol::LooksLikeKokoroVoice(hint)) {
                        voiceName = hint;
                        break;
                    }
            }
            auto r = g_ttsHttp.PostJsonHeaders(url,
                TtsProtocol::OpenAiSpeechBody(a_cfg.openaiTtsModel, voiceName, a_sentence, speed, a_cfg.openaiTtsStyle), h, 60);
            std::fill(key.begin(), key.end(), '\0');
            if (g_speechGen != a_gen) return false;
            if (!r.error.empty()) {
                a_error = r.error;
                return false;
            }
            if (r.status != 200) {
                a_error = TtsProtocol::DescribeHttpError(r.status, r.body, LooksLocal(url) ? "The local voice server" : "OpenAI");
                return false;
            }
            if (!TtsProtocol::ParseWav(r.body, a_out)) {
                a_error = "The voice server did not send WAV audio.";
                return false;
            }
            return true;
        }
        case TtsProtocol::Engine::ElevenLabs: {
            std::string key = SecretStore::Unprotect(a_cfg.elevenKeyProtected);
            if (key.empty()) {
                a_error = "ElevenLabs needs an API key (Settings > Voice output).";
                return false;
            }
            const std::string personaVoice = TtsProtocol::ElevenHint(hints);
            auto r = g_ttsHttp.PostJsonHeaders(TtsProtocol::ElevenLabsUrl(personaVoice.empty() ? a_cfg.elevenVoiceId : personaVoice),
                TtsProtocol::ElevenLabsBody(a_sentence, a_cfg.elevenModel, speed), { { "xi-api-key", key } }, 60);
            std::fill(key.begin(), key.end(), '\0');
            if (g_speechGen != a_gen) return false;
            if (!r.error.empty()) {
                a_error = r.error;
                return false;
            }
            if (r.status != 200) {
                a_error = TtsProtocol::DescribeHttpError(r.status, r.body, "ElevenLabs");
                return false;
            }
            a_out = TtsProtocol::FromPcm16(r.body, TtsProtocol::kElevenSampleRate);
            return true;
        }
        default:
            return false;
        }
    }

    // Returns false if the chosen voice failed (the caller then uses the Windows voice).
    bool SpeakGenerated(const Config& a_cfg, TtsProtocol::Engine a_engine, const SpeechItem& a_item) {
        const auto sentences = TtsProtocol::SplitSentences(TtsProtocol::CleanForSpeech(a_item.text), 260, 90);
        bool any = false;
        for (const auto& sentence : sentences) {
            if (g_speechGen != a_item.generation || g_ttsQuit) return true;
            TtsProtocol::Pcm pcm;
            std::string error;
            const auto t0 = std::chrono::steady_clock::now();
            if (!MakeSpeech(a_cfg, a_engine, sentence, a_item.generation, pcm, error)) {
                if (g_speechGen != a_item.generation) return true;   // stopped, not an error
                ReportTtsError(error);
                return any;   // nothing played yet: let Windows read the whole answer
            }
            if (a_cfg.debugLog)
                logger::info("Voice: {:.1f}s of speech made in {} ms", pcm.Seconds(),
                    std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
            TtsProtocol::ApplyVolume(pcm, a_cfg.ttsVolume);
            QueueAudio(std::move(pcm), a_item.generation);
            any = true;
        }
        SetTtsStatus("working");
        return true;
    }

    // Loads the natural voice model before the first answer, so the first answer is not late
    // (loading takes a few seconds). Runs on the voice thread while it has nothing to say.
    void WarmUp(std::string& a_warmed) {
        const auto cfg = Config::Snapshot();
        const std::string key = cfg.ttsEngine + "|" + cfg.naturalModel;
        if (key == a_warmed) return;
        a_warmed = key;
        if (TtsProtocol::EngineFrom(cfg.ttsEngine) != TtsProtocol::Engine::Natural || !NaturalVoice::RuntimeInstalled()) return;
        TtsProtocol::Pcm pcm;
        std::string error;
        const auto t0 = std::chrono::steady_clock::now();
        const std::uint64_t gen = g_speechGen;   // a new answer stops the warm-up
        if (NaturalVoice::Synthesize(cfg.naturalModel, cfg.naturalVoice, "Hi.", 1.0f, cfg.naturalThreads, pcm, error,
                [gen] { return g_ttsQuit.load() || g_speechGen != gen; }))
            logger::info("Voice: natural voice ready in {} ms",
                std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
    }

    void TtsThread() {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        EnumerateVoices();
        ISpVoice* voice = nullptr;
        if (FAILED(CoCreateInstance(CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, reinterpret_cast<void**>(&voice))) || !voice) {
            logger::warn("Voice: Windows text-to-speech is not available");
            voice = nullptr;
        }
        std::string warmed;
        while (!g_ttsQuit) {
            SpeechItem item;
            {
                std::unique_lock l(g_ttsLock);
                g_ttsCv.wait_for(l, 200ms, [] { return g_ttsQuit || !g_ttsQueue.empty() || g_ttsStop || g_ttsApply; });
                if (!g_ttsQueue.empty()) {
                    item = std::move(g_ttsQueue.front());
                    g_ttsQueue.pop_front();
                }
            }
            if (voice && g_ttsApply.exchange(false)) ApplySettings(voice);
            if (g_ttsStop.exchange(false) && voice) voice->Speak(nullptr, SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
            if (item.text.empty()) {
                WarmUp(warmed);
                continue;
            }
            if (item.generation != g_speechGen) continue;

            const auto cfg = Config::Snapshot();
            const auto engine = TtsProtocol::EngineFrom(cfg.ttsEngine);
            if (engine != TtsProtocol::Engine::Windows) {
                if (voice) voice->Speak(nullptr, SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr);
                if (SpeakGenerated(cfg, engine, item)) continue;
            }
            if (voice) {
                ApplySettings(voice);   // the persona may have changed
                voice->Speak(Widen(TtsProtocol::CleanForSpeech(item.text)).c_str(), SPF_ASYNC | SPF_PURGEBEFORESPEAK | SPF_IS_NOT_XML, nullptr);
            }
        }
        if (voice) {
            voice->Speak(nullptr, SPF_PURGEBEFORESPEAK, nullptr);
            voice->Release();
        }
        CoUninitialize();
    }

    // ======================================================================= model downloads
    std::mutex g_dlLock;
    std::string g_dlFile;          // being downloaded, "" = none
    std::string g_dlMessage;       // last result
    std::atomic<std::uint64_t> g_dlDone{ 0 };
    std::atomic<std::uint64_t> g_dlTotal{ 0 };
    HttpCall g_dlHttp;
}

namespace Voice {
    void Init() {
        std::thread(TtsThread).detach();
        std::thread(PlayerThread).detach();
        if (Config::Get().voiceInput) LoadModelAsync();
    }

    void LoadModelAsync() {
        if (g_modelLoading.exchange(true)) return;
        std::thread([] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            SetModelStatus("loading...");
            {
                // A different model may have been chosen: free the old one first.
                std::lock_guard l(g_whisperLock);
                if (g_whisper) {
                    whisper_free(g_whisper);
                    g_whisper = nullptr;
                }
            }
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

    void Speak(const std::string& a_text, bool a_force) {
        if ((!a_force && !Config::Get().speakAnswers) || a_text.empty()) return;
        StopSpeaking();   // a new answer replaces the one being read
        {
            std::lock_guard l(g_ttsLock);
            g_ttsQueue.push_back({ a_text, g_speechGen.load() });
        }
        g_ttsCv.notify_all();
    }

    void StopSpeaking() {
        ++g_speechGen;
        {
            std::lock_guard l(g_ttsLock);
            g_ttsQueue.clear();
        }
        {
            std::lock_guard l(g_playLock);
            g_playQueue.clear();
        }
        g_ttsHttp.Cancel();
        g_ttsStop = true;
        g_ttsCv.notify_all();
        g_playCv.notify_all();
    }

    void ApplyVoiceSettings() {
        g_ttsApply = true;
        g_ttsCv.notify_all();
    }

    std::vector<std::string> ListVoices() {
        std::lock_guard l(g_ttsLock);
        std::vector<std::string> names;
        for (auto& v : g_voices) names.push_back(v.name);
        return names;
    }

    std::string VoiceOutputStatus() {
        std::lock_guard l(g_ttsStatusLock);
        return g_ttsStatus;
    }

    // ---- Whisper model downloads
    std::filesystem::path ModelsFolder() { return Config::SageFolder() / "models"; }

    bool ModelInstalled(const std::string& a_file) {
        std::error_code ec;
        const auto p = ModelsFolder() / a_file;
        return std::filesystem::exists(p, ec) && std::filesystem::file_size(p, ec) > 1024 * 1024;
    }

    void DownloadModel(const std::string& a_file) {
        const auto* entry = VoiceCatalog::FindWhisperModel(a_file);
        if (!entry) return;
        {
            std::lock_guard l(g_dlLock);
            if (!g_dlFile.empty()) return;   // one at a time
            g_dlFile = entry->file;
            g_dlMessage.clear();
        }
        g_dlDone = 0;
        g_dlTotal = static_cast<std::uint64_t>(entry->sizeMb) * 1000 * 1000;
        std::thread([file = std::string(entry->file)] {
            SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_BELOW_NORMAL);
            logger::info("Voice: downloading {}", file);
            const auto r = g_dlHttp.Download(VoiceCatalog::WhisperUrl(file), ModelsFolder() / file,
                [](std::uint64_t a_done, std::uint64_t a_total) {
                    g_dlDone = a_done;
                    if (a_total > 0) g_dlTotal = a_total;
                },
                120);
            std::string msg;
            if (!r.error.empty()) msg = "Download failed: " + r.error;
            else if (r.status != 200) msg = std::format("Download failed (error {}). Try again later, or use get-voice-model.bat.", r.status);
            else msg = "Downloaded " + file + ". Select it and press \"Use this model\".";
            logger::info("Voice: {}", msg);
            std::lock_guard l(g_dlLock);
            g_dlMessage = msg;
            g_dlFile.clear();
        }).detach();
    }

    void CancelDownload() { g_dlHttp.Cancel(); }

    DownloadState Download() {
        std::lock_guard l(g_dlLock);
        return { g_dlFile, g_dlDone.load(), g_dlTotal.load(), g_dlMessage };
    }

    void Shutdown() {
        g_listening = false;
        g_ttsQuit = true;
        g_ttsHttp.Cancel();
        g_dlHttp.Cancel();
        g_ttsCv.notify_all();
        g_playCv.notify_all();
    }
}
