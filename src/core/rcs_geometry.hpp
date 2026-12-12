#pragma once
#include "ntr_geometry.hpp"
namespace moonflight {
// Every component is in local metres. Default outlet +Y, then +X and -X.
// The force angle points opposite the outlet. Geometry is pure 2D side view.
struct RcsSurface {std::string role;Vec2d origin;double angle=0;std::vector<Vec2d> profile;NtrMaterial material=NtrMaterial::Steel;bool smooth=false;};
struct RcsPipe {std::vector<Vec2d> points;double radius=0;NtrMaterial material=NtrMaterial::Steel;bool rear=false;};
struct RcsPlate {std::string role;std::vector<Vec2d> points;NtrMaterial material=NtrMaterial::Steel;bool detail=false;bool foreground=false;};
struct RcsFastener {Vec2d center;double radius=0;NtrMaterial material=NtrMaterial::Steel;};
struct RcsMountHole {Vec2d center,half_size;double radius=0;};
struct RcsLabel {std::string text;Vec2d origin;double height=0,angle=PI;};
struct RcsNozzle {Vec2d throat,outlet;double outlet_radius=0,force_angle=0;};
struct RcsGeometry {
    std::vector<RcsSurface> surfaces;std::vector<RcsPipe> pipes;std::vector<RcsPlate> plates;std::vector<RcsFastener> fasteners;std::vector<RcsLabel> labels;std::vector<RcsMountHole> mount_holes;
    std::vector<RcsNozzle> nozzles;std::vector<std::vector<Vec2d>> collision;std::vector<Vec2d> mount_interface;
    Vec2d bounds_min,bounds_max;double single_height=0,single_width=0;
};
bool is_rcs_definition(const Json&);
// Stable bounded descriptor storage; no resources, handedness or zoom in its key.
const RcsGeometry& rcs_geometry(const Json&);
std::vector<RcsNozzle> rcs_nozzles(const Json&);
std::vector<Vec2d> rcs_mount_interface(const Json&);
}
