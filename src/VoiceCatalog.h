#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

// What players can download for Sage's voice, with honest size / speed / quality notes,
// and how Sage recognises a "natural voice" model folder. No game headers (unit-tested).
namespace VoiceCatalog {
    // ---- Voice input: Whisper speech-recognition models (whisper.cpp ggml files)
    struct WhisperModel {
        const char* file;        // in <Sage folder>\models
        const char* label;
        int sizeMb;
        const char* notes;       // speed and quality, in plain words
        bool recommended;
    };
    const std::vector<WhisperModel>& WhisperModels();
    const WhisperModel* FindWhisperModel(const std::string& a_file);
    std::string WhisperUrl(const std::string& a_file);   // Hugging Face download address

    // ---- Voice output: natural offline voices (sherpa-onnx with Kokoro or Piper models)
    enum class NaturalKind { None, Kokoro, Piper };

    struct NaturalModel {
        NaturalKind kind = NaturalKind::None;
        std::filesystem::path folder;
        std::filesystem::path model;      // the .onnx file
        std::filesystem::path voices;     // Kokoro: voices.bin
        std::filesystem::path tokens;     // tokens.txt
        std::filesystem::path dataDir;    // espeak-ng-data (may be empty)
        std::string lexicons;             // Kokoro 1.x: comma-separated lexicon files
        std::vector<std::string> speakers;
        std::string Name() const;         // folder name
        std::string Describe() const;     // kind and number of voices, for Settings
    };

    // Looks at a folder and tells what model it holds (kind None if it is not a usable voice model).
    NaturalModel DetectNaturalModel(const std::filesystem::path& a_folder);
    // Speaker names: speakers.txt in the folder (one name per line) if present, else the known Kokoro
    // voice lists (matched by the size of voices.bin), else "Voice 1", "Voice 2", ...
    std::vector<std::string> SpeakerNames(const NaturalModel& a_model, int a_countHint);
    // Kokoro 1.x language for a voice name such as "ff_siwis" (French); "" = English (the lexicons handle it).
    std::string KokoroLanguage(const std::string& a_speaker);
    // A friendlier label for a Kokoro voice ("af_heart" -> "af_heart (US English, female)").
    std::string SpeakerLabel(const std::string& a_speaker);
}
