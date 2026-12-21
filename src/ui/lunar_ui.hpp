#pragma once
#include "core/common.hpp"
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/theme.hpp>
namespace godot {
moonflight::Json verify_lunar_motion(Control* app);
class MoonFlightApp;
void apply_ui_style(MoonFlightApp* app,bool second_sun);
void apply_lunar_glass(Control* panel);
void present_lunar_page(Control* app,Control* screen,const String& page,const String& section);
}
