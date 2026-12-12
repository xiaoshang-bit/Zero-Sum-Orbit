#pragma once
#include "core/kkv_geometry.hpp"
#include "ntr_visuals.hpp"
#include <godot_cpp/variant/vector2.hpp>
namespace godot {
class MoonFlightApp;class MoonFlightCanvas;
std::vector<NtrVisualTriangle> kkv_surface_triangles(const moonflight::KkvVisualGeometry&);
std::string kkv_material_shader_source();
bool draw_kkv_projectile(MoonFlightApp&,MoonFlightCanvas*,const moonflight::Json&,Vector2,double);
moonflight::Json kkv_visual_self_test();
void clear_kkv_visual_cache();
}
