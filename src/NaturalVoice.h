#pragma once

#include "TtsProtocol.h"
#include "VoiceCatalog.h"

// Natural offline voices: sherpa-onnx (Apache-2.0) with Kokoro or Piper models, loaded from the optional
// "Sage - Natural Voices" download (Data\SKSE\Plugins\Sage\Voices) or from <Sage folder>\voices.
// Runs on the processor, so the graphics card stays free for the game.
namespace NaturalVoice {
    std::vector<std::filesystem::path> SearchFolders();
    bool RuntimeInstalled();                              // sherpa-onnx-c-api.dll found
    std::vector<VoiceCatalog::NaturalModel> Models();      // cached; Rescan() to look again
    void Rescan();

    // Makes speech for one sentence. Keeps the model loaded between calls (loading takes a few seconds).
    // a_cancel: return true to stop early.
    bool Synthesize(const std::string& a_modelName, const std::string& a_speaker, const std::string& a_text, float a_speed, int a_threads,
        TtsProtocol::Pcm& a_out, std::string& a_error, const std::function<bool()>& a_cancel);
    void Unload();
}
