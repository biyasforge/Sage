#pragma once

// Runs the optional "Built-in AI" (llama.cpp server + one model, installed in Data/SKSE/Plugins/Sage/BuiltinAI)
// in its own hidden process, only on this PC. A crash there never takes Skyrim down; it is stopped with the game.
class BuiltinServer {
public:
    enum class State { Stopped, Loading, Ready, Failed };

    static BuiltinServer& Get() {
        static BuiltinServer s;
        return s;
    }

    std::filesystem::path Folder();
    bool Installed();              // server program and a model file are present
    std::string ModelName();       // model file name, "" if none
    State GetState() const { return _state; }
    std::string LastError();

    // Starts the server if needed and waits until the model is loaded (blocking: call from a worker thread).
    // Returns the base address ("http://127.0.0.1:<port>/v1") or "" with LastError() set.
    std::string EnsureRunning(int a_timeoutSec);
    void Stop();

private:
    std::string StartLocked(int a_timeoutSec);
    bool ProcessAlive();
    void Fail(std::string a_why);

    std::mutex _startLock;   // one start at a time
    std::mutex _lock;        // handles, error, url
    std::atomic<State> _state{ State::Stopped };
    std::atomic<std::uint64_t> _stopGeneration{ 0 };
    void* _process = nullptr;
    void* _job = nullptr;
    std::string _baseUrl;
    std::string _error;
    std::string _outputTail;
};
