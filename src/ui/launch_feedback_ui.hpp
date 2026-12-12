#pragma once
#include "godot/app.hpp"
namespace godot {
moonflight::Json launch_feedback_ui_self_test(MoonFlightApp*);
bool apply_launch_feedback_fixture(MoonFlightApp&,const String&);
}
