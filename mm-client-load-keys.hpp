#pragma once

#include <ncursesw/curses.h>
#include <cstring>

namespace mm_client_load {
enum class Key { None, CpuUp, CpuDown, RamUp, RamDown };
// ncurses permits application-defined key codes above KEY_MAX. Normalize
// xterm-compatible modifier sequences even if TERM lacks extended kUP/kDN.
constexpr int kShiftUp = KEY_MAX + 101;
constexpr int kShiftDown = KEY_MAX + 102;
constexpr int kCtrlUp = KEY_MAX + 103;
constexpr int kCtrlDown = KEY_MAX + 104;

inline void register_keys() {
    define_key("\033[1;2A", kShiftUp);
    define_key("\033[1;2B", kShiftDown);
    define_key("\033[1;5A", kCtrlUp);
    define_key("\033[1;5B", kCtrlDown);
}

inline Key decode_key(int result, wint_t key) {
    if (result != KEY_CODE_YES) return Key::None;
    switch (key) {
    case kShiftUp: case KEY_SR: return Key::CpuUp;
    case kShiftDown: case KEY_SF: return Key::CpuDown;
    case kCtrlUp: return Key::RamUp;
    case kCtrlDown: return Key::RamDown;
    default: break;
    }
    // Other terminals can expose the same keys via extended terminfo names.
    const char *name = keyname(static_cast<int>(key));
    if (!name) return Key::None;
    if (!std::strcmp(name,"kUP") || !std::strcmp(name,"kUP2")) return Key::CpuUp;
    if (!std::strcmp(name,"kDN") || !std::strcmp(name,"kDN2")) return Key::CpuDown;
    if (!std::strcmp(name,"kUP5")) return Key::RamUp;
    if (!std::strcmp(name,"kDN5")) return Key::RamDown;
    return Key::None;
}
} // namespace mm_client_load
