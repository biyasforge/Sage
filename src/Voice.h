#pragma once

// Voice for Sage: push-to-talk speech recognition (whisper.cpp, runs on this PC, offline)
// and spoken answers (Windows text-to-speech).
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

    // Text-to-speech
    void Speak(const std::string& a_text);
    void StopSpeaking();
    void ApplyVoiceSettings();            // after changing voice / rate / volume
    std::vector<std::string> ListVoices();

    void Shutdown();
}
