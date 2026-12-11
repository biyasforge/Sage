#include "Report.h"

#include <algorithm>
#include <cctype>

namespace {
    bool IsTokenChar(char c) {
        const auto u = static_cast<unsigned char>(c);
        return std::isalnum(u) || c == '-' || c == '_' || c == '.' || c == '+' || c == '/' || c == '=';
    }

    std::string LowerAscii(std::string s) {
        std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        return s;
    }

    // Replaces the token that starts at a_pos (up to the next non-token character).
    std::size_t HideToken(std::string& a_s, std::size_t a_pos) {
        std::size_t end = a_pos;
        while (end < a_s.size() && IsTokenChar(a_s[end])) ++end;
        if (end == a_pos) return a_pos;
        a_s.replace(a_pos, end - a_pos, "[hidden]");
        return a_pos + 8;
    }

    // Hides the value after every "marker" (case-insensitive), skipping spaces, ':' '=' and quotes.
    void HideAfter(std::string& a_s, const std::string& a_marker) {
        std::size_t pos = 0;
        for (;;) {
            const std::string lower = LowerAscii(a_s);
            pos = lower.find(a_marker, pos);
            if (pos == std::string::npos) return;
            std::size_t v = pos + a_marker.size();
            while (v < a_s.size() && (a_s[v] == ' ' || a_s[v] == ':' || a_s[v] == '=' || a_s[v] == '"' || a_s[v] == '\'')) ++v;
            pos = HideToken(a_s, v);
            if (pos == v) pos = v + 1;
        }
    }
}

std::string Report::Redact(const std::string& a_text) {
    std::string s = a_text;
    HideAfter(s, "bearer ");
    HideAfter(s, "xi-api-key");
    HideAfter(s, "api_key");
    HideAfter(s, "apikey");
    HideAfter(s, "sapikeyprotected");
    HideAfter(s, "keyprotected");

    // Keys with a known prefix, and any other long unbroken token (32+ letters/digits, at least one digit).
    std::string out;
    out.reserve(s.size());
    std::size_t i = 0;
    while (i < s.size()) {
        if (!IsTokenChar(s[i])) {
            out.push_back(s[i++]);
            continue;
        }
        std::size_t end = i;
        while (end < s.size() && IsTokenChar(s[end])) ++end;
        const std::string token = s.substr(i, end - i);
        const bool keyPrefix = token.rfind("sk-", 0) == 0 || token.rfind("sk_", 0) == 0 || token.rfind("AIza", 0) == 0 ||
                               token.rfind("gsk_", 0) == 0 || token.rfind("xai-", 0) == 0;
        std::size_t alnum = 0, digits = 0;
        for (const char c : token) {
            if (std::isalnum(static_cast<unsigned char>(c))) ++alnum;
            if (std::isdigit(static_cast<unsigned char>(c))) ++digits;
        }
        const bool looksSecret = alnum >= 32 && digits > 0 && token.find('/') == std::string::npos && token.find('.') == std::string::npos;
        out += (keyPrefix && token.size() >= 12) || looksSecret ? std::string("[hidden]") : token;
        i = end;
    }

    // C:\Users\<name>\ and C:/Users/<name>/
    for (const char* marker : { "\\users\\", "/users/" }) {
        std::size_t pos = 0;
        for (;;) {
            pos = LowerAscii(out).find(marker, pos);
            if (pos == std::string::npos) break;
            const std::size_t start = pos + 7;
            const char sep = marker[0];
            const std::size_t end = out.find(sep, start);
            if (end == std::string::npos || end == start) {
                pos = start;
                continue;
            }
            out.replace(start, end - start, "<you>");
            pos = start + 5;
        }
    }
    return out;
}

std::string Report::LastLines(const std::string& a_text, std::size_t a_count) {
    if (a_count == 0) return {};
    std::size_t lines = 0;
    std::size_t pos = a_text.size();
    if (pos > 0 && a_text[pos - 1] == '\n') --pos;   // ignore the final line break
    while (pos > 0) {
        --pos;
        if (a_text[pos] == '\n' && ++lines == a_count) return a_text.substr(pos + 1);
    }
    return a_text;
}

std::string Report::Table(const std::vector<std::pair<std::string, std::string>>& a_rows) {
    std::size_t width = 0;
    for (const auto& [k, v] : a_rows) width = std::max(width, k.size());
    std::string out;
    for (const auto& [k, v] : a_rows) out += k + ": " + std::string(width - k.size(), ' ') + v + "\n";
    return out;
}
