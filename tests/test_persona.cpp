#include "doctest.h"
#include "Persona.h"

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
