#pragma once

#include "Agent.h"

// "ChatGPT": runs OpenAI's Codex CLI (signed in with the player's ChatGPT account) once per question,
// connected to Sage's game tools, and reads its final answer.
class CodexAgent : public Agent {
public:
    static CodexAgent& Get() {
        static CodexAgent a;
        return a;
    }

    void Init() override;
    void Ask(std::string a_text, bool a_voice) override;
    void Narrate(std::string a_request) override;
    void Stop() override;
    void NewConversation() override;
    void Restart() override {}
    void Deactivate() override;
    void Shutdown() override;
    bool Busy() const override { return _busy; }
    std::string Describe() override;

private:
    struct Pending {
        std::string text;
        bool voice;
    };
    struct RunResult {
        bool started = false;
        bool cancelled = false;
        std::string answer;
        std::string error;      // from Codex's JSON events
        std::string stderrTail;
    };

    std::string FindCodex(std::wstring& a_exe, std::wstring& a_prefixArgs);
    void Worker();
    void RunTurn(const Pending& a_item, std::uint64_t a_generation);
    RunResult RunCodex(const std::string& a_sessionId, const std::string& a_prompt, std::uint64_t a_generation, std::string& a_launchError);
    void KillProcess();
    void FinishTurn();
    std::filesystem::path Folder();
    std::string LoadSession();
    void SaveSession(const std::string& a_id);

    std::once_flag _initOnce;
    std::mutex _lock;
    std::condition_variable _cv;
    std::deque<Pending> _queue;
    std::atomic<bool> _busy{ false };
    std::atomic<bool> _quit{ false };
    std::atomic<std::uint64_t> _generation{ 0 };

    std::mutex _procLock;
    void* _process = nullptr;
    void* _job = nullptr;
};
