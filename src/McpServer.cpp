#include "McpServer.h"
#include "Config.h"
#include "GameTools.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <random>

namespace {
    constexpr const char* kServerInstructions =
        "Read-only senses for the player's running Skyrim game. Use them to check facts before answering questions about "
        "the player's situation, surroundings, gear, spells, quests or the mods they have installed.";

    std::string RandomToken() {
        std::random_device rd;
        std::string t;
        for (int i = 0; i < 4; ++i) t += std::format("{:08x}", rd());
        return t;
    }

    std::string LowerAscii(std::string s) {
        for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return s;
    }

    bool SendAll(SOCKET s, const std::string& data) {
        std::size_t sent = 0;
        while (sent < data.size()) {
            const int n = send(s, data.data() + sent, static_cast<int>(std::min<std::size_t>(data.size() - sent, 1 << 20)), 0);
            if (n <= 0) return false;
            sent += static_cast<std::size_t>(n);
        }
        return true;
    }

    std::string HttpResponse(int a_code, const char* a_reason, const std::string& a_body, const char* a_type = "application/json", const std::string& a_extraHeaders = {}) {
        std::string r = std::format("HTTP/1.1 {} {}\r\nContent-Length: {}\r\nConnection: keep-alive\r\n", a_code, a_reason, a_body.size());
        if (!a_body.empty()) r += std::format("Content-Type: {}\r\n", a_type);
        r += a_extraHeaders;
        r += "\r\n";
        r += a_body;
        return r;
    }

    json RpcError(const json& a_id, int a_code, const std::string& a_msg) {
        return { { "jsonrpc", "2.0" }, { "id", a_id }, { "error", { { "code", a_code }, { "message", a_msg } } } };
    }

    json RpcResult(const json& a_id, json a_result) {
        return { { "jsonrpc", "2.0" }, { "id", a_id }, { "result", std::move(a_result) } };
    }
}

bool McpServer::Start() {
    if (_running) return true;
    WSADATA wsa{};
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
        logger::error("McpServer: WSAStartup failed");
        return false;
    }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) {
        logger::error("McpServer: socket failed ({})", WSAGetLastError());
        return false;
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);   // only this PC
    addr.sin_port = 0;                               // any free port
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(s, 16) != 0) {
        logger::error("McpServer: bind/listen failed ({})", WSAGetLastError());
        closesocket(s);
        return false;
    }
    int len = sizeof(addr);
    getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
    const int port = ntohs(addr.sin_port);

    _listen = static_cast<std::uintptr_t>(s);
    _token = RandomToken();
    _url = std::format("http://127.0.0.1:{}/mcp/{}", port, _token);
    _running = true;
    std::thread([this] { AcceptLoop(); }).detach();
    logger::info("McpServer: listening on 127.0.0.1:{}", port);
    return true;
}

void McpServer::AcceptLoop() {
    const auto listenSock = static_cast<SOCKET>(_listen);
    while (_running) {
        SOCKET c = accept(listenSock, nullptr, nullptr);
        if (c == INVALID_SOCKET) {
            std::this_thread::sleep_for(50ms);
            continue;
        }
        std::thread([this, c] { HandleConnection(static_cast<std::uintptr_t>(c)); }).detach();
    }
}

void McpServer::HandleConnection(std::uintptr_t a_socket) {
    const auto s = static_cast<SOCKET>(a_socket);
    DWORD timeout = 120000;   // idle keep-alive connections close after 2 minutes
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));

    std::string buffer;
    char chunk[8192];
    auto readMore = [&]() -> bool {
        const int n = recv(s, chunk, sizeof(chunk), 0);
        if (n <= 0) return false;
        buffer.append(chunk, static_cast<std::size_t>(n));
        return true;
    };

    while (_running) {
        // ---- headers
        std::size_t headerEnd;
        while ((headerEnd = buffer.find("\r\n\r\n")) == std::string::npos) {
            if (buffer.size() > 64 * 1024 || !readMore()) {
                closesocket(s);
                return;
            }
        }
        const std::string head = buffer.substr(0, headerEnd);
        buffer.erase(0, headerEnd + 4);

        std::string method, path;
        std::size_t contentLength = 0;
        bool chunked = false;
        {
            std::size_t lineEnd = head.find("\r\n");
            const std::string requestLine = head.substr(0, lineEnd);
            const auto sp1 = requestLine.find(' ');
            const auto sp2 = requestLine.find(' ', sp1 + 1);
            if (sp1 == std::string::npos || sp2 == std::string::npos) {
                closesocket(s);
                return;
            }
            method = requestLine.substr(0, sp1);
            path = requestLine.substr(sp1 + 1, sp2 - sp1 - 1);
            std::size_t pos = (lineEnd == std::string::npos) ? head.size() : lineEnd + 2;
            while (pos < head.size()) {
                std::size_t e = head.find("\r\n", pos);
                if (e == std::string::npos) e = head.size();
                const std::string line = head.substr(pos, e - pos);
                pos = e + 2;
                const auto colon = line.find(':');
                if (colon == std::string::npos) continue;
                const std::string key = LowerAscii(line.substr(0, colon));
                std::string value = line.substr(colon + 1);
                while (!value.empty() && value.front() == ' ') value.erase(value.begin());
                if (key == "content-length") contentLength = static_cast<std::size_t>(std::strtoull(value.c_str(), nullptr, 10));
                else if (key == "transfer-encoding" && LowerAscii(value).find("chunked") != std::string::npos) chunked = true;
            }
        }

        // ---- body
        std::string body;
        if (chunked) {
            while (true) {
                std::size_t le;
                while ((le = buffer.find("\r\n")) == std::string::npos)
                    if (!readMore()) { closesocket(s); return; }
                const std::size_t size = std::strtoull(buffer.substr(0, le).c_str(), nullptr, 16);
                buffer.erase(0, le + 2);
                while (buffer.size() < size + 2)
                    if (!readMore()) { closesocket(s); return; }
                body.append(buffer, 0, size);
                buffer.erase(0, size + 2);
                if (size == 0) break;
            }
        } else {
            if (contentLength > 32 * 1024 * 1024) { closesocket(s); return; }
            while (buffer.size() < contentLength)
                if (!readMore()) { closesocket(s); return; }
            body = buffer.substr(0, contentLength);
            buffer.erase(0, contentLength);
        }

        // ---- route
        const std::string expected = "/mcp/" + _token;
        std::string response;
        if (path != expected && !path.starts_with(expected + "?")) {
            response = HttpResponse(404, "Not Found", "{}");
        } else if (method == "POST") {
            bool onlyNotifications = false;
            std::string out = HandleRpcBody(body, onlyNotifications);
            response = onlyNotifications ? HttpResponse(202, "Accepted", "") : HttpResponse(200, "OK", out);
        } else if (method == "GET") {
            response = HttpResponse(405, "Method Not Allowed", "", "text/plain", "Allow: POST, DELETE\r\n");
        } else if (method == "DELETE") {
            response = HttpResponse(200, "OK", "");
        } else {
            response = HttpResponse(405, "Method Not Allowed", "", "text/plain", "Allow: POST, DELETE\r\n");
        }
        if (!SendAll(s, response)) break;
    }
    closesocket(s);
}

std::string McpServer::HandleRpcBody(const std::string& a_body, bool& a_onlyNotifications) {
    json parsed = json::parse(a_body, nullptr, false);
    if (parsed.is_discarded()) {
        a_onlyNotifications = false;
        return RpcError(nullptr, -32700, "Parse error").dump();
    }
    auto handleOne = [&](const json& m, json& out) -> bool {   // true if there is a response
        if (!m.is_object() || !m.contains("method")) return false;
        if (!m.contains("id")) return false;   // notification
        out = HandleRequest(m);
        return true;
    };
    if (parsed.is_array()) {
        json results = json::array();
        for (auto& m : parsed) {
            json r;
            if (handleOne(m, r)) results.push_back(std::move(r));
        }
        a_onlyNotifications = results.empty();
        return results.dump(-1, ' ', false, json::error_handler_t::replace);
    }
    json r;
    a_onlyNotifications = !handleOne(parsed, r);
    return a_onlyNotifications ? std::string() : r.dump(-1, ' ', false, json::error_handler_t::replace);
}

json McpServer::HandleRequest(const json& a_msg) {
    const json id = a_msg.value("id", json());
    const std::string method = a_msg.value("method", std::string());
    const json params = a_msg.value("params", json::object());

    if (method == "initialize") {
        std::string version = params.value("protocolVersion", std::string("2025-06-18"));
        return RpcResult(id, {
            { "protocolVersion", version },
            { "capabilities", { { "tools", { { "listChanged", false } } } } },
            { "serverInfo", { { "name", "sage" }, { "version", "1.0.0" } } },
            { "instructions", kServerInstructions } });
    }
    if (method == "ping") return RpcResult(id, json::object());
    if (method == "tools/list") {
        json tools = json::array();
        for (auto& t : GameTools::All()) {
            if (t.name == "look_at_screen" && !Config::Get().allowScreenshots) continue;
            tools.push_back({ { "name", t.name }, { "description", t.description }, { "inputSchema", t.inputSchema },
                              { "annotations", { { "readOnlyHint", true } } } });
        }
        return RpcResult(id, { { "tools", tools } });
    }
    if (method == "tools/call") {
        const std::string name = params.value("name", std::string());
        const json args = params.value("arguments", json::object());
        const auto* tool = GameTools::Find(name);
        if (!tool) return RpcError(id, -32602, "Unknown tool: " + name);
        if (onToolCall) onToolCall(name);
        if (Config::Get().debugLog) logger::info("McpServer: tool {} {}", name, args.dump());
        GameTools::Result r;
        try {
            r = tool->run(args);
        } catch (const std::exception& e) {
            r = { std::string("Tool failed: ") + e.what(), {}, {}, true };
        }
        json content = json::array();
        content.push_back({ { "type", "text" }, { "text", r.text } });
        if (!r.imageBase64.empty())
            content.push_back({ { "type", "image" }, { "data", r.imageBase64 }, { "mimeType", r.imageMime } });
        return RpcResult(id, { { "content", content }, { "isError", r.isError } });
    }
    return RpcError(id, -32601, "Method not found: " + method);
}
