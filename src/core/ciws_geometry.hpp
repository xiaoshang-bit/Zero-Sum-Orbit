#pragma once
#include "common.hpp"
#include <array>
namespace moonflight {
// The mount plane is (0,0), +Y points out of the ship and neutral fire is +X.
// These are independent meshes: pitch never rotates a pedestal or magazine.
enum class CiwsLayer {Magazine=0,BaseRear=1,Elevating=2,BaseFront=3};
enum class CiwsMaterial {WhitePaint,GrayPaint,Gunmetal,Steel,BlackRubber,Brass,Recess,Radome};
struct CiwsPatch {CiwsLayer layer;std::vector<Vec2d> points;CiwsMaterial material;double nx=0,ny=0,nz=1;bool detail=false;};
struct CiwsTube {CiwsLayer layer;std::vector<Vec2d> points;double radius=0;CiwsMaterial material;bool detail=false;};
struct CiwsDisc {CiwsLayer layer;Vec2d center;double radius=0,inner=0;CiwsMaterial material;bool detail=false;double curvature=.30;};
struct CiwsFastener {CiwsLayer layer;Vec2d center;double radius=0;};
struct CiwsRoundBody {CiwsLayer layer;Vec2d origin;double angle=0;std::vector<Vec2d> profile;CiwsMaterial material;};
struct CiwsGeometry {
    std::string variant;std::vector<CiwsPatch> patches;std::vector<CiwsTube> tubes;std::vector<CiwsDisc> discs;std::vector<CiwsFastener> fasteners;std::vector<CiwsRoundBody> round_bodies;
    // kind: patch=0, tube=1, disc=2, fastener=3, round body=4.
    std::vector<std::array<size_t,2>> draw_order;
    std::vector<std::vector<Vec2d>> fixed_collision,moving_collision,magazine_collision;
    Vec2d pivot,muzzle,bounds_min,bounds_max,magazine_center;std::vector<Vec2d> muzzles;double min_angle=0,max_angle=0,magazine_top=0,magazine_width=0,magazine_height=0,mount_neck_width=0;
    // A telescoping elevation actuator is fitted only on the Millennium model.
    bool has_actuator=false;Vec2d actuator_fixed,actuator_moving;double actuator_radius=0;
};
bool is_ciws_definition(const Json&);
// Stable descriptor storage. Angle, mirrored state and recess are not keys.
const CiwsGeometry& ciws_geometry(const Json&);
double ciws_clamp_aim(const Json&,double angle);
Vec2d ciws_mount_point(const Json&);
double ciws_neck_half_width(const Json&);
double ciws_magazine_scale(const Json&);
Vec2d ciws_pivot(const Json&);
Vec2d ciws_muzzle(const Json&,double aim=0);
Vec2d ciws_muzzle_for_shot(const Json&,double aim,size_t ordinal);
Vec2d ciws_layer_point(const Json&,CiwsLayer,Vec2d,double aim=0);
Vec2d ciws_magazine_center(const Json&);
std::vector<std::vector<Vec2d>> ciws_magazine_geometry(const Json&,double aim=0);
std::vector<std::vector<Vec2d>> ciws_fixed_gun_geometry(const Json&);
std::vector<std::vector<Vec2d>> ciws_collision_geometry(const Json&,double aim=0);
bool ciws_magazine_contains(const Json&,Vec2d local_point,double aim=0);
}
