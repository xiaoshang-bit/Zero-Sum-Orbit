#pragma once
#include "core/common.hpp"
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp;class MoonFlightCanvas;
moonflight::Json reference_plume_self_test();
void clear_reference_plume_visual_cache();
bool apply_reference_plume_fixture(MoonFlightApp&,const std::string&);
bool draw_reference_plume_fixture(MoonFlightApp&,MoonFlightCanvas*,const String&);
}
