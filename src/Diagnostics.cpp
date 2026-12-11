#include "Diagnostics.h"
#include "Agent.h"
#include "Chat.h"
#include "Config.h"
#include "NaturalVoice.h"
#include "Persona.h"
#include "Report.h"
#include "TtsProtocol.h"
#include "Voice.h"
#include "WinUtil.h"

#include <windows.h>

namespace {
    std::string ReadTail(const std::filesystem::path& a_file, std::size_t a_maxBytes) {
        std::ifstream in(a_file, std::ios::binary);   // spdlog keeps the log open; reading is still allowed
        if (!in) return "(could not open " + a_file.filename().string() + ")";
        in.seekg(0, std::ios::end);
        const auto size = static_cast<std::size_t>(std::max<std::streamoff>(0, in.tellg()));
        const std::size_t start = size > a_maxBytes ? size - a_maxBytes : 0;
        in.seekg(static_cast<std::streamoff>(start));
        std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (start > 0) {
            const auto nl = s.find('\n');
            if (nl != std::string::npos) s.erase(0, nl + 1);   // drop the cut first line
        }
        return s;
    }

    const char* EngineName(Engine a_engine) {
        switch (a_engine) {
        case Engine::Codex: return "ChatGPT (Codex CLI)";
        case Engine::Api: return "Any AI (API / local model)";
        case Engine::Builtin: return "Built-in AI";
        default: return "Claude Code";
        }
    }

    bool CopyToClipboard(const std::string& a_utf8) {
        const std::wstring w = WinUtil::Widen(a_utf8);
        if (!OpenClipboard(nullptr)) return false;
        EmptyClipboard();
        bool ok = false;
        if (HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, (w.size() + 1) * sizeof(wchar_t))) {
            if (void* p = GlobalLock(mem)) {
                std::memcpy(p, w.c_str(), (w.size() + 1) * sizeof(wchar_t));
                GlobalUnlock(mem);
                ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
            }
            if (!ok) GlobalFree(mem);   // on success the clipboard owns it
        }
        CloseClipboard();
        return ok;
    }

    std::string YesNo(bool a_v) { return a_v ? "yes" : "no"; }
}

std::filesystem::path Diagnostics::LogFolder() {
    if (auto dir = SKSE::log::log_directory()) return *dir;
    return Config::SageFolder();
}

std::string Diagnostics::BuildReport() {
    const auto cfg = Config::Snapshot();
    std::vector<std::pair<std::string, std::string>> rows;

    std::time_t now = std::time(nullptr);
    char when[32]{};
    std::tm tm{};
    localtime_s(&tm, &now);
    std::strftime(when, sizeof(when), "%Y-%m-%d %H:%M", &tm);
    rows.emplace_back("Report made", when);
    if (const auto* decl = SKSE::PluginDeclaration::GetSingleton()) rows.emplace_back("Sage version", decl->GetVersion().string());
    rows.emplace_back("Skyrim version", REL::Module::get().version().string());

    rows.emplace_back("AI", EngineName(cfg.engine));
    rows.emplace_back("AI status", Agents::Current().Describe());
    switch (cfg.engine) {
    case Engine::ClaudeCode:
        rows.emplace_back("Claude model", cfg.model.empty() ? "default" : cfg.model);
        rows.emplace_back("Claude path (ini)", cfg.claudePath.empty() ? "automatic" : cfg.claudePath);
        break;
    case Engine::Codex:
        rows.emplace_back("Codex model", cfg.codexModel.empty() ? "default" : cfg.codexModel);
        rows.emplace_back("Codex path (ini)", cfg.codexPath.empty() ? "automatic" : cfg.codexPath);
        break;
    case Engine::Api:
        rows.emplace_back("Provider", cfg.apiProvider);
        rows.emplace_back("Address", cfg.apiBaseUrl.empty() ? "provider default" : cfg.apiBaseUrl);
        rows.emplace_back("Model", cfg.apiModel.empty() ? "(not set)" : cfg.apiModel);
        rows.emplace_back("API key saved", YesNo(!cfg.apiKeyProtected.empty()));
        rows.emplace_back("Game tools / images", YesNo(cfg.apiTools) + " / " + YesNo(cfg.apiVision));
        break;
    case Engine::Builtin:
        rows.emplace_back("Use graphics card", YesNo(cfg.builtinGpu));
        break;
    }
    rows.emplace_back("Persona", Persona::LabelFor(cfg.persona));
    rows.emplace_back("Console commands", YesNo(cfg.allowConsole));
    rows.emplace_back("Voice input", cfg.voiceInput ? "on, " + Voice::ModelStatus() + ", language " + cfg.language : "off");
    std::string out = TtsProtocol::EngineId(TtsProtocol::EngineFrom(cfg.ttsEngine));
    if (!cfg.speakAnswers) out += " (speak answers is off)";
    if (TtsProtocol::EngineFrom(cfg.ttsEngine) == TtsProtocol::Engine::Natural)
        out += std::format(", engine installed: {}, models: {}", YesNo(NaturalVoice::RuntimeInstalled()), NaturalVoice::Models().size());
    if (const auto status = Voice::VoiceOutputStatus(); !status.empty()) out += ", last: " + status;
    rows.emplace_back("Voice output", out);

    std::string report = "==== Sage problem report (API keys and your Windows user name are hidden) ====\n";
    report += Report::Table(rows);

    report += "\n---- Last messages from Sage in the chat window ----\n";
    const auto messages = Chat::Get().Snapshot();
    std::vector<std::string> system;   // newest first, printed oldest first
    for (auto it = messages.rbegin(); it != messages.rend() && system.size() < 15; ++it)
        if (it->role == Chat::Role::System) system.push_back("[" + it->time + "] " + it->text);
    if (system.empty()) report += "(none)\n";
    for (auto it = system.rbegin(); it != system.rend(); ++it) report += *it + "\n";

    report += "\n---- End of Sage.log ----\n";
    report += Report::LastLines(ReadTail(LogFolder() / "Sage.log", 64 * 1024), 150);
    report += "\n==== End of report ====\n";
    return Report::Redact(report);
}

std::string Diagnostics::CopyReport() {
    const std::string report = BuildReport();
    const auto file = Config::SageFolder() / "problem report.txt";
    {
        std::ofstream out(file, std::ios::binary | std::ios::trunc);
        out << report;
    }
    logger::info("Diagnostics: problem report made ({} characters)", report.size());
    if (CopyToClipboard(report))
        return "Copied. Paste it (Ctrl+V) in your message on the Sage page. It is also saved as \"problem report.txt\" in the Sage folder.";
    return "Could not use the clipboard. The report is saved as \"problem report.txt\" in the Sage folder: attach or paste that file.";
}
