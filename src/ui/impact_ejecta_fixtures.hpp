#pragma once
#include <string>

namespace godot {
class MoonFlightApp;
// Invoke only behind the development-fixture gate. Performs its own rebuild.
bool apply_impact_ejecta_fixture(MoonFlightApp&,const std::string& kind);
}
