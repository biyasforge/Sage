#pragma once

// Hotkeys: open/close the chat window, hold-to-talk, and "press a key" capture for settings.
class Input : public RE::BSTEventSink<RE::InputEvent*> {
public:
    static Input& Get() {
        static Input i;
        return i;
    }

    void Register();

    // While the chat box has focus, hides hotkey presses from other mods (Wheeler, etc.). Call once, after
    // every plugin has loaded (kDataLoaded), so Sage sees input events before the other hooks do.
    static void InstallTypingGuard();

    // Settings page: the next key pressed is stored into *a_target.
    void CaptureNextKey(int* a_target) { _captureTarget = a_target; }
    bool Capturing() const { return _captureTarget != nullptr; }

    static std::string KeyName(int a_code);

    RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override;

private:
    std::atomic<int*> _captureTarget{ nullptr };
    bool _talkHeld = false;
};
