#include "Config.h"

#include "Character.h"
#include "Persona.h"

#include <SimpleIni.h>

std::filesystem::path Config::SageFolder() {
    static std::filesystem::path folder = [] {
        std::filesystem::path p;
        if (auto logDir = SKSE::log::log_directory())
            p = logDir->parent_path() / "Sage";   // ...\My Games\Skyrim Special Edition\Sage
        else
            p = std::filesystem::path("Data/SKSE/Plugins/Sage");
        std::error_code ec;
        std::filesystem::create_directories(p, ec);
        std::filesystem::create_directories(p / "models", ec);
        std::filesystem::create_directories(p / "personas", ec);
        std::filesystem::create_directories(p / "characters", ec);
        return p;
    }();
    return folder;
}

std::filesystem::path Config::IniPath() {
    return SageFolder() / "Sage.ini";
}

std::filesystem::path Config::WhisperModelPath() const {
    if (!whisperModel.empty()) {
        std::filesystem::path p = std::filesystem::u8path(whisperModel);
        if (p.is_relative()) p = SageFolder() / p;
        return p;
    }
    return SageFolder() / "models" / "ggml-base.bin";
}

std::filesystem::path Config::PersonasFolder() {
    return SageFolder() / "personas";
}

std::filesystem::path Config::CharactersFolder() {
    return SageFolder() / "characters";
}

namespace {
    std::mutex g_playerNameLock;
    std::string g_playerName;
}

void Config::SetPlayerName(std::string a_name) {
    std::lock_guard l(g_playerNameLock);
    g_playerName = std::move(a_name);
}

std::string Config::PlayerName() {
    std::lock_guard l(g_playerNameLock);
    return g_playerName;
}

std::string Config::CurrentBio() const {
    if (!characterBio) return {};
    const auto who = PlayerName();
    return who.empty() ? std::string() : Character::Load(CharactersFolder(), who);
}

std::string Config::SystemPromptSmall(const std::string& a_ai) const {
    return Persona::ComposeSmall(Persona::CharacterFor(persona, PersonasFolder()), name, callMe, extraStyle, a_ai,
        Character::PromptSection(CurrentBio(), 2500));
}

std::string Config::SystemPrompt(const std::string& a_ai, std::size_t a_bioMaxChars) const {
    return Persona::Compose(Persona::CharacterFor(persona, PersonasFolder()), name, callMe, extraStyle, a_ai,
        Character::PromptSection(CurrentBio(), a_bioMaxChars));
}

namespace {
    // A short guide next to the persona files, so players know what to write.
    void WritePersonaReadme() {
        const auto path = Config::PersonasFolder() / "README.txt";
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) return;
        std::ofstream out(path, std::ios::binary);
        out << "Sage personas\r\n"
               "=============\r\n\r\n"
               "Each .txt file in this folder is a persona you can pick in Sage's Settings page (Persona).\r\n"
               "This README is not a persona (files starting with _ and README.txt are ignored).\r\n\r\n"
               "How to make one:\r\n"
               "1. In the Settings page, pick the preset closest to what you want, then press \"Save as my persona\".\r\n"
               "   Or create a new text file here, for example \"Pirate.txt\".\r\n"
               "2. Write who Sage is and how it talks, in a few sentences. Example:\r\n"
               "   You are the ghost of an old pirate captain haunting {CALLME}'s amulet. You speak like a sailor,\r\n"
               "   call gold \"treasure\" and are rude but loyal.\r\n"
               "3. {NAME} becomes the name set in Settings and {CALLME} how Sage addresses you.\r\n"
               "   Lines starting with # are notes for you and are ignored.\r\n"
               "4. Pick it in Settings. It applies to your next message, no new conversation needed.\r\n\r\n"
               "You only write the character. Sage always adds its game rules (short spoken answers, game tools,\r\n"
               "console commands with Run/Cancel), so your persona cannot break them.\r\n";
    }

    // A short guide next to the character bios.
    void WriteCharactersReadme() {
        const auto path = Config::CharactersFolder() / "README.txt";
        std::error_code ec;
        if (std::filesystem::exists(path, ec)) return;
        std::ofstream out(path, std::ios::binary);
        out << "Sage - My character\r\n"
               "===================\r\n\r\n"
               "Each .txt file here is the bio of one of your characters, named after the character\r\n"
               "(for example \"Salim.txt\" for a character called Salim). Sage picks it automatically when you\r\n"
               "load that character, and reads it before answering, so its advice fits your roleplay.\r\n\r\n"
               "Easiest way: in game open Sage's Settings page > My character. Pick a ready-made bio under\r\n"
               "\"Start from\" or paste your own text, edit it, and press Save.\r\n\r\n"
               "Write who you play: race, homeland, fighting style, principles, politics, and your stance on the\r\n"
               "big quests (Paarthurnax, Dawnguard, Companions, Thieves Guild, Dark Brotherhood, Daedric Princes...).\r\n"
               "Lines starting with # are notes for you and are ignored. Keep it to about a page.\r\n\r\n"
               "With \"Decision helper\" on, Sage suggests the option that fits your character when a quest\r\n"
               "dialogue choice comes up. Characters without a bio are left alone.\r\n";
    }

    std::string GetStr(CSimpleIniA& ini, const char* sec, const char* key, const std::string& def) {
        const char* v = ini.GetValue(sec, key, nullptr);
        return v ? std::string(v) : def;
    }

    const char* EngineName(Engine a_engine) {
        switch (a_engine) {
        case Engine::Codex: return "codex";
        case Engine::Api: return "api";
        case Engine::Builtin: return "builtin";
        default: return "claude";
        }
    }

    Engine EngineFrom(const std::string& a_name) {
        if (a_name == "codex") return Engine::Codex;
        if (a_name == "api") return Engine::Api;
        if (a_name == "builtin") return Engine::Builtin;
        return Engine::ClaudeCode;
    }
}

void Config::Load() {
    std::lock_guard lock(Lock());
    WritePersonaReadme();
    WriteCharactersReadme();
    CSimpleIniA ini;
    ini.SetUnicode(true);
    const auto path = IniPath();
    if (ini.LoadFile(path.c_str()) < 0) {
        logger::info("Config: {} not found, using defaults and creating it", path.string());
        Save();
        return;
    }

    claudePath = GetStr(ini, "Claude", "sClaudePath", claudePath);
    model = GetStr(ini, "Claude", "sModel", model);
    effort = GetStr(ini, "Claude", "sEffort", effort);
    startWithGame = ini.GetBoolValue("Claude", "bStartWithGame", startWithGame);

    engine = EngineFrom(GetStr(ini, "AI", "sEngine", EngineName(engine)));
    codexPath = GetStr(ini, "AI", "sCodexPath", codexPath);
    codexModel = GetStr(ini, "AI", "sCodexModel", codexModel);
    apiProvider = GetStr(ini, "AI", "sProvider", apiProvider);
    apiBaseUrl = GetStr(ini, "AI", "sBaseUrl", apiBaseUrl);
    apiKeyProtected = GetStr(ini, "AI", "sApiKeyProtected", apiKeyProtected);
    apiModel = GetStr(ini, "AI", "sModel", apiModel);
    apiVision = ini.GetBoolValue("AI", "bVision", apiVision);
    apiTools = ini.GetBoolValue("AI", "bTools", apiTools);
    apiSmallModel = ini.GetBoolValue("AI", "bSmallModel", apiSmallModel);
    builtinGpu = ini.GetBoolValue("AI", "bBuiltinUseGpu", builtinGpu);

    persona = GetStr(ini, "Persona", "sPersona", persona);
    name = GetStr(ini, "Persona", "sName", name);
    callMe = GetStr(ini, "Persona", "sCallMe", callMe);
    extraStyle = GetStr(ini, "Persona", "sExtraStyle", extraStyle);

    characterBio = ini.GetBoolValue("Character", "bBio", characterBio);
    decisionHelper = ini.GetBoolValue("Character", "bDecisionHelper", decisionHelper);

    narrator = ini.GetBoolValue("Narrator", "bNarrator", narrator);
    narratorCooldown = static_cast<int>(ini.GetLongValue("Narrator", "iCooldownSeconds", narratorCooldown));
    narratePlaces = ini.GetBoolValue("Narrator", "bPlaces", narratePlaces);
    narrateFights = ini.GetBoolValue("Narrator", "bFights", narrateFights);
    narrateProgress = ini.GetBoolValue("Narrator", "bProgress", narrateProgress);

    hudAnswers = ini.GetBoolValue("Display", "bHudAnswers", hudAnswers);
    hudMaxChars = static_cast<int>(ini.GetLongValue("Display", "iHudMaxChars", hudMaxChars));

    chatKey = static_cast<int>(ini.GetLongValue("Keys", "iChatKey", chatKey));
    talkKey = static_cast<int>(ini.GetLongValue("Keys", "iTalkKey", talkKey));

    voiceInput = ini.GetBoolValue("Voice", "bVoiceInput", voiceInput);
    whisperModel = GetStr(ini, "Voice", "sWhisperModel", whisperModel);
    language = GetStr(ini, "Voice", "sLanguage", language);
    whisperThreads = static_cast<int>(ini.GetLongValue("Voice", "iWhisperThreads", whisperThreads));
    speakAnswers = ini.GetBoolValue("Voice", "bSpeakAnswers", speakAnswers);
    ttsEngine = GetStr(ini, "Voice", "sTtsEngine", ttsEngine);
    voiceFollowsPersona = ini.GetBoolValue("Voice", "bVoiceFollowsPersona", voiceFollowsPersona);
    ttsVoice = GetStr(ini, "Voice", "sTtsVoice", ttsVoice);
    ttsRate = static_cast<int>(ini.GetLongValue("Voice", "iTtsRate", ttsRate));
    ttsVolume = static_cast<int>(ini.GetLongValue("Voice", "iTtsVolume", ttsVolume));
    naturalModel = GetStr(ini, "Voice", "sNaturalModel", naturalModel);
    naturalVoice = GetStr(ini, "Voice", "sNaturalVoice", naturalVoice);
    naturalThreads = static_cast<int>(ini.GetLongValue("Voice", "iNaturalThreads", naturalThreads));
    openaiTtsUrl = GetStr(ini, "Voice", "sOpenAiTtsUrl", openaiTtsUrl);
    openaiTtsModel = GetStr(ini, "Voice", "sOpenAiTtsModel", openaiTtsModel);
    openaiTtsVoice = GetStr(ini, "Voice", "sOpenAiTtsVoice", openaiTtsVoice);
    openaiTtsStyle = GetStr(ini, "Voice", "sOpenAiTtsStyle", openaiTtsStyle);
    openaiTtsKeyProtected = GetStr(ini, "Voice", "sOpenAiTtsKeyProtected", openaiTtsKeyProtected);
    elevenVoiceId = GetStr(ini, "Voice", "sElevenLabsVoiceId", elevenVoiceId);
    elevenModel = GetStr(ini, "Voice", "sElevenLabsModel", elevenModel);
    elevenKeyProtected = GetStr(ini, "Voice", "sElevenLabsKeyProtected", elevenKeyProtected);

    allowScreenshots = ini.GetBoolValue("Senses", "bAllowScreenshots", allowScreenshots);
    screenshotMaxWidth = static_cast<int>(ini.GetLongValue("Senses", "iScreenshotMaxWidth", screenshotMaxWidth));

    allowConsole = ini.GetBoolValue("Console", "bAllowConsole", allowConsole);

    debugLog = ini.GetBoolValue("Debug", "bDebugLog", debugLog);

    hudMaxChars = std::clamp(hudMaxChars, 40, 400);
    narratorCooldown = std::clamp(narratorCooldown, 20, 900);
    whisperThreads = std::clamp(whisperThreads, 1, 16);
    ttsRate = std::clamp(ttsRate, -10, 10);
    ttsVolume = std::clamp(ttsVolume, 0, 100);
    naturalThreads = std::clamp(naturalThreads, 1, 8);
    screenshotMaxWidth = std::clamp(screenshotMaxWidth, 320, 2560);
    if (model.empty()) model = "sonnet";
    if (language.empty()) language = "auto";
    if (persona.empty()) persona = Persona::kDefaultId;

    // Older versions: persona_custom.txt replaced the whole prompt, game rules included. Move it into
    // personas\ (where Sage adds the rules) and keep using it.
    if (Persona::MigrateLegacyFile(SageFolder() / "persona_custom.txt", PersonasFolder(), "My persona")) {
        logger::info("Config: moved persona_custom.txt to personas\\My persona.txt");
        if (persona == Persona::kDefaultId) persona = std::string(Persona::kFilePrefix) + "My persona";
        Save();
    }
}

void Config::Save() const {
    std::lock_guard lock(Lock());
    CSimpleIniA ini;
    ini.SetUnicode(true);

    ini.SetValue("Claude", "sClaudePath", claudePath.c_str(),
        "; Full path to claude.exe. Leave empty to find it automatically.");
    ini.SetValue("Claude", "sModel", model.c_str(), "; sonnet (default), haiku (fastest), opus (smartest), or a full model name");
    ini.SetValue("Claude", "sEffort", effort.c_str(), "; empty = default, or low / medium / high");
    ini.SetBoolValue("Claude", "bStartWithGame", startWithGame, "; start Claude Code in the background when a save loads");

    ini.SetValue("AI", "sEngine", EngineName(engine), "; claude (Claude Code), codex (ChatGPT through Codex CLI), api (API key or local model) or builtin (the optional Built-in AI download)");
    ini.SetValue("AI", "sCodexPath", codexPath.c_str(), "; full path to codex.cmd / codex.exe. Empty = find it automatically.");
    ini.SetValue("AI", "sCodexModel", codexModel.c_str(), "; empty = Codex default");
    ini.SetValue("AI", "sProvider", apiProvider.c_str(), "; OpenAI, Google Gemini, Mistral, Groq, OpenRouter, Ollama, LM Studio or Custom");
    ini.SetValue("AI", "sBaseUrl", apiBaseUrl.c_str(), "; empty = the provider's usual address");
    ini.SetValue("AI", "sApiKeyProtected", apiKeyProtected.c_str(), "; encrypted with your Windows account. Set the key in the Settings page, not here.");
    ini.SetValue("AI", "sModel", apiModel.c_str(), "; model name, e.g. gpt-4.1-mini, gemini-2.5-flash, llama3.1");
    ini.SetBoolValue("AI", "bVision", apiVision, "; the model can see images (lets Sage send screenshots)");
    ini.SetBoolValue("AI", "bTools", apiTools, "; let the model use Sage's game tools (turn off for models that cannot use tools)");
    ini.SetBoolValue("AI", "bSmallModel", apiSmallModel, "; short, tool-first instructions for small local models (Ollama, LM Studio...). The Built-in AI always uses them");
    ini.SetBoolValue("AI", "bBuiltinUseGpu", builtinGpu, "; built-in AI: use the graphics card (false = processor only, slower but no video memory used)");

    ini.SetValue("Persona", "sPersona", persona.c_str(),
        "; sage, narrator, fairy, daedric, system, scholar, companion, plain, or file:<name> for personas\\<name>.txt");
    ini.SetValue("Persona", "sName", name.c_str());
    ini.SetValue("Persona", "sCallMe", callMe.c_str(), "; how Sage addresses you");
    ini.SetValue("Persona", "sExtraStyle", extraStyle.c_str(), "; extra personality instructions (optional)");

    ini.SetBoolValue("Character", "bBio", characterBio, "; send your character's bio (characters\\<character name>.txt) to the AI so advice fits your roleplay");
    ini.SetBoolValue("Character", "bDecisionHelper", decisionHelper,
        "; when a quest dialogue choice comes up, Sage suggests the option that fits your character (only for characters with a bio; one AI request per choice)");

    ini.SetBoolValue("Narrator", "bNarrator", narrator, "; Sage narrates on its own when something happens (each narration is one AI request)");
    ini.SetLongValue("Narrator", "iCooldownSeconds", narratorCooldown, "; at least this many seconds between two narrations (20-900)");
    ini.SetBoolValue("Narrator", "bPlaces", narratePlaces, "; entering a new place");
    ini.SetBoolValue("Narrator", "bFights", narrateFights, "; a fight starts, an enemy falls");
    ini.SetBoolValue("Narrator", "bProgress", narrateProgress, "; level-ups, new spells, being knocked down");

    ini.SetBoolValue("Display", "bHudAnswers", hudAnswers, "; show answers on the HUD when the chat window is closed");
    ini.SetLongValue("Display", "iHudMaxChars", hudMaxChars);

    ini.SetLongValue("Keys", "iChatKey", chatKey, "; DirectInput key code (open/close chat). 0x1B = the $ key on AZERTY (] on QWERTY), 0x41 = F7", true);
    ini.SetLongValue("Keys", "iTalkKey", talkKey, "; DirectInput key code, 0x2F = V (hold to talk)", true);

    ini.SetBoolValue("Voice", "bVoiceInput", voiceInput);
    ini.SetValue("Voice", "sWhisperModel", whisperModel.c_str(),
        "; Whisper model file. Empty = models\\ggml-base.bin in the Sage folder (Documents\\My Games\\Skyrim Special Edition\\Sage)");
    ini.SetValue("Voice", "sLanguage", language.c_str(), "; auto, en, fr, de, ...");
    ini.SetLongValue("Voice", "iWhisperThreads", whisperThreads);
    ini.SetBoolValue("Voice", "bSpeakAnswers", speakAnswers);
    ini.SetValue("Voice", "sTtsEngine", ttsEngine.c_str(),
        "; who reads answers aloud: windows (built in), natural (offline, needs the Sage - Natural Voices download), openai, elevenlabs");
    ini.SetBoolValue("Voice", "bVoiceFollowsPersona", voiceFollowsPersona, "; each persona uses its own matching voice when your voice engine has it");
    ini.SetValue("Voice", "sTtsVoice", ttsVoice.c_str(), "; part of a Windows voice name, empty = default voice");
    ini.SetLongValue("Voice", "iTtsRate", ttsRate);
    ini.SetLongValue("Voice", "iTtsVolume", ttsVolume);
    ini.SetValue("Voice", "sNaturalModel", naturalModel.c_str(), "; natural voices: model folder name, empty = the first one found");
    ini.SetValue("Voice", "sNaturalVoice", naturalVoice.c_str(), "; natural voices: voice name, e.g. bm_george");
    ini.SetLongValue("Voice", "iNaturalThreads", naturalThreads, "; processor threads for the natural voices (1-8)");
    ini.SetValue("Voice", "sOpenAiTtsUrl", openaiTtsUrl.c_str(), "; empty = OpenAI, or a local OpenAI-compatible voice server, e.g. http://localhost:8880/v1");
    ini.SetValue("Voice", "sOpenAiTtsModel", openaiTtsModel.c_str());
    ini.SetValue("Voice", "sOpenAiTtsVoice", openaiTtsVoice.c_str());
    ini.SetValue("Voice", "sOpenAiTtsStyle", openaiTtsStyle.c_str(), "; how the voice should speak (gpt-4o-mini-tts only)");
    ini.SetValue("Voice", "sOpenAiTtsKeyProtected", openaiTtsKeyProtected.c_str(), "; encrypted. Set it in the Settings page.");
    ini.SetValue("Voice", "sElevenLabsVoiceId", elevenVoiceId.c_str());
    ini.SetValue("Voice", "sElevenLabsModel", elevenModel.c_str());
    ini.SetValue("Voice", "sElevenLabsKeyProtected", elevenKeyProtected.c_str(), "; encrypted. Set it in the Settings page.");

    ini.SetBoolValue("Senses", "bAllowScreenshots", allowScreenshots, "; let Sage look at your screen when it helps");
    ini.SetLongValue("Senses", "iScreenshotMaxWidth", screenshotMaxWidth);

    ini.SetBoolValue("Console", "bAllowConsole", allowConsole,
        "; let Sage run console commands: reading commands run at once, anything that changes the game waits for your Run/Cancel");

    ini.SetBoolValue("Debug", "bDebugLog", debugLog);

    std::error_code ec;
    std::filesystem::create_directories(IniPath().parent_path(), ec);
    if (ini.SaveFile(IniPath().c_str()) < 0)
        logger::warn("Config: could not save {}", IniPath().string());
}
