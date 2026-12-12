#pragma once
#include "core/common.hpp"
#include <godot_cpp/variant/string.hpp>
namespace godot {
String lunar_directory(bool blueprint);
String lunar_slot_path(bool blueprint,int index);
String lunar_quick_path();
moonflight::Json read_lunar_document(const String& path);
void write_lunar_slot(bool blueprint,int index,const String& name,const moonflight::Json& payload);
void write_lunar_quick(const moonflight::Json& payload);
}
