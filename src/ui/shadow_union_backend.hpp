#pragma once
#include <array>
#include <cstddef>
#include <memory>
#include <vector>

// Pure geometry backend: no Godot object, renderer or simulation dependency.
// Coordinates cross this boundary as the same floats used by Geometry2D.
namespace moonflight::visual {
struct ShadowPoint {float x=0,y=0;};
using ShadowRing=std::vector<ShadowPoint>;
using ShadowTriangle=std::array<ShadowPoint,3>;
struct ShadowRegionData;
enum class ShadowGeometryFailure {None,InvalidInput,BooleanFailure,TriangulationFailure,VertexBudget};
struct ShadowRegion {
    std::vector<ShadowRing> contours;
    std::shared_ptr<const ShadowRegionData> data;
    size_t holes=0;
};
struct ShadowFeather {ShadowRing ring;ShadowPoint origin,outward;double width=0;};
bool shadow_union(const std::vector<ShadowRing>& masks,ShadowRegion& result,ShadowGeometryFailure& failure);
// Keep a shard's visible carrier as polygons until all holes are removed.
// No intermediate triangle mesh is generated or allowed to consume the budget.
bool shadow_fragment_region(const ShadowRegion& carrier,const ShadowRing& fragment,const std::vector<ShadowRing>& holes,ShadowRegion& result,ShadowGeometryFailure& failure);
bool shadow_region_triangles(const ShadowRegion& region,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure);
bool shadow_intersection_triangles(const ShadowRegion& region,const ShadowRing& receiver,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure,bool repair_cast_contours=false);
bool shadow_subtract_triangles(const ShadowRing& subject,const ShadowRegion& subtract,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure);
// Same polygon difference with a bounded scan conversion for perforated armor.
bool armor_subtract_triangles(const ShadowRing& subject,const ShadowRegion& subtract,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure);
bool shadow_region_intersection_triangles(const ShadowRegion& a,const ShadowRegion& b,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure,bool repair_cast_contours=false);
bool shadow_feather_strip(const ShadowRing& contour,size_t edge,double scale,ShadowFeather& strip);
float shadow_feather_weight(const ShadowFeather& strip,ShadowPoint point);
}
