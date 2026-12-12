#pragma once
#include "core/common.hpp"
namespace godot {
class MoonFlightApp;
void update_radar_audio(MoonFlightApp* app, double real_dt);
void clear_radar_audio(MoonFlightApp* app);
void reset_radar_audio(MoonFlightApp* app);
}
