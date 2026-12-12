#pragma once
#include "common.hpp"
#include <array>
namespace moonflight {
enum class BatteryMaterial {Aluminum,PolishedAluminum,BlackCoating,Kapton,Cable,Socket,Fastener,GoldContact,Insulator};
struct BatteryVisualVertex {Vec2d point,uv;double nx=0,ny=0,nz=1;BatteryMaterial material=BatteryMaterial::Aluminum;};
using BatteryVisualTriangle=std::array<BatteryVisualVertex,3>;
struct BatteryVisualGeometry {
    std::vector<BatteryVisualTriangle> triangles;
    size_t fasteners=0,mounting_holes=0,panel_covers=0,cable_bundles=0,metal_straps=0;
};
bool is_battery_definition(const Json&);
// Local metres, with the image background excluded. Real mounting holes remain
// open geometry; the procedural shader supplies only physical surface detail.
BatteryVisualGeometry battery_visual_geometry(const Json& definition,bool detail);
std::vector<std::vector<Vec2d>> battery_collision_geometry(const Json& definition);
}
