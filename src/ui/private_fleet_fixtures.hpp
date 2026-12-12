#pragma once
#include "core/simulation.hpp"
namespace godot {
class MoonFlightApp;
bool apply_private_fleet_fixture(MoonFlightApp&,const std::string&);
bool begin_private_fleet_fixture(MoonFlightApp&);
void tick_private_fleet_input(MoonFlightApp&);
moonflight::Json self_test_private_fleet_measurement(MoonFlightApp&);
}
