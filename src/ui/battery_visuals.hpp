#pragma once
#include "core/battery_geometry.hpp"
#include "ntr_visuals.hpp"
namespace godot {
// The shared indexed cache owns the GPU object. These builders are stateless.
std::vector<NtrVisualTriangle> battery_visual_triangles(const moonflight::Json&,bool detail);
std::string battery_material_shader_source();
moonflight::Json battery_visual_self_test();
}
