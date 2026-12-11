#include "WinUtil.h"

#include <windows.h>
#include <shellapi.h>

std::wstring WinUtil::Widen(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string WinUtil::Narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::wstring WinUtil::QuoteArg(const std::wstring& a) {
    if (!a.empty() && a.find_first_of(L" \t\n\v\"") == std::wstring::npos) return a;
    std::wstring r = L"\"";
    for (auto it = a.begin();; ++it) {
        std::size_t backslashes = 0;
        while (it != a.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == a.end()) {
            r.append(backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            r.append(backslashes * 2 + 1, L'\\');
            r.push_back(*it);
        } else {
            r.append(backslashes, L'\\');
            r.push_back(*it);
        }
    }
    r.push_back(L'"');
    return r;
}

std::wstring WinUtil::EnvVar(const wchar_t* a_name) {
    std::wstring buf(32768, L'\0');
    const DWORD n = GetEnvironmentVariableW(a_name, buf.data(), 32768);
    return (n > 0 && n < 32768) ? buf.substr(0, n) : std::wstring();
}

std::wstring WinUtil::SearchPathFor(const wchar_t* a_file) {
    wchar_t buf[MAX_PATH * 4]{};
    const DWORD n = SearchPathW(nullptr, a_file, nullptr, static_cast<DWORD>(std::size(buf)), buf, nullptr);
    return (n > 0 && n < std::size(buf)) ? std::wstring(buf, n) : std::wstring();
}

bool WinUtil::FileExists(const std::filesystem::path& p) {
    std::error_code ec;
    return std::filesystem::is_regular_file(p, ec);
}

void WinUtil::OpenInShell(const std::filesystem::path& a_path) {
    ShellExecuteW(nullptr, L"open", a_path.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}
