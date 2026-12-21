#pragma once
#include "core/common.hpp"
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/variant/transform2d.hpp>

namespace moonflight {class Catalog;}
namespace godot {
class MoonFlightApp;
class MoonFlightCanvas;

struct PartDecalLayer {
    Ref<ArrayMesh> mesh;
    std::string id;
    float opacity=1;
    size_t bytes=0;
    double pixel_extent=0;
};
using PartDecalLayers=std::vector<PartDecalLayer>;

PartDecalLayers build_part_decals(const moonflight::Catalog& catalog,const moonflight::Json& part,
                                  bool cutaway,double scale);
bool draw_part_decals(MoonFlightApp* app,MoonFlightCanvas* view,const PartDecalLayers& layers,
                      const Transform2D& pose,float brightness,float opacity,bool fragment);
bool draw_part_decal_preview(MoonFlightApp* app,MoonFlightCanvas* view,const moonflight::Json& part,
                             const moonflight::Json& decal,moonflight::Vec2d ship_center,
                             double scale,double ship_angle=0.0);
}
