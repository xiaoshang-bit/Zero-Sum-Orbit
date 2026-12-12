#pragma once
#include "common.hpp"
#include <array>
namespace moonflight {
// Source drawings are registered at the trunnion. +X is the optical axis,
// +Y is outside the mounting plane; all distances are metres.
enum class LaserLayer {BaseRear=0,Head=1,BaseFront=2,Glass=3};
// GPU material identifiers are 31 + this value.
enum class LaserMaterial {WhitePaint=0,GrayPaint=1,Metal=2,Black=3,Optics=4,RedMark=5,Gold=6,Glass=7,Highlight=8};
struct LaserPatch {LaserLayer layer;std::vector<Vec2d> points;LaserMaterial material;double nx=0,ny=0,nz=1;bool detail=false;Vec2d sphere_center;double sphere_radius=0;};
struct LaserTube {LaserLayer layer;std::vector<Vec2d> points;double radius=0;LaserMaterial material;bool detail=false;};
struct LaserDisc {LaserLayer layer;Vec2d center;double radius=0,inner=0;LaserMaterial material;bool detail=false;double curvature=.3;};
struct LaserFastener {LaserLayer layer;Vec2d center;double radius=0;};
struct LaserRoundBody {LaserLayer layer;Vec2d origin;double angle=0;std::vector<Vec2d> profile;LaserMaterial material;};
struct LaserGeometry {
    std::string variant;std::vector<LaserPatch> patches;std::vector<LaserTube> tubes;std::vector<LaserDisc> discs;std::vector<LaserFastener> fasteners;std::vector<LaserRoundBody> round_bodies;
    // patch=0, tube=1, disc=2, fastener=3, round body=4.
    std::vector<std::array<size_t,2>> draw_order;
    std::vector<std::vector<Vec2d>> fixed_collision,moving_collision;
    Vec2d pivot,muzzle,ir_optical_center,bounds_min,bounds_max;
    double min_angle=0,max_angle=0,aperture_radius=0,mount_half_width=0;
    bool has_ir_optics=false;
};
bool is_laser_definition(const Json&);
const LaserGeometry& laser_geometry(const Json&);
double laser_clamp_aim(const Json&,double angle);
Vec2d laser_mount_point(const Json&);
Vec2d laser_pivot(const Json&);
Vec2d laser_muzzle(const Json&,double aim=0);
Vec2d laser_outlet(const Json&,double aim=0);
double laser_aperture_radius(const Json&);
Vec2d laser_ir_optical_center(const Json&,double aim=0);
// Glass follows the rotating head. Submit layers BaseRear, Head, Glass,
// BaseFront, so the stationary front bearing correctly covers the dome.
Vec2d laser_layer_point(const Json&,LaserLayer,Vec2d,double aim=0);
std::vector<std::vector<Vec2d>> laser_collision_geometry(const Json&,double aim=0);
}
