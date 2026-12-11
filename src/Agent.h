#pragma once

// One AI engine that answers the player (Claude Code, ChatGPT through Codex CLI, or any OpenAI-compatible
// API / local model). The rest of Sage only talks to the engine chosen in Settings, through Agents.
class Agent {
public:
    virtual ~Agent() = default;

    virtual void Init() = 0;                              // start the worker (safe to call more than once)
    virtual void Warmup() {}                              // prepare early so the first answer is faster
    virtual void Ask(std::string a_text, bool a_voice) = 0;   // queue a player message
    virtual void Narrate(std::string a_request) = 0;          // narrator mode: queue a "[Narrate] ..." request (not shown as a player message)
    virtual void Stop() = 0;                              // stop the current answer
    virtual void NewConversation() = 0;                   // forget the conversation and start fresh
    virtual void Restart() = 0;                           // reload settings / restart the engine (keeps the conversation)
    virtual void Deactivate() = 0;                        // another engine was chosen: drop queued work, stop processes
    virtual void Shutdown() = 0;                          // game is closing
    virtual bool Busy() const = 0;
    virtual std::string Describe() = 0;                   // one line for the Settings page

    // Called with every final answer (from a worker thread). Set by Agents.
    std::function<void(const std::string& answer)> onAnswer;
};

namespace Agents {
    void Init(std::function<void(const std::string&)> a_onAnswer);   // kDataLoaded
    Agent& Current();
    void ApplyEngine();   // switch to the engine in Config if it changed (stops the previous one first)
    void Shutdown();
}
