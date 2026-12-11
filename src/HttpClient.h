#pragma once

// A small HTTPS/HTTP client (Windows WinHTTP) for the "Any AI" engine. One call at a time per object;
// Cancel() from another thread aborts the call in progress.
class HttpCall {
public:
    struct Result {
        int status = 0;          // HTTP status, 0 when the server could not be reached
        std::string body;
        std::string error;       // network problem in plain words (empty when an HTTP status was received)
        int retryAfterSec = 0;   // from a Retry-After header, 0 if none
    };

    // POST a JSON body. a_bearer empty = no Authorization header (local models).
    Result PostJson(const std::string& a_url, const std::string& a_body, const std::string& a_bearer, int a_timeoutSec);
    // POST a JSON body with any headers (e.g. "xi-api-key"); the answer may be audio.
    using Headers = std::vector<std::pair<std::string, std::string>>;
    Result PostJsonHeaders(const std::string& a_url, const std::string& a_body, const Headers& a_headers, int a_timeoutSec);
    // Plain GET (health checks).
    Result Get(const std::string& a_url, int a_timeoutSec);
    // Downloads a (large) file: written to <a_file>.part, renamed to a_file when complete.
    // a_progress(received, total) is called from this thread; total is 0 when the server does not say.
    Result Download(const std::string& a_url, const std::filesystem::path& a_file,
        const std::function<void(std::uint64_t, std::uint64_t)>& a_progress, int a_timeoutSec);
    void Cancel();

private:
    Result Send(const wchar_t* a_verb, const std::string& a_url, const std::string& a_body, const Headers& a_headers, bool a_json,
        int a_timeoutSec, std::ostream* a_sink = nullptr, const std::function<void(std::uint64_t, std::uint64_t)>* a_progress = nullptr);

    std::mutex _lock;
    void* _session = nullptr;
    void* _connect = nullptr;
    void* _request = nullptr;
    bool _cancelled = false;
};
