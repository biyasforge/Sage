#pragma once

// While the player types in Sage's chat box, key presses that would trigger other mods' hotkeys
// (Wheeler, etc.) are taken out of the game's input stream. The typed text still arrives, because
// SKSE Menu Framework reads letters from separate character events, not from these key presses.
// No game headers here, so the rule is unit-tested on its own (tests/test_typing_filter.cpp).
namespace TypingFilter {

    enum class Device { Keyboard, Mouse, Gamepad, Other };

    struct Key {
        Device device;
        int code;        // DirectInput scan code for the keyboard
        bool released;   // key going up
    };

    // Keys the text box needs as key presses: Esc, Backspace, Tab, Enter (both), Ctrl, Shift, Alt (both),
    // Home, arrows, Page Up/Down, End, Insert, Delete.
    inline bool IsEditKey(int a_code) {
        switch (a_code) {
        case 0x01: case 0x0E: case 0x0F: case 0x1C: case 0x9C:
        case 0x1D: case 0x9D: case 0x2A: case 0x36: case 0x38: case 0xB8:
        case 0xC7: case 0xC8: case 0xC9: case 0xCB: case 0xCD: case 0xCF: case 0xD0: case 0xD1: case 0xD2: case 0xD3:
            return true;
        default:
            return false;
        }
    }

    inline bool ShouldHide(const Key& a_key, bool a_typing, bool a_ctrlHeld, int a_chatKey) {
        if (!a_typing) return false;
        if (a_key.device != Device::Keyboard) return false;   // mouse and gamepad untouched
        if (a_key.released) return false;                    // a held key can never get stuck
        if (a_key.code == a_chatKey) return false;           // Sage's own key still closes the window
        if (a_ctrlHeld) return false;                        // Ctrl+A/C/V/X/Z
        return !IsEditKey(a_key.code);
    }
}
