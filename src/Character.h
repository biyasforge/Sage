#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// "My character": the player's own roleplay notes (who they play, their principles, their quest
// stances), one text file per character name in <Sage folder>\characters. Every AI engine gets it
// next to the persona, so advice and decisions fit the player's roleplay. No game headers (unit-tested).
namespace Character {
    struct Preset {
        const char* id;
        const char* label;
        const char* text;
    };

    // Ready-made bios to start from (Settings > My character > Start from).
    const std::vector<Preset>& Presets();
    const Preset* FindPreset(std::string_view a_id);

    // The empty layout shown when a character has no bio yet.
    std::string Template();

    // File name (without .txt) for a character name: path characters removed, "" if nothing usable is left.
    std::string FileStem(const std::string& a_characterName);
    std::filesystem::path FileFor(const std::filesystem::path& a_folder, const std::string& a_characterName);
    // The bio of a character: the file's text with '#' note lines removed. "" if there is none.
    std::string Load(const std::filesystem::path& a_folder, const std::string& a_characterName);
    bool Save(const std::filesystem::path& a_folder, const std::string& a_characterName, const std::string& a_text);
    // Names (file name without .txt) of the bios in a folder, sorted. Files starting with '_' and README.txt are skipped.
    std::vector<std::string> ListFiles(const std::filesystem::path& a_folder);

    // The system-prompt section for a bio, or "" when the bio is empty. Longer bios are cut at a_maxChars
    // (the built-in AI has a small memory). Uses {CALLME}, replaced later by Persona::Compose.
    std::string PromptSection(const std::string& a_bio, std::size_t a_maxChars);

    // ---- decision helper: quest dialogue choices

    struct Option {
        std::string text;          // what the player can say
        std::string quest;         // quest name ("" if none)
        bool questChoice = false;  // the option belongs to a story quest (not chatter, shops or radiant jobs)
    };

    // True when the menu shows a real quest choice: at least two options, one of them from a story quest.
    bool IsQuestChoice(const std::vector<Option>& a_options);
    // Stable key for a set of options, so the same choice is not asked about twice.
    std::string ChoiceKey(const std::string& a_speaker, const std::vector<Option>& a_options);
    // "[Decision] Delphine (quest: Paarthurnax) asks you to choose: 1. ... 2. ..." for the AI.
    std::string DecisionRequest(const std::string& a_speaker, const std::vector<Option>& a_options);

    // Quest types that count as story quests (TESQuest QUEST_DATA::Type values, numbered as in the game):
    // main, guilds, Dark Brotherhood, Daedric, side quests, civil war, Dawnguard, Dragonborn. Misc (6) and none (0) do not.
    bool IsStoryQuestType(int a_type);
}
