#pragma once

#include <filesystem>
#include <string>

// Sage's personality and rules, shared by every AI engine. No game headers (unit-tested).
namespace Persona {
    // a_ai: how Sage names itself if asked ("Claude, made by Anthropic", "an OpenAI model through Codex", ...).
    std::string Build(const std::string& a_name, const std::string& a_callMe, const std::string& a_extraStyle, const std::string& a_ai);

    // A player-written persona_custom.txt replaces the built-in persona completely.
    std::string WithCustomOverride(const std::string& a_built, const std::filesystem::path& a_customFile);
}
