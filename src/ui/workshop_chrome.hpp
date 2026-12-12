#pragma once
#include "atomic_print.hpp"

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

inline void draw_insignia(Control* seal) {
    atomic_print::insignia(seal,{18,18},16,lunar_palette::color(lunar_palette::vermilion),lunar_palette::color(lunar_palette::ink));
}

inline void insignia(Control* parent, Vector2 position) {
    auto* seal = memnew(Control);
    parent->add_child(seal);
    seal->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    seal->set_position(position);
    seal->set_size({36, 36});
    seal->connect("draw", callable_mp_static(&draw_insignia).bind(seal));
}
}
