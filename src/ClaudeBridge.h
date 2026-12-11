#pragma once

#include "Agent.h"

// Runs the official Claude Code program (claude.exe) in the background, signed in with the
// player's own Claude account, and talks to it through stream-json on stdin/stdout.
class ClaudeBridge : public Agent {
public:
    static ClaudeBridge& Get() {
        static ClaudeBridge b;
        return b;
    }

    void Init() override;                // start the worker thread (once)
    void Warmup() override;              // start claude.exe early so the first answer is faster
    void Ask(std::string a_text, bool a_voice) override;
    void Narrate(std::string a_request) override;
    void Stop() override;
    void NewConversation() override;
    void Restart() override;             // restart claude.exe (keeps the conversation)
    void Deactivate() override;          // another engine was chosen
    void Shutdown() override;

    bool Busy() const override { return _busy; }
    std::string Describe() override { return "Claude Code: " + ClaudePathFound(); }
    std::string ClaudePathFound();       // for the settings page

private:
    struct Pending {
        std::string text;
        bool voice;
    };

    void Worker();
    bool EnsureProcess(std::string& a_error);
    bool LaunchProcess(bool a_resume, std::string& a_error);
    void KillProcess();
    void ReaderLoop(std::uintptr_t a_stdout, std::uint64_t a_generation);
    void StderrLoop(std::uintptr_t a_stderr);
    void HandleLine(const std::string& a_line);
    bool WriteLine(const std::string& a_line);
    void FinishTurn();
    std::string FindClaude(std::wstring& a_exe, std::wstring& a_prefixArgs);
    std::filesystem::path WritePersonaFile();
    std::string PersonaText();
    std::filesystem::path WriteMcpConfig();
    std::string LoadSessionId();
    void SaveSessionId(const std::string& a_id);
    std::string Session();
    void SetSession(std::string a_id, bool a_save);

    std::once_flag _initOnce;
    std::mutex _lock;
    std::condition_variable _cv;
    std::deque<Pending> _queue;
    std::atomic<bool> _busy{ false };
    std::atomic<bool> _quit{ false };
    bool _warmupRequested = false;

    // process
    std::mutex _procLock;
    void* _process = nullptr;
    void* _job = nullptr;
    void* _stdinWrite = nullptr;
    std::atomic<bool> _alive{ false };
    std::atomic<std::uint64_t> _generation{ 0 };
    std::mutex _sessionLock;
    std::string _sessionId;
    std::atomic<bool> _resumeFailed{ false };
    std::atomic<bool> _gotInit{ false };
    bool _launchedWithResume = false;
    std::string _launchedPersona;        // persona claude.exe was started with (worker thread only)
    std::chrono::steady_clock::time_point _launchTime{};
    std::mutex _stderrLock;
    std::deque<std::string> _stderrTail;

    // current turn
    std::string _turnText;
    std::chrono::steady_clock::time_point _turnStart{};
};
