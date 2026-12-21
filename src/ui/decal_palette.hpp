#pragma once
#include <godot_cpp/variant/string.hpp>

namespace godot {
class MoonFlightApp;
class VBoxContainer;
class GridContainer;

void build_decal_library(MoonFlightApp* app,VBoxContainer* list,VBoxContainer* summary);
void build_decal_inspector(MoonFlightApp* app,VBoxContainer* column);
void build_decal_toolbar(MoonFlightApp* app,GridContainer* tools,float width);
void refresh_decal_widgets(MoonFlightApp* app);
void clear_decal_tool(MoonFlightApp* app);
void reset_decal_transform(MoonFlightApp* app);
void close_decal_mode(MoonFlightApp* app);
bool decal_palette_action(MoonFlightApp* app,const String& command);
}
