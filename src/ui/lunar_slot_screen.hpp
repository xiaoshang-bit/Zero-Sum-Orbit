#pragma once
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp;
void build_lunar_slot_screen(MoonFlightApp&,bool saving);
bool lunar_slot_action(MoonFlightApp&,String cmd);
}
