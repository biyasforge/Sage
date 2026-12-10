#include "Config.h"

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

namespace {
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
    builtinGpu = ini.GetBoolValue("AI", "bBuiltinUseGpu", builtinGpu);

    name = GetStr(ini, "Persona", "sName", name);
    callMe = GetStr(ini, "Persona", "sCallMe", callMe);
    extraStyle = GetStr(ini, "Persona", "sExtraStyle", extraStyle);

    hudAnswers = ini.GetBoolValue("Display", "bHudAnswers", hudAnswers);
    hudMaxChars = static_cast<int>(ini.GetLongValue("Display", "iHudMaxChars", hudMaxChars));

    chatKey = static_cast<int>(ini.GetLongValue("Keys", "iChatKey", chatKey));
    talkKey = static_cast<int>(ini.GetLongValue("Keys", "iTalkKey", talkKey));

    voiceInput = ini.GetBoolValue("Voice", "bVoiceInput", voiceInput);
    whisperModel = GetStr(ini, "Voice", "sWhisperModel", whisperModel);
    language = GetStr(ini, "Voice", "sLanguage", language);
    whisperThreads = static_cast<int>(ini.GetLongValue("Voice", "iWhisperThreads", whisperThreads));
    speakAnswers = ini.GetBoolValue("Voice", "bSpeakAnswers", speakAnswers);
    ttsVoice = GetStr(ini, "Voice", "sTtsVoice", ttsVoice);
    ttsRate = static_cast<int>(ini.GetLongValue("Voice", "iTtsRate", ttsRate));
    ttsVolume = static_cast<int>(ini.GetLongValue("Voice", "iTtsVolume", ttsVolume));

    allowScreenshots = ini.GetBoolValue("Senses", "bAllowScreenshots", allowScreenshots);
    screenshotMaxWidth = static_cast<int>(ini.GetLongValue("Senses", "iScreenshotMaxWidth", screenshotMaxWidth));

    allowConsole = ini.GetBoolValue("Console", "bAllowConsole", allowConsole);

    debugLog = ini.GetBoolValue("Debug", "bDebugLog", debugLog);

    hudMaxChars = std::clamp(hudMaxChars, 40, 400);
    whisperThreads = std::clamp(whisperThreads, 1, 16);
    ttsRate = std::clamp(ttsRate, -10, 10);
    ttsVolume = std::clamp(ttsVolume, 0, 100);
    screenshotMaxWidth = std::clamp(screenshotMaxWidth, 320, 2560);
    if (model.empty()) model = "sonnet";
    if (language.empty()) language = "auto";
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
    ini.SetBoolValue("AI", "bBuiltinUseGpu", builtinGpu, "; built-in AI: use the graphics card (false = processor only, slower but no video memory used)");

    ini.SetValue("Persona", "sName", name.c_str());
    ini.SetValue("Persona", "sCallMe", callMe.c_str(), "; how Sage addresses you");
    ini.SetValue("Persona", "sExtraStyle", extraStyle.c_str(), "; extra personality instructions (optional)");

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
    ini.SetValue("Voice", "sTtsVoice", ttsVoice.c_str(), "; part of a Windows voice name, empty = default voice");
    ini.SetLongValue("Voice", "iTtsRate", ttsRate);
    ini.SetLongValue("Voice", "iTtsVolume", ttsVolume);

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
