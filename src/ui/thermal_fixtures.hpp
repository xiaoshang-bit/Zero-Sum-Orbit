#pragma once
#include "core/common.hpp"
#include <string>
namespace godot {
class MoonFlightApp;
bool apply_thermal_fixture(MoonFlightApp&,const std::string&);
moonflight::Json weapon_thermal_visual_self_test();
}
