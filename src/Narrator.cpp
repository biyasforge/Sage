#include "Narrator.h"
#include "Agent.h"
#include "Config.h"
#include "UI.h"
#include "Voice.h"

namespace {
    std::mutex g_lock;
    std::vector<Narration::Pending> g_pending;
    Narration::State g_state;
    std::once_flag g_started;

    double Now() {
        using namespace std::chrono;
        return duration<double>(steady_clock::now().time_since_epoch()).count();
    }

    bool KindEnabled(const Config& a_cfg, Narration::Kind a_kind) {
        switch (a_kind) {
        case Narration::Kind::Place: return a_cfg.narratePlaces;
        case Narration::Kind::Fight: return a_cfg.narrateFights;
        default: return a_cfg.narrateProgress;
        }
    }

    void Worker() {
        for (;;) {
            std::this_thread::sleep_for(500ms);
            const auto cfg = Config::Snapshot();
            std::string request;
            {
                std::lock_guard l(g_lock);
                if (!cfg.narrator) {
                    g_pending.clear();
                    continue;
                }
                const bool busy = Agents::Current().Busy() || Voice::IsListening() || UI::IsTyping();
                const auto now = Now();
                switch (Narration::Decide(g_pending, g_state, now, static_cast<double>(cfg.narratorCooldown), busy)) {
                case Narration::Decision::Wait:
                    continue;
                case Narration::Decision::Drop:
                    g_pending.clear();
                    continue;
                case Narration::Decision::Send:
                    request = Narration::BuildRequest(g_pending);
                    g_pending.clear();
                    g_state.lastNarration = now;
                    break;
                }
            }
            if (cfg.debugLog) logger::info("Narrator: {}", request);
            Agents::Current().Narrate(std::move(request));
        }
    }
}

void Narrator::Start() {
    std::call_once(g_started, [] { std::thread(Worker).detach(); });
}

void Narrator::Notice(Narration::Kind a_kind, std::string a_text) {
    const auto cfg = Config::Snapshot();
    if (!cfg.narrator || !KindEnabled(cfg, a_kind)) return;
    std::lock_guard l(g_lock);
    if (g_pending.size() < 20) g_pending.push_back({ a_kind, std::move(a_text), Now() });
}

void Narrator::PlayerSpoke() {
    std::lock_guard l(g_lock);
    g_state.lastPlayer = Now();
    g_pending.clear();
}

void Narrator::Clear() {
    std::lock_guard l(g_lock);
    g_pending.clear();
    g_state.lastNarration = Now();   // no narration right after loading
}
