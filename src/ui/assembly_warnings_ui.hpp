#pragma once
#include "godot/app.hpp"
namespace godot {
void update_blueprint_warnings(MoonFlightApp&);
moonflight::Json blueprint_warnings_ui_self_test(MoonFlightApp*);
bool apply_blueprint_warnings_fixture(MoonFlightApp&,const String&);
}
