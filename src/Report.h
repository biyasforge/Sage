#pragma once

#include <string>
#include <vector>

// Text helpers for the "Copy problem report" button. No game headers (unit-tested).
namespace Report {
    // Hides what must never be pasted on a forum: API keys ("sk-...", "Bearer ...", "xi-api-key: ..."),
    // long secret-looking tokens, and the Windows user name in paths (C:\Users\<name>\ -> C:\Users\<you>\).
    std::string Redact(const std::string& a_text);
    // The last a_count lines of a text.
    std::string LastLines(const std::string& a_text, std::size_t a_count);
    // "key: value" lines, aligned, for the report header.
    std::string Table(const std::vector<std::pair<std::string, std::string>>& a_rows);
}
