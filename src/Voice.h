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

    // Whisper models (Settings > Voice input): the user puts them in <Sage folder>\models
    std::filesystem::path ModelsFolder();
    bool ModelInstalled(const std::string& a_file);

    // Text-to-speech. a_force: speak even if "Speak answers" is off (the Test button).
    void Speak(const std::string& a_text, bool a_force = false);
    void StopSpeaking();
    void ApplyVoiceSettings();            // after changing voice / rate / volume
    std::vector<std::string> ListVoices();         // Windows voices
    std::string VoiceOutputStatus();               // last problem of the chosen voice, or "working"

    void Shutdown();
}
