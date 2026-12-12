#pragma once
#include <godot_cpp/variant/color.hpp>

// UI surfaces only. Vessel materials, celestial textures, sensor channels and
// faction/temperature/warning colors keep their independent physical meanings.
namespace godot::lunar_palette {
// Palette constants are used before GDExtension bindings are initialized.
// Decode ASCII directly: Color::html would construct a Godot String during
// DLL loading and call an engine function pointer which is not available yet.
constexpr unsigned hex_digit(char digit) {
    return digit>='0'&&digit<='9'?unsigned(digit-'0'):
        digit>='a'&&digit<='f'?unsigned(digit-'a'+10):
        digit>='A'&&digit<='F'?unsigned(digit-'A'+10):0;
}
constexpr float hex_channel(const char* pair) {
    return float(16*hex_digit(pair[0])+hex_digit(pair[1]))/255.f;
}
constexpr Color color(const char* hex) {
    return Color(hex_channel(hex+1),hex_channel(hex+3),hex_channel(hex+5),hex[7]?hex_channel(hex+7):1.f);
}
inline constexpr const char* background="#121212";
inline constexpr const char* panel="#1b1b1a";
inline constexpr const char* panel_glass="#1b1b1aee";
inline constexpr const char* surface="#262625";
inline constexpr const char* hover="#343432";
inline constexpr const char* selected="#44433f";
inline constexpr const char* disabled="#1e1e1d";
inline constexpr const char* field="#151514";
inline constexpr const char* edge="#595955";
inline constexpr const char* edge_soft="#3c3c39";
inline constexpr const char* edge_hover="#aaa79f";
inline constexpr const char* text="#f1eee7";
inline constexpr const char* text_bright="#fffaf0";
inline constexpr const char* muted="#b8b5ae";
inline constexpr const char* subdued="#84827d";
inline constexpr const char* bone="#e5dfd2";
inline constexpr const char* cream="#d7cfbd";
inline constexpr const char* selection="#605e57";
inline constexpr const char* track="#20201f";
inline constexpr const char* fill="#c5c0b4";
}
