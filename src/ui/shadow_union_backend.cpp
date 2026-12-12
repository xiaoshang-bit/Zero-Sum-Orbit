#include "shadow_union_backend.hpp"
#include "clipper2/clipper.h"
#include "polypartition/polypartition.h"
#include <algorithm>
#include <cmath>
#include <limits>

namespace moonflight::visual {
using namespace Clipper2Lib;
struct ShadowRegionData {PathsD paths;std::vector<std::array<double,4>> bounds;};
namespace {
constexpr int shadow_precision=5;
std::array<double,4> path_bounds(const PathD& path){
    std::array<double,4> box{INFINITY,INFINITY,-INFINITY,-INFINITY};
    for(const auto& p:path){box[0]=std::min(box[0],p.x);box[1]=std::min(box[1],p.y);box[2]=std::max(box[2],p.x);box[3]=std::max(box[3],p.y);}return box;
}
PathsD nearby_paths(const ShadowRegionData& region,const PathD& query){
    const auto box=path_bounds(query);PathsD selected;selected.reserve(region.paths.size());
    // Keep enclosing outer contours and holes. Only paths strictly outside the
    // query's bounds can be omitted; this guard exceeds Clipper's precision-5
    // rounding. Candidate order and all coordinates remain unchanged.
    constexpr double guard=.001;
    for(size_t i=0;i<region.paths.size();++i){const auto& b=region.bounds[i];if(b[2]+guard<box[0]||box[2]+guard<b[0]||b[3]+guard<box[1]||box[3]+guard<b[1])continue;selected.push_back(region.paths[i]);}return selected;
}
bool path_from_ring(const ShadowRing& ring,PathD& result){
    if(ring.size()<3||ring.size()>65535)return false;result.reserve(ring.size());
    for(auto p:ring){if(!std::isfinite(p.x)||!std::isfinite(p.y)||std::abs(p.x)>1e6||std::abs(p.y)>1e6)return false;result.emplace_back(p.x,p.y);}return true;
}
void round_paths(PathsD& paths){for(auto& path:paths)for(auto& p:path){p.x=float(p.x);p.y=float(p.y);}}
double twice_area(const ShadowTriangle& tri){const auto a=tri[0],b=tri[1],c=tri[2];return (double(b.x)-a.x)*(double(c.y)-a.y)-(double(b.y)-a.y)*(double(c.x)-a.x);}
bool triangulate_paths(PathsD paths,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure){
    round_paths(paths);if(paths.empty())return true;
    // TPPL preserves holes and disconnected islands. It is the exact upstream
    // revision used by this Godot version, with its standard C++ containers.
    TPPLPolyList input,output;double expected_area=0;
    for(const auto& path:paths){if(path.size()<3)continue;TPPLPoly poly;poly.Init(long(path.size()));for(size_t i=0;i<path.size();++i){poly.GetPoint(long(i)).x=path[i].x;poly.GetPoint(long(i)).y=path[i].y;}const bool hole=!IsPositive(path);poly.SetHole(hole);poly.SetOrientation(hole?TPPL_ORIENTATION_CW:TPPL_ORIENTATION_CCW);expected_area+=Area(path);input.push_back(std::move(poly));}
    TPPLPartition partition;if(!partition.Triangulate_EC(&input,&output)){failure=ShadowGeometryFailure::TriangulationFailure;return false;}
    double triangle_area=0;for(const auto& poly:output){if(poly.GetNumPoints()!=3){failure=ShadowGeometryFailure::TriangulationFailure;return false;}ShadowTriangle tri;for(size_t i=0;i<3;++i)tri[i]={float(poly.GetPoint(long(i)).x),float(poly.GetPoint(long(i)).y)};double area=std::abs(twice_area(tri))*.5;if(!std::isfinite(area)){failure=ShadowGeometryFailure::TriangulationFailure;return false;}if(area<=1e-14)continue;if(triangles.size()>=max_vertices/3){triangles.clear();failure=ShadowGeometryFailure::VertexBudget;return false;}triangle_area+=area;triangles.push_back(tri);}
    if(std::abs(triangle_area-expected_area)>std::max(1e-7,std::abs(expected_area)*1e-5)){triangles.clear();failure=ShadowGeometryFailure::TriangulationFailure;return false;}return true;
}

bool triangulate_intersection(PathsD paths,size_t limit,std::vector<ShadowTriangle>& triangles,
        ShadowGeometryFailure& failure,bool repair_cast_contours){
    if(!repair_cast_contours)return triangulate_paths(std::move(paths),limit,triangles,failure);
    if(triangulate_paths(paths,limit,triangles,failure))return true;
    if(failure!=ShadowGeometryFailure::TriangulationFailure)return false;

    // At precision 5 the intersection of very thin frame edges may contain
    // a self-crossing contour. Its algebraic area is not the painted area.
    // Normalize the original (pre-float) intersection using its NonZero
    // winding, then validate triangles against that filled set.
    ClipperD clean(8);clean.PreserveCollinear(false);clean.AddSubject(paths);PathsD simple;
    if(!clean.Execute(ClipType::Union,FillRule::NonZero,simple))return false;
    const double filled_area=Area(simple);
    triangles.clear();failure=ShadowGeometryFailure::None;
    if(!triangulate_paths(std::move(simple),limit,triangles,failure))return false;
    double area=0;for(const auto& tri:triangles)area+=std::abs(twice_area(tri))*.5;
    if(std::abs(area-filled_area)>std::max(1e-7,std::abs(filled_area)*1e-5)){
        triangles.clear();failure=ShadowGeometryFailure::TriangulationFailure;return false;
    }
    return true;
}
}
bool shadow_union(const std::vector<ShadowRing>& masks,ShadowRegion& result,ShadowGeometryFailure& failure){
    result={};failure=ShadowGeometryFailure::None;if(masks.empty()){result.data=std::make_shared<ShadowRegionData>();return true;}
    PathsD subjects;subjects.reserve(masks.size());size_t points=0;
    for(const auto& ring:masks){PathD path;if(!path_from_ring(ring,path)||(points+=path.size())>262144){failure=ShadowGeometryFailure::InvalidInput;return false;}if(!IsPositive(path))std::reverse(path.begin(),path.end());subjects.push_back(std::move(path));}
    // Multiple subjects use NonZero after normalizing their winding. EvenOdd
    // would XOR overlaps, while simplification would erase source detail.
    ClipperD clip(shadow_precision);clip.PreserveCollinear(false);clip.AddSubject(subjects);auto data=std::make_shared<ShadowRegionData>();
    if(!clip.Execute(ClipType::Union,FillRule::NonZero,data->paths)){failure=ShadowGeometryFailure::BooleanFailure;return false;}round_paths(data->paths);
    data->bounds.reserve(data->paths.size());for(const auto& path:data->paths){data->bounds.push_back(path_bounds(path));if(path.size()<3)continue;ShadowRing ring;ring.reserve(path.size());for(auto p:path)ring.push_back({float(p.x),float(p.y)});if(!IsPositive(path))++result.holes;result.contours.push_back(std::move(ring));}
    result.data=std::move(data);return true;
}
bool shadow_fragment_region(const ShadowRegion& carrier,const ShadowRing& fragment,const std::vector<ShadowRing>& holes,ShadowRegion& result,ShadowGeometryFailure& failure){
    result={};failure=ShadowGeometryFailure::None;
    if(!carrier.data){failure=ShadowGeometryFailure::InvalidInput;return false;}
    PathD mask;if(!path_from_ring(fragment,mask)){failure=ShadowGeometryFailure::InvalidInput;return false;}
    if(!IsPositive(mask))std::reverse(mask.begin(),mask.end());
    ClipperD intersection(shadow_precision);intersection.PreserveCollinear(false);
    intersection.AddSubject(carrier.data->paths);intersection.AddClip({mask});PathsD visible;
    if(!intersection.Execute(ClipType::Intersection,FillRule::NonZero,visible)){failure=ShadowGeometryFailure::BooleanFailure;return false;}
    // Same first twelve twelve-sided openings as the surface mesh. NonZero
    // subtracts their union, including overlapping and wholly enclosed holes.
    PathsD cuts;size_t count=0;
    for(const auto& ring:holes){PathD cut;if(!path_from_ring(ring,cut)||(count+=cut.size())>144){failure=ShadowGeometryFailure::InvalidInput;return false;}if(!IsPositive(cut))std::reverse(cut.begin(),cut.end());cuts.push_back(std::move(cut));}
    auto data=std::make_shared<ShadowRegionData>();
    if(cuts.empty())data->paths=std::move(visible);
    else {ClipperD subtract(shadow_precision);subtract.PreserveCollinear(false);subtract.AddSubject(visible);subtract.AddClip(cuts);if(!subtract.Execute(ClipType::Difference,FillRule::NonZero,data->paths)){failure=ShadowGeometryFailure::BooleanFailure;return false;}}
    round_paths(data->paths);
    for(const auto& path:data->paths){data->bounds.push_back(path_bounds(path));if(path.size()<3)continue;ShadowRing ring;ring.reserve(path.size());for(auto p:path)ring.push_back({float(p.x),float(p.y)});if(!IsPositive(path))++result.holes;result.contours.push_back(std::move(ring));}
    result.data=std::move(data);return true;
}
bool shadow_region_triangles(const ShadowRegion& region,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure){
    triangles.clear();failure=ShadowGeometryFailure::None;
    if(!region.data){failure=ShadowGeometryFailure::InvalidInput;return false;}
    return triangulate_paths(region.data->paths,max_vertices,triangles,failure);
}
bool shadow_intersection_triangles(const ShadowRegion& region,const ShadowRing& receiver,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure,bool repair_cast_contours){
    triangles.clear();failure=ShadowGeometryFailure::None;if(!region.data){failure=ShadowGeometryFailure::InvalidInput;return false;}if(region.data->paths.empty())return true;
    PathD clip_path;if(!path_from_ring(receiver,clip_path)){failure=ShadowGeometryFailure::InvalidInput;return false;}if(!IsPositive(clip_path))std::reverse(clip_path.begin(),clip_path.end());
    auto subjects=nearby_paths(*region.data,clip_path);if(subjects.empty())return true;
    ClipperD clip(shadow_precision);clip.PreserveCollinear(false);clip.AddSubject(subjects);clip.AddClip({clip_path});PathsD result;
    if(!clip.Execute(ClipType::Intersection,FillRule::NonZero,result)){failure=ShadowGeometryFailure::BooleanFailure;return false;}return triangulate_intersection(std::move(result),max_vertices,triangles,failure,repair_cast_contours);
}
bool shadow_subtract_triangles(const ShadowRing& subject,const ShadowRegion& subtract,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure){
    triangles.clear();failure=ShadowGeometryFailure::None;if(!subtract.data){failure=ShadowGeometryFailure::InvalidInput;return false;}
    PathD path;if(!path_from_ring(subject,path)){failure=ShadowGeometryFailure::InvalidInput;return false;}if(!IsPositive(path))std::reverse(path.begin(),path.end());
    auto nearby=nearby_paths(*subtract.data,path);
    ClipperD clip(shadow_precision);clip.PreserveCollinear(false);clip.AddSubject({path});clip.AddClip(nearby);PathsD result;
    if(!clip.Execute(ClipType::Difference,FillRule::NonZero,result)){failure=ShadowGeometryFailure::BooleanFailure;return false;}return triangulate_paths(std::move(result),max_vertices,triangles,failure);
}
bool shadow_region_intersection_triangles(const ShadowRegion& a,const ShadowRegion& b,size_t max_vertices,std::vector<ShadowTriangle>& triangles,ShadowGeometryFailure& failure,bool repair_cast_contours){
    triangles.clear();failure=ShadowGeometryFailure::None;if(!a.data||!b.data){failure=ShadowGeometryFailure::InvalidInput;return false;}if(a.data->paths.empty()||b.data->paths.empty())return true;
    ClipperD clip(shadow_precision);clip.PreserveCollinear(false);clip.AddSubject(a.data->paths);clip.AddClip(b.data->paths);PathsD result;
    if(!clip.Execute(ClipType::Intersection,FillRule::NonZero,result)){failure=ShadowGeometryFailure::BooleanFailure;return false;}return triangulate_intersection(std::move(result),max_vertices,triangles,failure,repair_cast_contours);
}
bool shadow_feather_strip(const ShadowRing& contour,size_t edge,double scale,ShadowFeather& strip){
    if(contour.size()<3||edge>=contour.size()||!std::isfinite(scale)||scale<=0)return false;auto a=contour[edge],b=contour[(edge+1)%contour.size()];float dx=b.x-a.x,dy=b.y-a.y,length=std::sqrt(dx*dx+dy*dy);if(length<1e-6f||!std::isfinite(length))return false;
    // Clipper's outer and inner contours both keep the filled region to the
    // left. The right normal therefore fades into free space, including holes.
    strip.origin=a;strip.outward={dy/length,-dx/length};strip.width=1.75/scale+.015;float width=float(strip.width);
    strip.ring={a,b,{b.x+strip.outward.x*width,b.y+strip.outward.y*width},{a.x+strip.outward.x*width,a.y+strip.outward.y*width}};return true;
}
float shadow_feather_weight(const ShadowFeather& strip,ShadowPoint point){float dx=point.x-strip.origin.x,dy=point.y-strip.origin.y,dot=dx*strip.outward.x+dy*strip.outward.y;return float(std::clamp(1-double(dot)/strip.width,0.,1.));}
}
