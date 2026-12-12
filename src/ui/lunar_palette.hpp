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
inline constexpr const char* background="#0c141f";
inline constexpr const char* panel="#142639";
inline constexpr const char* panel_glass="#132435f5";
inline constexpr const char* surface="#213d57";
inline constexpr const char* hover="#315c81";
inline constexpr const char* selected="#18558d";
inline constexpr const char* disabled="#182737";
inline constexpr const char* field="#0c1928";
inline constexpr const char* edge="#556f83";
inline constexpr const char* edge_soft="#344d64";
inline constexpr const char* edge_hover="#ffbc6c";
inline constexpr const char* text="#f5ecd6";
inline constexpr const char* text_bright="#fff9ed";
inline constexpr const char* muted="#bbcbd3";
inline constexpr const char* subdued="#8b9fb1";
inline constexpr const char* bone="#f0e3c8";
inline constexpr const char* cream="#ffb356";
inline constexpr const char* selection="#2a67a0";
inline constexpr const char* track="#0a1623";
inline constexpr const char* fill="#f89131";
inline constexpr const char* paper="#f4e6c8";
inline constexpr const char* ink="#101c2c";
inline constexpr const char* vermilion="#bd3722";
inline constexpr const char* orange="#f1862f";
inline constexpr const char* cobalt="#1b528a";
inline constexpr const char* sky="#8ac6ee";
}
