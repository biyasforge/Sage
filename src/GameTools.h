#pragma once

// Sage's "senses": tools Claude can call to look at the running game, plus console commands
// (changes wait for the player's Run/Cancel).
namespace GameTools {
    struct Result {
        std::string text;        // JSON or plain text for Claude
        std::string imageBase64; // optional image (screenshot)
        std::string imageMime;
        bool isError = false;
    };

    struct Tool {
        std::string name;
        std::string description;
        json inputSchema;
        std::function<Result(const json&)> run;   // called on a worker thread
    };

    const std::vector<Tool>& All();
    const Tool* Find(std::string_view a_name);

    // One short line describing the current situation, sent along with each message.
    // Call from a worker thread (it waits for the game thread).
    std::string ContextSnapshot();

    // A console command waiting for the player's Run/Cancel (shown in the chat window).
    struct ConsoleRequest {
        std::uint64_t id = 0;
        std::string command;
        std::string reason;
        std::string target;
    };
    std::optional<ConsoleRequest> PendingConsoleRequest();
    void AnswerConsoleRequest(std::uint64_t a_id, bool a_run);

    // True once a save is loaded (tools return an error before that).
    void SetGameLoaded(bool a_loaded);
    bool IsGameLoaded();
}
