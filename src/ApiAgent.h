#pragma once

#include "Agent.h"
#include "ApiProtocol.h"
#include "HttpClient.h"

// "Any AI": talks to any OpenAI-compatible chat API (OpenAI, Gemini, Mistral, Groq, OpenRouter, Ollama,
// LM Studio...) directly, and runs Sage's game tools itself when the model asks for them.
class ApiAgent : public Agent {
public:
    static ApiAgent& Get() {
        static ApiAgent a;
        return a;
    }

    void Init() override;
    void Warmup() override;   // built-in AI: start loading the model in the background
    void Ask(std::string a_text, bool a_voice) override;
    void Narrate(std::string a_request) override;
    void Stop() override;
    void NewConversation() override;
    void Restart() override;
    void Deactivate() override;
    void Shutdown() override;
    bool Busy() const override { return _busy; }
    std::string Describe() override;

    // One short request without tools, for the Settings page. Blocking: call from a background thread.
    std::string TestConnection();

private:
    struct Pending {
        std::string text;
        bool voice;
    };
    struct Endpoint {
        std::string url;        // .../chat/completions
        std::string key;
        std::string provider;
        std::string model;
        std::string problem;    // why it cannot be used, in plain words ("" = fine)
        std::string identity;   // how Sage names its AI if asked
        nlohmann::json extra;   // extra request fields
        int timeoutSec = 120;
        std::size_t historyBudget = 24000;   // characters of conversation sent per request
        std::size_t toolResultMax = 6000;    // characters kept from each tool result
        bool builtin = false;
        bool smallModel = false;     // small local model: short tool-first instructions, retries when it only promises an action
    };

    // a_start: for the built-in AI, start the server and wait until it is ready (worker threads only).
    static Endpoint ResolveEndpoint(bool a_start);
    void Worker();
    void RunTurn(const Pending& a_item, std::uint64_t a_generation);
    void FinishTurn();
    void LoadHistory();
    void SaveHistory();
    void Compact(std::size_t a_keepUntil);   // drop tool traffic after index a_keepUntil
    bool Cancelled(std::uint64_t a_generation) const { return _quit || _generation != a_generation; }

    std::once_flag _initOnce;
    std::mutex _lock;
    std::condition_variable _cv;
    std::deque<Pending> _queue;
    std::atomic<bool> _busy{ false };
    std::atomic<bool> _quit{ false };
    std::atomic<std::uint64_t> _generation{ 0 };
    HttpCall _http;

    std::mutex _histLock;
    std::vector<ApiProtocol::Turn> _history;   // user/assistant text turns (+ tool traffic during a turn)
    std::string _noToolsModel;                  // provider|model that refused tools
};
