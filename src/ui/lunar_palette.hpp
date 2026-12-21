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
// The game has one UI tree. Resolve the active colors on the UI thread,
// including for controls built after a settings change (dialogs, HUD, etc).
struct Palette {
    bool sun;
    const char* background;
    const char* panel;
    const char* panel_glass;
    const char* surface;
    const char* hover;
    const char* selected;
    const char* disabled;
    const char* field;
    const char* edge;
    const char* edge_soft;
    const char* edge_hover;
    const char* text;
    const char* text_bright;
    const char* muted;
    const char* subdued;
    const char* bone;
    const char* cream;
    const char* selection;
    const char* track;
    const char* fill;
};
constexpr Palette scheme(bool sun) {
    return {sun,
        sun ? "#d5d4be" : "#121212",  // background
        sun ? "#f0f0e8" : "#1b1b1a",  // panel
        sun ? "#f0f0e8f5" : "#1b1b1aee",  // panel_glass
        sun ? "#d5d4be" : "#262625",  // surface
        sun ? "#fffdf5" : "#343432",  // hover
        sun ? "#ec6856" : "#44433f",  // selected
        sun ? "#dcdcca" : "#1e1e1d",  // disabled
        sun ? "#fffef6" : "#151514",  // field
        sun ? "#254e62" : "#595955",  // edge
        sun ? "#acb8b1" : "#3c3c39",  // edge_soft
        sun ? "#143f54" : "#aaa79f",  // edge_hover
        sun ? "#131819" : "#f1eee7",  // text
        sun ? "#0c2029" : "#fffaf0",  // text_bright
        sun ? "#435861" : "#b8b5ae",  // muted
        sun ? "#626e6e" : "#84827d",  // subdued
        sun ? "#194858" : "#e5dfd2",  // bone
        sun ? "#194858" : "#d7cfbd",  // cream
        sun ? "#e8b297" : "#605e57",  // selection
        sun ? "#c7cec5" : "#20201f",  // track
        sun ? "#254e62" : "#c5c0b4",  // fill
    };
}
inline Palette active=scheme(false);
inline bool second_sun() { return active.sun; }
inline void select(bool sun) { active=scheme(sun); }

// References keep existing call sites bound to the live theme.
inline const auto& background=active.background;
inline const auto& panel=active.panel;
inline const auto& panel_glass=active.panel_glass;
inline const auto& surface=active.surface;
inline const auto& hover=active.hover;
inline const auto& selected=active.selected;
inline const auto& disabled=active.disabled;
inline const auto& field=active.field;
inline const auto& edge=active.edge;
inline const auto& edge_soft=active.edge_soft;
inline const auto& edge_hover=active.edge_hover;
inline const auto& text=active.text;
inline const auto& text_bright=active.text_bright;
inline const auto& muted=active.muted;
inline const auto& subdued=active.subdued;
inline const auto& bone=active.bone;
inline const auto& cream=active.cream;
inline const auto& selection=active.selection;
inline const auto& track=active.track;
inline const auto& fill=active.fill;
}
