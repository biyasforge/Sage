#pragma once

// Small Windows helpers for starting helper programs (used by the Codex engine).
namespace WinUtil {
    std::wstring Widen(const std::string& a_s);
    std::string Narrow(const std::wstring& a_w);
    std::wstring QuoteArg(const std::wstring& a_arg);   // as CommandLineToArgvW / the C runtime parse it
    std::wstring EnvVar(const wchar_t* a_name);
    std::wstring SearchPathFor(const wchar_t* a_file);   // "" if not on PATH
    bool FileExists(const std::filesystem::path& a_path);
    void OpenInShell(const std::filesystem::path& a_path);   // opens a folder in Explorer or a file in its usual app
}
