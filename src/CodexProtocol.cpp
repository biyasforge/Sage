#include "CodexProtocol.h"

#include <nlohmann/json.hpp>

namespace {
    std::string FindString(const nlohmann::json& a_j, const char* a_key, int a_depth = 0) {
        if (a_depth > 4) return {};
        if (a_j.is_object()) {
            if (auto it = a_j.find(a_key); it != a_j.end() && it->is_string() && !it->get<std::string>().empty()) return it->get<std::string>();
            for (const auto& [k, v] : a_j.items())
                if (auto s = FindString(v, a_key, a_depth + 1); !s.empty()) return s;
        }
        return {};
    }

    nlohmann::json Parse(const std::string& a_line) {
        try {
            return nlohmann::json::parse(a_line);
        } catch (...) {
            return nullptr;
        }
    }
}

std::vector<std::string> CodexProtocol::BuildArgs(const std::string& a_mcpUrl, const std::string& a_model, const std::string& a_workDir,
    const std::string& a_answerFile, const std::string& a_sessionId) {
    // Every option belongs to 'codex exec' and goes before 'resume': the resume subcommand only
    // accepts the session id and the prompt, and rejects options such as --sandbox after it.
    std::vector<std::string> a{ "exec", "--json", "--skip-git-repo-check", "--sandbox", "read-only", "-C", a_workDir, "-o",
        a_answerFile, "-c", "mcp_servers.sage.url=\"" + a_mcpUrl + "\"" };
    if (!a_model.empty()) {
        a.push_back("-m");
        a.push_back(a_model);
    }
    if (!a_sessionId.empty()) {
        a.push_back("resume");
        a.push_back(a_sessionId);
    }
    a.push_back("-");
    return a;
}

std::string CodexProtocol::SessionIdFromEvent(const std::string& a_jsonLine) {
    const auto j = Parse(a_jsonLine);
    if (!j.is_object()) return {};
    if (auto s = FindString(j, "thread_id"); !s.empty()) return s;
    return FindString(j, "session_id");
}

std::string CodexProtocol::ErrorFromEvent(const std::string& a_jsonLine) {
    const auto j = Parse(a_jsonLine);
    if (!j.is_object()) return {};
    const std::string type = j.contains("type") && j["type"].is_string() ? j["type"].get<std::string>() : std::string();
    if (type.find("error") == std::string::npos && type.find("failed") == std::string::npos) return {};
    if (auto m = FindString(j, "message"); !m.empty()) return m;
    return type;
}
