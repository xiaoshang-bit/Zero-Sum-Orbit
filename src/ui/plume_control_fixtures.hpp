#pragma once
#include "core/common.hpp"
namespace godot {
class MoonFlightApp;
bool apply_plume_control_fixture(MoonFlightApp&,const std::string&);
moonflight::Json plume_control_preview_self_test(MoonFlightApp*);
}
