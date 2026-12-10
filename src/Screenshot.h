#pragma once

// Captures the game's screen as a JPEG (base64) so Sage can "see" what the player sees.
namespace Screenshot {
    void Install();   // hooks the swap chain's Present; call once at kDataLoaded
    bool CaptureJpegBase64(int a_maxWidth, std::string& a_outBase64, std::string& a_error);   // any thread except the game's main thread
}
