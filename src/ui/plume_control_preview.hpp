#pragma once
#include "core/simulation.hpp"
#include <optional>
namespace godot {
class MoonFlightApp;
// A value is the current paused-control preview's jets (possibly empty).
// No value means render the actual integrated snapshot. These queries do not
// advance time, consume stores or rewrite last delivered forces/jet telemetry.
std::optional<moonflight::Json> paused_main_exhaust_preview(const MoonFlightApp&,const moonflight::Ship&);
std::optional<double> paused_kkv_exhaust_preview(const MoonFlightApp&,const moonflight::Json&);
}
