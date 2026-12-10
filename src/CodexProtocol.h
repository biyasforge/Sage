#pragma once

#include <string>
#include <vector>

// How Sage drives OpenAI's Codex CLI ("ChatGPT" engine). Pure logic, unit-tested on its own.
namespace CodexProtocol {
    // Arguments after the codex executable. The player's question is written to Codex's standard input
    // (the final "-"), never put on the command line: npm installs Codex as a .cmd file, and Windows'
    // command interpreter would misread characters such as & | % ^ in a question.
    // a_sessionId empty = new conversation, else "exec resume <id>".
    std::vector<std::string> BuildArgs(const std::string& a_mcpUrl, const std::string& a_model, const std::string& a_workDir,
        const std::string& a_answerFile, const std::string& a_sessionId);

    // The conversation id in one line of Codex's JSON output (any "thread_id" or "session_id"), or "".
    std::string SessionIdFromEvent(const std::string& a_jsonLine);

    // The error message of an error or failure event, or "".
    std::string ErrorFromEvent(const std::string& a_jsonLine);
}
