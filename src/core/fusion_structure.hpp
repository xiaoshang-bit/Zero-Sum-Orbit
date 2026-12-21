#pragma once
#include "common.hpp"

namespace moonflight {
// Disjoint convex CCW cells in the original, unmirrored part frame (metres).
using FusionRings = std::vector<std::vector<Vec2d>>;
// Stable module order per engine profile. Each module owns one or more
// convex faces. Only the presence mask and nonzero wear are saved.
const std::vector<FusionRings>& fusion_module_cells(const Json& def);
std::vector<std::string> fusion_module_islands(const Json& part,const Json& def);
bool wear_fusion_module(Json& part,const Json& def,Vec2d point,double radius_m,double dose,bool thermal);
FusionRings fusion_remaining(const Json& part,const Json& def);
bool cut_fusion_structure(Json& part,const Json& def,Vec2d point,double radius_m);
std::vector<FusionRings> fusion_islands(const Json& part,const Json& def);
Json fusion_rings_json(const FusionRings& rings);
// Mass, first moments and polar inertia about the original part origin.
struct FusionMass { double mass=0.,moment_x=0.,moment_y=0.,inertia=0.; };
FusionMass fusion_structure_mass(const Json& part,const Json& def);
void validate_fusion_structure(const Json& part,const Json& base);
}
