#include "doctest.h"
#include "Persona.h"

#include <filesystem>
#include <fstream>

TEST_CASE("persona fills name, form of address and the AI identity") {
    const auto p = Persona::Build("Sage", "Master", "", "Claude, made by Anthropic");
    CHECK(p.find("You are Sage") != std::string::npos);
    CHECK(p.find("\"Master\"") != std::string::npos);
    CHECK(p.find("you are Claude, made by Anthropic") != std::string::npos);
    CHECK(p.find("{NAME}") == std::string::npos);
    CHECK(p.find("{CALLME}") == std::string::npos);
    CHECK(p.find("{AI}") == std::string::npos);
}

TEST_CASE("persona no longer names an MCP server, so it fits every AI engine") {
    const auto p = Persona::Build("Sage", "Master", "", "an OpenAI model through Codex");
    CHECK(p.find("\"sage\" server") == std::string::npos);
    CHECK(p.find("you are an OpenAI model through Codex") != std::string::npos);
    CHECK(p.find("Claude") == std::string::npos);
}

TEST_CASE("extra style instructions are added") {
    const auto p = Persona::Build("Sage", "Master", "Speak like a Dwemer.", "x");
    CHECK(p.find("Speak like a Dwemer.") != std::string::npos);
}

TEST_CASE("every preset keeps the game rules and fills its placeholders") {
    for (const auto& p : Persona::Presets()) {
        const auto t = Persona::Compose(p.character, "Sage", "Master", "", "x");
        INFO(p.id);
        CHECK(t.find("run_console_command") != std::string::npos);
        CHECK(t.find("[Context]") != std::string::npos);
        CHECK(t.find("Reply in the same language") != std::string::npos);
        CHECK(t.find('{') == std::string::npos);
        CHECK(Persona::FindPreset(p.id) == &p);
    }
    CHECK(Persona::Presets().size() >= 6);
    CHECK(Persona::FindPreset("nope") == nullptr);
}

TEST_CASE("the default persona keeps the Great Sage prefixes, other presets do not") {
    CHECK(Persona::Build("Sage", "Master", "", "x").find("\"Answer:\"") != std::string::npos);
    const auto plain = Persona::Compose(Persona::FindPreset("plain")->character, "Sage", "Master", "", "x");
    CHECK(plain.find("\"Answer:\"") == std::string::npos);
}

TEST_CASE("a custom character still gets the rules, names and extra instructions") {
    const auto t = Persona::Compose("You are a grumpy cat called {NAME} who serves {CALLME}.", "Mittens", "Human", "Purr a lot.", "x");
    CHECK(t.find("grumpy cat called Mittens who serves Human") != std::string::npos);
    CHECK(t.find("run_console_command") != std::string::npos);
    CHECK(t.find("Purr a lot.") != std::string::npos);
    CHECK(t.find("Answer:") == std::string::npos);
}

TEST_CASE("an empty character falls back to the default") {
    CHECK(Persona::Compose("   \n", "Sage", "Master", "", "x") == Persona::Build("Sage", "Master", "", "x"));
}

TEST_CASE("persona file text: comments and BOM are removed") {
    CHECK(Persona::CleanCharacterText("\xEF\xBB\xBF# note\r\nHello {NAME}.\r\n  # another\r\nBye.\r\n\r\n") == "Hello {NAME}.\nBye.");
    CHECK(Persona::CleanCharacterText("# only notes\n") == "");
}

TEST_CASE("safe persona file names") {
    CHECK(Persona::SafeFileName("My: Persona/1?") == "My Persona1");
    CHECK(Persona::SafeFileName("..\\..\\evil") == "evil");
    CHECK(Persona::SafeFileName("  ") == "");
    CHECK(Persona::SafeFileName("_hidden.") == "hidden");
}

TEST_CASE("persona files: list, select, save and migrate") {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "sage_persona_test";
    fs::remove_all(dir);
    const fs::path folder = dir / "personas";
    fs::create_directories(folder);
    { std::ofstream(folder / "Bard.txt") << Persona::FileTextFor("You sing every answer, {CALLME}.", "Rhyme."); }
    { std::ofstream(folder / "_skip.txt") << "x"; }
    { std::ofstream(folder / "notes.md") << "x"; }
    { std::ofstream(folder / "README.txt") << "x"; }
    { std::ofstream(folder / "Empty.txt") << "# nothing\n"; }

    const auto names = Persona::ListFiles(folder);
    REQUIRE(names.size() == 2);
    CHECK(names[0] == "Bard");
    CHECK(names[1] == "Empty");

    CHECK(Persona::CharacterFor("file:Bard", folder) == "You sing every answer, {CALLME}.\n\nRhyme.");
    CHECK(Persona::CharacterFor("file:Empty", folder) == Persona::FindPreset("sage")->character);   // empty file -> default
    CHECK(Persona::CharacterFor("file:Missing", folder) == Persona::FindPreset("sage")->character);
    CHECK(Persona::CharacterFor("file:../x", folder) == Persona::FindPreset("sage")->character);
    CHECK(Persona::CharacterFor("narrator", folder) == Persona::FindPreset("narrator")->character);
    CHECK(Persona::CharacterFor("", folder) == Persona::FindPreset("sage")->character);
    CHECK(Persona::LabelFor("file:Bard") == "Bard (my persona)");
    CHECK(Persona::LabelFor("fairy") == "Fairy Guide");

    const fs::path legacy = dir / "persona_custom.txt";
    { std::ofstream(legacy) << "You are a pirate."; }
    CHECK(Persona::MigrateLegacyFile(legacy, folder, "My old persona"));
    CHECK_FALSE(fs::exists(legacy));
    CHECK(fs::exists(dir / "persona_custom.txt.bak"));
    CHECK(Persona::CharacterFor("file:My old persona", folder) == "You are a pirate.");
    CHECK_FALSE(Persona::MigrateLegacyFile(legacy, folder, "My old persona"));   // nothing left to move
    fs::remove_all(dir);
}

TEST_CASE("persona voices: presets and persona files") {
    namespace fs = std::filesystem;
    const fs::path folder = fs::temp_directory_path() / "sage_persona_voice_test";
    fs::remove_all(folder);
    fs::create_directories(folder);
    for (const auto& p : Persona::Presets()) CHECK_FALSE(Persona::VoiceHints(p.id, folder).empty());
    CHECK(Persona::VoiceHints("sage", folder) == std::vector<std::string>{ "af_heart", "shimmer", "female" });
    CHECK(Persona::VoiceHints("unknown", folder) == Persona::VoiceHints("sage", folder));
    CHECK(Persona::FindPreset("waifu") != nullptr);
    CHECK(std::string(Persona::FindPreset("system")->character).find("Ding!") != std::string::npos);

    { std::ofstream(folder / "Pirate.txt") << Persona::FileTextFor("You are a pirate.", "", { "am_puck", "ash" }); }
    CHECK(Persona::VoiceHints("file:Pirate", folder) == std::vector<std::string>{ "am_puck", "ash" });
    CHECK(Persona::CharacterFor("file:Pirate", folder) == "You are a pirate.");
    { std::ofstream(folder / "Plain.txt") << Persona::FileTextFor("Plain.", ""); }
    CHECK(Persona::VoiceHints("file:Plain", folder).empty());
    { std::ofstream(folder / "Hand.txt") << "#Voice: male, eleven:abc123\nHi.\n"; }
    CHECK(Persona::VoiceHints("file:Hand", folder) == std::vector<std::string>{ "male", "eleven:abc123" });
    fs::remove_all(folder);
}

TEST_CASE("narration requests are explained in the rules") {
    CHECK(Persona::Build("Sage", "Master", "", "x").find("[Narrate]") != std::string::npos);
}

TEST_CASE("small-model prompt: tool-first, short, persona and bio kept, placeholders filled") {
    const auto full = Persona::Compose(Persona::FindPreset("sage")->character, "Sage", "Master", "", "x");
    const auto small = Persona::ComposeSmall(Persona::FindPreset("sage")->character, "Sage", "Master", "Be brief.", "a small AI",
        "Master's character (notes):\nRace: Redguard");
    CHECK(small.size() < full.size());
    CHECK(small.find("TOOLS FIRST") != std::string::npos);
    CHECK(small.find("run_console_command") != std::string::npos);
    CHECK(small.find("Great Sage") != std::string::npos);
    CHECK(small.find("Be brief.") != std::string::npos);
    CHECK(small.find("Race: Redguard") != std::string::npos);
    CHECK(small.find("you are a small AI") != std::string::npos);
    CHECK(small.find("{CALLME}") == std::string::npos);
    CHECK(small.find("{NAME}") == std::string::npos);
    CHECK(small.find("0A012345") == std::string::npos);
    CHECK(small.find("[Decision]") != std::string::npos);
}
