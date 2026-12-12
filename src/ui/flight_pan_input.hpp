#pragma once
#include "godot/app.hpp"
namespace godot {
void begin_flight_pan(MoonFlightApp&,MoonFlightCanvas*);
bool handle_flight_pan_input(MoonFlightApp&,const Ref<InputEvent>&);
void cancel_flight_pan(MoonFlightApp&);
}
