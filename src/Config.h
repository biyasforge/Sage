#pragma once

enum class Engine { ClaudeCode, Codex, Api, Builtin };

// Sage settings (Documents/My Games/Skyrim Special Edition/Sage/Sage.ini) and the folders Sage uses.
struct Config {
    // [Claude]
    std::string claudePath;          // empty = find claude.exe automatically
    std::string model = "sonnet";    // Claude Code model alias or full name
    std::string effort;              // empty = Claude Code default
    bool startWithGame = true;       // start Claude Code in the background when a game loads

    // [AI]  which AI answers: Claude Code, ChatGPT through Codex CLI, or any OpenAI-compatible API / local model
    Engine engine = Engine::ClaudeCode;
    std::string codexPath;           // empty = find codex automatically
    std::string codexModel;          // empty = Codex default
    std::string apiProvider = "OpenAI";
    std::string apiBaseUrl;          // empty = the provider's preset address
    std::string apiKeyProtected;     // DPAPI-encrypted (SecretStore), never plain text
    std::string apiModel;
    bool apiVision = false;          // the model can see images (screenshots)
    bool apiTools = true;            // offer the game tools to the model
    bool builtinGpu = true;          // built-in AI: use the graphics card (off = processor only)

    // [Persona]
    std::string name = "Sage";
    std::string callMe = "Master";
    std::string extraStyle;          // extra instructions added to the persona

    // [Display]
    bool hudAnswers = true;          // show answers as HUD notifications when the window is closed
    int hudMaxChars = 160;

    // [Keys]  (DirectInput scan codes; mouse buttons are 256+)
    int chatKey = 0x1B;              // "$" on a French AZERTY keyboard ("]" on QWERTY)
    int talkKey = 0x2F;              // V (hold to talk)

    // [Voice]
    bool voiceInput = false;         // off by default: turn on in the Settings page
    std::string whisperModel;        // empty = <Sage folder>/models/ggml-base.bin
    std::string language = "auto";   // "auto", "en", "fr", ...
    int whisperThreads = 4;
    bool speakAnswers = true;
    std::string ttsVoice;            // empty = Windows default voice
    int ttsRate = 0;                 // -10 .. 10
    int ttsVolume = 100;             // 0 .. 100

    // [Senses]
    bool allowScreenshots = true;
    int screenshotMaxWidth = 1280;

    // [Console]
    bool allowConsole = true;        // Sage may run console commands (changes always need your OK)

    // [Debug]
    bool debugLog = false;

    static Config& Get() {
        static Config c;
        return c;
    }

    // Settings are edited on the render thread and read by worker threads: lock while
    // editing, and take a copy (Snapshot) when reading text settings from another thread.
    static std::recursive_mutex& Lock() {
        static std::recursive_mutex m;
        return m;
    }
    static Config Snapshot() {
        std::lock_guard l(Lock());
        return Get();
    }

    void Load();
    void Save() const;

    // <Documents>/My Games/Skyrim Special Edition/Sage
    static std::filesystem::path SageFolder();
    static std::filesystem::path IniPath();
    std::filesystem::path WhisperModelPath() const;
};
