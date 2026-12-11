#include "ClaudeBridge.h"
#include "Persona.h"
#include "Chat.h"
#include "Config.h"
#include "GameTools.h"
#include "McpServer.h"

#include <windows.h>

namespace {
    std::wstring Widen(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring w(static_cast<std::size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        return w;
    }

    std::string Narrow(const std::wstring& w) {
        if (w.empty()) return {};
        const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
        std::string s(static_cast<std::size_t>(n), '\0');
        WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
        return s;
    }

    // Quotes one argument the way CommandLineToArgvW / the C runtime parse it.
    std::wstring QuoteArg(const std::wstring& a) {
        if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
        std::wstring r = L"\"";
        for (auto it = a.begin();; ++it) {
            std::size_t backslashes = 0;
            while (it != a.end() && *it == L'\\') { ++it; ++backslashes; }
            if (it == a.end()) {
                r.append(backslashes * 2, L'\\');
                break;
            }
            if (*it == L'"') {
                r.append(backslashes * 2 + 1, L'\\');
                r.push_back(*it);
            } else {
                r.append(backslashes, L'\\');
                r.push_back(*it);
            }
        }
        r.push_back(L'"');
        return r;
    }

    std::wstring EnvVar(const wchar_t* a_name) {
        wchar_t buf[32768];
        const DWORD n = GetEnvironmentVariableW(a_name, buf, 32768);
        return (n > 0 && n < 32768) ? std::wstring(buf, n) : std::wstring();
    }

    bool FileExists(const std::filesystem::path& p) {
        std::error_code ec;
        return std::filesystem::is_regular_file(p, ec);
    }

    std::wstring SearchPathFor(const wchar_t* a_file) {
        wchar_t buf[MAX_PATH * 4];
        const DWORD n = SearchPathW(nullptr, a_file, nullptr, MAX_PATH * 4, buf, nullptr);
        return (n > 0 && n < MAX_PATH * 4) ? std::wstring(buf, n) : std::wstring();
    }

    // Environment block for claude.exe: everything Skyrim has, minus ANTHROPIC_API_KEY so the
    // player's subscription login is used (an API key would switch Claude Code to API billing).
    std::wstring BuildEnvironment(bool& a_removedKey) {
        a_removedKey = false;
        std::wstring block;
        wchar_t* env = GetEnvironmentStringsW();
        if (!env) return block;
        for (const wchar_t* p = env; *p; p += wcslen(p) + 1) {
            std::wstring entry(p);
            std::wstring upper = entry;
            std::transform(upper.begin(), upper.end(), upper.begin(), [](wchar_t c) { return static_cast<wchar_t>(towupper(c)); });
            if (upper.starts_with(L"ANTHROPIC_API_KEY=") || upper.starts_with(L"ANTHROPIC_AUTH_TOKEN=")) {
                a_removedKey = true;
                continue;
            }
            block += entry;
            block.push_back(L'\0');
        }
        FreeEnvironmentStringsW(env);
        block.push_back(L'\0');
        return block;
    }
}

// ---------------------------------------------------------------------------- files

std::filesystem::path ClaudeBridge::WritePersonaFile() {
    const std::string text = PersonaText();
    _launchedPersona = text;
    const auto path = Config::SageFolder() / "persona_active.txt";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << text;
    return path;
}

std::string ClaudeBridge::PersonaText() {
    return Config::Snapshot().SystemPrompt("Claude, made by Anthropic");
}

std::filesystem::path ClaudeBridge::WriteMcpConfig() {
    json cfg;
    cfg["mcpServers"]["sage"] = { { "type", "http" }, { "url", McpServer::Get().Url() } };
    const auto path = Config::SageFolder() / "mcp.json";
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out << cfg.dump(2);
    return path;
}

std::string ClaudeBridge::LoadSessionId() {
    std::ifstream in(Config::SageFolder() / "session.txt");
    std::string id;
    std::getline(in, id);
    while (!id.empty() && std::isspace(static_cast<unsigned char>(id.back()))) id.pop_back();
    return id;
}

void ClaudeBridge::SaveSessionId(const std::string& a_id) {
    std::ofstream out(Config::SageFolder() / "session.txt", std::ios::trunc);
    out << a_id;
}

std::string ClaudeBridge::Session() {
    std::lock_guard l(_sessionLock);
    return _sessionId;
}

void ClaudeBridge::SetSession(std::string a_id, bool a_save) {
    {
        std::lock_guard l(_sessionLock);
        _sessionId = a_id;
    }
    if (a_save) SaveSessionId(a_id);
}

// ---------------------------------------------------------------------------- finding claude.exe

std::string ClaudeBridge::FindClaude(std::wstring& a_exe, std::wstring& a_prefixArgs) {
    a_exe.clear();
    a_prefixArgs.clear();
    const auto cfg = Config::Snapshot();

    if (!cfg.claudePath.empty()) {
        const auto p = std::filesystem::u8path(cfg.claudePath);
        if (FileExists(p)) {
            a_exe = p.wstring();
            return "Sage.ini path: " + cfg.claudePath;
        }
    }
    // Native installer (recommended): %USERPROFILE%\.local\bin\claude.exe
    if (auto home = EnvVar(L"USERPROFILE"); !home.empty()) {
        const auto p = std::filesystem::path(home) / L".local" / L"bin" / L"claude.exe";
        if (FileExists(p)) {
            a_exe = p.wstring();
            return Narrow(a_exe);
        }
    }
    if (auto p = SearchPathFor(L"claude.exe"); !p.empty()) {
        a_exe = p;
        return Narrow(a_exe);
    }
    // npm install: run its cli.js with node.exe (a .cmd file cannot be started directly).
    if (auto appdata = EnvVar(L"APPDATA"); !appdata.empty()) {
        const auto cli = std::filesystem::path(appdata) / L"npm" / L"node_modules" / L"@anthropic-ai" / L"claude-code" / L"cli.js";
        if (FileExists(cli)) {
            if (auto node = SearchPathFor(L"node.exe"); !node.empty()) {
                a_exe = node;
                a_prefixArgs = QuoteArg(cli.wstring());
                return "npm: " + Narrow(cli.wstring());
            }
        }
    }
    return {};
}

std::string ClaudeBridge::ClaudePathFound() {
    // Called every frame by the settings page: re-check the disk at most every 3 seconds.
    static std::string cached;
    static std::chrono::steady_clock::time_point last{};
    const auto now = std::chrono::steady_clock::now();
    if (cached.empty() || now - last > 3s) {
        std::wstring exe, prefix;
        auto r = FindClaude(exe, prefix);
        cached = r.empty() ? std::string("not found - install Claude Code (see the Sage guide)") : r;
        last = now;
    }
    return cached;
}

// ---------------------------------------------------------------------------- process

bool ClaudeBridge::LaunchProcess(bool a_resume, std::string& a_error) {
    std::wstring exe, prefixArgs;
    if (FindClaude(exe, prefixArgs).empty()) {
        a_error = "Claude Code (claude.exe) was not found. Install it, sign in once by running \"claude\" in a terminal, "
                  "or set sClaudePath in Sage.ini.";
        return false;
    }
    if (!McpServer::Get().Running() && !McpServer::Get().Start()) {
        a_error = "Sage's local tool server could not start (see Sage.log).";
        return false;
    }
    const auto cfg = Config::Snapshot();
    const auto persona = WritePersonaFile();
    const auto mcp = WriteMcpConfig();
    const auto workdir = Config::SageFolder() / "workspace";
    std::error_code ec;
    std::filesystem::create_directories(workdir, ec);

    std::vector<std::wstring> args = {
        L"-p", L"--input-format", L"stream-json", L"--output-format", L"stream-json", L"--verbose",
        L"--tools", L"",
        L"--strict-mcp-config", L"--mcp-config", mcp.wstring(),
        L"--allowedTools", L"mcp__sage",
        L"--system-prompt-file", persona.wstring(),
    };
    if (!cfg.model.empty()) {
        args.push_back(L"--model");
        args.push_back(Widen(cfg.model));
    }
    if (!cfg.effort.empty()) {
        args.push_back(L"--effort");
        args.push_back(Widen(cfg.effort));
    }
    const std::string session = Session();
    if (a_resume && !session.empty()) {
        args.push_back(L"--resume");
        args.push_back(Widen(session));
    }

    std::wstring cmd = QuoteArg(exe);
    if (!prefixArgs.empty()) cmd += L" " + prefixArgs;
    for (auto& a : args) {
        cmd += L" ";
        cmd += a.empty() ? std::wstring(L"\"\"") : QuoteArg(a);
    }

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE inRead = nullptr, inWrite = nullptr, outRead = nullptr, outWrite = nullptr, errRead = nullptr, errWrite = nullptr;
    if (!CreatePipe(&inRead, &inWrite, &sa, 0) || !CreatePipe(&outRead, &outWrite, &sa, 0) || !CreatePipe(&errRead, &errWrite, &sa, 0)) {
        a_error = "could not create pipes";
        return false;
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

    bool removedKey = false;
    std::wstring env = BuildEnvironment(removedKey);
    if (removedKey) logger::info("ClaudeBridge: ANTHROPIC_API_KEY is set on this PC; it is hidden from Claude Code so your subscription is used");

    PROCESS_INFORMATION pi{};
    std::wstring cmdMutable = cmd;
    const std::wstring wd = workdir.wstring();
    const BOOL ok = CreateProcessW(exe.c_str(), cmdMutable.data(), nullptr, nullptr, TRUE,
        CREATE_NO_WINDOW | CREATE_UNICODE_ENVIRONMENT | CREATE_SUSPENDED,
        env.empty() ? nullptr : env.data(), wd.c_str(), &si, &pi);
    CloseHandle(inRead);
    CloseHandle(outWrite);
    CloseHandle(errWrite);
    if (!ok) {
        a_error = std::format("could not start Claude Code (error {})", GetLastError());
        CloseHandle(inWrite);
        CloseHandle(outRead);
        CloseHandle(errRead);
        return false;
    }

    // Kill claude.exe automatically if Skyrim closes or crashes.
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
        AssignProcessToJobObject(job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    {
        std::lock_guard l(_procLock);
        _process = pi.hProcess;
        _job = job;
        _stdinWrite = inWrite;
        _alive = true;
        _launchTime = std::chrono::steady_clock::now();
        _gotInit = false;
        _launchedWithResume = a_resume && !session.empty();
    }
    {
        std::lock_guard l(_stderrLock);
        _stderrTail.clear();
    }
    const auto gen = ++_generation;
    std::thread([this, outRead, gen] { ReaderLoop(reinterpret_cast<std::uintptr_t>(outRead), gen); }).detach();
    std::thread([this, errRead] { StderrLoop(reinterpret_cast<std::uintptr_t>(errRead)); }).detach();

    logger::info("ClaudeBridge: started Claude Code ({}), model {}{}", Narrow(exe), cfg.model, _launchedWithResume ? ", resuming conversation" : "");
    if (cfg.debugLog) logger::info("ClaudeBridge: command line: {}", Narrow(cmd));
    return true;
}

void ClaudeBridge::KillProcess() {
    std::lock_guard l(_procLock);
    if (_job) {
        TerminateJobObject(static_cast<HANDLE>(_job), 1);
        CloseHandle(static_cast<HANDLE>(_job));
        _job = nullptr;
    } else if (_process) {
        TerminateProcess(static_cast<HANDLE>(_process), 1);
    }
    if (_process) CloseHandle(static_cast<HANDLE>(_process));
    if (_stdinWrite) CloseHandle(static_cast<HANDLE>(_stdinWrite));
    _process = nullptr;
    _stdinWrite = nullptr;
    _alive = false;
    ++_generation;   // the old reader thread's output is ignored from now on
}

bool ClaudeBridge::EnsureProcess(std::string& a_error) {
    if (_alive) return true;
    if (Session().empty()) SetSession(LoadSessionId(), false);
    return LaunchProcess(!Session().empty() && !_resumeFailed, a_error);
}

bool ClaudeBridge::WriteLine(const std::string& a_line) {
    std::lock_guard l(_procLock);
    if (!_stdinWrite) return false;
    std::string data = a_line + "\n";
    DWORD written = 0;
    std::size_t off = 0;
    while (off < data.size()) {
        if (!WriteFile(static_cast<HANDLE>(_stdinWrite), data.data() + off, static_cast<DWORD>(data.size() - off), &written, nullptr) || written == 0)
            return false;
        off += written;
    }
    return true;
}

void ClaudeBridge::StderrLoop(std::uintptr_t a_handle) {
    auto h = reinterpret_cast<HANDLE>(a_handle);
    char buf[4096];
    std::string pending;
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) {
        pending.append(buf, n);
        std::size_t nl;
        while ((nl = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, nl);
            pending.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            logger::info("claude stderr: {}", line);
            std::lock_guard l(_stderrLock);
            _stderrTail.push_back(line);
            if (_stderrTail.size() > 8) _stderrTail.pop_front();
        }
    }
    CloseHandle(h);
}

void ClaudeBridge::ReaderLoop(std::uintptr_t a_handle, std::uint64_t a_generation) {
    auto h = reinterpret_cast<HANDLE>(a_handle);
    char buf[16384];
    std::string pending;
    DWORD n = 0;
    while (ReadFile(h, buf, sizeof(buf), &n, nullptr) && n > 0) {
        pending.append(buf, n);
        std::size_t nl;
        while ((nl = pending.find('\n')) != std::string::npos) {
            std::string line = pending.substr(0, nl);
            pending.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty()) continue;
            if (_generation != a_generation) continue;
            HandleLine(line);
        }
    }
    CloseHandle(h);
    if (_generation != a_generation) return;   // killed on purpose

    // claude.exe exited on its own.
    const bool early = std::chrono::steady_clock::now() - _launchTime < 20s;
    std::string tail;
    {
        std::lock_guard l(_stderrLock);
        for (auto& s : _stderrTail) tail += s + "\n";
    }
    logger::warn("ClaudeBridge: Claude Code exited{}", early ? " right after starting" : "");
    {
        std::lock_guard l(_procLock);
        if (_process) CloseHandle(static_cast<HANDLE>(_process));
        if (_job) CloseHandle(static_cast<HANDLE>(_job));
        if (_stdinWrite) CloseHandle(static_cast<HANDLE>(_stdinWrite));
        _process = nullptr;
        _job = nullptr;
        _stdinWrite = nullptr;
        _alive = false;
    }
    if (early && !_gotInit && _launchedWithResume) {
        // Most likely the saved conversation could not be resumed. The worker starts a new
        // conversation and sends the message again.
        if (!_resumeFailed.exchange(true))
            logger::warn("ClaudeBridge: resuming the saved conversation failed, a new one will be started");
        _cv.notify_all();
        return;
    }
    if (_busy) {
        std::string msg = "Claude Code stopped unexpectedly.";
        if (!tail.empty()) msg += " Details: " + tail;
        Chat::Get().Add(Chat::Role::System, msg);
        FinishTurn();
    }
}

// ---------------------------------------------------------------------------- stream-json events

void ClaudeBridge::HandleLine(const std::string& a_line) {
    auto j = json::parse(a_line, nullptr, false);
    if (j.is_discarded() || !j.is_object()) {
        logger::info("claude: {}", a_line.substr(0, 300));
        return;
    }
    const std::string type = j.value("type", std::string());
    const std::string subtype = j.value("subtype", std::string());
    if (Config::Get().debugLog) logger::info("claude event: {} {}", type, subtype);

    if (auto sid = j.value("session_id", std::string()); !sid.empty() && sid != Session() && !(_launchedWithResume && !_gotInit && type == "result"))
        SetSession(sid, true);

    if (type == "system" && subtype == "init") {
        _resumeFailed = false;
        _gotInit = true;
        bool sageOk = false;
        if (j.contains("mcp_servers") && j["mcp_servers"].is_array()) {
            for (auto& s : j["mcp_servers"]) {
                if (s.value("name", std::string()) == "sage") {
                    const auto status = s.value("status", std::string());
                    sageOk = status == "connected" || status == "pending";
                    logger::info("ClaudeBridge: sage tools status: {}", status);
                }
            }
        }
        logger::info("ClaudeBridge: Claude Code ready, model {}", j.value("model", std::string("?")));
        if (!sageOk) Chat::Get().Add(Chat::Role::System, "Warning: Claude started but could not connect to Sage's game senses. Answers will not include live game data. See Sage.log.");
        if (!_busy) Chat::Get().SetStatus("");
        return;
    }
    if (type == "system" && subtype == "api_retry") {
        const std::string err = j.value("error", std::string());
        if (err == "authentication_failed" || err == "oauth_org_not_allowed")
            Chat::Get().SetStatus("Claude Code is not signed in (run \"claude\" in a terminal and log in)");
        else if (err == "rate_limit" || err == "overloaded")
            Chat::Get().SetStatus("Claude is busy, retrying...");
        else
            Chat::Get().SetStatus("Connection problem, retrying...");
        return;
    }
    if (type == "assistant" && j.contains("message")) {
        auto& content = j["message"]["content"];
        if (!content.is_array()) return;
        for (auto& block : content) {
            const auto btype = block.value("type", std::string());
            if (btype == "text") {
                std::lock_guard l(_lock);
                _turnText = block.value("text", std::string());
            } else if (btype == "tool_use") {
                std::string name = block.value("name", std::string());
                if (name.starts_with("mcp__sage__")) name = name.substr(11);
                std::replace(name.begin(), name.end(), '_', ' ');
                Chat::Get().SetStatus("Analyzing: " + name + "...");
            }
        }
        return;
    }
    if (type == "result") {
        if (!_gotInit && _launchedWithResume) {
            // "No conversation found with session ID": Claude Code reports it as a result and exits.
            // Not shown to the player: the worker starts a new conversation and resends.
            _resumeFailed = true;
            logger::warn("ClaudeBridge: the saved conversation could not be resumed ({})", subtype);
            _cv.notify_all();
            return;
        }
        std::string text = j.value("result", std::string());
        const bool isError = j.value("is_error", false) || (subtype != "success" && !subtype.empty());
        if (text.empty()) {
            std::lock_guard l(_lock);
            text = _turnText;
        }
        if (isError) {
            std::string msg = text.empty() ? ("Claude could not answer (" + subtype + ").") : text;
            const std::string lower = [&] { std::string l = msg; for (auto& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c))); return l; }();
            if (lower.find("login") != std::string::npos || lower.find("auth") != std::string::npos)
                msg += " To sign in: open a Command Prompt, type claude, press Enter and log in with your Claude account, then try again.";
            Chat::Get().Add(Chat::Role::System, msg);
        } else if (!text.empty()) {
            Chat::Get().Add(Chat::Role::Sage, text);
            if (onAnswer) onAnswer(text);
        }
        if (Config::Get().debugLog && j.contains("total_cost_usd"))
            logger::info("ClaudeBridge: turn done in {} ms", j.value("duration_ms", 0));
        FinishTurn();
        return;
    }
}

void ClaudeBridge::FinishTurn() {
    {
        std::lock_guard l(_lock);
        _busy = false;
        _turnText.clear();
    }
    Chat::Get().SetStatus("");
    _cv.notify_all();
}

// ---------------------------------------------------------------------------- public API

void ClaudeBridge::Init() {
    std::call_once(_initOnce, [this] { std::thread([this] { Worker(); }).detach(); });
}

void ClaudeBridge::Warmup() {
    std::lock_guard l(_lock);
    _warmupRequested = true;
    _cv.notify_all();
}

void ClaudeBridge::Ask(std::string a_text, bool a_voice) {
    while (!a_text.empty() && std::isspace(static_cast<unsigned char>(a_text.back()))) a_text.pop_back();
    if (a_text.empty()) return;
    Chat::Get().Add(Chat::Role::Player, a_text, a_voice);
    std::lock_guard l(_lock);
    _queue.push_back({ std::move(a_text), a_voice });
    _cv.notify_all();
}

void ClaudeBridge::Narrate(std::string a_request) {
    std::lock_guard l(_lock);
    if (_busy || !_queue.empty()) return;   // the player's questions come first
    _queue.push_back({ std::move(a_request), false });
    _cv.notify_all();
}

void ClaudeBridge::Stop() {
    if (!_busy) return;
    KillProcess();
    Chat::Get().Add(Chat::Role::System, "Stopped.");
    FinishTurn();
}

void ClaudeBridge::NewConversation() {
    KillProcess();
    {
        std::lock_guard l(_lock);
        _queue.clear();
    }
    SetSession({}, false);
    _resumeFailed = false;
    std::error_code ec;
    std::filesystem::remove(Config::SageFolder() / "session.txt", ec);
    Chat::Get().Clear();
    FinishTurn();
    Chat::Get().Add(Chat::Role::System, "New conversation started.");
    Warmup();
}

void ClaudeBridge::Restart() {
    KillProcess();
    FinishTurn();
    Warmup();
}

void ClaudeBridge::Deactivate() {
    {
        std::lock_guard l(_lock);
        _queue.clear();
        _warmupRequested = false;
    }
    KillProcess();
    if (_busy) FinishTurn();
}

void ClaudeBridge::Shutdown() {
    _quit = true;
    _cv.notify_all();
    KillProcess();
}

void ClaudeBridge::Worker() {
    while (!_quit) {
        Pending item;
        bool warmupOnly = false;
        {
            std::unique_lock l(_lock);
            _cv.wait(l, [&] { return _quit || (!_queue.empty() && !_busy) || _warmupRequested; });
            if (_quit) return;
            if (!_queue.empty() && !_busy) {
                item = std::move(_queue.front());
                _queue.pop_front();
                _busy = true;
                _warmupRequested = false;
            } else {
                warmupOnly = true;
                _warmupRequested = false;
            }
        }

        if (warmupOnly) {
            std::string err;
            if (!_alive && !EnsureProcess(err)) logger::warn("ClaudeBridge: warmup failed: {}", err);
            continue;
        }

        Chat::Get().SetStatus("Thinking...");
        _turnStart = std::chrono::steady_clock::now();
        const std::string context = GameTools::ContextSnapshot();
        const std::string text = std::format("[Context: {}]\n[{}] {}", context, item.voice ? "Spoken" : "Typed", item.text);
        json msg = { { "type", "user" }, { "message", { { "role", "user" }, { "content", text } } }, { "parent_tool_use_id", nullptr } };
        const std::string line = msg.dump(-1, ' ', false, json::error_handler_t::replace);

        // claude.exe reads the persona only when it starts: if the player changed it, restart
        // (the conversation is resumed) so the new persona applies to this message.
        if (_alive && PersonaText() != _launchedPersona) {
            logger::info("ClaudeBridge: persona changed, restarting Claude Code");
            KillProcess();
        }

        bool sent = false;
        for (int attempt = 0; attempt < 3 && !sent && !_quit; ++attempt) {
            std::string err;
            if (!EnsureProcess(err)) {
                Chat::Get().Add(Chat::Role::System, err);
                break;
            }
            sent = WriteLine(line);
            if (!sent) {
                KillProcess();
                continue;
            }
            // Wait for the answer. If claude.exe dies right away because the saved conversation
            // could not be resumed, start a fresh one and send the message again.
            std::unique_lock l(_lock);
            while (_busy && !_quit) {
                _cv.wait_for(l, 1s);
                if (!_alive && _busy && _resumeFailed) break;
                const auto secs = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now() - _turnStart).count();
                if (_busy && secs >= 25 && secs % 5 == 0) {
                    l.unlock();
                    Chat::Get().SetStatus(std::format("Still thinking... {}s", secs));
                    l.lock();
                }
            }
            if (_busy && _resumeFailed && !_alive) {
                l.unlock();
                SetSession({}, false);
                std::error_code ec;
                std::filesystem::remove(Config::SageFolder() / "session.txt", ec);
                Chat::Get().Add(Chat::Role::System, "The previous conversation could not be resumed; starting a new one.");
                sent = false;
                continue;
            }
        }
        if (!sent) FinishTurn();
    }
}
