#pragma once
#include "godot/app.hpp"
namespace godot {
moonflight::Json assembly_palette_ui_self_test(MoonFlightApp*);
bool apply_assembly_palette_fixture(MoonFlightApp&,const String&);
moonflight::Json assembly_palette_capture_state(MoonFlightApp*);
}
