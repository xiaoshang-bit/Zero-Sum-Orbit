#pragma once
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp;
void designer_begin_image_import(MoonFlightApp* app,bool create_node=false);
// Returns false for file actions belonging to another page. Errors propagate to
// the existing FileDialog error handler; no success is reported for a failed export.
bool designer_export_asset(MoonFlightApp* app,const String& action,const String& path);
}
