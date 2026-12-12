#pragma once
#include "godot/app.hpp"
namespace godot {
void build_armor_frame_controls(MoonFlightApp&,Control*,const moonflight::Json&);
bool armor_frame_action(MoonFlightApp&,const String&);
bool armor_frame_numeric(MoonFlightApp&,double,const String&);
bool armor_frame_option(MoonFlightApp&,int64_t,const String&);
bool armor_frame_canvas_input(MoonFlightApp&,MoonFlightCanvas*,const Ref<InputEvent>&);
// True when an explicitly selected frame station handled the shared Delete action.
bool armor_frame_delete_selection(MoonFlightApp&);
void armor_frame_clear_node_selection(MoonFlightApp&);
void draw_armor_frame_handles(MoonFlightApp&,MoonFlightCanvas*);
}
