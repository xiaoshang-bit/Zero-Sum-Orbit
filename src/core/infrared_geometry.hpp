#pragma once
#include "common.hpp"
#include <array>
#include <limits>
namespace moonflight {
// Coordinates are metres, +X right/+Y away from the bottom mounting plane.
// Aim is the absolute local optical-axis angle from +X, not an increment
// around the part centre. Only Head rotates about the measured trunnion.
enum class InfraredLayer {BaseRear=0,Head=1,BaseFront=2};
enum class InfraredMaterial {WhitePaint=0,GrayPaint=1,Metal=2,Black=3,Optics=4,GoldFoil=5,SilverFoil=6,DarkFabric=7,Highlight=8};
struct InfraredPatch {InfraredLayer layer;std::vector<Vec2d> points;InfraredMaterial material;double nx=0,ny=0,nz=1;bool detail=false;};
struct InfraredTube {InfraredLayer layer;std::vector<Vec2d> points;double radius=0;InfraredMaterial material;bool detail=false;};
struct InfraredDisc {InfraredLayer layer;Vec2d center;double radius=0,inner=0;InfraredMaterial material;bool detail=false;double curvature=.3;};
struct InfraredFastener {InfraredLayer layer;Vec2d center;double radius=0;};
struct InfraredRoundBody {InfraredLayer layer;Vec2d origin;double angle=0;std::vector<Vec2d> profile;InfraredMaterial material;};
struct InfraredGeometry {
    std::string variant;
    std::vector<InfraredPatch> patches;std::vector<InfraredTube> tubes;std::vector<InfraredDisc> discs;std::vector<InfraredFastener> fasteners;std::vector<InfraredRoundBody> round_bodies;
    // patch=0, tube=1, disc=2, fastener=3, round body=4; source overlap order.
    std::vector<std::array<size_t,2>> draw_order;
    std::vector<std::vector<Vec2d>> fixed_collision,moving_collision;
    Vec2d pivot,optical_center,outlet,mount,bounds_min,bounds_max;
    // Original 1280x1280 pixel registration, retained for reference audits.
    Vec2d source_pivot_px,source_mount_px,source_optical_center_px;
    double rest_aim=0,min_angle=0,max_angle=0,aperture_radius=0,mount_half_width=0;
};
bool is_infrared_optical_definition(const Json&);
const InfraredGeometry& infrared_geometry(const Json&);
double infrared_rest_aim(const Json&);
std::array<double,2> infrared_aim_limits(const Json&);
double infrared_clamp_aim(const Json&,double angle);
Vec2d infrared_mount_point(const Json&);
Vec2d infrared_pivot(const Json&);
Vec2d infrared_optical_center(const Json&,double aim=std::numeric_limits<double>::quiet_NaN());
Vec2d infrared_outlet(const Json&,double aim=std::numeric_limits<double>::quiet_NaN());
double infrared_aperture_radius(const Json&);
Vec2d infrared_layer_point(const Json&,InfraredLayer,Vec2d,double aim=std::numeric_limits<double>::quiet_NaN());
std::vector<std::vector<Vec2d>> infrared_collision_geometry(const Json&,double aim=std::numeric_limits<double>::quiet_NaN());
}
