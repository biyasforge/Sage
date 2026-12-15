#pragma once

#include "Character.h"

// Conversations with NPCs: the options on screen, the lines heard recently, and the decision helper
// (when a quest choice comes up and the character has a bio, Sage suggests the option that fits it).
namespace Dialogue {
    struct Snapshot {
        bool open = false;                      // the dialogue menu is open
        std::string speaker;                    // who the player is talking to
        std::vector<Character::Option> options;  // what the player can say now
    };

    // The dialogue menu right now. Game thread only.
    Snapshot Read();
    // Recent lines heard in conversations, oldest first ("Delphine: ..." / "You: ..."). Any thread.
    std::vector<std::string> RecentLines(std::size_t a_max);
    // Starts the background watcher (records lines, runs the decision helper). kDataLoaded.
    void Start();
    void Clear();   // a save was loaded
}
