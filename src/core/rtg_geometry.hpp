#pragma once
#include "common.hpp"
#include <array>
namespace moonflight {
// Front orthographic hardware, traced in one common image scale. Local +Y is
// toward the small upper cap. The outer mounting foot is at -height/2.
enum class RtgMaterial {BrushedMetal,PolishedMetal,DarkFin,FinEdge,Recess,Fastener,Insulator};
struct RtgVisualVertex {Vec2d point,uv;double nx=0,ny=0,nz=1;RtgMaterial material=RtgMaterial::BrushedMetal;};
using RtgVisualTriangle=std::array<RtgVisualVertex,3>;
struct RtgVisualGeometry {
    std::vector<RtgVisualTriangle> triangles;
    size_t fasteners=0,fin_panels=0,edge_rails=0,clamp_brackets=0,base_braces=0;
};
bool is_rtg_definition(const Json&);
RtgVisualGeometry rtg_visual_geometry(const Json& definition,bool detail);
// Seven moderate convex proxies retain the actual under-fin mounting gaps.
std::vector<std::vector<Vec2d>> rtg_collision_geometry(const Json& definition);
Vec2d rtg_mount_point(const Json& definition);
}
