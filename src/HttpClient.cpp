#include "HttpClient.h"

#include <windows.h>
#include <winhttp.h>

namespace {
    std::wstring Widen(const std::string& s) {
        if (s.empty()) return {};
        const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
        std::wstring w(static_cast<std::size_t>(n), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
        return w;
    }

    std::string NetworkError(DWORD a_code, const std::string& a_url) {
        const bool local = a_url.find("://localhost") != std::string::npos || a_url.find("://127.0.0.1") != std::string::npos;
        switch (a_code) {
        case ERROR_WINHTTP_CANNOT_CONNECT:
        case ERROR_WINHTTP_CONNECTION_ERROR:
            return local ? "Could not reach the local AI. Is Ollama or LM Studio running, with its server started?"
                         : "Could not connect to the AI service. Check your internet connection and the address in Settings > AI.";
        case ERROR_WINHTTP_NAME_NOT_RESOLVED:
            return "The AI service address was not found. Check the address in Settings > AI and your internet connection.";
        case ERROR_WINHTTP_TIMEOUT:
            return "The AI took too long to answer. Try again, or try a smaller/faster model.";
        case ERROR_WINHTTP_SECURE_FAILURE:
            return "The secure connection to the AI service failed (certificate problem).";
        case ERROR_WINHTTP_OPERATION_CANCELLED:
            return "Cancelled.";
        default:
            return std::format("Network error {} while talking to the AI service.", a_code);
        }
    }
}

HttpCall::Result HttpCall::PostJson(const std::string& a_url, const std::string& a_body, const std::string& a_bearer, int a_timeoutSec) {
    return Send(L"POST", a_url, a_body, a_bearer, a_timeoutSec);
}

HttpCall::Result HttpCall::Get(const std::string& a_url, int a_timeoutSec) { return Send(L"GET", a_url, {}, {}, a_timeoutSec); }

HttpCall::Result HttpCall::Send(const wchar_t* a_verb, const std::string& a_url, const std::string& a_body, const std::string& a_bearer,
    int a_timeoutSec) {
    Result res;
    const std::wstring url = Widen(a_url);
    URL_COMPONENTS parts{};
    parts.dwStructSize = sizeof(parts);
    wchar_t host[256]{};
    wchar_t path[2048]{};
    parts.lpszHostName = host;
    parts.dwHostNameLength = static_cast<DWORD>(std::size(host));
    parts.lpszUrlPath = path;
    parts.dwUrlPathLength = static_cast<DWORD>(std::size(path));
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &parts)) {
        res.error = "The AI address in Settings > AI is not a valid web address.";
        return res;
    }
    const bool secure = parts.nScheme == INTERNET_SCHEME_HTTPS;

    {
        std::lock_guard l(_lock);
        _cancelled = false;
        _session = WinHttpOpen(L"Sage-Skyrim/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (!_session)
            _session = WinHttpOpen(L"Sage-Skyrim/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
        if (_session) {
            const int ms = std::max(5, a_timeoutSec) * 1000;
            WinHttpSetTimeouts(_session, 10000, 10000, 30000, ms);
            _connect = WinHttpConnect(_session, host, parts.nPort, 0);
        }
        if (_connect)
            _request = WinHttpOpenRequest(_connect, a_verb, path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                secure ? WINHTTP_FLAG_SECURE : 0);
    }

    auto cleanup = [this] {
        std::lock_guard l(_lock);
        if (_request) WinHttpCloseHandle(_request);
        if (_connect) WinHttpCloseHandle(_connect);
        if (_session) WinHttpCloseHandle(_session);
        _request = _connect = _session = nullptr;
    };

    HINTERNET request = nullptr;
    {
        std::lock_guard l(_lock);
        request = _request;
    }
    if (!request) {
        res.error = NetworkError(GetLastError(), a_url);
        cleanup();
        return res;
    }

    std::wstring headers = a_body.empty() ? L"Accept: application/json\r\n" : L"Content-Type: application/json\r\nAccept: application/json\r\n";
    if (!a_bearer.empty()) headers += L"Authorization: Bearer " + Widen(a_bearer) + L"\r\n";

    BOOL ok = WinHttpSendRequest(request, headers.c_str(), static_cast<DWORD>(headers.size()),
        a_body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(a_body.data()), static_cast<DWORD>(a_body.size()),
        static_cast<DWORD>(a_body.size()), 0);
    if (ok) ok = WinHttpReceiveResponse(request, nullptr);
    if (!ok) {
        const DWORD err = GetLastError();
        bool cancelled = false;
        {
            std::lock_guard l(_lock);
            cancelled = _cancelled;
        }
        res.error = cancelled ? std::string("Cancelled.") : NetworkError(err, a_url);
        cleanup();
        return res;
    }

    auto wasCancelled = [this] {
        std::lock_guard l(_lock);
        return _cancelled;
    };
    if (wasCancelled()) {
        res.error = "Cancelled.";
        cleanup();
        return res;
    }

    DWORD status = 0;
    DWORD size = sizeof(status);
    WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &size,
        WINHTTP_NO_HEADER_INDEX);
    res.status = static_cast<int>(status);

    wchar_t retry[32]{};
    DWORD retrySize = sizeof(retry);
    if (WinHttpQueryHeaders(request, WINHTTP_QUERY_RETRY_AFTER, WINHTTP_HEADER_NAME_BY_INDEX, retry, &retrySize, WINHTTP_NO_HEADER_INDEX))
        res.retryAfterSec = std::max(0, _wtoi(retry));

    for (;;) {
        if (wasCancelled()) {
            res.error = "Cancelled.";
            res.status = 0;
            break;
        }
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(request, &avail)) {
            res.error = NetworkError(GetLastError(), a_url);
            res.status = 0;
            break;
        }
        if (avail == 0) break;
        std::string chunk(avail, '\0');
        DWORD read = 0;
        if (!WinHttpReadData(request, chunk.data(), avail, &read)) {
            res.error = NetworkError(GetLastError(), a_url);
            res.status = 0;
            break;
        }
        chunk.resize(read);
        res.body += chunk;
        if (res.body.size() > 16u * 1024u * 1024u) break;   // nobody needs a 16 MB answer
    }
    cleanup();
    return res;
}

void HttpCall::Cancel() {
    std::lock_guard l(_lock);
    _cancelled = true;
    // Closing the handles makes the blocking WinHTTP call return at once with "operation cancelled".
    if (_request) {
        WinHttpCloseHandle(_request);
        _request = nullptr;
    }
}
