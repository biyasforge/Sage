#include "Chat.h"
#include "Config.h"

namespace {
    std::filesystem::path HistoryPath() { return Config::SageFolder() / "chat_history.jsonl"; }

    std::string NowClock() {
        const auto now = std::chrono::system_clock::now();
        const std::time_t t = std::chrono::system_clock::to_time_t(now);
        std::tm tm{};
        localtime_s(&tm, &t);
        return std::format("{:02}:{:02}", tm.tm_hour, tm.tm_min);
    }

    const char* RoleName(Chat::Role r) {
        switch (r) {
        case Chat::Role::Player: return "player";
        case Chat::Role::Sage: return "sage";
        default: return "system";
        }
    }

    Chat::Role RoleFrom(const std::string& s) {
        if (s == "player") return Chat::Role::Player;
        if (s == "sage") return Chat::Role::Sage;
        return Chat::Role::System;
    }
}

void Chat::LoadHistory() {
    std::ifstream in(HistoryPath(), std::ios::binary);
    if (!in) return;
    std::deque<Message> last;
    std::string line;
    while (std::getline(in, line)) {
        auto j = json::parse(line, nullptr, false);
        if (j.is_discarded() || !j.is_object()) continue;
        Message m{ RoleFrom(j.value("role", std::string())), j.value("text", std::string()), j.value("time", std::string()), j.value("voice", false) };
        if (m.role == Role::System) continue;
        last.push_back(std::move(m));
        if (last.size() > 60) last.pop_front();
    }
    std::lock_guard l(_lock);
    _messages.assign(last.begin(), last.end());
    ++_version;
}

void Chat::Add(Role a_role, std::string a_text, bool a_voice) {
    Message m{ a_role, std::move(a_text), NowClock(), a_voice };
    const std::string text = m.text;
    if (a_role == Role::System) logger::info("Shown to the player: {}", text);   // so Sage.log explains what went wrong
    {
        std::lock_guard l(_lock);
        if (a_role != Role::System) {
            json j{ { "role", RoleName(a_role) }, { "text", m.text }, { "time", m.time }, { "voice", a_voice } };
            std::ofstream out(HistoryPath(), std::ios::binary | std::ios::app);
            if (out) out << j.dump(-1, ' ', false, json::error_handler_t::replace) << '\n';
        }
        _messages.push_back(std::move(m));
        if (_messages.size() > kMaxShown) _messages.erase(_messages.begin(), _messages.begin() + (_messages.size() - kMaxShown));
        ++_version;
    }
    if (a_role == Role::System && onSystemMessage) onSystemMessage(text);
}

void Chat::Clear() {
    {
        std::lock_guard l(_lock);
        _messages.clear();
        ++_version;
    }
    std::lock_guard l(_lock);
    std::error_code ec;
    const auto p = HistoryPath();
    if (std::filesystem::exists(p, ec)) {
        auto backup = p;
        backup.replace_extension(".previous.jsonl");
        std::filesystem::rename(p, backup, ec);   // keep one old conversation, just in case
    }
}

std::vector<Chat::Message> Chat::Snapshot() {
    std::lock_guard l(_lock);
    return _messages;
}

void Chat::SetStatus(std::string a_status) {
    std::lock_guard l(_lock);
    _status = std::move(a_status);
    ++_version;
}

std::string Chat::Status() {
    std::lock_guard l(_lock);
    return _status;
}
