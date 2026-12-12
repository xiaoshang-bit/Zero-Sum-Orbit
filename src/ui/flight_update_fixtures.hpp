#pragma once
#include "core/common.hpp"
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp;
bool apply_flight_update_fixture(MoonFlightApp&,const String&);
moonflight::Json flight_update_self_test(MoonFlightApp*);
}
