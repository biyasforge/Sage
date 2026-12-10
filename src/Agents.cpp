#include "Agent.h"
#include "ApiAgent.h"
#include "BuiltinServer.h"
#include "ClaudeBridge.h"
#include "CodexAgent.h"
#include "Config.h"

namespace {
    std::mutex g_lock;
    Agent* g_current = nullptr;
    Engine g_engine = Engine::ClaudeCode;
    std::function<void(const std::string&)> g_onAnswer;

    Agent& AgentFor(Engine a_engine) {
        switch (a_engine) {
        case Engine::Api:
        case Engine::Builtin:
            return ApiAgent::Get();
        case Engine::Codex:
            return CodexAgent::Get();
        default:
            return ClaudeBridge::Get();
        }
    }

    const char* EngineLabel(Engine a_engine) {
        switch (a_engine) {
        case Engine::Codex: return "ChatGPT (Codex CLI)";
        case Engine::Api: return "Any AI";
        case Engine::Builtin: return "Built-in AI";
        default: return "Claude Code";
        }
    }

    void Activate(Engine a_engine) {
        Agent& agent = AgentFor(a_engine);
        // Only the current engine may deliver answers, so a late reply from a previous engine is dropped.
        // Set once: the engine's threads may read onAnswer at any time after its first activation.
        if (!agent.onAnswer) agent.onAnswer = [&agent](const std::string& a_answer) {
            std::function<void(const std::string&)> cb;
            {
                std::lock_guard l(g_lock);
                if (g_current != &agent) return;
                cb = g_onAnswer;
            }
            if (cb) cb(a_answer);
        };
        agent.Init();
        g_current = &agent;
        g_engine = a_engine;
        logger::info("AI engine: {}", EngineLabel(a_engine));
    }
}

void Agents::Init(std::function<void(const std::string&)> a_onAnswer) {
    std::lock_guard l(g_lock);
    g_onAnswer = std::move(a_onAnswer);
    Activate(Config::Snapshot().engine);
}

Agent& Agents::Current() {
    std::lock_guard l(g_lock);
    if (!g_current) Activate(Config::Snapshot().engine);
    return *g_current;
}

void Agents::ApplyEngine() {
    Agent* old = nullptr;
    {
        std::lock_guard l(g_lock);
        const Engine wanted = Config::Snapshot().engine;
        if (g_current && wanted == g_engine && &AgentFor(wanted) == g_current) return;
        old = g_current;
        g_current = nullptr;   // the old engine can no longer deliver answers
    }
    if (old) old->Deactivate();
    if (Config::Snapshot().engine != Engine::Builtin) BuiltinServer::Get().Stop();   // free the PC's memory
    std::lock_guard l(g_lock);
    Activate(Config::Snapshot().engine);
}

void Agents::Shutdown() {
    Agent* cur = nullptr;
    {
        std::lock_guard l(g_lock);
        cur = g_current;
    }
    if (cur) cur->Shutdown();
    BuiltinServer::Get().Stop();
}
