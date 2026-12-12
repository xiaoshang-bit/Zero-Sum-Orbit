#pragma once
#include "common.hpp"
#include <array>
namespace moonflight {
// Reference pose: +X right, +Y away from the real bottom mounting plane.
// Faces are independent physical phase centres, never a merged 360-degree cone.
struct RadarFace {Vec2d origin;double min_angle=0,max_angle=0;};
enum class RadarMaterial {White=0,Gray=1,Metal=2,Black=3,Optical=4,Red=5,Gold=6};
struct RadarPatch {std::vector<Vec2d> points;RadarMaterial material=RadarMaterial::White;double nx=0,ny=0,nz=1;bool detail=false;};
struct RadarTube {std::vector<Vec2d> points;double radius=0;RadarMaterial material=RadarMaterial::White;bool detail=false;};
struct RadarDisc {Vec2d center;double radius=0,inner=0;RadarMaterial material=RadarMaterial::Metal;bool detail=false;double curvature=.3;};
struct RadarFastener {Vec2d center;double radius=0;};
struct RadarRoundBody {Vec2d origin;double angle=0;std::vector<Vec2d> profile;RadarMaterial material=RadarMaterial::White;};
struct RadarGeometry {
    std::string variant;std::vector<RadarPatch> patches;std::vector<RadarTube> tubes;std::vector<RadarDisc> discs;std::vector<RadarFastener> fasteners;std::vector<RadarRoundBody> round_bodies;
    // patch=0, tube=1, disc=2, fastener=3, round body=4; authored overlap order.
    std::vector<std::array<size_t,2>> draw_order;
    std::vector<std::vector<Vec2d>> collision;std::vector<RadarFace> faces;
    Vec2d bounds_min,bounds_max;double mount_half_width=0,top_mount_width=0;
};
bool is_radar_definition(const Json&); // Includes the three reference antennas.
const RadarGeometry& radar_geometry(const Json&);
std::vector<std::vector<Vec2d>> radar_collision_geometry(const Json&);
double radar_top_mount_width(const Json&);
Vec2d radar_mount_point(const Json&);
// Actual axial end-to-end length of the diagonal communication mast, without
// confusing its mounting foot or two-dimensional envelope with rod length.
double radar_antenna_rod_length(const Json&);
}
