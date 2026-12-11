#include "CodexAgent.h"
#include "Chat.h"
#include "CodexProtocol.h"
#include "Config.h"
#include "GameTools.h"
#include "McpServer.h"
#include "Persona.h"
#include "WinUtil.h"

#include <windows.h>

using namespace WinUtil;

namespace {
    std::string Lower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    std::string ReadFileText(const std::filesystem::path& p) {
        std::ifstream in(p, std::ios::binary);
        if (!in) return {};
        std::string s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
        return s;
    }

    bool LooksSignedOut(const std::string& a_text) {
        const auto t = Lower(a_text);
        return t.find("not logged in") != std::string::npos || t.find("login") != std::string::npos ||
               t.find("unauthorized") != std::string::npos || t.find("401") != std::string::npos;
    }

    bool LooksLikeMissingSession(const std::string& a_text) {
        const auto t = Lower(a_text);
        return t.find("session") != std::string::npos && (t.find("not found") != std::string::npos || t.find("no ") != std::string::npos);
    }
}

std::filesystem::path CodexAgent::Folder() {
    const auto p = Config::SageFolder() / "codex";
    std::error_code ec;
    std::filesystem::create_directories(p, ec);
    return p;
}

std::string CodexAgent::LoadSession() { return ReadFileText(Folder() / "session.txt"); }

void CodexAgent::SaveSession(const std::string& a_id) {
    std::ofstream out(Folder() / "session.txt", std::ios::binary | std::ios::trunc);
    out << a_id;
}

std::string CodexAgent::FindCodex(std::wstring& a_exe, std::wstring& a_prefixArgs) {
    a_exe.clear();
    a_prefixArgs.clear();
    const auto cfg = Config::Snapshot();
    auto useJs = [&](const std::filesystem::path& js) -> bool {
        if (!FileExists(js)) return false;
        const auto node = SearchPathFor(L"node.exe");
        if (node.empty()) return false;
        a_exe = node;
        a_prefixArgs = QuoteArg(js.wstring());
        return true;
    };

    if (!cfg.codexPath.empty()) {
        const auto p = std::filesystem::u8path(cfg.codexPath);
        const auto ext = Lower(p.extension().string());
        if (ext == ".exe" && FileExists(p)) {
            a_exe = p.wstring();
            return "Sage.ini path: " + cfg.codexPath;
        }
        if (ext == ".js" && useJs(p)) return "Sage.ini path: " + cfg.codexPath;
        // codex.cmd from npm cannot be started directly: use the script next to it.
        if (useJs(p.parent_path() / "node_modules" / "@openai" / "codex" / "bin" / "codex.js")) return "npm (from Sage.ini path)";
    }
    if (auto p = SearchPathFor(L"codex.exe"); !p.empty()) {
        a_exe = p;
        return Narrow(p);
    }
    // The official installer (chatgpt.com/codex/install.ps1) puts codex.exe here and adds it to the user PATH,
    // but a game started from Vortex or MO2 that was already open still has the old PATH: look here directly.
    if (auto local = EnvVar(L"LOCALAPPDATA"); !local.empty()) {
        const auto exe = std::filesystem::path(local) / L"Programs" / L"OpenAI" / L"Codex" / L"bin" / L"codex.exe";
        if (FileExists(exe)) {
            a_exe = exe.wstring();
            return Narrow(exe.wstring());
        }
    }
    if (auto custom = EnvVar(L"CODEX_INSTALL_DIR"); !custom.empty()) {
        const auto exe = std::filesystem::path(custom) / L"codex.exe";
        if (FileExists(exe)) {
            a_exe = exe.wstring();
            return Narrow(exe.wstring());
        }
    }
    if (auto appdata = EnvVar(L"APPDATA"); !appdata.empty()) {
        const auto js = std::filesystem::path(appdata) / L"npm" / L"node_modules" / L"@openai" / L"codex" / L"bin" / L"codex.js";
        if (useJs(js)) return "npm: " + Narrow(js.wstring());
    }
    return {};
}

std::string CodexAgent::Describe() {
    static std::string cached;
    static std::chrono::steady_clock::time_point last{};
    const auto now = std::chrono::steady_clock::now();
    if (cached.empty() || now - last > std::chrono::seconds(3)) {
        std::wstring exe, prefix;
        const auto r = FindCodex(exe, prefix);
        cached = "ChatGPT (Codex CLI): " + (r.empty() ? std::string("not found - install Codex (see the Sage guide)") : r);
        last = now;
    }
    return cached;
}

void CodexAgent::Init() {
    std::call_once(_initOnce, [this] { std::thread([this] { Worker(); }).detach(); });
}

void CodexAgent::Ask(std::string a_text, bool a_voice) {
    while (!a_text.empty() && std::isspace(static_cast<unsigned char>(a_text.back()))) a_text.pop_back();
    if (a_text.empty()) return;
    Chat::Get().Add(Chat::Role::Player, a_text, a_voice);
    std::lock_guard l(_lock);
    _queue.push_back({ std::move(a_text), a_voice });
    _cv.notify_all();
}

void CodexAgent::Narrate(std::string a_request) {
    std::lock_guard l(_lock);
    if (_busy || !_queue.empty()) return;   // the player's questions come first
    _queue.push_back({ std::move(a_request), false });
    _cv.notify_all();
}

void CodexAgent::Stop() {
    if (!_busy) return;
    ++_generation;
    KillProcess();
    Chat::Get().Add(Chat::Role::System, "Stopped.");
    FinishTurn();
}

void CodexAgent::NewConversation() {
    {
        std::lock_guard l(_lock);
        _queue.clear();
    }
    ++_generation;
    KillProcess();
    std::error_code ec;
    std::filesystem::remove(Folder() / "session.txt", ec);
    Chat::Get().Clear();
    FinishTurn();
    Chat::Get().Add(Chat::Role::System, "New conversation started.");
}

void CodexAgent::Deactivate() {
    {
        std::lock_guard l(_lock);
        _queue.clear();
    }
    ++_generation;
    KillProcess();
    if (_busy) FinishTurn();
}

void CodexAgent::Shutdown() {
    _quit = true;
    ++_generation;
    KillProcess();
    _cv.notify_all();
}

void CodexAgent::FinishTurn() {
    _busy = false;
    Chat::Get().SetStatus("");
    _cv.notify_all();
}

void CodexAgent::KillProcess() {
    std::lock_guard l(_procLock);
    if (_job) {
        TerminateJobObject(static_cast<HANDLE>(_job), 1);
        CloseHandle(static_cast<HANDLE>(_job));
        _job = nullptr;
    } else if (_process) {
        TerminateProcess(static_cast<HANDLE>(_process), 1);
    }
    if (_process) CloseHandle(static_cast<HANDLE>(_process));
    _process = nullptr;
}

void CodexAgent::Worker() {
    while (!_quit) {
        Pending item;
        std::uint64_t generation = 0;
        {
            std::unique_lock l(_lock);
            _cv.wait(l, [&] { return _quit || (!_queue.empty() && !_busy); });
            if (_quit) return;
            item = std::move(_queue.front());
            _queue.pop_front();
            _busy = true;
            generation = _generation;
        }
        Chat::Get().SetStatus("Thinking...");
        try {
            RunTurn(item, generation);
        } catch (const std::exception& ex) {
            logger::error("CodexAgent: {}", ex.what());
        }
        if (_generation == generation && !_quit) FinishTurn();
    }
}

void CodexAgent::RunTurn(const Pending& a_item, std::uint64_t a_generation) {
    if (!McpServer::Get().Running() && !McpServer::Get().Start()) {
        Chat::Get().Add(Chat::Role::System, "Sage's local tool server could not start (see Sage.log).");
        return;
    }
    const auto cfg = Config::Snapshot();
    // Codex reads AGENTS.md from its working folder when a conversation starts: that is Sage's persona.
    const std::string persona = cfg.SystemPrompt("an OpenAI model through Codex");
    {
        std::ofstream out(Folder() / "AGENTS.md", std::ios::binary | std::ios::trunc);
        out << persona
            << "\n\nWorking rules for this session: you are inside the game, not in a code project. Use only the tools of the \"sage\" "
               "MCP server to look at the game. Do not read, write or run anything in this folder.\n";
    }
    std::string session = LoadSession();
    std::string prompt = std::format("[Context: {}]\n[{}] {}", GameTools::ContextSnapshot(), a_item.voice ? "Spoken" : "Typed", a_item.text);
    // A resumed conversation keeps the persona it started with: if the player changed it since, send the new one.
    const auto sentFile = Folder() / "persona_sent.txt";
    std::string personaTrimmed = persona;
    while (!personaTrimmed.empty() && std::isspace(static_cast<unsigned char>(personaTrimmed.back()))) personaTrimmed.pop_back();
    if (!session.empty() && ReadFileText(sentFile) != personaTrimmed)
        prompt = "[The player changed your persona. From now on, follow these instructions instead of the earlier ones.]\n" + persona +
                 "\n[End of the new persona.]\n\n" + prompt;
    if (_generation != a_generation) return;

    std::string launchError;
    RunResult r = RunCodex(session, prompt, a_generation, launchError);
    if (!r.started) {
        Chat::Get().Add(Chat::Role::System, launchError);
        return;
    }
    if (r.cancelled || _generation != a_generation) return;
    if (r.answer.empty() && !session.empty() && LooksLikeMissingSession(r.error + " " + r.stderrTail)) {
        logger::info("CodexAgent: saved conversation not found, starting a new one");
        std::error_code ec;
        std::filesystem::remove(Folder() / "session.txt", ec);
        r = RunCodex({}, prompt, a_generation, launchError);
        if (r.cancelled || _generation != a_generation) return;
    }
    if (!r.answer.empty()) {
        {
            std::ofstream out(sentFile, std::ios::binary | std::ios::trunc);
            out << persona;
        }
        Chat::Get().Add(Chat::Role::Sage, r.answer);
        if (onAnswer) onAnswer(r.answer);
        return;
    }
    const std::string why = !r.error.empty() ? r.error : r.stderrTail;
    logger::warn("CodexAgent: no answer. {}", why);
    if (LooksSignedOut(why))
        Chat::Get().Add(Chat::Role::System, "Codex is not signed in. Open a terminal, run \"codex\" once and sign in with your ChatGPT account.");
    else
        Chat::Get().Add(Chat::Role::System, "Codex did not answer" + (why.empty() ? std::string(".") : ": " + why.substr(0, 300)));
}

CodexAgent::RunResult CodexAgent::RunCodex(const std::string& a_sessionId, const std::string& a_prompt, std::uint64_t a_generation,
    std::string& a_launchError) {
    RunResult result;
    std::wstring exe, prefix;
    if (FindCodex(exe, prefix).empty()) {
        a_launchError = "Codex was not found. Install it with the official installer (see the Sage guide), run \"codex\" once in a new "
                        "PowerShell window to sign in with ChatGPT, then restart Vortex or MO2 and the game. Or set sCodexPath in Sage.ini.";
        return result;
    }
    const auto cfg = Config::Snapshot();
    const auto folder = Folder();
    const auto answerFile = folder / "answer.txt";
    std::error_code ec;
    std::filesystem::remove(answerFile, ec);

    const auto args = CodexProtocol::BuildArgs(McpServer::Get().Url(), cfg.codexModel, Narrow(folder.wstring()), Narrow(answerFile.wstring()), a_sessionId);
    std::wstring cmd = QuoteArg(exe);
    if (!prefix.empty()) cmd += L" " + prefix;
    for (const auto& a : args) cmd += L" " + QuoteArg(Widen(a));

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr, errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&errRead, &errWrite, &sa, 0)) {
        a_launchError = "Could not start Codex (pipes).";
        return result;
    }
    SetHandleInformation(inWrite, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(errRead, HANDLE_FLAG_INHERIT, 0);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = inRead;
    si.hStdOutput = outWrite;
    si.hStdError = errWrite;
    PROCESS_INFORMATION pi{};
    const std::wstring wd = folder.wstring();
    const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, wd.c_str(), &si, &pi);
    CloseHandle(inRead);
    CloseHandle(outWrite);
    CloseHandle(errWrite);
    if (!ok) {
        a_launchError = std::format("Could not start Codex (error {}).", GetLastError());
        CloseHandle(inWrite);
        CloseHandle(outRead);
        CloseHandle(errRead);
        return result;
    }
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
        AssignProcessToJobObject(job, pi.hProcess);
    }
    {
        std::lock_guard l(_procLock);
        _process = pi.hProcess;
        _job = job;
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    result.started = true;
    if (cfg.debugLog) logger::info("CodexAgent: {}", Narrow(cmd));

    // The question goes in through standard input (never on the command line).
    DWORD written = 0;
    WriteFile(inWrite, a_prompt.data(), static_cast<DWORD>(a_prompt.size()), &written, nullptr);
    CloseHandle(inWrite);

    std::string errTail;
    std::mutex errLock;
    std::thread errThread([errRead, &errTail, &errLock] {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(errRead, buf, sizeof(buf), &n, nullptr) && n > 0) {
            std::lock_guard l(errLock);
            errTail.append(buf, n);
            if (errTail.size() > 4000) errTail.erase(0, errTail.size() - 4000);
        }
        CloseHandle(errRead);
    });

    std::string pending;
    char buf[8192];
    DWORD n = 0;
    while (ReadFile(outRead, buf, sizeof(buf), &n, nullptr) && n > 0) {
        pending.append(buf, n);
        for (std::size_t nl; (nl = pending.find('\n')) != std::string::npos;) {
            const std::string line = pending.substr(0, nl);
            pending.erase(0, nl + 1);
            if (cfg.debugLog) logger::info("CodexAgent < {}", line.substr(0, 400));
            if (auto id = CodexProtocol::SessionIdFromEvent(line); !id.empty() && id != a_sessionId) SaveSession(id);
            if (auto e = CodexProtocol::ErrorFromEvent(line); !e.empty()) result.error = e;
            if (line.find("mcp") != std::string::npos && line.find("\"type\"") != std::string::npos && line.find("tool") != std::string::npos)
                Chat::Get().SetStatus("Analyzing the game...");
        }
    }
    CloseHandle(outRead);
    errThread.join();
    {
        std::lock_guard l(errLock);
        result.stderrTail = errTail;
    }
    while (!result.stderrTail.empty() && std::isspace(static_cast<unsigned char>(result.stderrTail.back()))) result.stderrTail.pop_back();

    {
        std::lock_guard l(_procLock);
        if (_process == pi.hProcess) {
            WaitForSingleObject(pi.hProcess, 5000);
            CloseHandle(pi.hProcess);
            if (_job) CloseHandle(static_cast<HANDLE>(_job));
            _process = nullptr;
            _job = nullptr;
        }
    }
    result.cancelled = _generation != a_generation || _quit;
    if (!result.cancelled) result.answer = ReadFileText(answerFile);
    return result;
}
