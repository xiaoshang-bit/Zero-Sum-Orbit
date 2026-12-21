#pragma once
#include "godot/app.hpp"
namespace godot {
void stop_decal_gestures(MoonFlightApp* app);
void clear_decal_pointer(MoonFlightApp* app);
void update_selected_decal(MoonFlightApp* app);
bool handle_decal_adjustment(MoonFlightApp* app,const Ref<InputEvent>& event);
bool decal_canvas_input(MoonFlightApp* app,MoonFlightCanvas* view,const Ref<InputEvent>& event);
void draw_decal_tools(MoonFlightApp* app,MoonFlightCanvas* view,moonflight::Vec2d center);
void reset_decal_selection(MoonFlightApp* app);
bool decal_shortcut(MoonFlightApp* app,const String& command);
}
