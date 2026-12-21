#pragma once
#include "core/common.hpp"

namespace godot {
class MoonFlightApp;
class Control;

// One live, bounded forecast is shared without copying its sampled states.
// The reference stays valid until clear/app teardown; later calls may refresh
// its contents. Copy only when an independent historical snapshot is required.
const moonflight::Json& navigation_lunar_preview(MoonFlightApp*,bool force=false,bool wait_for_result=false);
// Small node/budget view, without numerical/display point arrays.
const moonflight::Json& navigation_maneuver_summary(MoonFlightApp*,bool force=false);
const moonflight::Json& navigation_burn_preview(MoonFlightApp*);
void clear_lunar_navigation_preview(MoonFlightApp*);
void build_lunar_navigation_controls(MoonFlightApp*,Control* parent);
void update_lunar_navigation_controls(MoonFlightApp*);
}
