#pragma once
#include "core/common.hpp"
#include "core/catalog.hpp"
#include <godot_cpp/classes/shader_material.hpp>

namespace godot {
// Body UV is the local bounding rectangle, x left to right and y top to bottom.
// Lighting and continuous microgeometry are evaluated per fragment, independently
// of the mesh tessellation. Frame, necks and armor use the ordinary detail mesh.
Ref<ShaderMaterial> tank_surface_shader(const moonflight::Json& part,const moonflight::Json& definition,double pixels_per_metre,double attenuation);
// For the mixed game canvas: UV.x=18+2*finish+u, UV.y=v+(legacy?4:0).
// Tank CUSTOM0.xy carries unmirrored local metres and .zw its exact width/height,
// preserving physical pitch and dark caps even when tagged UV pixel steps fall
// below float precision. Other tag families retain their original RG payload.
// Flat panels use UV.x=48+2*finish+u (0..9; 8 is a copper return tube, 9 a cylindrical frame seat), UV.y=v.
// Panel COLOR.gb stores RGBA8-compatible high/low bytes of log2(width);
// orthogonal UV derivatives recover height without a per-part uniform.
// Reactors use UV.x=80+2*variant+u (40/100/500); crew uses 86+2*finish+u
// for the same nine tank materials. UV.y=v for both vessel families.
// COLOR.gb carries width as above for untagged probes. Native vessels carry
// exact local metres in CUSTOM0.xy and dimensions in .zw, like tank bodies;
// tagged UV derivatives never determine their dimensions. Crew vessels
// preserve local X as their axis, including heat and fracture/decal masks.
// All ordinary UVs pass through unchanged. COLOR.r stores surface brightness.
// Emissive panels use 400+2*kind+u, v and the CPU's real thermal tint in
// COLOR. Their coverage is the identical pn_finish alpha used by cold panels.
// Emissive reactors/crew reuse the same 80+2*variant+u, with UV.y=-v
// as the hot tag. The identical coordinate magnitude preserves float precision;
// nr_surface supplies exactly the same alpha as the cold vessel.
Ref<ShaderMaterial> tank_surface_canvas_shader();
// Armor: UV.x=120+2*catalogIndex+u, UV.y=v+2*mode; modes barrel, left port, flat, right port.
// Frame mode 4 keeps global linear UVs; float32 CUSTOM0 carries normalized local
// y and local/reference radius, avoiding RGBA8 color quantization at cut edges.
// The fragment divides transverse position by this radius factor, preserving
// angular pattern/highlight coordinates as a cone narrows. Its output is opaque.
void configure_armor_surface_shader(const moonflight::Catalog& catalog);
std::string tank_surface_shader_code();
void clear_tank_surface_shader_cache();
}
