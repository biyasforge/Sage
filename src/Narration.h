#pragma once

#include <string>
#include <vector>

// Narrator mode: when Sage speaks up on its own. No game headers (unit-tested).
namespace Narration {
    enum class Kind { Place, Fight, Progress };

    struct Pending {
        Kind kind;
        std::string text;
        double time = 0.0;   // seconds (any clock)
    };

    struct State {
        double lastNarration = -1e9;   // when Sage last narrated
        double lastPlayer = -1e9;      // when the player last asked something
    };

    // What to do with the waiting events now.
    enum class Decision { Wait, Send, Drop };
    // a_busy: the AI is answering, the player is talking or typing.
    Decision Decide(const std::vector<Pending>& a_pending, const State& a_state, double a_now, double a_cooldown, bool a_busy);

    inline constexpr double kGather = 2.5;          // wait this long to gather events that come together
    inline constexpr double kStale = 20.0;          // older events are not worth narrating
    inline constexpr double kAfterPlayer = 20.0;    // stay quiet this long after the player asked something

    // "[Narrate] You entered Bleak Falls Barrow; Draugr started fighting you" (duplicates removed, at most 5).
    std::string BuildRequest(const std::vector<Pending>& a_pending);
}
