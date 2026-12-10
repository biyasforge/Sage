#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include "doctest.h"
#include "TypingFilter.h"

using TypingFilter::Device;
using TypingFilter::Key;
using TypingFilter::ShouldHide;

namespace {
    constexpr int kChatKey = 0x1B;  // "$" on AZERTY
    Key Press(int code, Device d = Device::Keyboard) { return { d, code, false }; }
    Key Release(int code, Device d = Device::Keyboard) { return { d, code, true }; }
}

TEST_CASE("nothing is hidden when the player is not typing in Sage") {
    CHECK_FALSE(ShouldHide(Press(0x3A), false, false, kChatKey));   // CapsLock (Wheeler's default key)
    CHECK_FALSE(ShouldHide(Press(0x11), false, false, kChatKey));   // W
    CHECK_FALSE(ShouldHide(Press(0x3B), false, false, kChatKey));   // F1
}

TEST_CASE("while typing, hotkey presses are hidden from other mods") {
    CHECK(ShouldHide(Press(0x3A), true, false, kChatKey));   // CapsLock
    CHECK(ShouldHide(Press(0x11), true, false, kChatKey));   // W
    CHECK(ShouldHide(Press(0x10), true, false, kChatKey));   // Q / A
    CHECK(ShouldHide(Press(0x39), true, false, kChatKey));   // Space (its character still arrives separately)
    CHECK(ShouldHide(Press(0x3B), true, false, kChatKey));   // F1
    CHECK(ShouldHide(Press(0x02), true, false, kChatKey));   // 1
}

TEST_CASE("while typing, editing keys still reach the text box") {
    for (int code : { 0x01, 0x0E, 0x0F, 0x1C, 0x9C, 0x1D, 0x9D, 0x2A, 0x36, 0x38, 0xB8,
                      0xC7, 0xC8, 0xC9, 0xCB, 0xCD, 0xCF, 0xD0, 0xD1, 0xD2, 0xD3 }) {
        CAPTURE(code);
        CHECK_FALSE(ShouldHide(Press(code), true, false, kChatKey));
    }
}

TEST_CASE("while typing, Ctrl shortcuts keep working") {
    CHECK_FALSE(ShouldHide(Press(0x2F), true, true, kChatKey));   // Ctrl+V
    CHECK_FALSE(ShouldHide(Press(0x1E), true, true, kChatKey));   // Ctrl+A / Ctrl+Q
    CHECK_FALSE(ShouldHide(Press(0x2C), true, true, kChatKey));   // Ctrl+Z / Ctrl+W
}

TEST_CASE("key releases are never hidden, so a held key cannot get stuck") {
    CHECK_FALSE(ShouldHide(Release(0x11), true, false, kChatKey));
    CHECK_FALSE(ShouldHide(Release(0x3A), true, false, kChatKey));
}

TEST_CASE("Sage's own chat key still reaches Sage so it can close the window") {
    CHECK_FALSE(ShouldHide(Press(kChatKey), true, false, kChatKey));
    CHECK_FALSE(ShouldHide(Press(0x2F), true, false, 0x2F));   // chat key rebound to V
}

TEST_CASE("mouse and gamepad are never touched") {
    CHECK_FALSE(ShouldHide(Press(0, Device::Mouse), true, false, kChatKey));
    CHECK_FALSE(ShouldHide(Press(0x1000, Device::Gamepad), true, false, kChatKey));
    CHECK_FALSE(ShouldHide(Press(5, Device::Other), true, false, kChatKey));
}
