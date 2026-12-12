#pragma once
#include "godot/app.hpp"
namespace godot {
bool apply_flight_performance_fixture(MoonFlightApp& app,const std::string& command);
void tick_flight_performance_fixture(MoonFlightApp& app);
moonflight::Json flight_performance_report(MoonFlightApp& app);
}
