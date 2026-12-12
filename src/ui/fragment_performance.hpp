#pragma once
#include "godot/app.hpp"
namespace godot {
bool apply_fragment_performance_fixture(MoonFlightApp&,const std::string&);
void tick_fragment_performance_fixture(MoonFlightApp&);
moonflight::Json fragment_performance_report(MoonFlightApp&);
}
