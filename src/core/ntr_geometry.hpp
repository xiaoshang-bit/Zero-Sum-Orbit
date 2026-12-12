#pragma once
#include "common.hpp"
namespace moonflight {
// Measured hardware, not the PNG canvas. X is the thrust axis: mount +X,
// exhaust -X. Profiles store axial metres and projected cylinder radius.
enum class NtrMaterial {Steel,DarkSteel,Copper,Brass,Radiator,Recess,Seam,MeshSteel,Graphite,PolishedSteel,RedPaint,BluePaint,GreenPaint,CoolingSteel};
struct NtrSurface {std::string role;NtrMaterial material=NtrMaterial::Steel;double center_y=0;std::vector<Vec2d> profile;};
struct NtrPipe {std::vector<Vec2d> points;double radius=0;NtrMaterial material=NtrMaterial::Steel;bool structural=false;};
struct NtrPanel {std::vector<Vec2d> points;NtrMaterial material=NtrMaterial::Radiator;};
struct NtrGeometry {
    std::vector<NtrSurface> surfaces;std::vector<NtrPipe> pipes;std::vector<NtrPanel> panels;
    std::vector<std::vector<Vec2d>> collision;
    Vec2d mount,outlet;double mount_radius=0,outlet_radius=0;
};
bool is_ntr_definition(const Json&);
double ntr_outlet_radius(const Json& definition);
NtrGeometry ntr_geometry(const Json& definition);
double ntr_surface_radius(const NtrSurface&,double axial_m);
double ntr_surface_slope(const NtrSurface&,double axial_m);
std::vector<Vec2d> ntr_surface_render_profile(const NtrSurface&,int subdivisions=48);
std::vector<Vec2d> ntr_mount_interface(const Json& definition);
}
