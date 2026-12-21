#pragma once
#include "ntr_visuals.hpp"

namespace godot {
// The same metre-space geometry feeds the indexed renderer, damage cuts and shards.
std::vector<NtrVisualTriangle> fusion_visual_triangles(const moonflight::Json& def,bool detail);
const char* fusion_material_shader_source();
}
