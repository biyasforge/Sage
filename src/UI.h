#pragma once

#include "SKSEMenuFramework.h"

// Chat window and settings page (SKSE Menu Framework).
namespace UI {
    void Register();
    void ToggleWindow();
    bool IsWindowOpen();
    bool IsTyping();   // the chat input box has keyboard focus

    void __stdcall RenderWindow();
    void __stdcall RenderSettings();
}
