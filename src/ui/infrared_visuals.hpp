#pragma once
#include "core/infrared_geometry.hpp"
#include "ntr_visuals.hpp"
#include <godot_cpp/variant/transform2d.hpp>
namespace godot {
std::vector<NtrVisualTriangle> infrared_visual_triangles(const moonflight::Json&,bool detail,moonflight::InfraredLayer);
std::vector<NtrVisualTriangle> posed_infrared_visual_triangles(const moonflight::Json&,bool detail,double aim);
Transform2D infrared_visual_transform(const moonflight::Json&,moonflight::InfraredLayer,double aim);
std::string infrared_geometry_cache_key(const moonflight::Json&,bool detail);
std::string infrared_material_shader_source();
moonflight::Json infrared_visual_self_test();
moonflight::Json infrared_visual_cache_self_test();
}
