#pragma once
#include "core/common.hpp"
#include <godot_cpp/variant/string.hpp>
namespace godot {
class MoonFlightApp;class Control;class Button;class InputEvent;
Button* armor_material_button(MoonFlightApp*,Control*,String origin,int64_t layer,const std::string& current,const std::string& part_id,String name);
void open_armor_material_picker(MoonFlightApp*,String origin,int64_t layer,String part_id);
void close_armor_material_picker(MoonFlightApp*);
void rebuild_armor_material_picker(MoonFlightApp*);
bool armor_material_picker_open(MoonFlightApp*);
moonflight::Json armor_material_picker_self_test(MoonFlightApp*);
bool apply_armor_material_fixture(MoonFlightApp&,const std::string&);
}
