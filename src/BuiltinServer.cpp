#include "BuiltinServer.h"
#include "BuiltinProtocol.h"
#include "Config.h"
#include "HttpClient.h"
#include "WinUtil.h"

#include <winsock2.h>
#include <windows.h>

using namespace WinUtil;

namespace {
    // Folder of Sage.dll (Data/SKSE/Plugins, also inside Mod Organizer's virtual folder).
    std::filesystem::path PluginFolder() {
        HMODULE self = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&PluginFolder), &self);
        wchar_t buf[MAX_PATH * 4]{};
        const DWORD n = GetModuleFileNameW(self, buf, static_cast<DWORD>(std::size(buf)));
        return std::filesystem::path(std::wstring(buf, n)).parent_path();
    }

    int FreePort() {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 0;
        int port = 0;
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s != INVALID_SOCKET) {
            sockaddr_in addr{};
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            addr.sin_port = 0;
            int len = sizeof(addr);
            if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0 && getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) == 0)
                port = ntohs(addr.sin_port);
            closesocket(s);
        }
        WSACleanup();
        return port;
    }

    std::string Lower(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }
}

std::filesystem::path BuiltinServer::Folder() { return PluginFolder() / "Sage" / "BuiltinAI"; }

std::string BuiltinServer::ModelName() {
    std::vector<std::pair<std::string, std::uintmax_t>> files;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(Folder(), ec), end; !ec && it != end; it.increment(ec)) {
        std::error_code ec2;
        if (it->is_regular_file(ec2)) files.emplace_back(Narrow(it->path().filename().wstring()), it->file_size(ec2));
    }
    return BuiltinProtocol::PickModel(files);
}

bool BuiltinServer::Installed() { return FileExists(Folder() / "llama-server.exe") && !ModelName().empty(); }

std::string BuiltinServer::LastError() {
    std::lock_guard l(_lock);
    return _error;
}

void BuiltinServer::Fail(std::string a_why) {
    {
        std::lock_guard l(_lock);
        _error = std::move(a_why);
    }
    _state = State::Failed;
}

bool BuiltinServer::ProcessAlive() {
    std::lock_guard l(_lock);
    return _process && WaitForSingleObject(static_cast<HANDLE>(_process), 0) == WAIT_TIMEOUT;
}

std::string BuiltinServer::EnsureRunning(int a_timeoutSec) {
    std::lock_guard start(_startLock);
    if (_state == State::Ready && ProcessAlive()) {
        std::lock_guard l(_lock);
        return _baseUrl;
    }
    Stop();
    return StartLocked(a_timeoutSec);
}

std::string BuiltinServer::StartLocked(int a_timeoutSec) {
    const auto folder = Folder();
    const auto exe = folder / "llama-server.exe";
    const std::string model = ModelName();
    if (!FileExists(exe) || model.empty()) {
        Fail("The Built-in AI is not installed. Download the optional file \"Sage - Built-in AI\" from the Sage page on Nexus and "
             "install it with your mod manager.");
        return {};
    }
    const int port = FreePort();
    if (port == 0) {
        Fail("The Built-in AI could not find a free local port.");
        return {};
    }
    const auto cfg = Config::Snapshot();
    const auto args = BuiltinProtocol::ServerArgs(Narrow((folder / Widen(model)).wstring()), port, cfg.builtinGpu, 16384);
    std::wstring cmd = QuoteArg(exe.wstring());
    for (const auto& a : args) cmd += L" " + QuoteArg(Widen(a));

    SECURITY_ATTRIBUTES sa{ sizeof(sa), nullptr, TRUE };
    HANDLE outRead = nullptr, outWrite = nullptr;
    if (!CreatePipe(&outRead, &outWrite, &sa, 0)) {
        Fail("The Built-in AI could not start (pipe).");
        return {};
    }
    SetHandleInformation(outRead, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES | STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    si.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    si.hStdOutput = outWrite;
    si.hStdError = outWrite;
    PROCESS_INFORMATION pi{};
    const std::wstring wd = folder.wstring();
    const BOOL ok = CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED | BELOW_NORMAL_PRIORITY_CLASS,
        nullptr, wd.c_str(), &si, &pi);
    CloseHandle(outWrite);
    if (!ok) {
        CloseHandle(outRead);
        Fail(std::format("The Built-in AI could not start (error {}).", GetLastError()));
        return {};
    }
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    if (job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info{};
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof(info));
        AssignProcessToJobObject(job, pi.hProcess);
    }
    {
        std::lock_guard l(_lock);
        _process = pi.hProcess;
        _job = job;
        _baseUrl.clear();
        _error.clear();
        _outputTail.clear();
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    _state = State::Loading;
    logger::info("BuiltinServer: starting {} on port {} ({})", model, port, cfg.builtinGpu ? "graphics card" : "processor only");

    // Keep reading the server's output: it must never block on a full pipe, and its last lines explain failures.
    std::thread([this, outRead] {
        char buf[4096];
        DWORD n = 0;
        while (ReadFile(outRead, buf, sizeof(buf), &n, nullptr) && n > 0) {
            std::lock_guard l(_lock);
            _outputTail.append(buf, n);
            if (_outputTail.size() > 8000) _outputTail.erase(0, _outputTail.size() - 8000);
        }
        CloseHandle(outRead);
    }).detach();

    const std::uint64_t generation = _stopGeneration;
    const std::string base = std::format("http://127.0.0.1:{}", port);
    HttpCall http;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(a_timeoutSec);
    while (std::chrono::steady_clock::now() < deadline) {
        if (_stopGeneration != generation) {
            _state = State::Stopped;
            return {};
        }
        if (!ProcessAlive()) {
            std::string tail;
            {
                std::lock_guard l(_lock);
                tail = Lower(_outputTail);
            }
            logger::warn("BuiltinServer: stopped while loading. Output: {}", tail.size() > 1500 ? tail.substr(tail.size() - 1500) : tail);
            const bool memory = tail.find("out of memory") != std::string::npos || tail.find("outofdevicememory") != std::string::npos ||
                                tail.find("failed to allocate") != std::string::npos || tail.find("unable to allocate") != std::string::npos;
            Fail(memory ? "The Built-in AI ran out of video memory. Turn off \"Use graphics card\" in Settings > AI and try again."
                        : "The Built-in AI stopped while loading (see Sage.log). Try turning off \"Use graphics card\" in Settings > AI.");
            Stop();
            return {};
        }
        const auto r = http.Get(base + "/health", 5);
        if (r.status == 200) {
            {
                std::lock_guard l(_lock);
                _baseUrl = base + "/v1";
            }
            _state = State::Ready;
            logger::info("BuiltinServer: ready");
            return base + "/v1";
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
    }
    Fail("The Built-in AI took too long to load. Your PC may be busy; try again, or turn off \"Use graphics card\".");
    Stop();
    return {};
}

void BuiltinServer::Stop() {
    ++_stopGeneration;
    std::lock_guard l(_lock);
    if (_job) {
        TerminateJobObject(static_cast<HANDLE>(_job), 0);
        CloseHandle(static_cast<HANDLE>(_job));
        _job = nullptr;
    } else if (_process) {
        TerminateProcess(static_cast<HANDLE>(_process), 0);
    }
    if (_process) CloseHandle(static_cast<HANDLE>(_process));
    _process = nullptr;
    _baseUrl.clear();
    if (_state != State::Failed) _state = State::Stopped;
}
