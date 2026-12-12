#pragma once
#include "godot/app.hpp"
namespace godot {
bool apply_hardware_fixture(MoonFlightApp&,const String&);
moonflight::Json hardware_ui_self_test(MoonFlightApp*);
}
