#pragma once
#include "core/ntr_geometry.hpp"
#include <array>
namespace godot {
struct NtrVisualVertex {moonflight::Vec2d point;double axial=0,across=0,radius=0;int material=0;double slope=0;double nozzle_u=-1,nozzle_weight_mean=0;};
using NtrVisualTriangle=std::array<NtrVisualVertex,3>;
// Native geometry in local metres. No reference bitmap is sampled by rendering.
std::vector<NtrVisualTriangle> ntr_visual_triangles(const moonflight::Json& definition,bool detail);
moonflight::Json ntr_visual_self_test();
moonflight::Json ntr_interpolation_self_test();
}
