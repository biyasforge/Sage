#include "Narration.h"

#include <algorithm>

Narration::Decision Narration::Decide(const std::vector<Pending>& a_pending, const State& a_state, double a_now, double a_cooldown,
    bool a_busy) {
    if (a_pending.empty()) return Decision::Wait;
    double oldest = a_pending.front().time, newest = a_pending.front().time;
    for (const auto& p : a_pending) {
        oldest = std::min(oldest, p.time);
        newest = std::max(newest, p.time);
    }
    if (a_now - newest > kStale) return Decision::Drop;                 // nothing recent left
    if (a_now - a_state.lastNarration < a_cooldown) {
        return a_now - oldest > kStale ? Decision::Drop : Decision::Wait;
    }
    if (a_now - a_state.lastPlayer < kAfterPlayer) return Decision::Drop;   // the player is talking with Sage
    if (a_busy) return Decision::Wait;
    if (a_now - newest < kGather) return Decision::Wait;                // more may be coming
    return Decision::Send;
}

std::string Narration::BuildRequest(const std::vector<Pending>& a_pending) {
    std::vector<std::string> seen;
    for (const auto& p : a_pending) {
        if (std::find(seen.begin(), seen.end(), p.text) != seen.end()) continue;
        seen.push_back(p.text);
        if (seen.size() == 5) break;
    }
    std::string out = "[Narrate] ";
    for (std::size_t i = 0; i < seen.size(); ++i) {
        if (i) out += "; ";
        out += seen[i];
    }
    return out;
}
