#pragma once
#include "radar_scope_model.hpp"
namespace godot {
class MoonFlightApp;
class String;
// All scope drawing and popup anchoring use this same cached display frame.
const moonflight::radar_scope::Frame& radar_scope_frame(MoonFlightApp*);
moonflight::Json radar_scope_diagnostics(MoonFlightApp*);
void reset_radar_scope_state(MoonFlightApp*);
String radar_distance_caption(MoonFlightApp*,double distance_km);
}
