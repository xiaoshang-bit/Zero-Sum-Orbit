#pragma once
#include "core/laser_geometry.hpp"
#include "ntr_visuals.hpp"
namespace godot {
std::vector<NtrVisualTriangle> laser_visual_triangles(const moonflight::Json&,bool detail,moonflight::LaserLayer);
// vec4 mf_laser_finish(int material,float axial,vec2 cylinder,float slope_angle)
// uses cylinder=(local y,-4+normal.y), slope_angle=atan(normal.x/normal.z).
// Materials 38 and 39 carry source-over glass/highlight alpha.
std::string laser_material_shader_source();
moonflight::Json laser_visual_self_test();
}
