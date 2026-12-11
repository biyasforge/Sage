#include "doctest.h"
#include "Narration.h"

using namespace Narration;

TEST_CASE("narrator waits, sends, and drops at the right times") {
    State s;
    std::vector<Pending> p = { { Kind::Place, "You entered Riverwood", 100.0 } };
    CHECK(Decide({}, s, 100.0, 90, false) == Decision::Wait);
    CHECK(Decide(p, s, 101.0, 90, false) == Decision::Wait);    // still gathering
    CHECK(Decide(p, s, 103.0, 90, false) == Decision::Send);
    CHECK(Decide(p, s, 103.0, 90, true) == Decision::Wait);     // the AI is busy
    CHECK(Decide(p, s, 130.0, 90, false) == Decision::Drop);    // too old

    s.lastNarration = 50.0;                                      // narrated 53 s ago, cooldown 90
    CHECK(Decide(p, s, 103.0, 90, false) == Decision::Wait);
    CHECK(Decide(p, s, 125.0, 90, false) == Decision::Drop);

    s = {};
    s.lastPlayer = 95.0;                                         // the player just asked something
    CHECK(Decide(p, s, 103.0, 90, false) == Decision::Drop);
}

TEST_CASE("narration request lists events once") {
    const std::vector<Pending> p = { { Kind::Fight, "Bandit started fighting you", 1 }, { Kind::Fight, "Bandit started fighting you", 2 },
        { Kind::Place, "You entered Embershard Mine", 3 } };
    CHECK(BuildRequest(p) == "[Narrate] Bandit started fighting you; You entered Embershard Mine");
}
