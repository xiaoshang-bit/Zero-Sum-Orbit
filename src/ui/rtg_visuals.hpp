#pragma once
#include "core/rtg_geometry.hpp"
#include "ntr_visuals.hpp"
namespace godot {
// Native metre geometry shares the existing brushed/black-coated hardware
// finishes. No image pixels, per-zoom tessellation or per-part shader copies.
std::vector<NtrVisualTriangle> rtg_visual_triangles(const moonflight::Json&,bool detail);
moonflight::Json rtg_visual_self_test();
}
