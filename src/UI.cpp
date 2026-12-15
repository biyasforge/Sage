#include "UI.h"
#include "Agent.h"
#include "Chat.h"
#include "ApiAgent.h"
#include "ApiProtocol.h"
#include "BuiltinServer.h"
#include "WinUtil.h"
#include "Config.h"
#include "Diagnostics.h"
#include "GameTools.h"
#include "Input.h"
#include "Narrator.h"
#include "NaturalVoice.h"
#include "Character.h"
#include "Persona.h"
#include "SecretStore.h"
#include "TtsProtocol.h"
#include "Voice.h"
#include "VoiceCatalog.h"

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
        Narrator::PlayerSpoke();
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

    // ---- Settings > Persona: presets, the player's own persona files, name and extra instructions.
    std::vector<std::string> g_personaFiles;
    std::chrono::steady_clock::time_point g_personaFilesTime{};
    char g_personaSaveName[64] = "My persona";
    std::string g_personaMessage;

    const std::vector<std::string>& PersonaFiles() {
        const auto now = std::chrono::steady_clock::now();
        if (now - g_personaFilesTime > std::chrono::seconds(2)) {   // new files show up while the menu is open
            g_personaFiles = Persona::ListFiles(Config::PersonasFolder());
            g_personaFilesTime = now;
        }
        return g_personaFiles;
    }

    void RenderPersonaSection(Config& cfg, bool& changed) {
        ImGui::SeparatorText("Persona");
        const std::string current = Persona::LabelFor(cfg.persona);
        if (ImGui::BeginCombo("Persona##SagePersona", current.c_str())) {
            for (const auto& p : Persona::Presets()) {
                if (ImGui::Selectable(p.label, cfg.persona == p.id)) {
                    cfg.persona = p.id;
                    changed = true;
                }
                if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", p.summary);
            }
            const auto& files = PersonaFiles();
            if (!files.empty()) ImGui::SeparatorText("My personas");
            for (const auto& f : files) {
                const std::string id = std::string(Persona::kFilePrefix) + f;
                const std::string label = f + "##SagePersonaFile";
                if (ImGui::Selectable(label.c_str(), cfg.persona == id)) {
                    cfg.persona = id;
                    changed = true;
                }
            }
            ImGui::EndCombo();
        }
        Help("Who Sage is and how it talks. The built-in personas are ready to use. To make your own, see the buttons below. "
             "A new persona applies to your next message, the conversation is kept.");
        if (const auto* preset = Persona::FindPreset(cfg.persona)) ImGui::TextDisabled("%s", preset->summary);

        changed |= InputString("Name", cfg.name, 64);
        Help("Sage's name in the chat window and in its answers.");
        changed |= InputString("Calls you", cfg.callMe, 64);
        Help("How Sage addresses you, e.g. Master, Dragonborn, your character's name.");
        changed |= InputString("Extra instructions", cfg.extraStyle, 1000);
        Help("Optional, added on top of the persona, e.g. \"Never use more than two sentences.\" or \"Speak like a pirate.\"");

        // Make your own: save the current persona (+ extra instructions) as a file the player can edit.
        ImGui::SetNextItemWidth(ImGui::GetFontSize() * 12.0f);
        ImGui::InputText("##SagePersonaSaveName", g_personaSaveName, sizeof(g_personaSaveName));
        ImGui::SameLine();
        if (ImGui::Button("Save as my persona##SagePersonaSave")) {
            const std::string name = Persona::SafeFileName(g_personaSaveName);
            if (name.empty()) {
                g_personaMessage = "Type a name for your persona first.";
            } else {
                const auto folder = Config::PersonasFolder();
                std::error_code ec;
                std::filesystem::create_directories(folder, ec);
                const auto file = folder / std::filesystem::path(std::u8string(name.begin(), name.end()) + u8".txt");
                const bool existed = std::filesystem::exists(file, ec);
                if (!existed) {
                    std::ofstream out(file, std::ios::binary | std::ios::trunc);
                    out << Persona::FileTextFor(Persona::CharacterFor(cfg.persona, folder), cfg.extraStyle, Persona::VoiceHints(cfg.persona, folder));
                    cfg.extraStyle.clear();   // now part of the file
                }
                cfg.persona = std::string(Persona::kFilePrefix) + name;
                changed = true;
                g_personaFilesTime = {};
                g_personaMessage = existed ? "A persona with that name already exists: it is now selected. Press Edit to change it."
                                           : "Saved and selected. Press Edit to change what it says, then save the file.";
            }
        }
        Help("Copies the current persona and your extra instructions into a text file in the personas folder and selects it. "
             "Then press Edit, change the text in Notepad and save: Sage uses it from your next message.");
        const bool isFile = cfg.persona.rfind(Persona::kFilePrefix, 0) == 0;
        if (isFile) {
            ImGui::SameLine();
            if (ImGui::Button("Edit##SagePersonaEdit")) {
                const std::string name = cfg.persona.substr(Persona::kFilePrefix.size());
                WinUtil::OpenInShell(Config::PersonasFolder() / std::filesystem::path(std::u8string(name.begin(), name.end()) + u8".txt"));
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("Open personas folder##SagePersonaFolder")) WinUtil::OpenInShell(Config::PersonasFolder());
        Help("Every .txt file in this folder is a persona. README.txt there explains how to write one. You can also share persona files with friends.");
        if (!g_personaMessage.empty()) ImGui::TextWrapped("%s", g_personaMessage.c_str());
    }


    // ---- Settings > My character: the bio of the character being played (characters\<name>.txt).
    std::vector<char> g_bio(16 * 1024, '\0');
    std::string g_bioFor;            // the character whose bio is in the box
    std::string g_bioMessage;
    std::vector<std::string> g_bioFiles;
    std::chrono::steady_clock::time_point g_bioFilesTime{};

    void SetBioText(const std::string& a_text) {
        std::fill(g_bio.begin(), g_bio.end(), '\0');
        std::memcpy(g_bio.data(), a_text.data(), std::min(a_text.size(), g_bio.size() - 1));
    }

    std::string ReadBioFile(const std::string& a_name) {
        const auto path = Character::FileFor(Config::CharactersFolder(), a_name);
        std::ifstream in(path, std::ios::binary);
        if (!in) return {};
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF) text.erase(0, 3);   // BOM
        text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
        return text;
    }

    void RenderCharacterSection(Config& cfg, bool& changed) {
        ImGui::SeparatorText("My character");
        changed |= ImGui::Checkbox("Sage knows my character's bio##SageBio", &cfg.characterBio);
        Help("Write who you play: race, principles, politics, your stance on the big quests. Sage reads it before every answer so its "
             "advice fits your roleplay. Each character has its own bio, picked by the character's name.");
        if (!cfg.characterBio) return;
        const std::string who = Config::PlayerName();
        if (who.empty()) {
            ImGui::TextDisabled("Load a save to write the bio of that character.");
            return;
        }
        if (who != g_bioFor) {   // another character was loaded
            g_bioFor = who;
            const auto text = ReadBioFile(who);
            SetBioText(text.empty() ? Character::Template() : text);
            g_bioMessage.clear();
        }
        ImGui::Text("Bio of %s", who.c_str());

        const auto now = std::chrono::steady_clock::now();
        if (now - g_bioFilesTime > std::chrono::seconds(2)) {
            g_bioFiles = Character::ListFiles(Config::CharactersFolder());
            g_bioFilesTime = now;
        }
        if (ImGui::BeginCombo("Start from##SageBioFrom", "pick a ready-made bio or another character's")) {
            for (const auto& p : Character::Presets()) {
                if (ImGui::Selectable((std::string(p.label) + "##SageBioPreset").c_str(), false)) {
                    SetBioText(p.text);
                    g_bioMessage = std::string("Copied \"") + p.label + "\". Change what you like, then press Save.";
                }
            }
            bool header = false;
            for (const auto& f : g_bioFiles) {
                if (Character::FileStem(who) == f) continue;
                if (!header) {
                    ImGui::SeparatorText("My other characters");
                    header = true;
                }
                if (ImGui::Selectable((f + "##SageBioFile").c_str(), false)) {
                    SetBioText(ReadBioFile(f));
                    g_bioMessage = "Copied the bio of " + f + ". Change what you like, then press Save.";
                }
            }
            if (ImGui::Selectable("Empty layout##SageBioTemplate", false)) SetBioText(Character::Template());
            ImGui::EndCombo();
        }
        Help("Replaces the text in the box below (nothing is saved until you press Save).");
        ImGui::InputTextMultiline("##SageBioText", g_bio.data(), g_bio.size(), ImVec2(-1.0f, ImGui::GetTextLineHeight() * 16.0f), 0, nullptr, nullptr);
        if (ImGui::Button("Save##SageBioSave")) {
            const bool ok = Character::Save(Config::CharactersFolder(), who, g_bio.data());
            g_bioMessage = ok ? (Character::Load(Config::CharactersFolder(), who).empty() ? "Saved, but the bio is still empty: Sage ignores it until you write something."
                                                                                           : "Saved. Sage uses it from your next message.")
                              : "Could not save the file (see Sage.log).";
            g_bioFilesTime = {};
        }
        ImGui::SameLine();
        if (ImGui::Button("Paste##SageBioPaste")) {
            if (const char* clip = ImGui::GetClipboardText(); clip && *clip) {
                std::string text = clip;
                text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
                SetBioText(text);
                g_bioMessage = "Pasted. Press Save to keep it.";
            }
        }
        Help("Replaces the box with the text you copied (Ctrl+C) somewhere else, e.g. a bio written in a text editor or on a website.");
        ImGui::SameLine();
        if (ImGui::Button("Undo changes##SageBioReload")) {
            const auto text = ReadBioFile(who);
            SetBioText(text.empty() ? Character::Template() : text);
            g_bioMessage.clear();
        }
        ImGui::SameLine();
        if (ImGui::Button("Open folder##SageBioFolder")) WinUtil::OpenInShell(Config::CharactersFolder());
        if (!g_bioMessage.empty()) ImGui::TextWrapped("%s", g_bioMessage.c_str());

        changed |= ImGui::Checkbox("Decision helper: suggest an option at quest choices##SageDecision", &cfg.decisionHelper);
        Help("When a dialogue choice of a quest comes up, Sage says in a sentence which option fits your character and why. "
             "Ordinary chatter, shops and radiant jobs are skipped. Only for characters with a bio. Each suggestion is one AI request.");
    }

    // ---- Settings > Voice input / Voice output
    char g_ttsKeyInput[256] = {};

    void RenderVoiceInputSection(Config& cfg, bool& changed) {
        ImGui::SeparatorText("Voice input (Whisper, runs on your PC)");
        if (ImGui::Checkbox("Enable voice input", &cfg.voiceInput)) {
            changed = true;
            if (cfg.voiceInput) Voice::LoadModelAsync();
        }
        ImGui::TextWrapped("How well Sage understands you depends on the model you download. Bigger models understand accents, "
                           "names and other languages better, but take longer before Sage answers. They run on the processor, "
                           "so the graphics card stays free for the game.");

        const auto current = cfg.WhisperModelPath().filename().string();
        const auto dl = Voice::Download();
        for (const auto& m : VoiceCatalog::WhisperModels()) {
            ImGui::PushID(m.file);
            const bool installed = Voice::ModelInstalled(m.file);
            const std::string label = std::format("{} ({} MB){}", m.label, m.sizeMb, m.recommended ? "  - recommended" : "");
            ImGui::BeginDisabled(!installed);
            if (ImGui::RadioButton(label.c_str(), current == m.file) && current != m.file) {
                cfg.whisperModel = std::string("models\\") + m.file;
                changed = true;
                Voice::LoadModelAsync();
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            if (dl.file == m.file) {
                const float frac = dl.total > 0 ? static_cast<float>(static_cast<double>(dl.done) / static_cast<double>(dl.total)) : 0.0f;
                const std::string overlay = std::format("{} / {} MB", dl.done / 1000000, dl.total / 1000000);
                ImGui::ProgressBar(std::min(frac, 1.0f), ImVec2{ ImGui::GetFontSize() * 10.0f, 0 }, overlay.c_str());
                ImGui::SameLine();
                if (ImGui::SmallButton("Cancel")) Voice::CancelDownload();
            } else if (installed) {
                ImGui::TextDisabled("installed");
            } else {
                ImGui::BeginDisabled(!dl.file.empty());
                if (ImGui::SmallButton("Download")) Voice::DownloadModel(m.file);
                ImGui::EndDisabled();
            }
            ImGui::Indent();
            ImGui::TextDisabled("%s", m.notes);
            ImGui::Unindent();
            ImGui::PopID();
        }
        if (!dl.message.empty()) ImGui::TextWrapped("%s", dl.message.c_str());
        ImGui::TextWrapped("Model: %s", Voice::ModelStatus().c_str());
        if (InputWithHint("Other model file##SageWhisperFile", "optional, e.g. models\\ggml-small.en.bin", cfg.whisperModel, 400)) changed = true;
        Help("Any whisper.cpp model works (.bin). Put it in the models folder and type its name here. "
             "Models ending in .en only understand English, but are a bit more accurate in English.");
        ImGui::SameLine();
        if (ImGui::Button("Load model")) Voice::LoadModelAsync();
        if (ImGui::Button("Open models folder")) WinUtil::OpenInShell(Voice::ModelsFolder());
        changed |= ComboString("Language", cfg.language, { "en", "fr", "de", "es", "it", "pt", "ru", "ja", "zh", "ar" }, "auto");
        Help("auto works for most people. Setting your language helps the smaller models.");
        if (ImGui::SliderInt("CPU threads", &cfg.whisperThreads, 1, 16)) changed = true;
        Help("More threads = faster recognition, but less processor time left for the game. 4 is a good start.");
    }

    const char* TtsEngineChoice(TtsProtocol::Engine a_engine) {
        switch (a_engine) {
        case TtsProtocol::Engine::Natural: return "Natural voices (free, offline, optional download)";
        case TtsProtocol::Engine::OpenAI: return "OpenAI voices (online, paid per use) or a local voice server";
        case TtsProtocol::Engine::ElevenLabs: return "ElevenLabs (online, most natural, paid plan)";
        default: return "Windows voices (built in, free, robotic)";
        }
    }

    const char* TtsEngineNote(TtsProtocol::Engine a_engine) {
        switch (a_engine) {
        case TtsProtocol::Engine::Natural:
            return "Human-sounding voices that run on your PC (Kokoro or Piper models). Free and private. "
                   "Needs the optional \"Sage - Natural Voices\" download from the Sage page on Nexus. "
                   "The voice starts about a second after the answer, a bit more on older processors.";
        case TtsProtocol::Engine::OpenAI:
            return "Very natural voices from OpenAI, paid per use with an API key (a few cents per hour of play for most people). "
                   "Also works with a free local voice server that speaks the same language (for example Kokoro-FastAPI): type its address.";
        case TtsProtocol::Engine::ElevenLabs:
            return "The most natural and expressive voices, with thousands to choose from on elevenlabs.io. "
                   "Needs an ElevenLabs API key; the free plan has a small monthly allowance.";
        default:
            return "Comes with Windows: instant and free, but it sounds like a computer. Add more voices in Windows Settings > "
                   "Time & language > Speech. Pick another engine below for a more human voice.";
        }
    }

    // Shared "paste a key / Save / Remove" block for the cloud voices.
    void KeyEditor(const char* a_id, std::string& a_protected, bool& changed, const char* a_fallbackNote) {
        ImGui::PushID(a_id);
        if (!a_protected.empty()) ImGui::TextUnformatted("API key: saved (encrypted with your Windows account)");
        else ImGui::TextUnformatted(a_fallbackNote ? a_fallbackNote : "API key: not set");
        ImGui::InputTextWithHint("##key", "paste your API key here", g_ttsKeyInput, sizeof(g_ttsKeyInput), ImGuiInputTextFlags_Password);
        ImGui::SameLine();
        if (ImGui::Button("Save key") && g_ttsKeyInput[0] != '\0') {
            std::string key = g_ttsKeyInput;
            while (!key.empty() && std::isspace(static_cast<unsigned char>(key.back()))) key.pop_back();
            while (!key.empty() && std::isspace(static_cast<unsigned char>(key.front()))) key.erase(key.begin());
            a_protected = SecretStore::Protect(key);
            std::fill(std::begin(g_ttsKeyInput), std::end(g_ttsKeyInput), '\0');
            std::fill(key.begin(), key.end(), '\0');
            changed = true;
        }
        if (!a_protected.empty()) {
            ImGui::SameLine();
            if (ImGui::Button("Remove key")) {
                a_protected.clear();
                changed = true;
            }
        }
        ImGui::PopID();
    }

    void RenderVoiceOutputSection(Config& cfg, bool& changed) {
        ImGui::SeparatorText("Voice output");
        changed |= ImGui::Checkbox("Speak answers", &cfg.speakAnswers);
        const auto engine = TtsProtocol::EngineFrom(cfg.ttsEngine);
        if (ImGui::BeginCombo("Voice engine", TtsEngineChoice(engine))) {
            for (auto e : { TtsProtocol::Engine::Windows, TtsProtocol::Engine::Natural, TtsProtocol::Engine::OpenAI, TtsProtocol::Engine::ElevenLabs }) {
                if (ImGui::Selectable(TtsEngineChoice(e), e == engine) && e != engine) {
                    cfg.ttsEngine = TtsProtocol::EngineId(e);
                    changed = true;
                    Voice::StopSpeaking();
                }
            }
            ImGui::EndCombo();
        }
        Help("How natural Sage sounds depends on the engine you pick and, for natural voices, on the model you download.");
        ImGui::TextWrapped("%s", TtsEngineNote(engine));
        if (ImGui::Checkbox("Each persona uses its own voice", &cfg.voiceFollowsPersona)) {
            changed = true;
            Voice::ApplyVoiceSettings();
        }
        Help("Every built-in persona has a matching voice (for example a deep male voice for the Daedric Whisper, a bright one "
             "for the Fairy). Sage uses it when your voice engine has it, otherwise the voice you pick below. "
             "Your own personas can name voices with a line like \"# voice: bm_george\" in their file.");

        switch (engine) {
        case TtsProtocol::Engine::Windows:
            if (ComboString("Voice", cfg.ttsVoice, Voice::ListVoices(), "Windows default")) {
                changed = true;
                Voice::ApplyVoiceSettings();
            }
            break;
        case TtsProtocol::Engine::Natural: {
            if (!NaturalVoice::RuntimeInstalled()) {
                ImGui::TextColored(kWarnColor, "Not installed yet.");
                ImGui::TextWrapped("Install the optional \"Sage - Natural Voices\" file from the Sage page on Nexus with your mod manager, "
                                   "then press \"Look again\".");
            }
            const auto models = NaturalVoice::Models();
            const VoiceCatalog::NaturalModel* chosen = nullptr;
            for (const auto& m : models)
                if (m.Name() == cfg.naturalModel) chosen = &m;
            if (!chosen && !models.empty()) chosen = &models.front();
            if (ImGui::BeginCombo("Model##SageNaturalModel", chosen ? chosen->Describe().c_str() : "none found")) {
                for (const auto& m : models) {
                    if (ImGui::Selectable(m.Describe().c_str(), chosen == &m)) {
                        cfg.naturalModel = m.Name();
                        cfg.naturalVoice.clear();
                        changed = true;
                    }
                }
                ImGui::EndCombo();
            }
            Help("Kokoro: the most natural offline voices (English, plus French, Spanish, Italian, Portuguese, Hindi, Japanese, "
                 "Chinese voices in Kokoro 1.0). Piper: lighter and faster, one voice per model, many languages. "
                 "Extra models (Kokoro or Piper folders from the sherpa-onnx project) can go in the voices folder.");
            if (chosen) {
                std::string currentVoice = cfg.naturalVoice.empty() && !chosen->speakers.empty() ? chosen->speakers.front() : cfg.naturalVoice;
                if (ImGui::BeginCombo("Voice##SageNaturalVoice", VoiceCatalog::SpeakerLabel(currentVoice).c_str())) {
                    for (const auto& sp : chosen->speakers) {
                        if (ImGui::Selectable(VoiceCatalog::SpeakerLabel(sp).c_str(), sp == currentVoice)) {
                            cfg.naturalVoice = sp;
                            changed = true;
                        }
                    }
                    ImGui::EndCombo();
                }
                Help("Pick a voice in the language Sage answers in. For Kokoro: af/am = US English, bf/bm = British English, "
                     "ff = French, ef/em = Spanish, if/im = Italian, pf/pm = Portuguese (f = female, m = male).");
            }
            if (ImGui::SliderInt("Processor threads##SageNaturalThreads", &cfg.naturalThreads, 1, 8)) changed = true;
            Help("More threads = the voice starts sooner, but less processor time for the game. 2 is a good start.");
            if (ImGui::Button("Look again##SageNaturalRescan")) NaturalVoice::Rescan();
            ImGui::SameLine();
            if (ImGui::Button("Open voices folder##SageNaturalFolder")) {
                std::error_code ec;
                std::filesystem::create_directories(Config::SageFolder() / "voices", ec);
                WinUtil::OpenInShell(Config::SageFolder() / "voices");
            }
            break;
        }
        case TtsProtocol::Engine::OpenAI: {
            changed |= InputWithHint("Address##SageTtsUrl", "empty = OpenAI, or e.g. http://localhost:8880/v1", cfg.openaiTtsUrl);
            Help("Leave empty for OpenAI. For a local voice server that copies OpenAI's speech API (Kokoro-FastAPI, openedai-speech...), "
                 "type its address. Local servers need no key.");
            KeyEditor("openai", cfg.openaiTtsKeyProtected, changed,
                cfg.apiProvider == "OpenAI" && !cfg.apiKeyProtected.empty() ? "API key: using the OpenAI key from Settings > AI"
                                                                           : "API key: not set");
            changed |= InputWithHint("Model##SageTtsModel", "gpt-4o-mini-tts", cfg.openaiTtsModel, 128);
            Help("gpt-4o-mini-tts follows the speaking style below. tts-1 is cheaper, tts-1-hd sounds a bit better. "
                 "OpenAI has announced it will retire these speech models on 6 January 2027: Sage will need an update then. "
                 "For a local server, use the model name it expects (for example kokoro).");
            if (cfg.openaiTtsUrl.empty()) {
                if (ComboString("Voice##SageTtsVoice", cfg.openaiTtsVoice, TtsProtocol::OpenAiVoices(), "onyx")) changed = true;
                Help("Listen to the voices at openai.fm. onyx and ash are deep, fable is British, sage is calm.");
            } else {
                changed |= InputWithHint("Voice##SageTtsVoiceText", "voice name, e.g. bm_george", cfg.openaiTtsVoice, 128);
            }
            changed |= InputWithHint("Speaking style##SageTtsStyle", "e.g. calm, wise old mage, slight echo of authority", cfg.openaiTtsStyle, 400);
            Help("How the voice should sound. Only gpt-4o-mini-tts follows it.");
            break;
        }
        case TtsProtocol::Engine::ElevenLabs: {
            KeyEditor("eleven", cfg.elevenKeyProtected, changed, nullptr);
            changed |= InputWithHint("Voice ID##SageElevenVoice", "e.g. JBFqnCBsd6RMkjVDRZzb", cfg.elevenVoiceId, 64);
            Help("On elevenlabs.io, open Voices, pick a voice and copy its ID. The default is George, a warm British narrator.");
            if (ComboString("Model##SageElevenModel", cfg.elevenModel, { "eleven_flash_v2_5", "eleven_multilingual_v2" }, "eleven_flash_v2_5"))
                changed = true;
            Help("eleven_flash_v2_5: fast and cheaper, good for a game. eleven_multilingual_v2: richer voice, slower and costs more.");
            break;
        }
        }

        if (ImGui::SliderInt("Speed", &cfg.ttsRate, -10, 10)) { changed = true; Voice::ApplyVoiceSettings(); }
        if (ImGui::SliderInt("Volume", &cfg.ttsVolume, 0, 100)) { changed = true; Voice::ApplyVoiceSettings(); }
        if (ImGui::Button("Test voice")) {
            if (changed) cfg.Save();
            Voice::Speak("I am ready, " + cfg.callMe + ". This is how I will sound when I answer you.", true);
        }
        if (engine != TtsProtocol::Engine::Windows) {
            const auto status = Voice::VoiceOutputStatus();
            if (!status.empty() && status != "working") {
                ImGui::SameLine();
                ImGui::TextColored(kWarnColor, "Last problem:");
                ImGui::TextWrapped("%s", status.c_str());
            }
        }
    }

    void RenderNarratorSection(Config& cfg, bool& changed) {
        ImGui::SeparatorText("Narrator mode");
        changed |= ImGui::Checkbox("Sage narrates your adventure", &cfg.narrator);
        Help("Sage speaks up on its own when something happens, in the voice and style of your persona: "
             "a new place, a fight, a level-up. It stays quiet while you talk to it and right after you asked something.");
        if (!cfg.narrator) return;
        ImGui::TextColored(kWarnColor, "Each narration is one AI request. With a paid API or a subscription limit, keep the pause long.");
        if (ImGui::SliderInt("Pause between narrations (seconds)", &cfg.narratorCooldown, 20, 900)) changed = true;
        changed |= ImGui::Checkbox("New places", &cfg.narratePlaces);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Fights", &cfg.narrateFights);
        ImGui::SameLine();
        changed |= ImGui::Checkbox("Level-ups and setbacks", &cfg.narrateProgress);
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
            Help("Install Codex once with the official installer: in PowerShell run\n"
                 "irm https://chatgpt.com/codex/install.ps1 | iex\n"
                 "Then open a NEW PowerShell, run \"codex\" and sign in with your ChatGPT account. "
                 "Restart Vortex or MO2 before starting the game so they see the new program. "
                 "(The npm install also works, but needs Node.js 22 or newer.)");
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
            changed |= ImGui::Checkbox("Small model mode##SageSmallModel", &cfg.apiSmallModel);
            Help("For small local models (about 3 to 14 billion parameters, e.g. in Ollama or LM Studio): Sage sends short, tool-first "
                 "instructions with examples and asks again when the model only says what it will do. Leave off for big online models.");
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
        Help("Forgets everything said so far.");
    }

    std::string g_reportMessage;

    void RenderHelpSection() {
        ImGui::SeparatorText("Problems?");
        if (ImGui::Button("Copy problem report")) g_reportMessage = Diagnostics::CopyReport();
        Help("Copies your Sage settings and the end of Sage.log, so you can paste them on the Sage page when asking for help. "
             "API keys and your Windows user name are hidden. Your conversation is not included, only Sage's error messages.");
        ImGui::SameLine();
        if (ImGui::Button("Open log folder")) WinUtil::OpenInShell(Diagnostics::LogFolder());
        if (!g_reportMessage.empty()) ImGui::TextWrapped("%s", g_reportMessage.c_str());
        ImGui::TextDisabled("Tip: turn on \"Debug logging\" below, make the problem happen again, then copy the report.");
    }

    void __stdcall RenderSettings() {
        std::lock_guard lock(Config::Lock());
        auto& cfg = Config::Get();
        bool changed = false;

        RenderAiSection(cfg, changed);

        RenderPersonaSection(cfg, changed);

        RenderCharacterSection(cfg, changed);

        ImGui::SeparatorText("Keys");
        KeyButton("Open/close chat:", cfg.chatKey, "##chatkey");
        KeyButton("Hold to talk:", cfg.talkKey, "##talkkey");

        RenderVoiceInputSection(cfg, changed);
        RenderVoiceOutputSection(cfg, changed);
        RenderNarratorSection(cfg, changed);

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
        Help("Writes more details in Sage.log (commands sent to the AI, tool calls). Turn it on only while you look for a problem.");

        RenderHelpSection();

        if (changed) cfg.Save();
        ImGui::Spacing();
        ImGui::TextDisabled("Settings file: %s", Config::IniPath().string().c_str());
    }
}
