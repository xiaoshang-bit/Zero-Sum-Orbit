#pragma once
#include <string>
namespace godot {
class MoonFlightApp;
// Called only from the development-fixture gate. Owns its final rebuild.
bool apply_airburst_fixture(MoonFlightApp&,const std::string& kind);
}
