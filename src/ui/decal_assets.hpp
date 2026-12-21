#pragma once
#include <godot_cpp/classes/texture2d.hpp>
#include <string>
#include <vector>

namespace godot {
class MoonFlightApp;
const std::vector<std::string>& decal_ids();
String decal_name(const std::string& id);
String decal_style(const std::string& id);
Ref<Texture2D> decal_texture(MoonFlightApp* app,const std::string& id,double pixels=0);
double decal_price(MoonFlightApp* app,const std::string& id,double width);
}
