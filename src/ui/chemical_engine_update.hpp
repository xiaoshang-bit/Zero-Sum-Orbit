#pragma once
#include "godot/app.hpp"
namespace godot {
bool apply_chemical_engine_fixture(MoonFlightApp&,const String&);
moonflight::Json chemical_engine_update_self_test(MoonFlightApp*);
}
