#pragma once
#include "core/ciws_geometry.hpp"
#include "ntr_visuals.hpp"
namespace godot {
// Stateless conversion into the existing bounded indexed hardware cache.
// Cache one template per layer/LOD; transform Elevating around ciws_pivot.
std::vector<NtrVisualTriangle> ciws_visual_triangles(const moonflight::Json&,bool detail,moonflight::CiwsLayer layer);
// Only the exposed long barrel tubes; no turret, radome or magazine heat mask.
std::vector<NtrVisualTriangle> ciws_barrel_visual_triangles(const moonflight::Json&,bool detail);
// At most two moving rods and one feed neck. Submit directly without caching
// an unbounded series of aim angles; the four large meshes above remain static.
std::vector<NtrVisualTriangle> ciws_dynamic_visual_triangles(const moonflight::Json&,double aim,bool detail);
std::string ciws_material_shader_source();
moonflight::Json ciws_visual_self_test();
}
