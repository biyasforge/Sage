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
    bool apiSmallModel = false;      // short tool-first instructions for small local models (always on for the Built-in AI)
    bool builtinGpu = true;          // built-in AI: use the graphics card (off = processor only)

    // [Persona]
    std::string persona = "sage";    // a preset id (Persona::Presets) or "file:<name>" for personas\<name>.txt
    std::string name = "Sage";
    std::string callMe = "Master";
    std::string extraStyle;          // extra instructions added to the persona

    // [Character]  the player's own roleplay notes (characters\<character name>.txt)
    bool characterBio = true;        // send the bio of the current character to the AI
    bool decisionHelper = true;      // suggest an option when a quest dialogue choice comes up (only when the character has a bio)

    // [Narrator]  Sage speaks up on its own when something happens (each time is one AI request)
    bool narrator = false;
    int narratorCooldown = 90;       // seconds between two narrations
    bool narratePlaces = true;       // entering a new place
    bool narrateFights = true;       // a fight starts, an enemy falls
    bool narrateProgress = true;     // level-ups, new spells, being knocked down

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
    bool voiceFollowsPersona = true; // each persona picks its own voice when the engine has it
    std::string ttsEngine = "windows";   // windows, natural, openai, elevenlabs (TtsProtocol::Engine)
    std::string ttsVoice;            // Windows voice, empty = Windows default voice
    int ttsRate = 0;                 // -10 .. 10 (every engine)
    int ttsVolume = 100;             // 0 .. 100 (every engine)
    std::string naturalModel;        // natural voices: model folder name, empty = the first one found
    std::string naturalVoice;        // natural voices: speaker name, empty = the model's first
    int naturalThreads = 2;          // processor threads for the natural voices
    std::string openaiTtsUrl;        // empty = OpenAI; or a local OpenAI-compatible voice server
    std::string openaiTtsModel = "gpt-4o-mini-tts";
    std::string openaiTtsVoice = "onyx";
    std::string openaiTtsStyle;      // how to speak (gpt-4o-mini-tts only)
    std::string openaiTtsKeyProtected;   // DPAPI; empty = the "Any AI" OpenAI key if there is one
    std::string elevenVoiceId = "JBFqnCBsd6RMkjVDRZzb";
    std::string elevenModel = "eleven_flash_v2_5";
    std::string elevenKeyProtected;  // DPAPI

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
    // <Sage folder>/personas: the player's own persona files
    static std::filesystem::path PersonasFolder();
    // <Sage folder>/characters: one bio per character name
    static std::filesystem::path CharactersFolder();
    // The name of the character in the loaded save ("" in the main menu). Set from the game thread.
    static void SetPlayerName(std::string a_name);
    static std::string PlayerName();
    // The bio of the current character ("" if none or if bios are turned off).
    std::string CurrentBio() const;
    // The full system prompt for the chosen persona. a_ai: how Sage names itself if asked.
    // a_bioMaxChars: longer bios are cut (the built-in AI has a small memory).
    std::string SystemPrompt(const std::string& a_ai, std::size_t a_bioMaxChars = 8000) const;
    // The short, tool-first prompt for small local models (Persona::ComposeSmall).
    std::string SystemPromptSmall(const std::string& a_ai) const;
};
