#pragma once
#include "core/rcs_geometry.hpp"
#include "ntr_visuals.hpp"
namespace godot {
std::vector<NtrVisualTriangle> rcs_visual_triangles(const moonflight::Json&,bool detail);
moonflight::Json rcs_visual_self_test();
}
