#pragma once

// A tiny MCP (Model Context Protocol) server on 127.0.0.1 that exposes GameTools to Claude Code.
// Only this PC can reach it, and the URL contains a random secret.
class McpServer {
public:
    static McpServer& Get() {
        static McpServer s;
        return s;
    }

    bool Start();
    std::string Url() const { return _url; }
    bool Running() const { return _running; }

    // Called (from server threads) when Claude uses a tool, for the status line.
    std::function<void(const std::string& toolName)> onToolCall;

private:
    void AcceptLoop();
    void HandleConnection(std::uintptr_t a_socket);
    std::string HandleRpcBody(const std::string& a_body, bool& a_onlyNotifications);
    json HandleRequest(const json& a_msg);

    std::uintptr_t _listen = ~static_cast<std::uintptr_t>(0);
    std::string _token;
    std::string _url;
    std::atomic<bool> _running{ false };
};
