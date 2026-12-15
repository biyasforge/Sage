#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

// The OpenAI-compatible chat format used by the "Any AI" engine (OpenAI, Gemini, Mistral, Groq, OpenRouter,
// Ollama, LM Studio...). Pure logic, no game or network code, so it is unit-tested on its own.
namespace ApiProtocol {

    struct Preset {
        std::string name;
        std::string baseUrl;   // ends before /chat/completions; empty for Custom
        bool needsKey;
    };
    const std::vector<Preset>& Presets();
    const Preset* FindPreset(const std::string& a_name);

    struct ToolSpec {
        std::string name;
        std::string description;
        nlohmann::json schema;
    };

    // One message of the conversation. role: system | user | assistant | tool.
    struct Turn {
        std::string role;
        std::string text;
        nlohmann::json toolCalls;     // assistant turn that asked for tools: the provider's tool_calls array
        std::string toolCallId;       // tool turn: which call this result answers
        std::string imageDataUrl;     // user turn with a picture ("data:image/jpeg;base64,...")
    };

    // a_extra: provider-specific fields merged into the request body (e.g. turning a model's thinking mode off).
    nlohmann::json BuildRequest(const std::string& a_model, const std::vector<Turn>& a_turns, const std::vector<ToolSpec>& a_tools,
        bool a_vision, const nlohmann::json& a_extra = nlohmann::json());

    struct Reply {
        struct Call {
            std::string id;
            std::string name;
            nlohmann::json args;   // always an object
            bool argsValid = true;
        };
        std::string text;
        std::vector<Call> calls;
        nlohmann::json assistantToolCalls;   // to store in the assistant turn (ids filled in)
    };
    std::optional<Reply> ParseReply(const std::string& a_body, std::string& a_error);

    // A short explanation for the player, from an HTTP error.
    std::string ErrorText(int a_status, const std::string& a_body, const std::string& a_provider);

    // The provider refused because the model cannot use tools.
    bool IsToolRejection(int a_status, const std::string& a_body);

    // Keeps the system turn and the newest exchanges that fit a_budgetChars (the newest exchange is always kept).
    // An exchange is a user turn and everything after it up to the next user turn, so tool calls and their
    // results always stay together.
    std::vector<Turn> Trim(const std::vector<Turn>& a_history, std::size_t a_budgetChars);

    std::string Clip(const std::string& a_text, std::size_t a_max);

    // ---- help for small local models

    // The reply says it is about to do something ("I will scan your inventory", "Let me check...",
    // "[Scanning...]") instead of doing it. Small models often stop there without calling a tool.
    bool PromisesAction(const std::string& a_text);
    // The player's message asks about the game itself (items, spells, quests, stats, the place, people...):
    // an answer to it without any tool call is a guess.
    bool AsksAboutGame(const std::string& a_userText);
    // The message Sage sends back when a small model answered without the tool it needed.
    std::string ToolNudge();
    // Removes a copied "[Context: ...]" / "[Typed]" header that small models sometimes repeat at the start.
    std::string StripEcho(const std::string& a_text);
    // A past user turn without its "[Context: ...]" line (only the newest question keeps it).
    std::string WithoutContext(const std::string& a_userText);
}
