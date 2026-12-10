#pragma once

// The conversation shown in the chat window (thread-safe), saved to chat_history.jsonl.
class Chat {
public:
    enum class Role { Player, Sage, System };

    struct Message {
        Role role;
        std::string text;
        std::string time;    // real-world time "20:51"
        bool voice = false;  // player message came from the microphone
    };

    static Chat& Get() {
        static Chat c;
        return c;
    }

    void LoadHistory();                       // last messages from disk
    void Add(Role a_role, std::string a_text, bool a_voice = false);
    void Clear();                             // also clears the saved history
    std::vector<Message> Snapshot();
    std::uint64_t Version() const { return _version; }

    // Status line under the chat ("Thinking...", "Listening...").
    void SetStatus(std::string a_status);
    std::string Status();

    // Called after a System message is added (errors, warnings), e.g. to show it on the HUD.
    std::function<void(const std::string&)> onSystemMessage;

private:
    std::mutex _lock;
    std::vector<Message> _messages;
    std::string _status;
    std::atomic<std::uint64_t> _version{ 0 };
    static constexpr std::size_t kMaxShown = 300;
};
