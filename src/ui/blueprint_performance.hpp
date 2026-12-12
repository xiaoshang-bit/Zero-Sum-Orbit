#pragma once
#include "godot/app.hpp"
namespace godot {
bool apply_blueprint_performance_fixture(MoonFlightApp&,const std::string&);
void tick_blueprint_performance_fixture(MoonFlightApp&);
moonflight::Json blueprint_performance_report(MoonFlightApp&);
}
