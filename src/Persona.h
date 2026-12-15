#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

// Sage's personality and rules, shared by every AI engine. No game headers (unit-tested).
//
// A persona has two parts:
//   - the character: who Sage is and how it talks. It comes from a built-in preset or from a
//     text file in <Sage folder>\personas, and may use {NAME} and {CALLME}.
//   - the game rules: brevity for text-to-speech, the [Context] line, the tools, the console
//     Run/Cancel rules. They are always added, whatever the character says.
namespace Persona {
    struct Preset {
        const char* id;          // stored in Sage.ini (sPersona)
        const char* label;       // shown in the Settings page
        const char* summary;     // one line for the Settings page
        const char* character;   // the character text
        const char* voices;      // preferred voices, best first: Kokoro names, OpenAI names, "male"/"female" for Windows
    };

    const std::vector<Preset>& Presets();
    const Preset* FindPreset(std::string_view a_id);

    inline constexpr std::string_view kFilePrefix = "file:";   // sPersona value for a personas\<name>.txt file
    inline constexpr const char* kDefaultId = "sage";

    // The full system prompt: character + game rules + the player's extra instructions.
    // a_ai: how Sage names itself if asked ("Claude, made by Anthropic", "an OpenAI model through Codex", ...).
    // a_playerCharacter: the "My character" section (Character::PromptSection), may be empty.
    std::string Compose(const std::string& a_character, const std::string& a_name, const std::string& a_callMe,
        const std::string& a_extraStyle, const std::string& a_ai, const std::string& a_playerCharacter = {});

    // A short, tool-first version for small local models (the Built-in AI): same persona and bio, far
    // fewer rules, concrete tool examples. The persona only shapes the tone of the final answer.
    std::string ComposeSmall(const std::string& a_character, const std::string& a_name, const std::string& a_callMe,
        const std::string& a_extraStyle, const std::string& a_ai, const std::string& a_playerCharacter = {});

    // The default "Sage" persona (kept for callers and tests).
    std::string Build(const std::string& a_name, const std::string& a_callMe, const std::string& a_extraStyle, const std::string& a_ai);

    // ---- persona files (<Sage folder>\personas\*.txt)

    // Removes lines that start with '#' (notes for the author) and trims blank space.
    std::string CleanCharacterText(const std::string& a_raw);
    // Names (file name without .txt) of the persona files in a folder, sorted. Files starting with '_' and README.txt are skipped.
    std::vector<std::string> ListFiles(const std::filesystem::path& a_folder);
    std::string ReadFileText(const std::filesystem::path& a_file);
    // Character text for an sPersona value: a preset id, or "file:<name>". Unknown or empty -> the Sage preset.
    std::string CharacterFor(const std::string& a_selection, const std::filesystem::path& a_folder);
    // Label for the Settings page.
    std::string LabelFor(const std::string& a_selection);
    // A safe file name (no path characters), or "" if nothing usable is left.
    std::string SafeFileName(const std::string& a_name);
    // The text written by "Save as my persona": a short header, the character and the extra instructions.
    std::string FileTextFor(const std::string& a_character, const std::string& a_extraStyle, const std::vector<std::string>& a_voices = {});

    // Preferred voices of a persona, best first. Presets have their own list; a persona file can name
    // voices with lines like "# voice: bm_george" (Kokoro), "# voice: onyx" (OpenAI), "# voice: male"
    // (Windows) or "# voice: eleven:<voice id>" (ElevenLabs). Each voice engine takes the first one it has.
    std::vector<std::string> VoiceHints(const std::string& a_selection, const std::filesystem::path& a_folder);

    // Older versions used persona_custom.txt to replace the whole prompt (and lost the game rules).
    // Moves it to personas\<a_name>.txt (keeping a .bak copy of the old file). Returns true if it was moved.
    bool MigrateLegacyFile(const std::filesystem::path& a_legacyFile, const std::filesystem::path& a_folder, const std::string& a_name);
}
