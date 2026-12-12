#pragma once
#include <string>
namespace godot {
class MoonFlightApp;class MoonFlightCanvas;
// Development fixture gate and dispatch live in performance_fixtures.cpp.
bool apply_projectile_contact_fixture(MoonFlightApp&,const std::string& kind);
void observe_live_optics_fixture(MoonFlightApp&,MoonFlightCanvas&);
}
