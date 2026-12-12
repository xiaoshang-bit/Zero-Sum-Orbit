#pragma once
#include "godot/app.hpp"
namespace godot {
moonflight::Json flight_engine_operating_status(const MoonFlightApp&);
void update_flight_engine_status(MoonFlightApp&);
}
