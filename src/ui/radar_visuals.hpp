#pragma once
#include "core/radar_geometry.hpp"
#include "ntr_visuals.hpp"
namespace godot {
// Existing analytic hardware material codes31..37: no sampled reference bitmap.
std::vector<NtrVisualTriangle> radar_visual_triangles(const moonflight::Json&,bool detail);
moonflight::Json radar_visual_self_test();
}
