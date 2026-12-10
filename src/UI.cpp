#include "UI.h"
#include "Agent.h"
#include "Chat.h"
#include "ApiAgent.h"
#include "ApiProtocol.h"
#include "BuiltinServer.h"
#include "WinUtil.h"
#include "Config.h"
#include "GameTools.h"
#include "Input.h"
#include "SecretStore.h"
#include "Voice.h"

namespace {
    MENU_WINDOW g_window = nullptr;
    std::atomic<bool> g_typing{ false };
    char g_input[2048]{};
    std::uint64_t g_lastVersion = 0;
    bool g_focusInput = false;
    bool g_talkButtonHeld = false;

    constexpr ImVec4 kPlayerColor{ 0.55f, 0.80f, 1.00f, 1.0f };
    constexpr ImVec4 kSageColor{ 1.00f, 0.82f, 0.40f, 1.0f };
    constexpr ImVec4 kSystemColor{ 0.60f, 0.60f, 0.60f, 1.0f };
    constexpr ImVec4 kStatusColor{ 0.60f, 0.90f, 0.60f, 1.0f };
    constexpr ImVec4 kWarnColor{ 1.00f, 0.55f, 0.40f, 1.0f };

    void ColoredText(const ImVec4& a_color, const std::string& a_text) {
        ImGui::PushStyleColor(ImGuiCol_Text, a_color);
        ImGui::TextUnformatted(a_text.c_str());
        ImGui::PopStyleColor();
    }

    void Help(const char* a_text) {
        ImGui::SameLine();
        ImGui::TextDisabled("(?)");
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", a_text);
    }

    void SendInput() {
        std::string text = g_input;
        g_input[0] = '\0';
        if (text.find_first_not_of(" \t\r\n") == std::string::npos) return;
        Agents::Current().Ask(std::move(text), false);
        g_focusInput = true;
    }

    bool InputString(const char* a_label, std::string& a_value, std::size_t a_max = 256) {
        std::vector<char> buf(a_max + 1, '\0');
        std::memcpy(buf.data(), a_value.data(), std::min(a_value.size(), a_max));
        if (ImGui::InputText(a_label, buf.data(), buf.size())) {
            a_value = buf.data();
            return true;
        }
        return false;
    }

    bool ComboString(const char* a_label, std::string& a_value, const std::vector<std::string>& a_options, const char* a_emptyLabel) {
        bool changed = false;
        const std::string preview = a_value.empty() ? std::string(a_emptyLabel) : a_value;
        if (ImGui::BeginCombo(a_label, preview.c_str())) {
            if (ImGui::Selectable(a_emptyLabel, a_value.empty())) {
                a_value.clear();
                changed = true;
            }
            for (auto& o : a_options) {
                if (ImGui::Selectable(o.c_str(), o == a_value)) {
                    a_value = o;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        return changed;
    }

    void KeyButton(const char* a_label, int& a_key, const char* a_id) {
        ImGui::TextUnformatted(a_label);
        ImGui::SameLine();
        const bool capturing = Input::Get().Capturing();
        std::string text = capturing ? std::string("Press a key... (Esc cancels)") : Input::KeyName(a_key);
        text += a_id;
        if (ImGui::Button(text.c_str()) && !capturing) Input::Get().CaptureNextKey(&a_key);
    }
}

namespace UI {
    void Register() {
        if (!SKSEMenuFramework::IsInstalled()) {
            logger::warn("UI: SKSE Menu Framework is not installed, Sage has no window");
            return;
        }
        SKSEMenuFramework::SetSection("Sage");
        SKSEMenuFramework::AddSectionItem("Settings", RenderSettings);
        g_window = SKSEMenuFramework::AddWindow(RenderWindow);
        logger::info("UI: registered");
    }

    void ToggleWindow() {
        if (!g_window) return;
        const bool open = !g_window->IsOpen;
        g_window->IsOpen = open;
        if (open) g_focusInput = true;
        else g_typing = false;
    }

    bool IsWindowOpen() { return g_window && g_window->IsOpen; }
    bool IsTyping() { return g_typing && IsWindowOpen(); }

    void __stdcall RenderWindow() {
        auto* viewport = ImGui::GetMainViewport();
        ImGui::SetNextWindowSize(ImVec2{ viewport->Size.x * 0.34f, viewport->Size.y * 0.55f }, ImGuiCond_FirstUseEver);
        ImGui::SetNextWindowPos(ImVec2{ viewport->Size.x * 0.62f, viewport->Size.y * 0.20f }, ImGuiCond_FirstUseEver, ImVec2{ 0.0f, 0.0f });
        bool open = true;
        const std::string title = Config::Snapshot().name + "##SageChatWindow";
        if (!ImGui::Begin(title.c_str(), &open, ImGuiWindowFlags_NoCollapse)) {
            ImGui::End();
            if (!open) g_window->IsOpen = false;
            return;
        }

        // ---- conversation
        const auto pendingCmd = GameTools::PendingConsoleRequest();
        float footer = ImGui::GetFrameHeightWithSpacing() * 2.2f + ImGui::GetTextLineHeightWithSpacing();
        if (pendingCmd) footer += ImGui::GetFrameHeightWithSpacing() * 1.3f + ImGui::GetTextLineHeightWithSpacing() * 4.0f;
        ImGui::BeginChild("##SageHistory", ImVec2{ 0, -footer }, ImGuiChildFlags_Border);
        const auto version = Chat::Get().Version();
        const auto messages = Chat::Get().Snapshot();
        const auto cfg = Config::Snapshot();
        for (auto& m : messages) {
            switch (m.role) {
            case Chat::Role::Player:
                ColoredText(kPlayerColor, std::format("[{}] You{}:", m.time, m.voice ? " (voice)" : ""));
                break;
            case Chat::Role::Sage:
                ColoredText(kSageColor, std::format("[{}] {}:", m.time, cfg.name));
                break;
            default:
                break;
            }
            if (m.role == Chat::Role::System) {
                ImGui::PushStyleColor(ImGuiCol_Text, kSystemColor);
                ImGui::TextWrapped("%s", m.text.c_str());
                ImGui::PopStyleColor();
            } else {
                ImGui::TextWrapped("%s", m.text.c_str());
            }
            ImGui::Spacing();
        }
        if (messages.empty())
            ColoredText(kSystemColor, std::format("{} is listening. Type below, or hold {} and speak.", cfg.name, Input::KeyName(cfg.talkKey)));
        if (version != g_lastVersion) {
            ImGui::SetScrollHereY(1.0f);
            g_lastVersion = version;
        }
        ImGui::EndChild();

        // ---- console command waiting for the player's OK
        if (pendingCmd) {
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{ 1.0f, 0.8f, 0.35f, 1.0f });
            ImGui::TextWrapped("%s wants to run this console command:", cfg.name.c_str());
            ImGui::PopStyleColor();
            ImGui::TextWrapped("    %s", pendingCmd->command.c_str());
            if (!pendingCmd->target.empty()) ImGui::TextWrapped("On: %s", pendingCmd->target.c_str());
            if (!pendingCmd->reason.empty()) ImGui::TextWrapped("Why: %s", pendingCmd->reason.c_str());
            if (ImGui::Button("Run##SageConsoleRun")) GameTools::AnswerConsoleRequest(pendingCmd->id, true);
            ImGui::SameLine();
            if (ImGui::Button("Cancel##SageConsoleCancel")) GameTools::AnswerConsoleRequest(pendingCmd->id, false);
        }

        // ---- status
        const std::string status = Chat::Get().Status();
        ColoredText(kStatusColor, status.empty() ? std::string(" ") : status);

        // ---- input row
        const bool busy = Agents::Current().Busy();
        if (g_focusInput || ImGui::IsWindowAppearing()) {
            ImGui::SetKeyboardFocusHere();
            g_focusInput = false;
        }
        ImGui::SetNextItemWidth(-ImGui::GetFrameHeightWithSpacing() * 5.5f);
        if (ImGui::InputTextWithHint("##SageInput", "Ask...", g_input, sizeof(g_input), ImGuiInputTextFlags_EnterReturnsTrue))
            SendInput();
        g_typing = ImGui::IsItemActive();
        ImGui::SameLine();
        if (ImGui::Button("Send")) SendInput();
        ImGui::SameLine();
        if (busy) {
            if (ImGui::Button("Stop")) Agents::Current().Stop();
        } else {
            ImGui::BeginDisabled(!cfg.voiceInput);
            ImGui::Button(Voice::IsListening() ? "Listening" : "Talk");
            ImGui::EndDisabled();
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("Hold to talk");
            const bool held = ImGui::IsItemActive();
            if (held && !g_talkButtonHeld) Voice::StartListening();
            if (!held && g_talkButtonHeld) Voice::StopListening();
            g_talkButtonHeld = held;
        }

        ImGui::End();
        if (!open) {
            g_window->IsOpen = false;
            g_typing = false;
        }
    }

    // ---- Settings > AI: which AI answers, and its options.
    std::mutex g_testLock;
    std::string g_testResult;
    std::atomic<bool> g_testRunning{ false };
    char g_keyInput[256] = {};

    const char* EngineChoice(Engine a_engine) {
        switch (a_engine) {
        case Engine::Codex: return "ChatGPT (Codex CLI, ChatGPT plan)";
        case Engine::Api: return "Any AI (API key or local model)";
        case Engine::Builtin: return "Built-in AI (free, offline, optional download)";
        default: return "Claude Code (Claude plan)";
        }
    }

    const char* ModelExample(const std::string& a_provider) {
        if (a_provider == "OpenAI") return "e.g. gpt-4.1-mini";
        if (a_provider == "Google Gemini") return "e.g. gemini-2.5-flash";
        if (a_provider == "Mistral") return "e.g. mistral-small-latest";
        if (a_provider == "Groq") return "e.g. llama-3.3-70b-versatile";
        if (a_provider == "OpenRouter") return "e.g. openai/gpt-4.1-mini";
        if (a_provider == "Ollama") return "e.g. llama3.1 (a model you pulled in Ollama)";
        if (a_provider == "LM Studio") return "the model loaded in LM Studio";
        return "model name";
    }

    bool InputWithHint(const char* a_label, const char* a_hint, std::string& a_value, std::size_t a_max = 400) {
        std::vector<char> buf(a_max + 1, '\0');
        std::memcpy(buf.data(), a_value.data(), std::min(a_value.size(), a_max));
        if (ImGui::InputTextWithHint(a_label, a_hint, buf.data(), buf.size())) {
            a_value = buf.data();
            return true;
        }
        return false;
    }

    void RenderAiSection(Config& cfg, bool& changed) {
        ImGui::SeparatorText("AI");
        if (ImGui::BeginCombo("AI##SageEngine", EngineChoice(cfg.engine))) {
            for (auto e : { Engine::ClaudeCode, Engine::Codex, Engine::Api, Engine::Builtin }) {
                if (ImGui::Selectable(EngineChoice(e), cfg.engine == e) && cfg.engine != e) {
                    cfg.engine = e;
                    changed = true;
                    Agents::ApplyEngine();
                }
            }
            ImGui::EndCombo();
        }
        Help("Which AI answers as Sage. Claude Code and Codex use your Claude or ChatGPT subscription. "
             "Any AI works with an API key (OpenAI, Google Gemini, Mistral, Groq, OpenRouter...) or a free local model (Ollama, LM Studio). "
             "Built-in AI needs the optional \"Sage - Built-in AI\" download and nothing else.");

        switch (cfg.engine) {
        case Engine::ClaudeCode:
            ImGui::TextWrapped("%s", Agents::Current().Describe().c_str());
            changed |= ComboString("Model##SageClaudeModel", cfg.model, { "sonnet", "haiku", "opus" }, "Claude Code default");
            Help("sonnet: balanced (default). haiku: fastest answers. opus: deepest thinking, slower.");
            changed |= ComboString("Effort##SageClaudeEffort", cfg.effort, { "low", "medium", "high" }, "default");
            Help("Lower effort answers faster. Leave on default if unsure.");
            break;
        case Engine::Codex:
            ImGui::TextWrapped("%s", Agents::Current().Describe().c_str());
            changed |= InputWithHint("Model##SageCodexModel", "empty = Codex default", cfg.codexModel, 128);
            Help("Install Codex once (npm install -g @openai/codex), then run \"codex\" in a terminal and sign in with your ChatGPT account.");
            break;
        case Engine::Builtin: {
            auto& server = BuiltinServer::Get();
            ImGui::TextWrapped("%s", ApiAgent::Get().Describe().c_str());
            if (!server.Installed())
                ImGui::TextWrapped("Expected in: %s", WinUtil::Narrow(server.Folder().wstring()).c_str());
            if (ImGui::Checkbox("Use graphics card##SageBuiltinGpu", &cfg.builtinGpu)) {
                changed = true;
                server.Stop();   // restarts with the new setting on the next question
            }
            Help("Faster answers, but uses about 3-5 GB of video memory next to the game. Turn off if the game stutters or the AI "
                 "runs out of memory: it then runs on the processor (slower).");
            const bool running = server.GetState() == BuiltinServer::State::Ready || server.GetState() == BuiltinServer::State::Loading;
            if (!running) {
                if (ImGui::Button("Start now##SageBuiltinStart") && server.Installed()) {
                    if (changed) cfg.Save();
                    std::thread([] { BuiltinServer::Get().EnsureRunning(180); }).detach();
                }
                Help("Loads the model now so the first answer is quicker. Otherwise it loads with your first question.");
            } else if (ImGui::Button("Stop##SageBuiltinStop")) {
                server.Stop();
            }
            if (server.GetState() == BuiltinServer::State::Failed && !server.LastError().empty())
                ImGui::TextWrapped("%s", server.LastError().c_str());
            break;
        }
        case Engine::Api: {
            std::vector<std::string> names;
            for (auto& p : ApiProtocol::Presets()) names.push_back(p.name);
            if (ImGui::BeginCombo("Provider##SageProvider", cfg.apiProvider.c_str())) {
                for (auto& n : names) {
                    if (ImGui::Selectable(n.c_str(), n == cfg.apiProvider) && n != cfg.apiProvider) {
                        cfg.apiProvider = n;
                        cfg.apiBaseUrl.clear();   // use the provider's own address
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            const auto* preset = ApiProtocol::FindPreset(cfg.apiProvider);
            const std::string addressHint = preset && !preset->baseUrl.empty() ? preset->baseUrl : std::string("https://.../v1");
            changed |= InputWithHint("Address##SageBaseUrl", addressHint.c_str(), cfg.apiBaseUrl);
            Help("Leave empty to use the provider's usual address. For Custom, type the address that ends before /chat/completions.");

            const bool needsKey = !preset || preset->needsKey;
            if (needsKey) {
                ImGui::TextUnformatted(cfg.apiKeyProtected.empty() ? "API key: not set" : "API key: saved (encrypted with your Windows account)");
                ImGui::InputTextWithHint("##SageApiKey", "paste your API key here", g_keyInput, sizeof(g_keyInput), ImGuiInputTextFlags_Password);
                ImGui::SameLine();
                if (ImGui::Button("Save key##SageSaveKey") && g_keyInput[0] != '\0') {
                    std::string key = g_keyInput;
                    while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) key.pop_back();
                    while (!key.empty() && std::isspace(static_cast<unsigned char>(key.front()))) key.erase(key.begin());
                    cfg.apiKeyProtected = SecretStore::Protect(key);
                    std::fill(std::begin(g_keyInput), std::end(g_keyInput), '\0');
                    std::fill(key.begin(), key.end(), '\0');
                    changed = true;
                }
                if (!cfg.apiKeyProtected.empty()) {
                    ImGui::SameLine();
                    if (ImGui::Button("Remove key##SageRemoveKey")) {
                        cfg.apiKeyProtected.clear();
                        changed = true;
                    }
                }
            } else {
                ImGui::TextUnformatted("No API key needed: the model runs on your PC.");
            }
            changed |= InputWithHint("Model##SageApiModel", ModelExample(cfg.apiProvider), cfg.apiModel, 128);
            changed |= ImGui::Checkbox("Model can see images##SageVision", &cfg.apiVision);
            Help("Turn on only for models that accept pictures; Sage can then send screenshots.");
            changed |= ImGui::Checkbox("Use game tools##SageTools", &cfg.apiTools);
            Help("Lets the model look up anything in your game. Turn off for small models that cannot use tools (function calling).");

            ImGui::BeginDisabled(g_testRunning.load());
            if (ImGui::Button(g_testRunning ? "Testing...##SageTest" : "Test connection##SageTest")) {
                if (changed) cfg.Save();
                g_testRunning = true;
                std::thread([] {
                    auto r = ApiAgent::Get().TestConnection();
                    std::lock_guard l(g_testLock);
                    g_testResult = std::move(r);
                    g_testRunning = false;
                }).detach();
            }
            ImGui::EndDisabled();
            {
                std::lock_guard l(g_testLock);
                if (!g_testResult.empty()) ImGui::TextWrapped("%s", g_testResult.c_str());
            }
            break;
        }
        }

        changed |= ImGui::Checkbox("Start the AI when a save loads", &cfg.startWithGame);
        if (ImGui::Button("Apply / restart")) {
            Agents::ApplyEngine();
            Agents::Current().Restart();
        }
        ImGui::SameLine();
        if (ImGui::Button("New conversation")) Agents::Current().NewConversation();
        Help("Forgets everything said so far. Persona changes take effect in a new conversation.");
    }

    void __stdcall RenderSettings() {
        std::lock_guard lock(Config::Lock());
        auto& cfg = Config::Get();
        bool changed = false;

        RenderAiSection(cfg, changed);

        ImGui::SeparatorText("Persona");
        changed |= InputString("Name", cfg.name, 64);
        changed |= InputString("Calls you", cfg.callMe, 64);
        changed |= InputString("Extra instructions", cfg.extraStyle, 1000);
        Help("Optional, e.g. \"Speak like an ancient Dwemer scholar.\" For a fully custom persona, create persona_custom.txt in the Sage folder.");

        ImGui::SeparatorText("Keys");
        KeyButton("Open/close chat:", cfg.chatKey, "##chatkey");
        KeyButton("Hold to talk:", cfg.talkKey, "##talkkey");

        ImGui::SeparatorText("Voice input (Whisper, offline)");
        if (ImGui::Checkbox("Enable voice input", &cfg.voiceInput)) {
            changed = true;
            if (cfg.voiceInput) Voice::LoadModelAsync();
        }
        ImGui::TextWrapped("Model: %s", Voice::ModelStatus().c_str());
        ImGui::TextWrapped("File: %s", cfg.WhisperModelPath().string().c_str());
        if (InputString("Model file (optional)", cfg.whisperModel, 400)) changed = true;
        if (ImGui::Button("Load model")) Voice::LoadModelAsync();
        changed |= ComboString("Language", cfg.language, { "en", "fr", "de", "es", "it", "pt", "ru", "ja", "zh", "ar" }, "auto");
        if (ImGui::SliderInt("CPU threads", &cfg.whisperThreads, 1, 16)) changed = true;

        ImGui::SeparatorText("Voice output (Windows text-to-speech)");
        changed |= ImGui::Checkbox("Speak answers", &cfg.speakAnswers);
        if (ComboString("Voice", cfg.ttsVoice, Voice::ListVoices(), "Windows default")) {
            changed = true;
            Voice::ApplyVoiceSettings();
        }
        if (ImGui::SliderInt("Speed", &cfg.ttsRate, -10, 10)) { changed = true; Voice::ApplyVoiceSettings(); }
        if (ImGui::SliderInt("Volume", &cfg.ttsVolume, 0, 100)) { changed = true; Voice::ApplyVoiceSettings(); }
        if (ImGui::Button("Test voice")) Voice::Speak("Answer: I am ready, " + cfg.callMe + ".");

        ImGui::SeparatorText("Console commands");
        changed |= ImGui::Checkbox("Allow console commands", &cfg.allowConsole);
        Help("Commands that only read information run at once. Anything that changes your game shows a Run / Cancel box in the chat window first. "
             "Quitting, deleting objects, killall and killing/disabling/resetting your character are always refused. "
             "Every command is logged in console_history.txt in the Sage folder.");

        ImGui::SeparatorText("Display and senses");
        changed |= ImGui::Checkbox("Show answers on the HUD when the chat is closed", &cfg.hudAnswers);
        if (ImGui::SliderInt("HUD answer length", &cfg.hudMaxChars, 40, 400)) changed = true;
        changed |= ImGui::Checkbox("Allow Sage to look at the screen", &cfg.allowScreenshots);
        if (ImGui::SliderInt("Screenshot width", &cfg.screenshotMaxWidth, 640, 1920)) changed = true;
        changed |= ImGui::Checkbox("Debug logging (Sage.log)", &cfg.debugLog);

        if (changed) cfg.Save();
        ImGui::Spacing();
        ImGui::TextDisabled("Settings file: %s", Config::IniPath().string().c_str());
    }
}
