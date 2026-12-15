#include "doctest.h"
#include "Character.h"
#include "Persona.h"

#include <filesystem>
#include <fstream>

namespace {
    std::filesystem::path TempFolder(const char* a_name) {
        auto p = std::filesystem::temp_directory_path() / a_name;
        std::filesystem::remove_all(p);
        std::filesystem::create_directories(p);
        return p;
    }
}

TEST_CASE("character bio: one file per character name, safe file names") {
    CHECK(Character::FileStem("Salim") == "Salim");
    CHECK(Character::FileStem("  Ulfric/Storm:cloak? ") == "UlfricStormcloak");
    CHECK(Character::FileStem("...") == "");
    CHECK(Character::FileStem("README") == "README_");
    CHECK(Character::FileFor("x", "").empty());
}

TEST_CASE("character bio: save, load, notes ignored, empty template counts as no bio") {
    const auto dir = TempFolder("sage_char_test");
    CHECK(Character::Load(dir, "Salim").empty());
    CHECK(Character::Save(dir, "Salim", Character::Template()));
    CHECK(Character::Load(dir, "Salim").empty());   // the untouched template is not a bio
    CHECK(Character::Save(dir, "Salim", "# a note\nRace: Redguard\nSecret: necromancy"));
    const auto bio = Character::Load(dir, "Salim");
    CHECK(bio.find("Redguard") != std::string::npos);
    CHECK(bio.find("a note") == std::string::npos);
    CHECK(bio.find('\r') == std::string::npos);
    CHECK(Character::ListFiles(dir) == std::vector<std::string>{ "Salim" });
    CHECK(Character::Load(dir, "Lydia").empty());
    std::filesystem::remove_all(dir);
}

TEST_CASE("character bio: presets are complete and look like the template") {
    CHECK(Character::Presets().size() >= 8);
    for (const auto& p : Character::Presets()) {
        CAPTURE(p.id);
        const std::string t = p.text;
        CHECK(t.find("Principles") != std::string::npos);
        CHECK(t.find("Quest decisions") != std::string::npos);
        CHECK(Character::FindPreset(p.id) == &p);
    }
}

TEST_CASE("character bio: prompt section, cut for small models, empty when no bio") {
    CHECK(Character::PromptSection("   ", 100).empty());
    const auto s = Character::PromptSection("Race: Redguard", 1000);
    CHECK(s.find("Race: Redguard") != std::string::npos);
    CHECK(s.find("{CALLME}") != std::string::npos);
    const auto cut = Character::PromptSection(std::string(500, 'a'), 100);
    CHECK(cut.find("[...]") != std::string::npos);
    CHECK(cut.find(std::string(101, 'a')) == std::string::npos);
}

TEST_CASE("persona: the bio section goes between the character and the rules, placeholders filled") {
    const auto p = Persona::Compose("Calm advisor.", "Sage", "Master", "", "x", Character::PromptSection("Race: Redguard", 1000));
    const auto bio = p.find("Race: Redguard");
    CHECK(bio != std::string::npos);
    CHECK(bio > p.find("Calm advisor."));
    CHECK(bio < p.find("How you speak:"));
    CHECK(p.find("Master's character") != std::string::npos);
    CHECK(p.find("{CALLME}") == std::string::npos);
    CHECK(p.find("[Decision]") != std::string::npos);
}

TEST_CASE("decision helper: only real quest choices") {
    using O = Character::Option;
    CHECK_FALSE(Character::IsQuestChoice({}));
    CHECK_FALSE(Character::IsQuestChoice({ O{ "Spare him", "Paarthurnax", true } }));   // one option is not a choice
    CHECK_FALSE(Character::IsQuestChoice({ O{ "What do you have for sale?", "", false }, O{ "Goodbye", "", false } }));
    CHECK(Character::IsQuestChoice({ O{ "I won't kill him.", "Paarthurnax", true }, O{ "Goodbye", "", false } }));
    CHECK(Character::IsStoryQuestType(1));
    CHECK_FALSE(Character::IsStoryQuestType(0));
    CHECK_FALSE(Character::IsStoryQuestType(6));
}

TEST_CASE("decision helper: request lists the options and the quest") {
    using O = Character::Option;
    const std::vector<O> opts{ O{ "I won't kill him.", "Paarthurnax", true }, O{ "Fine, I'll do it.", "Paarthurnax", true }, O{ " ", "", false } };
    const auto r = Character::DecisionRequest("Delphine", opts);
    CHECK(r.rfind("[Decision] Delphine (quest: Paarthurnax)", 0) == 0);
    CHECK(r.find("1. I won't kill him.") != std::string::npos);
    CHECK(r.find("2. Fine, I'll do it.") != std::string::npos);
    CHECK(r.find("3.") == std::string::npos);
    CHECK(Character::ChoiceKey("Delphine", opts) != Character::ChoiceKey("Esbern", opts));
}
