#pragma once

#include "Narration.h"

// Narrator mode: Sage speaks up on its own when something happens (a new place, a fight starts,
// a level-up...), in the voice of the chosen persona. Off by default: every narration is one AI request.
namespace Narrator {
    void Start();                                          // kDataLoaded
    void Notice(Narration::Kind a_kind, std::string a_text);   // game thread (EventLog)
    void PlayerSpoke();                                    // the player asked something: stay quiet a moment
    void Clear();                                          // a save was loaded
}
