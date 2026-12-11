#pragma once

// Voice for Sage: push-to-talk speech recognition (whisper.cpp, runs on this PC, offline)
// and spoken answers (Windows text-to-speech, natural offline voices, or a cloud voice).
namespace Voice {
    void Init();                          // kDataLoaded

    // Microphone (hold the talk key)
    void StartListening();
    void StopListening();                 // transcribes on a worker thread, then calls onTranscript
    bool IsListening();
    void LoadModelAsync();                // load the Whisper model in the background
    std::string ModelStatus();

    // Called with the recognised text (worker thread).
    inline std::function<void(const std::string&)> onTranscript;
    // Called when the microphone starts recording (input thread).
    inline std::function<void()> onListenStart;

    // Whisper model downloads (Settings > Voice input), into <Sage folder>\models
    struct DownloadState {
        std::string file;        // being downloaded, "" = none
        std::uint64_t done = 0;
        std::uint64_t total = 0;
        std::string message;     // result of the last download
    };
    std::filesystem::path ModelsFolder();
    bool ModelInstalled(const std::string& a_file);
    void DownloadModel(const std::string& a_file);   // VoiceCatalog file name; one at a time, in the background
    void CancelDownload();
    DownloadState Download();

    // Text-to-speech. a_force: speak even if "Speak answers" is off (the Test button).
    void Speak(const std::string& a_text, bool a_force = false);
    void StopSpeaking();
    void ApplyVoiceSettings();            // after changing voice / rate / volume
    std::vector<std::string> ListVoices();         // Windows voices
    std::string VoiceOutputStatus();               // last problem of the chosen voice, or "working"

    void Shutdown();
}
