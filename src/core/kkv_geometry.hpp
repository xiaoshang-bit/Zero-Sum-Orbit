#pragma once
#include "common.hpp"
#include <array>
namespace moonflight {
enum class KkvMaterial {Metal,DarkMetal,Glass,RedPaint,YellowPaint,OrangePaint,Black,Polished,Nozzle};
struct KkvVisualVertex {Vec2d point,uv;double nx=0,ny=0,nz=1;KkvMaterial material=KkvMaterial::Metal;};
using KkvVisualTriangle=std::array<KkvVisualVertex,3>;
struct KkvVisualGeometry {std::vector<KkvVisualTriangle> triangles;size_t fasteners=0,service_panels=0,rcs_ports=0;};
bool is_vls_definition(const Json&);
KkvVisualGeometry kkv_visual_geometry(const Json& spec,const std::string& warhead,bool detail);
struct KkvRcsPort {Vec2d point,exhaust,throat;double outlet_radius=0;};
std::vector<KkvRcsPort> kkv_rcs_ports(const Json& spec);
KkvVisualGeometry vls_visual_geometry(const Json& definition,const Json& part,bool detail,bool cutaway,double hatch_fraction);
std::vector<std::vector<Vec2d>> vls_collision_geometry(const Json& definition);
std::vector<std::vector<Vec2d>> vls_collision_geometry(const Json& definition,const Json& part);
struct VlsLaunchGeometry {Vec2d stored_center,eject_normal,hatch_point;double heading_angle=0,clearance_m=0;};
struct VlsHatchGeometry {double left=0,right=0,top=0;};
VlsHatchGeometry vls_hatch_geometry(const Json& definition,const Json& part,int module_index);
VlsLaunchGeometry vls_launch_geometry(const Json& definition,const Json& part,int cell_index);
double vls_hatch_fraction(const Json& part,double time_s,int cell_index=0);
}
