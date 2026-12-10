#include "Input.h"
#include "Config.h"
#include "TypingFilter.h"
#include "UI.h"
#include "Voice.h"

#include <windows.h>

namespace {
    // The game hands each frame's input events to every listener from one call. SKSE Menu Framework,
    // Wheeler and others wrap that same call; the last one installed sees the events first. Sage installs
    // after every plugin has loaded, so while you type in Sage's chat box it can take hotkey presses out
    // before Wheeler (or any other hotkey mod) reacts to them. Text still reaches the box through the
    // separate character events. When you are not typing, the events pass through untouched.
    struct DispatchHook {
        static void Thunk(RE::BSTEventSource<RE::InputEvent*>* a_dispatcher, RE::InputEvent** a_events) {
            if (a_events && *a_events && UI::IsTyping()) Filter(a_events);
            Original(a_dispatcher, a_events);
        }

        static void Filter(RE::InputEvent** a_events) {
            const bool ctrl = (GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0;
            const int chatKey = Config::Get().chatKey;
            RE::InputEvent* prev = nullptr;
            for (auto* e = *a_events; e;) {
                auto* next = e->next;
                bool hide = false;
                if (auto* button = e->AsButtonEvent()) {
                    TypingFilter::Device device = TypingFilter::Device::Other;
                    switch (button->GetDevice()) {
                    case RE::INPUT_DEVICE::kKeyboard: device = TypingFilter::Device::Keyboard; break;
                    case RE::INPUT_DEVICE::kMouse: device = TypingFilter::Device::Mouse; break;
                    case RE::INPUT_DEVICE::kGamepad: device = TypingFilter::Device::Gamepad; break;
                    default: break;
                    }
                    const TypingFilter::Key key{ device, static_cast<int>(button->GetIDCode()), button->IsUp() };
                    hide = TypingFilter::ShouldHide(key, true, ctrl, chatKey);
                }
                if (hide) {
                    if (prev) prev->next = next;
                    else *a_events = next;
                } else {
                    prev = e;
                }
                e = next;
            }
        }

        static inline REL::Relocation<decltype(Thunk)> Original;
    };
}

void Input::InstallTypingGuard() {
    auto& trampoline = SKSE::GetTrampoline();
    REL::Relocation<std::uintptr_t> caller{ REL::RelocationID(67315, 68617) };
    DispatchHook::Original = trampoline.write_call<5>(caller.address() + REL::Relocate(0x7B, 0x7B, 0x81), DispatchHook::Thunk);
    logger::info("Input: typing guard installed (other mods' hotkeys are ignored while you type in the chat box)");
}

void Input::Register() {
    if (auto* mgr = RE::BSInputDeviceManager::GetSingleton()) {
        mgr->AddEventSink(this);
        logger::info("Input: hotkeys registered (chat {}, talk {})", KeyName(Config::Get().chatKey), KeyName(Config::Get().talkKey));
    }
}

std::string Input::KeyName(int a_code) {
    static const std::unordered_map<int, const char*> names = {
        { 0x01, "Esc" }, { 0x0E, "Backspace" }, { 0x0F, "Tab" }, { 0x1C, "Enter" }, { 0x1D, "Left Ctrl" }, { 0x2A, "Left Shift" },
        { 0x36, "Right Shift" }, { 0x38, "Left Alt" }, { 0x39, "Space" }, { 0x3A, "Caps Lock" }, { 0x29, "` / ²" }, { 0x2B, "\\ / *" }, { 0x1A, "[ / ^" }, { 0x1B, "] / $" }, { 0x27, "; / M" }, { 0x28, "' / ù" },
        { 0x3B, "F1" }, { 0x3C, "F2" }, { 0x3D, "F3" }, { 0x3E, "F4" }, { 0x3F, "F5" }, { 0x40, "F6" }, { 0x41, "F7" }, { 0x42, "F8" },
        { 0x43, "F9" }, { 0x44, "F10" }, { 0x57, "F11" }, { 0x58, "F12" }, { 0x9D, "Right Ctrl" }, { 0xB8, "Right Alt" },
        { 0xC7, "Home" }, { 0xC8, "Up" }, { 0xC9, "Page Up" }, { 0xCB, "Left" }, { 0xCD, "Right" }, { 0xCF, "End" }, { 0xD0, "Down" },
        { 0xD1, "Page Down" }, { 0xD2, "Insert" }, { 0xD3, "Delete" },
        { 0x02, "1" }, { 0x03, "2" }, { 0x04, "3" }, { 0x05, "4" }, { 0x06, "5" }, { 0x07, "6" }, { 0x08, "7" }, { 0x09, "8" }, { 0x0A, "9" }, { 0x0B, "0" },
        { 0x10, "Q" }, { 0x11, "W" }, { 0x12, "E" }, { 0x13, "R" }, { 0x14, "T" }, { 0x15, "Y" }, { 0x16, "U" }, { 0x17, "I" }, { 0x18, "O" }, { 0x19, "P" },
        { 0x1E, "A" }, { 0x1F, "S" }, { 0x20, "D" }, { 0x21, "F" }, { 0x22, "G" }, { 0x23, "H" }, { 0x24, "J" }, { 0x25, "K" }, { 0x26, "L" },
        { 0x2C, "Z" }, { 0x2D, "X" }, { 0x2E, "C" }, { 0x2F, "V" }, { 0x30, "B" }, { 0x31, "N" }, { 0x32, "M" },
        { 0x47, "Num 7" }, { 0x48, "Num 8" }, { 0x49, "Num 9" }, { 0x4B, "Num 4" }, { 0x4C, "Num 5" }, { 0x4D, "Num 6" },
        { 0x4F, "Num 1" }, { 0x50, "Num 2" }, { 0x51, "Num 3" }, { 0x52, "Num 0" }, { 0x4E, "Num +" }, { 0x4A, "Num -" }, { 0x37, "Num *" },
        { 256, "Left Mouse" }, { 257, "Right Mouse" }, { 258, "Middle Mouse" }, { 259, "Mouse 4" }, { 260, "Mouse 5" },
    };
    if (a_code <= 0) return "none";
    if (auto it = names.find(a_code); it != names.end()) return it->second;
    return std::format("Key 0x{:02X}", a_code);
}

RE::BSEventNotifyControl Input::ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) {
    if (!a_event) return RE::BSEventNotifyControl::kContinue;
    auto& cfg = Config::Get();
    for (auto* e = *a_event; e; e = e->next) {
        auto* button = e->AsButtonEvent();
        if (!button) continue;
        const auto device = button->GetDevice();
        int code = static_cast<int>(button->GetIDCode());
        if (device == RE::INPUT_DEVICE::kMouse) code += 256;
        else if (device != RE::INPUT_DEVICE::kKeyboard) continue;

        // Settings: "press a key"
        if (auto* target = _captureTarget.load(); target && button->IsDown()) {
            {
                std::lock_guard lock(Config::Lock());
                if (code != 0x01) *target = code;   // Esc cancels
                cfg.Save();
            }
            _captureTarget = nullptr;
            continue;
        }

        // Ignore hotkeys while typing in the console.
        if (auto* ui = RE::UI::GetSingleton(); ui && ui->IsMenuOpen(RE::Console::MENU_NAME)) continue;

        if (code == cfg.chatKey && button->IsDown()) {
            UI::ToggleWindow();
        } else if (code == cfg.talkKey && cfg.voiceInput && !UI::IsTyping()) {
            if (button->IsDown() && !_talkHeld) {
                _talkHeld = true;
                Voice::StartListening();
            } else if (button->IsUp() && _talkHeld) {
                _talkHeld = false;
                Voice::StopListening();
            }
        }
    }
    return RE::BSEventNotifyControl::kContinue;
}
