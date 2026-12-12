#pragma once
#include "godot/app.hpp"
namespace godot {
bool apply_hull_fragment_performance_fixture(MoonFlightApp&,const std::string&);
bool tick_hull_fragment_performance_fixture(MoonFlightApp&);
moonflight::Json hull_fragment_performance_report(MoonFlightApp&);
}
