#pragma once
#include "lunar_palette.hpp"

#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace godot::workshop {

// Keep the dense instrument rows at their original type size while using
// the application's common button, field and popup states.
inline void compact_theme(Control* app, Control* page) {
    Ref<Theme> theme = app->get_theme()->duplicate(false);
    theme->set_default_font_size(12);
    page->set_theme(theme);
}

inline void draw_moon_seal(Control* seal) {
    const Vector2 center(18, 18);
    const Color stone = Color::html(lunar_palette::bone);
    const Color maria = Color::html(lunar_palette::subdued);
    const Color orbit = Color(.57,.56,.53,.59);
    seal->draw_arc(center, 16, .38f, 5.92f, 48, orbit, 1, true);
    seal->draw_circle(center, 10, stone, true, -1, true);
    seal->draw_circle(center + Vector2(-3, 2), 3.4f, maria, true, -1, true);
    seal->draw_circle(center + Vector2(1, 5), 2, maria, true, -1, true);
    seal->draw_circle(center + Vector2(4, -4), 1.8f, maria, true, -1, true);
    seal->draw_circle(center + Vector2(16, 0), 1.8f, Color::html(lunar_palette::cream), true, -1, true);
}

inline void moon_seal(Control* parent, Vector2 position) {
    auto* seal = memnew(Control);
    parent->add_child(seal);
    seal->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    seal->set_position(position);
    seal->set_size({36, 36});
    seal->connect("draw", callable_mp_static(&draw_moon_seal).bind(seal));
}
}
