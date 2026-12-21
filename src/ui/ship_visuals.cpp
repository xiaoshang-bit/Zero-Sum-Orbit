#include "assembly_draw_cache.hpp"
#include "decal_render.hpp"
#include "fragment_key_cache.hpp"
#include "fragment_visual_variation.hpp"
#include "godot/app.hpp"
#include "view_camera.hpp"
#include "core/catalog.hpp"
#include "core/celestial_system.hpp"
#include "surface_sunlight.hpp"
#include "core/collision.hpp"
#include "core/damage_effects.hpp"
#include "core/debris.hpp"
#include "core/tank_materials.hpp"
#include "core/crew_model.hpp"
#include "core/armor_frame.hpp"
#include "core/truss_connectivity.hpp"
#include "core/pressure_opening.hpp"
#include "core/saddle_geometry.hpp"
#include "core/panels.hpp"
#include "core/weapon_thermal.hpp"
#include "tank_surface_shader.hpp"
#include "armor_surface_materials.hpp"
#include "tank_connector_geometry.hpp"
#include "part_view.hpp"
#include "structures_selftest.hpp"
#include "frame_visual_geometry.hpp"
#include "ntr_visuals.hpp"
#include "fusion_visuals.hpp"
#include "core/fusion_geometry.hpp"
#include "core/fusion_structure.hpp"
#include "part_visual_cache.hpp"
#include "panel_visual_roots.hpp"
#include "chemical_engine_visuals.hpp"
#include "engine_indexed_mesh.hpp"
#include "engine_thermal_visuals.hpp"
#include "fragment_thermal_mask.hpp"
#include "rcs_visuals.hpp"
#include "battery_visuals.hpp"
#include "rtg_visuals.hpp"
#include "kkv_visuals.hpp"
#include "core/vls_storage.hpp"
#include "ciws_visuals.hpp"
#include "laser_visuals.hpp"
#include "radar_visuals.hpp"
#include "infrared_visuals.hpp"
#include "shadow_union_backend.hpp"
#include "shadow_sweep_bounds.hpp"
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/classes/array_mesh.hpp>
#include <godot_cpp/classes/geometry2d.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>
#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <set>
#include <limits>
#include <memory>
#include <functional>
#include <cstring>

using namespace moonflight;
namespace godot {
namespace {
Color hex_color(const std::string& value,Color fallback){
    if(value.size()!=7||value[0]!='#')return fallback;
    const auto text=String::utf8(value.c_str());return Color::html_is_valid(text)?Color::html(text):fallback;
}
Color rgba(float r,float g,float b,float a=1){return Color(r,g,b,a);}
// Opacity is a submission property, never part of the immutable material mesh.
// In particular, authored vertex alpha may carry optical metadata until mesh
// preparation transfers it into CUSTOM0. Modulate only the prepared draw.
thread_local float submitted_part_opacity=1;
struct PartOpacityScope {
    float previous;
    explicit PartOpacityScope(double opacity):previous(submitted_part_opacity){submitted_part_opacity*=float(std::clamp(opacity,0.,1.));}
    ~PartOpacityScope(){submitted_part_opacity=previous;}
};
// CanvasItem retains mesh RIDs in its draw list. A global LRU entry may be
// evicted while a thumbnail or another canvas keeps that list unchanged.
// Pin only this canvas' submitted resources until its next _draw replaces it.
void submit_part_mesh(MoonFlightCanvas* view,const Ref<ArrayMesh>& mesh,const Transform2D& transform,Color tint=Color(1,1,1,1)){
    if(mesh.is_null())return;
    tint.a*=submitted_part_opacity;
    draw_recordable_mesh(view,mesh,transform,tint);
}

Color hull_color(const std::string& category){
    if(category=="crew")return Color(.73,.77,.81);if(category=="tank")return Color(.48,.52,.55);if(category=="engine")return Color(.39,.42,.45);if(category=="power")return Color(.31,.42,.52);if(category=="weapon")return Color(.56,.47,.44);if(category=="sensor")return Color(.52,.58,.52);if(category=="thermal")return Color(.61,.54,.43);return Color(.6,.6,.6);
}

// Every point starts in metres relative to a part. The orbital origin never
// crosses this boundary, and this painter leaves CanvasItem's transform intact.
struct PartMesh {
    // Keep complete triangles and reject the entire surface on overflow. A
    // partial surface would silently hide parts of the authored geometry.
    static constexpr int64_t max_vertices=65535;
    std::vector<Vector3> vertices;std::vector<Color> colors;
    bool rejected=false;int64_t vertex_limit=max_vertices;
    static bool valid(Vector2 p){return std::isfinite(p.x)&&std::isfinite(p.y)&&std::abs(p.x)<=1e8f&&std::abs(p.y)<=1e8f;}
    static bool valid(Color c){return std::isfinite(c.r)&&std::isfinite(c.g)&&std::isfinite(c.b)&&std::isfinite(c.a);}
    bool reserve(int64_t count){if(rejected)return false;if(count<0||count>vertex_limit-int64_t(vertices.size())){rejected=true;return false;}return true;}
    void triangle(Vector2 a,Vector2 b,Vector2 c,Color ca,Color cb,Color cc){if(!reserve(3))return;if(!valid(a)||!valid(b)||!valid(c)||!valid(ca)||!valid(cb)||!valid(cc)){rejected=true;return;}vertices.push_back({a.x,a.y,0});vertices.push_back({b.x,b.y,0});vertices.push_back({c.x,c.y,0});colors.push_back(ca);colors.push_back(cb);colors.push_back(cc);}
    void quad(Vector2 a,Vector2 b,Vector2 c,Vector2 d,Color ca,Color cb,Color cc,Color cd){triangle(a,b,c,ca,cb,cc);triangle(a,c,d,ca,cc,cd);}
    void polygon(const PackedVector2Array& points,Color color){if(rejected||points.size()<3)return;if(points.size()>2048||!reserve((points.size()-2)*3)||!valid(color)){rejected=true;return;}double area=0;for(int i=0;i<points.size();++i){auto a=points[i],b=points[(i+1)%points.size()];if(!valid(a)||!valid(b)){rejected=true;return;}area+=double(a.x)*b.y-double(a.y)*b.x;}if(std::abs(area)<1e-7)return;auto indices=Geometry2D::get_singleton()->triangulate_polygon(points);if(indices.size()%3){rejected=true;return;}for(int i=0;i+2<indices.size();i+=3){if(indices[i]<0||indices[i]>=points.size()||indices[i+1]<0||indices[i+1]>=points.size()||indices[i+2]<0||indices[i+2]>=points.size()){rejected=true;return;}triangle(points[indices[i]],points[indices[i+1]],points[indices[i+2]],color,color,color);}}
    void line(Vector2 a,Vector2 b,Color color,double width){if(rejected)return;if(!valid(a)||!valid(b)||!valid(color)||!std::isfinite(width)||width<0||width>1e7){rejected=true;return;}auto delta=b-a;double length=delta.length();if(length<1e-6)return;Vector2 normal(-delta.y/float(length),delta.x/float(length));float inner=float(std::max(.05,width*.5-.25)),outer=float(width*.5+.5);Color transparent=color;transparent.a=0;quad(a-normal*inner,b-normal*inner,b+normal*inner,a+normal*inner,color,color,color,color);quad(a-normal*outer,b-normal*outer,b-normal*inner,a-normal*inner,transparent,transparent,color,color);quad(a+normal*inner,b+normal*inner,b+normal*outer,a+normal*outer,color,color,transparent,transparent);}
    Ref<ArrayMesh> finish(const PackedVector2Array& uv=PackedVector2Array(),const PackedVector2Array& optical=PackedVector2Array(),Vector2 physical_size=Vector2(),const PackedVector2Array& optical_shape=PackedVector2Array()){
        Ref<ArrayMesh> mesh;if(rejected||vertices.empty()||vertices.size()!=colors.size()||vertices.size()%3||(!uv.is_empty()&&uv.size()!=vertices.size())||(!optical.is_empty()&&optical.size()!=vertices.size())||(!optical_shape.is_empty()&&(optical.is_empty()||optical_shape.size()!=vertices.size())))return mesh;
        mesh.instantiate();
        // Clip amplification may exceed a single surface's vertex budget.
        // Submit complete triangle chunks with their own original UV/metric
        // payload; averaging tagged colors would erase the material identity.
        for(int64_t begin=0;begin<int64_t(vertices.size());begin+=max_vertices){
            const int64_t count=std::min(max_vertices,int64_t(vertices.size())-begin);
            PackedVector3Array packed_vertices;PackedColorArray packed_colors;packed_vertices.resize(count);packed_colors.resize(count);std::copy_n(vertices.begin()+begin,count,packed_vertices.ptrw());std::copy_n(colors.begin()+begin,count,packed_colors.ptrw());
            Array arrays;arrays.resize(Mesh::ARRAY_MAX);arrays[Mesh::ARRAY_VERTEX]=packed_vertices;arrays[Mesh::ARRAY_COLOR]=packed_colors;
            if(!uv.is_empty()){PackedVector2Array values;values.resize(count);std::copy_n(uv.ptr()+begin,count,values.ptrw());arrays[Mesh::ARRAY_TEX_UV]=values;}
            BitField<Mesh::ArrayFormat> flags(0);
            if(!optical.is_empty()){
                const bool metric=!optical_shape.is_empty()||(physical_size.x>0&&physical_size.y>0);
                const int stride=metric?4:2;
                PackedFloat32Array payload;payload.resize(count*stride);
                // A single writable view avoids repeated engine calls and
                // copy-on-write checks at every new cut vertex.
                auto* dst=payload.ptrw();
                const auto* src=optical.ptr()+begin;
                const auto* shape=optical_shape.is_empty()?nullptr:optical_shape.ptr()+begin;
                for(int64_t i=0;i<count;++i){
                    *dst++=src[i].x;*dst++=src[i].y;
                    if(metric){const auto size=shape?shape[i]:physical_size;*dst++=size.x;*dst++=size.y;}
                }
                arrays[Mesh::ARRAY_CUSTOM0]=payload;
                flags=BitField<Mesh::ArrayFormat>(uint64_t(Mesh::ARRAY_FORMAT_CUSTOM0)|(uint64_t(metric?Mesh::ARRAY_CUSTOM_RGBA_FLOAT:Mesh::ARRAY_CUSTOM_RG_FLOAT)<<Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT));
            }
            mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays,Array(),Dictionary(),flags);
        }return mesh;
    }
};
// Only discard complete triangles outside the final convex shard. Retained
// geometry and RGBA are copied verbatim; malformed masks use the original path.
struct FragmentMarkBounds {
    double left=0,right=0,top=0,bottom=0;bool enabled=false;
    bool intersects(Vector2 a,Vector2 b,Vector2 c)const{return !enabled||!(std::max({a.x,b.x,c.x})<left||std::min({a.x,b.x,c.x})>right||std::max({a.y,b.y,c.y})<top||std::min({a.y,b.y,c.y})>bottom);}
};
FragmentMarkBounds fragment_mark_bounds(const Json& part,double scale,const PartMesh& source){
    FragmentMarkBounds result;auto clip=part.find("cppFragmentClip");if(clip==part.end()||!clip->is_array()||clip->size()<3)return result;
    std::vector<Vector2> mask;double largest=0,min_edge=INFINITY,min_half=1,orientation=0;
    double left=INFINITY,right=-INFINITY,top=INFINITY,bottom=-INFINITY;
    for(const auto& point:*clip){Vector2 p(float(number(point,"x")*scale),float(-number(point,"y")*scale));if(!PartMesh::valid(p))return result;mask.push_back(p);largest=std::max({largest,std::abs(double(p.x)),std::abs(double(p.y))});left=std::min(left,double(p.x));right=std::max(right,double(p.x));top=std::min(top,double(p.y));bottom=std::max(bottom,double(p.y));}
    for(size_t i=0;i<mask.size();++i){auto incoming=mask[i]-mask[(i+mask.size()-1)%mask.size()],outgoing=mask[(i+1)%mask.size()]-mask[i];double a=incoming.length(),b=outgoing.length();if(a<.001||b<.001)return result;min_edge=std::min({min_edge,a,b});double turn=incoming.cross(outgoing);if(turn!=0){if(orientation!=0&&std::signbit(turn)!=std::signbit(orientation))return result;orientation=turn;}double half=(incoming/float(a)+outgoing/float(b)).length()/2;if(half<.001)return result;min_half=std::min(min_half,half);}
    if(orientation==0)return result;
    for(const auto& p:source.vertices){if(!PartMesh::valid(Vector2(p.x,p.y)))return result;largest=std::max({largest,std::abs(double(p.x)),std::abs(double(p.y))});}
    // Include the final clip's -1e-6 half-plane tolerance, acute-corner
    // miters, float interpolation error and 100 precision-5 boolean grid cells.
    // Use the source extent as well: distant history can have larger coordinates.
    const double guard=.001+(1e-6+256*std::numeric_limits<float>::epsilon()*(largest+1)*(largest+1))/(min_edge*min_half);
    if(!std::isfinite(guard))return result;return {left-guard,right+guard,top-guard,bottom+guard,true};
}
void prune_fragment_marks(PartMesh& mesh,const Json& part,double scale){
    if(mesh.rejected||mesh.vertices.empty())return;const auto bounds=fragment_mark_bounds(part,scale,mesh);if(!bounds.enabled)return;
    size_t kept=0;for(size_t i=0;i+2<mesh.vertices.size();i+=3){auto a=mesh.vertices[i],b=mesh.vertices[i+1],c=mesh.vertices[i+2];if(!bounds.intersects({a.x,a.y},{b.x,b.y},{c.x,c.y}))continue;for(size_t k=0;k<3;++k){mesh.vertices[kept]=mesh.vertices[i+k];mesh.colors[kept]=mesh.colors[i+k];++kept;}}
    mesh.vertices.resize(kept);mesh.colors.resize(kept);
}

void track_composite_peak(const PartMesh& mesh,size_t* peak){if(peak)*peak=std::max(*peak,mesh.rejected?size_t(PartMesh::max_vertices)+1:mesh.vertices.size());}
// Split complete triangles against a convex hole without changing their color
// or material-coordinate metadata. Results are bounded by PartMesh's budget.
void cut_visual_opening(PartMesh& mesh,std::vector<Vector2> hole){
    if(hole.size()<3||mesh.vertices.empty())return;double area=0;Vector2 lo=hole.front(),hi=lo;for(size_t i=0;i<hole.size();++i){area+=hole[i].cross(hole[(i+1)%hole.size()]);lo.x=std::min(lo.x,hole[i].x);lo.y=std::min(lo.y,hole[i].y);hi.x=std::max(hi.x,hole[i].x);hi.y=std::max(hi.y,hole[i].y);}if(area<0)std::reverse(hole.begin(),hole.end());PartMesh result;
    result.vertex_limit=mesh.vertex_limit;
    for(size_t i=0;i+2<mesh.vertices.size();i+=3){auto va=mesh.vertices[i],vb=mesh.vertices[i+1],vc=mesh.vertices[i+2];Vector2 a(va.x,va.y),b(vb.x,vb.y),c(vc.x,vc.y);auto ca=mesh.colors[i],cb=mesh.colors[i+1],cc=mesh.colors[i+2];
        if(std::max({a.x,b.x,c.x})<lo.x||std::min({a.x,b.x,c.x})>hi.x||std::max({a.y,b.y,c.y})<lo.y||std::min({a.y,b.y,c.y})>hi.y){result.triangle(a,b,c,ca,cb,cc);continue;}
        double denominator=(b-a).cross(c-a);if(std::abs(denominator)<1e-9)continue;auto color=[&](Vector2 q){double u=(b-q).cross(c-q)/denominator,v=(c-q).cross(a-q)/denominator,w=1-u-v;return Color(float(ca.r*u+cb.r*v+cc.r*w),float(ca.g*u+cb.g*v+cc.g*w),float(ca.b*u+cb.b*v+cc.b*w),float(ca.a*u+cb.a*v+cc.a*w));};std::vector<Vector2> inside={a,b,c};
        for(size_t edge=0;edge<hole.size()&&!inside.empty();++edge){auto from=hole[edge],direction=hole[(edge+1)%hole.size()]-from;std::vector<Vector2> keep,outside;for(size_t k=0;k<inside.size();++k){auto q=inside[k],r=inside[(k+1)%inside.size()];double x=direction.cross(q-from),y=direction.cross(r-from);if(x>=0)keep.push_back(q);else outside.push_back(q);if((x>=0)!=(y>=0)){auto at=q+(r-q)*float(x/(x-y));keep.push_back(at);outside.push_back(at);}}for(size_t j=1;j+1<outside.size();++j)result.triangle(outside[0],outside[j],outside[j+1],color(outside[0]),color(outside[j]),color(outside[j+1]));inside=std::move(keep);}
    }if(!result.rejected)mesh=std::move(result);
}
// Use the same metre-space wound for the solid, thermal, shadow and paint
// passes. The engine's impact log is in reflected coordinates, whereas its
// accumulated section damage is recorded on the original material.
struct EngineTear {
    Vec2d center,u,v;
    double wear,phase,aperture;
    bool torn,melt;
    Vec2d edge(int step)const{
        // Unequal arc lengths along a superellipse keep the cut convex
        // for clipping while breaking up the silhouette of the exposed lip.
        const double a=(step%24+(torn&&step%6!=0?.41*std::sin((step%24)*2.65+phase):0.))*PI/12.;
        if(!torn)return u*std::cos(a)+v*std::sin(a);
        auto shape=[](double x){return std::copysign(std::pow(std::abs(x),.74),x);};
        return u*shape(std::cos(a))+v*shape(std::sin(a));
    }
};
bool engine_section(const Json& zone){
    const auto name=text(zone,"section");
    return name=="coil"||name=="core"||name=="frame"||name=="feed"||name=="nozzle"||name=="mount";
}
bool has_engine_tear(const Json& part,const Json& hit){
    auto zones=part.find("cppSectionDamage");if(zones==part.end())return false;
    const double x=number(hit,"x"),y=number(hit,"y")*(flag(part,"mirrored")?-1.:1.);
    for(const auto& zone:*zones)if((engine_section(zone)||flag(zone,"penetrated"))&&
        std::hypot(x-number(zone,"x"),y-number(zone,"y"))<=std::max({.021,number(hit,"radiusM"),number(zone,"radiusM")}))return true;
    return false;
}
EngineTear engine_tear(const Json& part,const Json& zone){
    const auto type=text(part,"typeId"),section=text(zone,"section");
    const double x=number(zone,"x"),y=number(zone,"y"),sign=flag(part,"mirrored")?-1.:1.;
    const double wear=std::clamp(number(zone,"damage"),0.,1.),growth=std::sqrt(wear);
    const auto kind=text(zone,"openingKind",flag(zone,"penetrated")?"pierce":"surface");
    const bool torn=kind=="open",melt=kind=="melt";
    const double aperture=kind=="surface"?0.:std::max(0.,number(zone,"openingRadiusM",number(zone,"radiusM")));
    const double phase=std::remainder(x*7.23+y*13.07,2.*PI);
    const bool along=section=="frame"||section=="coil";
    const double a=(section=="coil"?PI*.5:0.)+(along?.17:.52)*std::sin(phase);
    // The small orifice is surrounded by deformed material. Scale the
    // crushed zone by the hardware gauge, independently of the camera.
    const double gauge=type=="engine-daedalus-titan"?1.36:type=="engine-daedalus-bronto"?.82:.55;
    // Only the abrasion / heat halo grows with wear. The actual clear
    // opening always has the simulation's minor radius, including at zoom.
    const double depth=std::max(aperture/.68,gauge*(.22+.72*growth+(aperture>0.?.17:0.)));
    const double aspect=torn?(along?1.95:1.48)+.27*std::cos(phase*1.7):
                        melt?1.05:aperture>0.?1.13:2.15;
    const double length=depth*aspect;
    return {{x,y*sign},{length*std::cos(a),sign*length*std::sin(a)},
            {-depth*std::sin(a),sign*depth*std::cos(a)},wear,phase,aperture/depth,torn,melt};
}
double opening_pixels(const Json& hit,double scale){
    // A melted tank wall can have a subpixel hole. Only its optical bloom
    // should have a screen-space minimum, never the hole or its shadow.
    return std::max(flag(hit,"tankMelt")?0.:1.6,number(hit,"radiusM")*scale);
}
bool sectioned_truss(const Json& part){
    const auto kind=truss_kind(part);
    return kind==TrussKind::Giant||kind==TrussKind::Adapter;
}
bool fusion_piece(const Json& part){
    return part.contains("cppFusionModules")||part.contains("cppFusionRings");
}
bool modular_fusion(const Json& part){
    // Legacy cut cells may still be present on a loaded dev118 ship.
    return part.contains("cppFusionModules")&&!part.contains("cppFusionRings");
}
// Subtract a convex opening from complete triangles, preserving interpolated colors.
// This leaves transparent geometry; the star field/grid is visible through a hole.
void cut_penetrations(PartMesh& mesh,const Json& part,double scale,size_t* peak=nullptr,bool decal=false){
    track_composite_peak(mesh,peak);
    if(mesh.vertices.empty())return;
    // These parts already cut gaps per member. A second through-hole here
    // would also remove unrelated diagonals, shadows and service runs.
    if(sectioned_truss(part)||modular_fusion(part))return;
    const auto fragment_bounds=decal?fragment_mark_bounds(part,scale,mesh):FragmentMarkBounds{};
    if(auto sections=part.find("cppSectionDamage");sections!=part.end()&&!mesh.vertices.empty()){
        for(const auto& zone:*sections)if(engine_section(zone)){
            const auto tear=engine_tear(part,zone);
            if(!(tear.aperture>0.))continue;
            std::vector<Vector2> hole;
            for(int i=0;i<24;i+=tear.torn?2:1){
                const auto q=tear.center+tear.edge(i)*tear.aperture;
                hole.emplace_back(float(q.x*scale),float(-q.y*scale));
            }
            cut_visual_opening(mesh,std::move(hole));
            track_composite_peak(mesh,peak);
        }
    }
    const auto sites=part.find("cppImpactSites");if(sites==part.end())return;
    int openings=0;for(const auto& hit:*sites){if(!flag(hit,"penetrated")||has_engine_tear(part,hit)||openings++>=12)continue;Vector2 center(float(number(hit,"x")*scale),float(-number(hit,"y")*scale));double radius=opening_pixels(hit,scale);if(radius<=0.)continue;std::vector<Vector2> hole;for(int i=0;i<12;++i){double angle=i*2*PI/12;hole.push_back(center+Vector2(float(std::cos(angle)*radius),float(std::sin(angle)*radius)));}PartMesh result;result.vertex_limit=mesh.vertex_limit;
        // Repeated holes must not spend the decal budget subdividing triangles
        // which the final shard clip will remove. Keep all retained arithmetic.
        auto emit=[&](Vector2 a,Vector2 b,Vector2 c,Color ca,Color cb,Color cc){if(fragment_bounds.intersects(a,b,c))result.triangle(a,b,c,ca,cb,cc);};
        for(int i=0;i+2<mesh.vertices.size();i+=3){auto va=mesh.vertices[i],vb=mesh.vertices[i+1],vc=mesh.vertices[i+2];Vector2 a(va.x,va.y),b(vb.x,vb.y),c(vc.x,vc.y);auto ca=mesh.colors[i],cb=mesh.colors[i+1],cc=mesh.colors[i+2];if(std::max({a.x,b.x,c.x})<center.x-radius||std::min({a.x,b.x,c.x})>center.x+radius||std::max({a.y,b.y,c.y})<center.y-radius||std::min({a.y,b.y,c.y})>center.y+radius){emit(a,b,c,ca,cb,cc);continue;}
            double denominator=(b-a).cross(c-a);if(std::abs(denominator)<1e-9){emit(a,b,c,ca,cb,cc);continue;}auto color=[&](Vector2 p){double u=(b-p).cross(c-p)/denominator,v=(c-p).cross(a-p)/denominator,z=1-u-v;return Color(float(ca.r*u+cb.r*v+cc.r*z),float(ca.g*u+cb.g*v+cc.g*z),float(ca.b*u+cb.b*v+cc.b*z),float(ca.a*u+cb.a*v+cc.a*z));};std::vector<Vector2> inside={a,b,c};
            for(int edge=0;edge<12&&!inside.empty();++edge){auto from=hole[edge],direction=hole[(edge+1)%12]-from;std::vector<Vector2> keep,outside;for(size_t k=0;k<inside.size();++k){auto p=inside[k],q=inside[(k+1)%inside.size()];double x=direction.cross(p-from),y=direction.cross(q-from);if(x>=0)keep.push_back(p);else outside.push_back(p);if((x>=0)!=(y>=0)){auto at=p+(q-p)*float(x/(x-y));keep.push_back(at);outside.push_back(at);}}for(size_t j=1;j+1<outside.size();++j)emit(outside[0],outside[j],outside[j+1],color(outside[0]),color(outside[j]),color(outside[j+1]));inside=std::move(keep);}
        }track_composite_peak(result,peak);if(result.rejected){if(decal)mesh=PartMesh{};return;}mesh=std::move(result);
    }
}
struct FragmentClipBoundsStats {uint64_t calls=0,input_triangles=0,skipped_triangles=0,verified_calls=0,verified_vertices=0;};
FragmentClipBoundsStats fragment_clip_bounds_stats;
thread_local bool verify_fragment_clip_bounds=false;
struct FragmentClipBoundsVerification {
    bool previous;
    explicit FragmentClipBoundsVerification(bool enabled):previous(verify_fragment_clip_bounds){verify_fragment_clip_bounds=enabled;}
    ~FragmentClipBoundsVerification(){verify_fragment_clip_bounds=previous;}
};
void clip_fragment_mesh_impl(PartMesh& mesh,const Json& part,double scale,size_t* peak,bool decal,bool bounds_enabled){
    track_composite_peak(mesh,peak);
    if(!part.contains("cppFragmentClip"))return;CollisionRing mask;for(const auto& p:part["cppFragmentClip"])mask.push_back({number(p,"x")*scale,-number(p,"y")*scale});if(mask.size()<3)return;double area=0;for(size_t i=0;i<mask.size();++i)area+=mask[i].x*mask[(i+1)%mask.size()].y-mask[i].y*mask[(i+1)%mask.size()].x;if(area<0)std::reverse(mask.begin(),mask.end());PartMesh result;
    // A triangle clipped against N convex edges has at most N+3 vertices.
    // This finite source-derived bound permits exact chunked output, while
    // ordinary authored builders retain the existing single-surface limit.
    result.vertex_limit=std::max(PartMesh::max_vertices,int64_t(mesh.vertices.size())*int64_t(mask.size()+1));
    struct ClipEdge {Vector2 from,direction;};
    std::vector<ClipEdge> edges;edges.reserve(mask.size());
    for(size_t edge=0;edge<mask.size();++edge){
        Vector2 from(float(mask[edge].x),float(mask[edge].y)),to(float(mask[(edge+1)%mask.size()].x),float(mask[(edge+1)%mask.size()].y));
        edges.push_back({from,to-from});
    }
    const auto bounds=bounds_enabled?fragment_mark_bounds(part,scale,mesh):FragmentMarkBounds{};
    if(bounds_enabled){++fragment_clip_bounds_stats.calls;fragment_clip_bounds_stats.input_triangles+=mesh.vertices.size()/3;}
    std::vector<Vector2> polygon,next;polygon.reserve(mask.size()+3);next.reserve(mask.size()+3);
    for(int i=0;i+2<mesh.vertices.size();i+=3){
        auto va=mesh.vertices[i],vb=mesh.vertices[i+1],vc=mesh.vertices[i+2];Vector2 a(va.x,va.y),b(vb.x,vb.y),c(vc.x,vc.y);
        if(!bounds.intersects(a,b,c)){++fragment_clip_bounds_stats.skipped_triangles;continue;}
        double denominator=(b-a).cross(c-a);if(std::abs(denominator)<1e-9)continue;
        auto color=[&](Vector2 p){double u=(b-p).cross(c-p)/denominator,v=(c-p).cross(a-p)/denominator,w=1-u-v;auto x=mesh.colors[i],y=mesh.colors[i+1],z=mesh.colors[i+2];return Color(float(x.r*u+y.r*v+z.r*w),float(x.g*u+y.g*v+z.g*w),float(x.b*u+y.b*v+z.b*w),float(x.a*u+y.a*v+z.a*w));};
        polygon.clear();polygon.push_back(a);polygon.push_back(b);polygon.push_back(c);
        for(const auto& edge:edges){
            if(polygon.empty())break;
            const auto from=edge.from,direction=edge.direction;next.clear();
            for(size_t k=0;k<polygon.size();++k){auto p=polygon[k],q=polygon[(k+1)%polygon.size()];double x=direction.cross(p-from),y=direction.cross(q-from);if(x>=-1e-6)next.push_back(p);if((x>=0)!=(y>=0))next.push_back(p+(q-p)*float(x/(x-y)));}
            polygon.swap(next);
        }
        for(size_t j=1;j+1<polygon.size();++j)result.triangle(polygon[0],polygon[j],polygon[j+1],color(polygon[0]),color(polygon[j]),color(polygon[j+1]));
    }
    if(!result.rejected)mesh=std::move(result);else if(decal)mesh=PartMesh{};

    track_composite_peak(mesh,peak);
}
void clip_fragment_mesh(PartMesh& mesh,const Json& part,double scale,size_t* peak=nullptr,bool decal=false){
    if(!verify_fragment_clip_bounds||!part.contains("cppFragmentClip")){clip_fragment_mesh_impl(mesh,part,scale,peak,decal,true);return;}
    auto original=mesh;size_t original_peak=peak?*peak:0;
    clip_fragment_mesh_impl(original,part,scale,peak?&original_peak:nullptr,decal,false);
    clip_fragment_mesh_impl(mesh,part,scale,peak,decal,true);
    if(mesh.rejected!=original.rejected||mesh.vertex_limit!=original.vertex_limit||mesh.vertices.size()!=original.vertices.size()||mesh.colors.size()!=original.colors.size()||(peak&&*peak!=original_peak)||
       (!mesh.vertices.empty()&&(std::memcmp(mesh.vertices.data(),original.vertices.data(),mesh.vertices.size()*sizeof(Vector3))||std::memcmp(mesh.colors.data(),original.colors.data(),mesh.colors.size()*sizeof(Color)))))
        throw std::runtime_error("Fragment clip bounds differs from original ordered geometry");
    ++fragment_clip_bounds_stats.verified_calls;fragment_clip_bounds_stats.verified_vertices+=mesh.vertices.size();
}
struct PartPainter {
    PartMesh* builder;Vector2 origin;double cosine,sine,scale,reflection;float attenuation;
    Vector2 point(Vec2d q) const {q.y*=reflection;return origin+Vector2(float((q.x*cosine-q.y*sine)*scale),float(-(q.x*sine+q.y*cosine)*scale));}
    Color shade(Color color) const {return color.darkened(attenuation);}
    void line(Vec2d a,Vec2d b,Color color,double width_px=1) const {builder->line(point(a),point(b),shade(color),width_px);}
    void poly(const std::vector<Vec2d>& points,Color fill,Color edge=Color(),double stroke=0) const {if(points.size()<3)return;PackedVector2Array polygon;for(auto q:points)polygon.push_back(point(q));builder->polygon(polygon,shade(fill));if(stroke>0)for(size_t i=0;i<points.size();++i)line(points[i],points[(i+1)%points.size()],edge,stroke);}
    void poly(std::initializer_list<Vec2d> points,Color fill,Color edge=Color(),double stroke=0) const {poly(std::vector<Vec2d>(points),fill,edge,stroke);}
    void rect(double x,double y,double w,double h,Color fill,Color edge=Color(),double stroke=0) const {poly({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},fill,edge,stroke);}
    void circle(Vec2d center,double radius,Color fill,Color edge=Color(),double stroke=0) const {if(radius*scale<.4)return;ellipse(center,radius,radius,fill,edge,stroke,24);}
    void ellipse(Vec2d center,double rx,double ry,Color fill,Color edge=Color(),double stroke=0,int segments=24) const {std::vector<Vec2d> points;points.reserve(segments);for(int i=0;i<segments;++i){double angle=2*PI*i/segments;points.push_back({center.x+std::cos(angle)*rx,center.y+std::sin(angle)*ry});}poly(points,fill,edge,stroke);}
    void arc(Vec2d center,double rx,double ry,double start,double end,Color color,double width_px=1,int segments=20) const {Vec2d previous;for(int i=0;i<=segments;++i){double angle=start+(end-start)*i/segments;Vec2d next{center.x+rx*std::cos(angle),center.y+ry*std::sin(angle)};if(i)line(previous,next,color,width_px);previous=next;}}
    PartPainter aimed(double angle) const {double c=std::cos(angle*reflection),s=std::sin(angle*reflection);auto result=*this;result.cosine=cosine*c-sine*s;result.sine=sine*c+cosine*s;return result;}
};
size_t paint_fragment_fracture_faces(PartPainter face,const Json& part,const Json& definition,const Json& materials){
    if(!part.contains("cppFragmentClip")||!part.contains("cppFragmentVariationSeed"))return 0;
    std::vector<Vec2d> outline;for(const auto& q:part.at("cppFragmentClip"))outline.push_back({number(q,"x"),number(q,"y")});
    double min_x=1e100,max_x=-1e100,min_y=min_x,max_y=max_x;for(auto q:outline){min_x=std::min(min_x,q.x);max_x=std::max(max_x,q.x);min_y=std::min(min_y,q.y);max_y=std::max(max_y,q.y);}
    if(outline.size()<3||std::hypot(max_x-min_x,max_y-min_y)*face.scale<8.)return 0;
    const auto style=visual::fracture_style(part,definition,materials);const auto seed=uint32_t(number(part,"cppFragmentVariationSeed"));
    const auto facets=visual::fragment_fracture_facets(outline,seed,style);face.reflection=1;
    const Color edge=style==visual::FractureStyle::laminate?Color(.38,.44,.46,.40):style==visual::FractureStyle::brittle?Color(.85,.86,.82,.44):Color(.86,.90,.92,.43);
    for(const auto& facet:facets){const auto& q=facet.points;face.poly({q[0],q[1],q[2],q[3]},facet.bright?Color(edge.r,edge.g,edge.b,.18f):Color(.025,.035,.045,.28));face.line(q[3],q[2],facet.bright?edge:Color(.04,.05,.06,.5),.65);}
    return facets.size();
}
uint32_t scar_noise(uint32_t value){value^=value>>16;value*=0x7feb352dU;value^=value>>15;value*=0x846ca68bU;return value^(value>>16);}
double scar_random(uint32_t seed,unsigned index){return double(scar_noise(seed+index*0x9e3779b9U))/4294967296.;}
uint32_t scar_seed(const Json& part,const Json& site){uint32_t value=2166136261U;for(unsigned char q:text(part,"id")+text(site,"kind"))value=(value^q)*16777619U;for(const char* field:{"x","y","timeS","radiusM"}){double number_value=number(site,field);if(!std::isfinite(number_value))continue;uint64_t bits=0;std::memcpy(&bits,&number_value,sizeof(bits));value=scar_noise(value^uint32_t(bits)^uint32_t(bits>>32));}return value;}
void impact_surface_scar(const PartPainter& p,const Json& part,const Json& site,double radius,bool detail){
    Vec2d at{number(site,"x"),number(site,"y")};if(!std::isfinite(at.x+at.y+radius)||radius<=0||!std::isfinite(p.scale)||p.scale<=0||p.builder->rejected)return;
    auto normal_json=site.value("normalLocal",Json::object()),velocity_json=site.value("relativeVelocityLocalMS",Json::object());Vec2d normal{number(normal_json,"x"),number(normal_json,"y")},velocity{number(velocity_json,"x"),number(velocity_json,"y")};
    if(!std::isfinite(normal.x+normal.y)||normal.length()<1e-9){auto face=text(site,"face","front");normal=face=="top"?Vec2d{0,1}:face=="bottom"?Vec2d{0,-1}:face=="back"?Vec2d{-1,0}:Vec2d{1,0};}normal=normal/normal.length();if(!std::isfinite(velocity.x+velocity.y))velocity={};auto tangential=velocity-normal*velocity.dot(normal);double grazing=velocity.length()>1e-9?std::clamp(tangential.length()/velocity.length(),0.,1.):0.;Vec2d tangent=tangential.length()>1e-9?tangential/tangential.length():Vec2d{-normal.y,normal.x};
    const uint32_t seed=scar_seed(part,site);const double pixels=radius*p.scale;detail=detail&&pixels>=10;const bool penetrated=flag(site,"penetrated");auto kind=text(site,"kind");const bool thermal=kind=="laser"||kind=="particle"||kind=="heat"||kind=="thermal"||kind=="nuclear";const bool brittle=text(part,"tankMaterial")=="carbon-fiber"||text(part,"tankMaterial")=="sic"||text(part,"plateMaterialId")=="MAT-046"||text(part,"plateMaterialId")=="MAT-054";
    double energy=std::max(0.,number(site,"absorbedJ",number(site,"energyJ",number(site,"incidentJ"))));if(!std::isfinite(energy))energy=0;const double severity=std::clamp(.18+std::log10(1+energy)*.095+number(site,"damage")*.35,.18,1.);const float darkness=float((thermal?.32:.20)+severity*(thermal?.28:.26));
    auto triangle=[&](Vec2d a,Vec2d b,Vec2d c,Color ca,Color cb,Color cc){p.builder->triangle(p.point(a),p.point(b),p.point(c),p.shade(ca),p.shade(cb),p.shade(cc));};
    if(penetrated){
        // Keep the actual twelve-sided physical opening. The torn lip outside
        // it is interrupted, uneven and cool metallic rather than an orange ring.
        for(unsigned i=0;i<12;++i){double a=i*2*PI/12,b=(i+1)*2*PI/12;Vec2d u{std::cos(a),std::sin(a)},v{std::cos(b),std::sin(b)};double ru=1.10+.18*scar_random(seed,10+i),rv=1.10+.18*scar_random(seed,10+(i+1)%12);Color inner(.055,.060,.063,darkness),outer(.11,.115,.12,0);triangle(at+u*radius,at+v*radius,at+v*(radius*rv),inner,inner,outer);triangle(at+u*radius,at+v*(radius*rv),at+u*(radius*ru),inner,outer,outer);
            if(pixels>=6&&scar_random(seed,40+i)>.30){auto a0=at+u*(radius*1.025),a1=at+(u*.30+v*.70)*(radius*(1.025+.035*scar_random(seed,60+i)));double light=.35+.24*std::max(0.,u.dot(Vec2d{-.6,.8}));p.line(a0,a1,Color(float(light),float(light*1.02),float(light*1.03),float(.25+.22*severity)),.5+severity*.45);}}
    }else{
        // A glancing hit leaves an elongated scrape running with the surface
        // component of the incident velocity; a head-on contact leaves a shallow
        // compact depression. Stable unequal lobes break up the circular stamp.
        Vec2d center=at-normal*(radius*(.20+.08*grazing))+tangent*(radius*.12*grazing);double length=radius*(.72+grazing*.82),depth=radius*(.45-grazing*.18);const unsigned stride=pixels>=18?1:2;Color middle(thermal?.055f:.070f,thermal?.047f:.074f,thermal?.042f:.078f,darkness);
        for(unsigned i=0;i<16;i+=stride){auto edge=[&](unsigned n){double angle=(n%16)*2*PI/16,rough=.78+.24*scar_random(seed,80+n%16);return center+tangent*(std::cos(angle)*length*rough)+normal*(std::sin(angle)*depth*rough);};auto a=edge(i),b=edge(i+stride);float aa=float((.035+.08*scar_random(seed,110+i))*severity),ab=float((.035+.08*scar_random(seed,110+(i+stride)%16))*severity);triangle(center,a,b,middle,Color(.16,.17,.18,aa),Color(.16,.17,.18,ab));}
        if(detail){int streaks=2+int(grazing*2);for(int i=0;i<streaks;++i){double side=(scar_random(seed,140+i)-.5)*depth*1.4;auto start=center-normal*side-tangent*(length*(.15+.25*scar_random(seed,150+i))),end=center-normal*side+tangent*(length*(.35+.48*scar_random(seed,160+i)));p.line(start,end,Color(.44,.46,.47,float(.16+.21*severity)),.5+.25*scar_random(seed,170+i));}}
    }
    if(detail){
        const unsigned cracks=brittle?4:penetrated?2:1;for(unsigned i=0;i<cracks;++i){double angle=2*PI*scar_random(seed,200+i);Vec2d direction{std::cos(angle),std::sin(angle)};if(!penetrated&&direction.dot(normal)>.1)direction=direction-normal*(direction.dot(normal)+.1);direction=direction/std::max(1e-9,direction.length());double start=penetrated?1.04:.45,reach=(brittle?.35:.18)+scar_random(seed,220+i)*(brittle?.55:.30);auto a=at+direction*(radius*start),b=a+direction*(radius*reach*.55)+tangent*(radius*(scar_random(seed,240+i)-.5)*.12),c=b+direction*(radius*reach*.45)-tangent*(radius*(scar_random(seed,260+i)-.5)*.14);p.line(a,b,Color(.040,.044,.047,float(.20+.25*severity)),brittle?.7:.55);if(pixels>=20)p.line(b,c,Color(.08,.085,.09,float(.10+.18*severity)),.5);}
        const unsigned pits=thermal?4:2;for(unsigned i=0;i<pits;++i){double angle=2*PI*scar_random(seed,300+i),distance=radius*(penetrated?1.12+.15*scar_random(seed,320+i):.22+.38*scar_random(seed,320+i));auto point=at+Vec2d{std::cos(angle),std::sin(angle)}*distance;double size=std::max(.30/p.scale,radius*(.018+.025*scar_random(seed,340+i)));p.ellipse(point,size,size*(.45+.3*scar_random(seed,360+i)),Color(.065,.065,.062,float(.25+.20*severity)),Color(),0,8);if(pixels>=28)p.line(point-tangent*size,point+tangent*size,Color(.46,.44,.39,.24),.5);}
    }
}
// Clip the cooled rim and its independent glow to the same curved hull.
// The interior edge follows the same 12 vertices as cut_penetrations().
// Shape variation depends only on the contact location, never the clock.
void tank_melt_art(const PartPainter& p,const Json& site,PartMesh* hot,double sun){
    const Vec2d center{number(site,"x"),number(site,"y")};
    const double r=number(site,"radiusM");
    if(!(r>0.)||!std::isfinite(center.x+center.y+r))return;
    const bool open=flag(site,"penetrated");
    const double phase=center.x*47.+center.y*31.;
    const auto light=float(.26+.74*sun);
    auto steel=[&](double v,double alpha){return Color(v*.97*light,v*light,v*1.04*light,alpha);};
    for(int i=0;i<12;++i){
        const double a=i*PI/6.,b=(i+1)*PI/6.;
        const Vec2d u{std::cos(a)*r,std::sin(a)*r},v{std::cos(b)*r,std::sin(b)*r};
        auto bead=[&](double t){return .17+.045*std::sin(3*t+phase)+.035*std::cos(5*t-phase);};
        const auto aa=bead(a),bb=bead(b);
        auto band=[&](PartMesh& m,double offset,double width,double from,double to,Color inner,Color outer){
            auto at=[&](Vec2d d,double w,double t){return p.point(center+d*(offset+width*t+w*t));};
            m.quad(at(u,aa,from),at(v,bb,from),at(v,bb,to),at(u,aa,to),inner,inner,outer,outer);
        };
        auto& metal=*p.builder;
        const double gleam=.46+.28*std::cos(a+phase*.13)+.19*std::sin(4*a+phase);
        if(!open){
            const auto stain=Color(.12,.073,.045,.7);
            metal.triangle(p.point(center),p.point(center+u),p.point(center+v),stain,steel(.10,.48),steel(.10,.48));
            if(hot){
                const Color edge(1.,.36,.035,.85);
                hot->triangle(p.point(center),p.point(center+u),p.point(center+v),Color(1.,.94,.7),edge,edge);
            }
        }
        // Darkened alloy, tempered band and a raised resolidified lip.
        band(metal,1.,1.85,0.,1.,steel(.052,.92),steel(.15,0.));
        band(metal,1.,.59,0.,1.,Color(.43,.21,.087,.87),Color(.12,.17,.26,.23));
        if(open){
            band(metal,1.,0.,0.,.72,steel(.047,1.),steel(gleam,1.));
            band(metal,1.,0.,.72,1.12,steel(gleam+.13,.96),steel(.12,.84));
        }
        if(hot){
            band(*hot,1.,1.68,0.,1.,Color(1.,.17,.012,.56),Color(.85,.058,.009,0.));
            band(*hot,1.,.42,0.,1.,Color(1.,.63,.09,.98),Color(1.,.16,.009,0.));
            if(open)band(*hot,1.,.02,0.,1.,Color(1.,.95,.69,.99),Color(1.,.59,.055,.60+.39*gleam));
        }
    }
}
struct CachedPartMesh {
    mutable std::string module_hits;
    mutable Ref<ArrayMesh> module_marks;
    Ref<ArrayMesh> rims;
    std::vector<std::pair<double,Ref<ArrayMesh>>> hot_rims;
    std::vector<std::pair<size_t,Ref<ArrayMesh>>> tank_rims;
    size_t rim_bytes=0;
    Ref<ArrayMesh> mesh,interior,scars,masked_scars,annotations,emission,local_emission,body,armor;PartDecalLayers decals;size_t bytes=0;uint64_t used=0;size_t shadow_prefix_vertices=0,composite_peak_vertices=0;unsigned fragment_void=0;};
#include "fragment_parent_geometry.inc"
// Damage is paint on existing material, never an independent circular object.
// Source masks use the rendered triangles, including narrow pipes and bores;
// the physical collider and convex fracture envelope are deliberately not used.
struct ScarSupportEntry {moonflight::visual::ShadowRegion region;size_t bytes=0;uint64_t used=0;};
std::map<std::string,ScarSupportEntry> scar_support_cache;
size_t scar_support_bytes=0;uint64_t scar_support_serial=0,scar_support_builds=0,scar_support_hits=0,scar_support_failures=0;
constexpr size_t scar_support_budget=8*1024*1024,scar_vertex_budget=262143;
struct MarkBounds {float left=INFINITY,right=-INFINITY,top=INFINITY,bottom=-INFINITY;};
MarkBounds mark_bounds(const PartMesh& mesh){MarkBounds b;for(auto q:mesh.vertices){b.left=std::min(b.left,q.x);b.right=std::max(b.right,q.x);b.top=std::min(b.top,q.y);b.bottom=std::max(b.bottom,q.y);}return b;}
bool mark_triangle_overlaps(Vector2 a,Vector2 b,Vector2 c,const MarkBounds& bounds){return std::max({a.x,b.x,c.x})>=bounds.left&&std::min({a.x,b.x,c.x})<=bounds.right&&std::max({a.y,b.y,c.y})>=bounds.top&&std::min({a.y,b.y,c.y})<=bounds.bottom;}
Color triangle_color(const PartMesh& mesh,size_t i,Vector2 p){auto va=mesh.vertices[i],vb=mesh.vertices[i+1],vc=mesh.vertices[i+2];Vector2 a(va.x,va.y),b(vb.x,vb.y),c(vc.x,vc.y);double denominator=(b-a).cross(c-a);if(std::abs(denominator)<1e-12)return Color();double x=(b-p).cross(c-p)/denominator,y=(c-p).cross(a-p)/denominator,z=1-x-y;auto ca=mesh.colors[i],cb=mesh.colors[i+1],cc=mesh.colors[i+2];return Color(float(ca.r*x+cb.r*y+cc.r*z),float(ca.g*x+cb.g*y+cc.g*z),float(ca.b*x+cb.b*y+cc.b*z),float(ca.a*x+cb.a*y+cc.a*z));}
bool surface_mark_region(const MarkBounds& bounds,std::initializer_list<const PartMesh*> sources,const PartMesh* tagged_source,moonflight::visual::ShadowRegion& region){
    using namespace moonflight::visual;
    std::vector<ShadowRing> masks;std::string key;size_t input_vertices=0;
    for(const auto* source:sources){if(!source||source->rejected)continue;for(size_t i=0;i+2<source->vertices.size();i+=3){auto va=source->vertices[i],vb=source->vertices[i+1],vc=source->vertices[i+2];Vector2 a(va.x,va.y),b(vb.x,vb.y),c(vc.x,vc.y);if(!mark_triangle_overlaps(a,b,c,bounds)||std::abs((b-a).cross(c-a))<1e-8)continue;if(source!=tagged_source&&source->colors[i]==Color(0,0,0,0)&&source->colors[i+1]==Color(0,0,0,0)&&source->colors[i+2]==Color(0,0,0,0))continue;ShadowRing ring={{a.x,a.y},{b.x,b.y},{c.x,c.y}};for(auto p:ring){key.append(reinterpret_cast<const char*>(&p.x),sizeof(float));key.append(reinterpret_cast<const char*>(&p.y),sizeof(float));}masks.push_back(std::move(ring));input_vertices+=3;}}
    if(masks.empty())return false;if(input_vertices>262144){++scar_support_failures;return false;}
    auto found=scar_support_cache.find(key);ShadowGeometryFailure failure;
    if(found!=scar_support_cache.end()){++scar_support_hits;found->second.used=++scar_support_serial;region=found->second.region;}
    else {++scar_support_builds;if(!shadow_union(masks,region,failure)){++scar_support_failures;return false;}size_t bytes=key.size()*2+input_vertices*sizeof(ShadowPoint)*4+2048;for(const auto& ring:region.contours)bytes+=ring.size()*sizeof(ShadowPoint)*4+128;if(bytes<=scar_support_budget){while(!scar_support_cache.empty()&&(scar_support_cache.size()>=64||scar_support_bytes+bytes>scar_support_budget)){auto oldest=std::min_element(scar_support_cache.begin(),scar_support_cache.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});scar_support_bytes-=oldest->second.bytes;scar_support_cache.erase(oldest);}scar_support_bytes+=bytes;scar_support_cache.emplace(std::move(key),ScarSupportEntry{region,bytes,++scar_support_serial});}}
    return true;
}
PartMesh clip_surface_marks(const PartMesh& marks,std::initializer_list<const PartMesh*> sources,const PartMesh* tagged_source=nullptr,moonflight::visual::ShadowRegion* covered=nullptr,const MarkBounds* original_bounds=nullptr){
    using namespace moonflight::visual;PartMesh result;result.vertex_limit=scar_vertex_budget;if(marks.vertices.empty())return result;
    // Filtering paint must retain the original carrier union and cache key.
    ShadowRegion region;ShadowGeometryFailure failure;
    if(!surface_mark_region(original_bounds?*original_bounds:mark_bounds(marks),sources,tagged_source,region))return result;
    if(covered)*covered=region;
    for(size_t i=0;i+2<marks.vertices.size();i+=3){auto a=marks.vertices[i],b=marks.vertices[i+1],c=marks.vertices[i+2];if(std::abs(Vector2(b.x-a.x,b.y-a.y).cross(Vector2(c.x-a.x,c.y-a.y)))<1e-8)continue;std::vector<ShadowTriangle> triangles;if(!shadow_intersection_triangles(region,{{a.x,a.y},{b.x,b.y},{c.x,c.y}},scar_vertex_budget-result.vertices.size(),triangles,failure)){++scar_support_failures;return PartMesh{};}for(const auto& t:triangles){Vector2 x(t[0].x,t[0].y),y(t[1].x,t[1].y),z(t[2].x,t[2].y);result.triangle(x,y,z,triangle_color(marks,i,x),triangle_color(marks,i,y),triangle_color(marks,i,z));}}
    if(result.rejected){++scar_support_failures;return PartMesh{};}return result;
}
bool clip_marks_to_faces(const PartMesh& marks,const std::vector<moonflight::visual::ShadowTriangle>& triangles,PartMesh& output){
    PartMesh result;result.vertex_limit=scar_vertex_budget;
    struct Point {double x,y;};auto side=[](Point a,Point b,Point p){return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x);};
    result.vertices.reserve(marks.vertices.size());
    result.colors.reserve(marks.colors.size());
    struct Face {MarkBounds bounds;std::array<Point,3> points;};
    std::vector<Face> faces;
    faces.reserve(triangles.size());
    for(const auto& triangle:triangles){
        const auto a=triangle[0],b=triangle[1],c=triangle[2];
        Face face;
        face.bounds={std::min({a.x,b.x,c.x}),std::max({a.x,b.x,c.x}),std::min({a.y,b.y,c.y}),std::max({a.y,b.y,c.y})};
        auto& pts=face.points;
        pts={Point{a.x,a.y},Point{b.x,b.y},Point{c.x,c.y}};
        if(side(pts[0],pts[1],pts[2])<0)std::swap(pts[1],pts[2]);
        faces.push_back(face);
    }
    for(size_t i=0;i+2<marks.vertices.size();i+=3){
        auto a=marks.vertices[i],b=marks.vertices[i+1],c=marks.vertices[i+2];
        if(std::abs(Vector2(b.x-a.x,b.y-a.y).cross(Vector2(c.x-a.x,c.y-a.y)))<1e-8)continue;
        const MarkBounds bounds{std::min({a.x,b.x,c.x}),std::max({a.x,b.x,c.x}),std::min({a.y,b.y,c.y}),std::max({a.y,b.y,c.y})};
        for(const auto& face:faces){
            const auto& box=face.bounds;
            if(bounds.left>box.right||bounds.right<box.left||bounds.top>box.bottom||bounds.bottom<box.top)continue;
            const auto& clip=face.points;
            // At most six distinct vertices survive a triangle-on-triangle
            // clip. Two fixed buffers avoid thousands of temporary allocations
            // per salvo. Room for 3 * 2^3 also covers coincident duplicates.
            Point buffers[2][24];
            auto* polygon=buffers[0];auto* next=buffers[1];
            polygon[0]={a.x,a.y};polygon[1]={b.x,b.y};polygon[2]={c.x,c.y};
            // Most lip triangles lie entirely on a single carrier face.
            // Reject disjoint faces and preserve uncut colors without
            // recomputing barycentric coordinates at their own vertices.
            bool whole=true,outside=false;
            for(size_t edge=0;edge<3;++edge){
                const auto v=clip[edge],w=clip[(edge+1)%3];
                const int negative=int(side(v,w,polygon[0])<0)+int(side(v,w,polygon[1])<0)+int(side(v,w,polygon[2])<0);
                if(negative==3){outside=true;break;}
                if(negative)whole=false;
            }
            if(outside)continue;
            if(whole){
                result.triangle({a.x,a.y},{b.x,b.y},{c.x,c.y},marks.colors[i],marks.colors[i+1],marks.colors[i+2]);
                if(result.rejected)return false;
                break;
            }
            size_t count=3;
            for(size_t edge=0;edge<3&&count;++edge){
                size_t kept=0;
                for(size_t k=0;k<count;++k){
                    auto p=polygon[k],q=polygon[(k+1)%count];
                    double x=side(clip[edge],clip[(edge+1)%3],p),y=side(clip[edge],clip[(edge+1)%3],q);
                    if(x>=0)next[kept++]=p;
                    if((x>=0)!=(y>=0)){
                        double f=x/(x-y);
                        next[kept++]={p.x+(q.x-p.x)*f,p.y+(q.y-p.y)*f};
                    }
                }
                std::swap(polygon,next);
                count=kept;
            }
            for(size_t k=1;k+1<count;++k){
                const Vector2 x{float(polygon[0].x),float(polygon[0].y)};
                const Vector2 y{float(polygon[k].x),float(polygon[k].y)};
                const Vector2 z{float(polygon[k+1].x),float(polygon[k+1].y)};
                if(std::abs((y-x).cross(z-x))<=1e-10)continue;
                result.triangle(x,y,z,triangle_color(marks,i,x),triangle_color(marks,i,y),triangle_color(marks,i,z));
            }
            if(result.rejected)return false;
        }
    }
    output=std::move(result);return true;
}
// Distributivity lets a plain structural shard use its uncut carrier once:
// ((fittings - holes) union body union armor) - holes, intersect fragment
// equals (fittings union body union armor) intersect fragment - holes.
// Preserve every source paint triangle and its alpha compositing order. Only
// the shared support region is triangulated; no serial hole-cut triangle fan
// can inflate the next union or erase visible scars by exhausting its budget.
bool clip_fragment_surface_marks(const PartMesh& marks,std::initializer_list<const PartMesh*> sources,const PartMesh* tagged_source,const Json& part,double scale,const MarkBounds& original_bounds,PartMesh& output){
    using namespace moonflight::visual;
    if(marks.rejected||!std::isfinite(scale)||scale<=0)return false;
    auto fragment_json=part.find("cppFragmentClip");if(fragment_json==part.end()||!fragment_json->is_array())return false;
    ShadowRing fragment;for(const auto& q:*fragment_json)fragment.push_back({float(number(q,"x")*scale),float(-number(q,"y")*scale)});
    std::vector<ShadowRing> holes;int openings=0;auto sites=part.find("cppImpactSites");
    if(sites!=part.end()&&sites->is_array())for(const auto& hit:*sites){
        if(!flag(hit,"penetrated")||openings++>=12)continue;
        Vector2 center(float(number(hit,"x")*scale),float(-number(hit,"y")*scale));double radius=opening_pixels(hit,scale);ShadowRing hole;
        for(int i=0;i<12;++i){double angle=i*2*PI/12;auto at=center+Vector2(float(std::cos(angle)*radius),float(std::sin(angle)*radius));hole.push_back({at.x,at.y});}holes.push_back(std::move(hole));
    }
    ShadowRegion carrier,visible;ShadowGeometryFailure failure;std::vector<ShadowTriangle> triangles;
    if(!surface_mark_region(original_bounds,sources,tagged_source,carrier)||!shadow_fragment_region(carrier,fragment,holes,visible,failure)||!shadow_region_triangles(visible,scar_vertex_budget,triangles,failure))return false;
    return clip_marks_to_faces(marks,triangles,output);
}
struct MaskedSurfaceMarks {PartMesh marks,metadata;};
MaskedSurfaceMarks project_surface_marks(const PartMesh& marks,const PartMesh& surface){
    MaskedSurfaceMarks result;result.marks.vertex_limit=result.metadata.vertex_limit=scar_vertex_budget;if(marks.vertices.empty()||surface.vertices.empty())return result;
    const auto bounds=mark_bounds(marks);
    for(size_t j=0;j+2<surface.vertices.size();j+=3){auto sa=surface.vertices[j],sb=surface.vertices[j+1],sc=surface.vertices[j+2];Vector2 a(sa.x,sa.y),b(sb.x,sb.y),c(sc.x,sc.y);if(!mark_triangle_overlaps(a,b,c,bounds))continue;double turn=(b-a).cross(c-a);if(std::abs(turn)<1e-8)continue;std::array<Vector2,3> clip={a,b,c};if(turn<0)std::swap(clip[1],clip[2]);MarkBounds sbounds;sbounds.left=std::min({a.x,b.x,c.x});sbounds.right=std::max({a.x,b.x,c.x});sbounds.top=std::min({a.y,b.y,c.y});sbounds.bottom=std::max({a.y,b.y,c.y});
        for(size_t i=0;i+2<marks.vertices.size();i+=3){auto ma=marks.vertices[i],mb=marks.vertices[i+1],mc=marks.vertices[i+2];Vector2 x(ma.x,ma.y),y(mb.x,mb.y),z(mc.x,mc.y);if(!mark_triangle_overlaps(x,y,z,sbounds)||std::abs((y-x).cross(z-x))<1e-8)continue;std::vector<Vector2> polygon={x,y,z};for(size_t edge=0;edge<3&&!polygon.empty();++edge){auto from=clip[edge],direction=clip[(edge+1)%3]-from;std::vector<Vector2> next;for(size_t k=0;k<polygon.size();++k){auto p=polygon[k],q=polygon[(k+1)%polygon.size()];double side=direction.cross(p-from),other=direction.cross(q-from);if(side>=-1e-6)next.push_back(p);if((side>=0)!=(other>=0))next.push_back(p+(q-p)*float(side/(side-other)));}polygon=std::move(next);}for(size_t k=1;k+1<polygon.size();++k){auto p=polygon[0],q=polygon[k],r=polygon[k+1];result.marks.triangle(p,q,r,triangle_color(marks,i,p),triangle_color(marks,i,q),triangle_color(marks,i,r));result.metadata.triangle(p,q,r,triangle_color(surface,j,p),triangle_color(surface,j,q),triangle_color(surface,j,r));}}
    }
    if(result.marks.rejected||result.metadata.rejected){++scar_support_failures;return {};}
    return result;
}
void exclude_covered_marks(MaskedSurfaceMarks& mesh,const moonflight::visual::ShadowRegion& covered){
    using namespace moonflight::visual;if(!covered.data||mesh.marks.vertices.empty())return;MaskedSurfaceMarks result;result.marks.vertex_limit=result.metadata.vertex_limit=scar_vertex_budget;
    for(size_t i=0;i+2<mesh.marks.vertices.size();i+=3){auto a=mesh.marks.vertices[i],b=mesh.marks.vertices[i+1],c=mesh.marks.vertices[i+2];if(std::abs(Vector2(b.x-a.x,b.y-a.y).cross(Vector2(c.x-a.x,c.y-a.y)))<1e-8)continue;std::vector<ShadowTriangle> triangles;ShadowGeometryFailure failure;if(!shadow_subtract_triangles({{a.x,a.y},{b.x,b.y},{c.x,c.y}},covered,scar_vertex_budget-result.marks.vertices.size(),triangles,failure)){++scar_support_failures;mesh={};return;}for(const auto& t:triangles){Vector2 x(t[0].x,t[0].y),y(t[1].x,t[1].y),z(t[2].x,t[2].y);result.marks.triangle(x,y,z,triangle_color(mesh.marks,i,x),triangle_color(mesh.marks,i,y),triangle_color(mesh.marks,i,z));result.metadata.triangle(x,y,z,triangle_color(mesh.metadata,i,x),triangle_color(mesh.metadata,i,y),triangle_color(mesh.metadata,i,z));}}
    if(result.marks.rejected||result.metadata.rejected){++scar_support_failures;mesh={};return;}mesh=std::move(result);
}
// Geometry2D rounds polygon coordinates through ClipperD (precision 5).
// Keep a much wider gap than that grid; touching, tiny, extreme or nonfinite
// inputs retain the original polygon operation. Bounds never change a ring.
constexpr double shadow_clip_guard=.001;
struct ShadowBounds {double left=INFINITY,right=-INFINITY,bottom=INFINITY,top=-INFINITY;bool finite=false,union_safe=false;};
ShadowBounds shadow_bounds(const PackedVector2Array& ring){
    ShadowBounds bounds;if(ring.size()<3)return bounds;double twice_area=0,perimeter=0;
    for(int64_t i=0;i<ring.size();++i){const auto a=ring[i],b=ring[(i+1)%ring.size()];if(!std::isfinite(a.x)||!std::isfinite(a.y)||std::abs(a.x)>1e6||std::abs(a.y)>1e6)return ShadowBounds();bounds.left=std::min(bounds.left,double(a.x));bounds.right=std::max(bounds.right,double(a.x));bounds.bottom=std::min(bounds.bottom,double(a.y));bounds.top=std::max(bounds.top,double(a.y));twice_area+=double(a.x)*b.y-double(a.y)*b.x;perimeter+=std::hypot(double(b.x)-a.x,double(b.y)-a.y);}
    bounds.finite=true;
    // A disjoint union can still return one ring when Clipper drops a
    // degenerate input. Only bypass it when both inputs have robust area.
    bounds.union_safe=std::isfinite(twice_area)&&std::isfinite(perimeter)&&std::abs(twice_area)>4*shadow_clip_guard*perimeter+8*shadow_clip_guard*shadow_clip_guard;
    return bounds;
}
bool shadow_bounds_disjoint(const ShadowBounds& a,const ShadowBounds& b){return a.finite&&b.finite&&(a.right+shadow_clip_guard<b.left||b.right+shadow_clip_guard<a.left||a.top+shadow_clip_guard<b.bottom||b.top+shadow_clip_guard<a.bottom);}
struct ShadowMask {PackedVector2Array ring;ShadowBounds bounds;};
using moonflight::visual::ShadowProjectionBox;
struct ShadowReceiver {std::vector<PackedVector2Array> local_receivers;std::vector<ShadowBounds> local_bounds;ShadowProjectionBox box;moonflight::visual::ShadowRegion region;moonflight::visual::ShadowGeometryFailure union_failure{};size_t bytes=0;uint64_t used=0;};
struct ShadowCandidate {
    size_t index=0;
    double reach=0;
    // Ordinary casters and intact engines fit inline. A cut engine can
    // contain hundreds of convex cells. Never alias ring 32/64 with ring 0.
    uint64_t first=0;
    std::vector<uint64_t> extra;
    void include(size_t ring){
        const uint64_t bit=uint64_t(1)<<(ring%64);
        const size_t word=ring/64;
        if(!word){first|=bit;return;}
        if(extra.size()<word)extra.resize(word);
        extra[word-1]|=bit;
    }
    bool visible(size_t ring)const{
        const size_t word=ring/64;
        const uint64_t bits=!word?first:word<=extra.size()?extra[word-1]:0;
        return (bits&(uint64_t(1)<<(ring%64)))!=0;
    }
    bool empty()const{return !first&&extra.empty();}
};
struct ShadowInput {std::shared_ptr<ShadowReceiver> receiver;std::vector<ShadowCandidate> candidates;};
struct ShadowStageProfile {uint64_t receiver_us=0,key_us=0,hull_us=0,union_us=0,intersect_us=0,triangulate_us=0,feather_us=0,composite_us=0,cuts_us=0,fragment_us=0,upload_us=0,candidate_rings=0,merges=0,intersections=0,triangulations=0,feather_edges=0,union_aabb_rejects=0,intersection_aabb_rejects=0;};
uint64_t shadow_rings_examined=0,shadow_rings_out_of_reach=0;
ShadowStageProfile shadow_stage_profile;
uint64_t shadow_stamp(bool enabled){return enabled?Time::get_singleton()->get_ticks_usec():0;}
void shadow_elapsed(bool enabled,uint64_t start,uint64_t& total){if(enabled)total+=Time::get_singleton()->get_ticks_usec()-start;}
struct ShadowStageTimer {bool enabled;uint64_t start;uint64_t& total;ShadowStageTimer(bool e,uint64_t& t):enabled(e),start(shadow_stamp(e)),total(t){}~ShadowStageTimer(){shadow_elapsed(enabled,start,total);}};
std::map<std::string,std::shared_ptr<ShadowReceiver>> shadow_receivers;
constexpr size_t shadow_receiver_budget=4*1024*1024;
size_t shadow_receiver_bytes=0;uint64_t shadow_receiver_serial=0,shadow_receiver_builds=0,shadow_receiver_hits=0;
template<class T>void append_shadow_bits(std::string& key,const T& value){key.append(reinterpret_cast<const char*>(&value),sizeof(value));}
void append_shadow_text(std::string& key,const std::string& value){append_shadow_bits(key,value.size());key+=value;}
struct CachedShadowOverlay {PartMesh raw;Ref<ArrayMesh> mesh;size_t peak_vertices=0,bytes=0;uint64_t used=0;std::string legacy_key;};
struct CachedShadowRelief {std::map<std::string,double> values;std::vector<std::vector<ShadowProjectionBox>> ring_boxes;size_t bytes=0;uint64_t used=0;};
std::map<std::string,std::shared_ptr<CachedShadowOverlay>> shadow_overlays;
std::map<std::string,std::shared_ptr<CachedShadowRelief>> shadow_reliefs;
constexpr size_t shadow_overlay_budget=16*1024*1024,shadow_overlay_entry_budget=16*1024*1024,shadow_overlay_entry_limit=2048,shadow_relief_budget=4*1024*1024;
size_t shadow_overlay_bytes=0,shadow_relief_bytes=0;
uint64_t shadow_overlay_serial=0,shadow_relief_serial=0,shadow_overlay_builds=0,shadow_overlay_hits=0,shadow_overlay_evictions=0,shadow_relief_builds=0,generic_base_builds=0,generic_base_hits=0,generic_composite_fallbacks=0;
uint64_t generic_emission_builds=0,generic_emission_skips=0;
uint64_t engine_invariant_light_key_uses=0,engine_invariant_light_key_changes=0,engine_invariant_light_key_hits=0;
uint64_t ciws_ammo_invariant_key_uses=0,ciws_ammo_invariant_mesh_hits=0;
bool engine_light_key_is_invariant(const Json& part,bool authored_engine_body,bool legacy_composite,bool cpu_lit_fittings){
    return authored_engine_body&&!legacy_composite&&!cpu_lit_fittings&&!part.contains("cppFragmentClip")&&(!part.contains("armor")||part["armor"].empty());
}
double shadow_overlay_build_ms=0;
uint64_t shadow_batch_builds=0,shadow_batch_fallbacks=0,shadow_batch_budget_fallbacks=0,shadow_batch_holes=0,shadow_batch_max_input_rings=0,shadow_batch_clip_triangulate_us=0;
struct WeaponThermalSurfaces {PartMesh body,local;};
WeaponThermalSurfaces partition_weapon_thermal_surfaces(const PartMesh& carrier,const PartMesh& local_candidate){
    using namespace moonflight::visual;WeaponThermalSurfaces result;ShadowRegion source,local;ShadowGeometryFailure failure;
    auto region=[&](const PartMesh& mesh,ShadowRegion& output){std::vector<ShadowRing> rings;for(size_t i=0;i+2<mesh.vertices.size();i+=3){const auto a=mesh.vertices[i],b=mesh.vertices[i+1],c=mesh.vertices[i+2];if(std::abs((double(b.x)-a.x)*(double(c.y)-a.y)-(double(b.y)-a.y)*(double(c.x)-a.x))<1e-8)continue;rings.push_back({{a.x,a.y},{b.x,b.y},{c.x,c.y}});}return shadow_union(rings,output,failure);};
    if(!region(carrier,source)||!region(local_candidate,local))throw std::runtime_error("Weapon thermal source union failed");
    auto append=[](PartMesh& mesh,const std::vector<ShadowTriangle>& triangles){for(const auto& t:triangles)mesh.triangle({t[0].x,t[0].y},{t[1].x,t[1].y},{t[2].x,t[2].y},Color(1,1,1),Color(1,1,1),Color(1,1,1));};
    std::vector<ShadowTriangle> local_triangles;if(!shadow_region_intersection_triangles(source,local,PartMesh::max_vertices,local_triangles,failure))throw std::runtime_error("Weapon local thermal support intersection failed");append(result.local,local_triangles);
    if(carrier.vertices.empty())return result;const auto bounds=mark_bounds(carrier);std::vector<ShadowTriangle> source_triangles;
    if(!shadow_intersection_triangles(source,{{bounds.left-1,bounds.top-1},{bounds.right+1,bounds.top-1},{bounds.right+1,bounds.bottom+1},{bounds.left-1,bounds.bottom+1}},PartMesh::max_vertices,source_triangles,failure))throw std::runtime_error("Weapon thermal carrier triangulation failed");
    for(const auto& t:source_triangles){std::vector<ShadowTriangle> body;if(!shadow_subtract_triangles({t[0],t[1],t[2]},local,PartMesh::max_vertices-result.body.vertices.size(),body,failure))throw std::runtime_error("Weapon body thermal partition failed");append(result.body,body);}
    if(result.body.rejected||result.local.rejected)throw std::runtime_error("Weapon thermal surfaces exceed the hard vertex budget");return result;
}
struct NtrLocalMesh {Ref<ArrayMesh> body,emission,local_emission;PackedVector3Array emission_vertices;PackedInt32Array emission_indices;size_t bytes=0,vertices=0,indices=0;uint64_t used=0;bool chemical=false,rcs=false,battery=false,ciws=false,laser=false,radar=false,rtg=false,infrared=false;};
struct TankMetreMesh {Ref<ArrayMesh> mesh;size_t bytes=0;uint64_t used=0;};
std::map<std::string,TankMetreMesh> tank_metre_meshes;
constexpr size_t tank_metre_budget=16*1024*1024,tank_metre_entry_limit=256;
size_t tank_metre_bytes=0;uint64_t tank_metre_serial=0,tank_metre_builds=0,tank_metre_hits=0;
std::map<std::string,NtrLocalMesh> ntr_local_meshes;
constexpr size_t ntr_local_budget=64*1024*1024;
constexpr size_t ntr_local_entry_limit=192;
size_t ntr_local_bytes=0;uint64_t ntr_local_serial=0,ntr_local_builds=0,ntr_local_hits=0,ntr_emission_builds=0;
double ntr_local_build_ms=0;
bool ntr_shared_surface(const Json& part,bool retain_disabled=false){
    if(fusion_piece(part))return false;
    if(flag(part,"breached")||flag(part,"cppFragment")||(!retain_disabled&&!flag(part,"enabled",true)))return false;
    for(const auto* field:{"cppImpactSites","cppFragmentClip","armor","shellDamageSites","cppSectionDamage"}){auto it=part.find(field);if(it!=part.end()&&!it->empty())return false;}
    return true;
}
NtrLocalMesh& ntr_local_mesh(const Json& def,bool detail,bool glow,int ciws_layer=-1,int laser_layer=-1,const std::string* base_key=nullptr,int infrared_layer=-1){
    // Metre-space meshes survive arbitrary zoom, movement and temperature.
    // Keep them apart from pixel-width marks/shadows and their per-scale LRU.
    const bool propulsion=def.contains("fusionVariant")||is_ntr_definition(def)||is_chemical_engine_definition(def)||is_rcs_definition(def);
    std::string key=base_key?*base_key:engine_geometry_cache_key(def,detail);
    if(ciws_layer>=0)key+="|layer="+std::to_string(ciws_layer);
    if(laser_layer>=0)key+="|laser-layer="+std::to_string(laser_layer);
    if(infrared_layer>=0)key+="|infrared-layer="+std::to_string(infrared_layer);
    auto found=ntr_local_meshes.find(key);
    if(found==ntr_local_meshes.end()){
        const auto start=Time::get_singleton()->get_ticks_usec();const bool chemical=is_chemical_engine_definition(def),rcs=is_rcs_definition(def),battery=is_battery_definition(def),ciws=ciws_layer>=0&&is_ciws_definition(def),laser=laser_layer>=0&&is_laser_definition(def),radar=is_radar_definition(def),rtg=is_rtg_definition(def),infrared=infrared_layer>=0&&is_infrared_optical_definition(def);
        const auto triangles=def.contains("fusionVariant")||def.contains("sphereVariant")?fusion_visual_triangles(def,detail):infrared?infrared_visual_triangles(def,detail,InfraredLayer(infrared_layer)):rtg?rtg_visual_triangles(def,detail):radar?radar_visual_triangles(def,detail):laser?laser_visual_triangles(def,detail,LaserLayer(laser_layer)):ciws?ciws_visual_triangles(def,detail,CiwsLayer(ciws_layer)):rcs?rcs_visual_triangles(def,detail):battery?battery_visual_triangles(def,detail):chemical?chemical_engine_visual_triangles(def,detail):ntr_visual_triangles(def,detail);
        const auto indexed=index_engine_triangles(triangles);
        NtrLocalMesh entry;entry.body=indexed.finish();if(!propulsion){entry.emission_vertices=indexed.vertices;entry.emission_indices=indexed.indices;}entry.vertices=indexed.vertices.size();entry.indices=indexed.indices.size();entry.chemical=chemical;entry.rcs=rcs;entry.battery=battery;entry.ciws=ciws;entry.laser=laser;entry.radar=radar;entry.rtg=rtg;entry.infrared=infrared;
        // Engine heat is part of its original material; only other hardware
        // can need the lazily uploaded white emission mask.
        entry.bytes=indexed.reserved_bytes(!propulsion)*(ciws&&ciws_layer==int(CiwsLayer::Elevating)?2:1)+key.size()+2048;
        if(entry.bytes>ntr_local_budget)throw std::runtime_error("Procedural engine exceeds bounded mesh cache budget");
        while(!ntr_local_meshes.empty()&&(ntr_local_meshes.size()>=ntr_local_entry_limit||ntr_local_bytes+entry.bytes>ntr_local_budget)){
            auto oldest=std::min_element(ntr_local_meshes.begin(),ntr_local_meshes.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});ntr_local_bytes-=oldest->second.bytes;ntr_local_meshes.erase(oldest);
        }
        ntr_local_bytes+=entry.bytes;found=ntr_local_meshes.emplace(std::move(key),std::move(entry)).first;
        ++ntr_local_builds;ntr_local_build_ms+=(Time::get_singleton()->get_ticks_usec()-start)/1000.;
    }else ++ntr_local_hits;
    auto& entry=found->second;entry.used=++ntr_local_serial;
    if(glow&&!propulsion&&entry.emission.is_null()&&entry.body.is_valid()){
        // Build the white emission mask directly from retained CPU vertices/indices
        // so activating barrel/body glow never stalls on a synchronous GPU readback.
        EngineIndexedMesh mask;mask.vertices=entry.emission_vertices;mask.indices=entry.emission_indices;
        entry.emission=mask.finish_emission();
        entry.emission_vertices=PackedVector3Array();entry.emission_indices=PackedInt32Array();
        ++ntr_emission_builds;
        if(entry.ciws&&ciws_layer==int(CiwsLayer::Elevating)){auto hot=index_engine_triangles(ciws_barrel_visual_triangles(def,detail));if(!hot.vertices.is_empty())entry.local_emission=hot.finish_emission();}
    }
    return entry;
}
Transform2D ciws_local_transform(const Json& def,CiwsLayer layer,double aim){
    Transform2D transform;if(layer==CiwsLayer::Elevating){auto pivot=ciws_pivot(def);Vector2 p(float(pivot.x),float(-pivot.y));transform=Transform2D(float(-ciws_clamp_aim(def,aim)),Vector2());transform[2]=p-transform.basis_xform(p);}
    else if(layer==CiwsLayer::Magazine){double factor=ciws_magazine_scale(def),top=ciws_geometry(def).magazine_top;transform[1]*=float(factor);transform[2].y=float((factor-1)*top);}return transform;
}
void elevate_ciws_vertices(std::vector<NtrVisualTriangle>& triangles,Vec2d pivot,double angle){
    const double c=std::cos(angle),s=std::sin(angle);
    for(auto& triangle:triangles)for(auto& vertex:triangle){
        const auto q=vertex.point-pivot;
        vertex.point=pivot+Vec2d{q.x*c-q.y*s,q.x*s+q.y*c};
    }
}
std::vector<NtrVisualTriangle> posed_ciws_triangles(const Json& def,bool detail,double aim){
    const auto& geometry=ciws_geometry(def);
    const double top=geometry.magazine_top,factor=ciws_magazine_scale(def);
    std::vector<NtrVisualTriangle> result;
    for(auto layer:{CiwsLayer::Magazine,CiwsLayer::BaseRear,CiwsLayer::Elevating,CiwsLayer::BaseFront}){
        auto triangles=ciws_visual_triangles(def,detail,layer);
        if(layer==CiwsLayer::Magazine){
            for(auto& triangle:triangles)for(auto& vertex:triangle){
                vertex.point.y=top+(vertex.point.y-top)*factor;
                vertex.across=vertex.point.y;
            }
        }else if(layer==CiwsLayer::Elevating)elevate_ciws_vertices(triangles,geometry.pivot,ciws_clamp_aim(def,aim));
        result.insert(result.end(),triangles.begin(),triangles.end());
    }
    auto links=ciws_dynamic_visual_triangles(def,aim,detail);result.insert(result.end(),links.begin(),links.end());return result;
}
std::vector<NtrVisualTriangle> posed_ciws_barrel_triangles(const Json& def,bool detail,double aim){
    const auto& geometry=ciws_geometry(def);
    auto barrel=ciws_barrel_visual_triangles(def,detail);
    elevate_ciws_vertices(barrel,geometry.pivot,ciws_clamp_aim(def,aim));
    std::vector<moonflight::visual::ShadowRing> covers;for(const auto& patch:geometry.patches)if(patch.layer==CiwsLayer::BaseFront){moonflight::visual::ShadowRing ring;for(auto p:patch.points)ring.push_back({float(p.x),float(p.y)});covers.push_back(std::move(ring));}
    if(covers.empty())return barrel;
    moonflight::visual::ShadowRegion region;moonflight::visual::ShadowGeometryFailure failure;if(!moonflight::visual::shadow_union(covers,region,failure))throw std::runtime_error("CIWS fixed casing thermal mask failed");
    std::vector<NtrVisualTriangle> result;for(const auto& t:barrel){moonflight::visual::ShadowRing source;for(const auto& v:t)source.push_back({float(v.point.x),float(v.point.y)});std::vector<moonflight::visual::ShadowTriangle> clipped;if(!moonflight::visual::shadow_subtract_triangles(source,region,65535,clipped,failure))throw std::runtime_error("CIWS fixed casing thermal clipping failed");for(const auto& c:clipped){NtrVisualTriangle triangle;for(size_t i=0;i<3;++i)triangle[i]={{c[i].x,c[i].y},c[i].x,c[i].y,-4,25,0};result.push_back(triangle);}}
    return result;
}
Transform2D laser_local_transform(const Json& def,LaserLayer layer,double aim){
    // Derive the affine pose from the same physical layer mapping used by the
    // hit geometry; the neutral mesh itself never changes with elevation.
    if(layer!=LaserLayer::Head&&layer!=LaserLayer::Glass)return Transform2D();
    const auto& g=laser_geometry(def);double lo=number(def,"gimbalMinDeg",g.min_angle*180/PI)*PI/180,hi=number(def,"gimbalMaxDeg",g.max_angle*180/PI)*PI/180;if(lo>hi)std::swap(lo,hi);aim=std::clamp(std::isfinite(aim)?aim:0.,lo,hi);
    const double cosine=std::cos(aim),sine=std::sin(aim);auto point=[&](Vec2d p){auto q=p-g.pivot;return g.pivot+Vec2d{q.x*cosine-q.y*sine,q.x*sine+q.y*cosine};};
    auto o=point({}),x=point({1,0})-o,y=point({0,-1})-o;
    return Transform2D(Vector2(float(x.x),float(-x.y)),Vector2(float(y.x),float(-y.y)),Vector2(float(o.x),float(-o.y)));
}
std::vector<NtrVisualTriangle> posed_laser_triangles(const Json& def,bool detail,double aim,bool heat_mask=false){
    std::vector<NtrVisualTriangle> result;
    const auto& g=laser_geometry(def);double lo=number(def,"gimbalMinDeg",g.min_angle*180/PI)*PI/180,hi=number(def,"gimbalMaxDeg",g.max_angle*180/PI)*PI/180;if(lo>hi)std::swap(lo,hi);aim=std::clamp(std::isfinite(aim)?aim:0.,lo,hi);const double cosine=std::cos(aim),sine=std::sin(aim);
    for(auto layer:{LaserLayer::BaseRear,LaserLayer::Head,LaserLayer::Glass,LaserLayer::BaseFront}){
        if(heat_mask&&layer==LaserLayer::Glass)continue;
        auto triangles=laser_visual_triangles(def,detail,layer);
        if(layer==LaserLayer::Head||layer==LaserLayer::Glass)for(auto& triangle:triangles)for(auto& vertex:triangle){auto q=vertex.point-g.pivot;vertex.point=g.pivot+Vec2d{q.x*cosine-q.y*sine,q.x*sine+q.y*cosine};}
        result.insert(result.end(),triangles.begin(),triangles.end());
    }return result;
}
// A convex fracture proxy can cover a real gap in authored hardware. Prove
// that case from all original high-detail layers, never from a missing mesh
// or a rejected budget. This is only called for otherwise empty cold builds.
unsigned prove_fragment_artwork_void(const Json& part,const Json& def,double scale){
    if(!part.contains("cppFragmentClip")||(part.contains("armor")&&!part["armor"].empty()))return 0;
    const bool ciws=is_ciws_definition(def),laser=is_laser_definition(def);if(!ciws&&!laser)return 0;
    const auto triangles=ciws?posed_ciws_triangles(def,true,number(part,"gunAimAngle")):posed_laser_triangles(def,true,number(part,"laserAimAngle"));
    PartMesh original;PartPainter painter{&original,{},1,0,scale,flag(part,"mirrored")?-1.:1.,0};
    for(const auto& triangle:triangles)original.triangle(painter.point(triangle[0].point),painter.point(triangle[1].point),painter.point(triangle[2].point),Color(1,1,1),Color(1,1,1),Color(1,1,1));
    if(original.rejected||original.vertices.empty())return 0;
    auto unpunctured=original;clip_fragment_mesh(unpunctured,part,scale);if(unpunctured.rejected)return 0;
    if(unpunctured.vertices.empty())return 1;
    size_t peak=0;cut_penetrations(original,part,scale,&peak);if(original.rejected||peak>size_t(PartMesh::max_vertices))return 0;
    clip_fragment_mesh(original,part,scale);return !original.rejected&&original.vertices.empty()?2:0;
}
Ref<ArrayMesh> laser_aperture_mesh;
Ref<ArrayMesh> laser_aperture_glow_mesh(){
    // One small shared radial patch, independent of model, aim and zoom. It
    // represents an aperture state cue, never propagation of an invisible beam.
    if(laser_aperture_mesh.is_valid())return laser_aperture_mesh;PartMesh builder;
    constexpr int segments=32;for(int i=0;i<segments;++i){const double a=i*2*PI/segments,b=(i+1)*2*PI/segments;Vector2 u(float(std::cos(a)),float(std::sin(a))),v(float(std::cos(b)),float(std::sin(b)));builder.triangle({},u,v,Color(1,1,1,.84f),Color(1,1,1,0),Color(1,1,1,0));}laser_aperture_mesh=builder.finish();return laser_aperture_mesh;
}
void draw_laser_aperture_glow(MoonFlightCanvas* view,const Json& part,const Json& def,const Transform2D& base){
    if(number(part,"lastLaserOpticalW")<=0||!flag(part,"enabled",true)||flag(part,"electronicsFailed"))return;
    const bool sphere=text(def,"laserVariant").rfind("sphere-",0)==0;const auto outlet=laser_outlet(def,number(part,"laserAimAngle"));
    const float radius=float(laser_aperture_radius(def)*(sphere?.85:.5));if(radius<=0)return;
    Transform2D glow;glow[0]*=radius;glow[1]*=radius;glow[2]={float(outlet.x),float(-outlet.y)};
    const auto tint=hex_color(text(def,"laserGlowColor"),sphere?Color(.54,.39,1):Color(1,.32,.12));
    submit_part_mesh(view,laser_aperture_glow_mesh(),base*glow,Color(tint.r,tint.g,tint.b,sphere?.82f:.62f));
    view->effect_counts["laserApertureMicroglows"]=number(view->effect_counts,"laserApertureMicroglows")+1;
}
struct ThermalPanelMeshEntry {Ref<ArrayMesh> source,mesh;size_t bytes=0;uint64_t used=0;};
std::map<std::string,ThermalPanelMeshEntry> thermal_panel_meshes;
size_t thermal_panel_cache_bytes=0;uint64_t thermal_panel_cache_serial=0;
std::map<std::string,CachedPartMesh> part_meshes,runtime_part_meshes,fragment_part_meshes;
size_t runtime_mesh_cache_bytes=0,runtime_mesh_cache_peak=0;
uint64_t runtime_mesh_builds=0,runtime_mesh_hits=0,runtime_mesh_evictions=0;
constexpr size_t runtime_mesh_cache_budget=512*1024*1024,runtime_mesh_cache_limit=4096;
void clear_runtime_mesh_cache(){runtime_part_meshes.clear();runtime_mesh_cache_bytes=runtime_mesh_cache_peak=0;runtime_mesh_builds=runtime_mesh_hits=runtime_mesh_evictions=0;}
uint64_t fragment_material_builds=0,fragment_material_hits=0,fragment_material_evictions=0;
size_t fragment_material_peak_bytes=0;
size_t fragment_mesh_cache_bytes=0;
constexpr size_t max_mesh_cache_bytes=16*1024*1024;
constexpr size_t max_fragment_mesh_cache_bytes=512*1024*1024;
std::map<std::string,uint64_t> fragment_build_profile_us;
std::map<std::string,uint64_t> fragment_draw_profile_us;
size_t mesh_cache_bytes=0;uint64_t mesh_use_serial=0;
const Catalog* mesh_catalog=nullptr;uint64_t mesh_epoch=0;
uint64_t configured_tank_material_id=0;double configured_tank_density=-1,configured_tank_roughness=-1;
void reset_mesh_cache(){ciws_ammo_invariant_key_uses=ciws_ammo_invariant_mesh_hits=0;engine_invariant_light_key_uses=engine_invariant_light_key_changes=engine_invariant_light_key_hits=0;clear_fragment_parent_geometry();fragment_clip_bounds_stats={};clear_runtime_mesh_cache();fragment_build_profile_us.clear();fragment_draw_profile_us.clear();fragment_material_builds=fragment_material_hits=fragment_material_evictions=0;fragment_material_peak_bytes=0;shadow_rings_examined=shadow_rings_out_of_reach=0;scar_support_cache.clear();scar_support_bytes=0;scar_support_serial=scar_support_builds=scar_support_hits=scar_support_failures=0;shadow_batch_builds=shadow_batch_fallbacks=shadow_batch_budget_fallbacks=shadow_batch_holes=shadow_batch_max_input_rings=shadow_batch_clip_triangulate_us=0;shadow_receivers.clear();shadow_receiver_bytes=0;shadow_receiver_serial=shadow_receiver_builds=shadow_receiver_hits=0;shadow_stage_profile={};generic_emission_builds=generic_emission_skips=0;shadow_overlays.clear();shadow_reliefs.clear();shadow_overlay_bytes=shadow_relief_bytes=0;shadow_overlay_evictions=shadow_overlay_serial=shadow_relief_serial=shadow_overlay_builds=shadow_overlay_hits=shadow_relief_builds=generic_base_builds=generic_base_hits=generic_composite_fallbacks=0;shadow_overlay_build_ms=0;thermal_panel_meshes.clear();thermal_panel_cache_bytes=0;thermal_panel_cache_serial=0;part_meshes.clear();fragment_part_meshes.clear();fragment_mesh_cache_bytes=0;mesh_cache_bytes=0;mesh_use_serial=0;ntr_local_meshes.clear();tank_metre_meshes.clear();tank_metre_bytes=0;tank_metre_serial=tank_metre_builds=tank_metre_hits=0;laser_aperture_mesh.unref();ntr_local_bytes=0;ntr_local_serial=ntr_local_builds=ntr_local_hits=ntr_emission_builds=0;ntr_local_build_ms=0;}
int64_t visual_quantize(double value,double scale){return std::isfinite(value)?int64_t(std::llround(std::clamp(value,-1e12,1e12)*scale)):0;}
bool ciws_ammo_key_is_invariant(const Json& part,const Json& def){return !part.contains("cppFragmentClip")&&is_ciws_definition(def);}
std::string ciws_visual_definition_identity(const Json& part,const Json& def,const Catalog& owner){
    // Firing changes these physical mass/inertia outputs, not the authored
    // turret or magazine artwork. Keep the real definition for all rendering
    // and physics; normalize only its complete, collision-free cache identity.
    Json visual=def;
    for(const char* field:{"dryMassKg","massCenterOffsetY","armorFirstMomentXKgM","dryInertiaKgM2","coreDryMassKg"})visual.erase(field);
    std::string key="ciws-visual:"+std::to_string(reinterpret_cast<std::uintptr_t>(&owner))+":"+std::to_string(owner.definition_epoch())+":"+visual.dump();
    for(const char* field:{"gunAmmoType","ciwsMagazineResidueKg"}){const auto found=part.find(field);if(found!=part.end())key+="|"+std::string(field)+"="+found->dump();}
    return key;
}
std::string part_mesh_key(const Json& part,const Json& def,double scale,const Catalog* owner=nullptr){
    auto* shared=FragmentMeshKeyScope::for_part(part);
    if(fusion_piece(part))shared=nullptr;
    const bool modules=modular_fusion(part);
    if(shared&&(!part.contains("cppFragmentClip")||!part.contains("cppFragmentSurfaceOnly")))shared=nullptr;
    auto assemble=[&]{
        std::string key;key.reserve(shared->before_clip.size()+shared->after_clip.size()+512);
        key+=shared->before_clip;
        key+="|cppFragmentClip=";key+=part.at("cppFragmentClip").dump();
        key+="|cppFragmentSurfaceOnly=";key+=part.at("cppFragmentSurfaceOnly").dump();
        if(part.contains("cppFragmentVariationSeed")){key+="|cppFragmentVariationSeed=";key+=part.at("cppFragmentVariationSeed").dump();}
        key+=shared->after_clip;return key;
    };
    if(shared&&shared->ready&&shared->definition==&def&&shared->scale==scale){++shared->hits;return assemble();}
    if(shared)shared->ready=false;
    const bool ammo_invariant=owner&&ciws_ammo_key_is_invariant(part,def);
    if(ammo_invariant)++ciws_ammo_invariant_key_uses;
    std::string key=(ammo_invariant?ciws_visual_definition_identity(part,def,*owner):std::to_string(reinterpret_cast<std::uintptr_t>(&def)))+":"+std::to_string(scale);
    if(part.contains("decals"))key+="|decals="+part["decals"].dump();
    if(def.contains("separationMode"))key+="|separationHalf="+std::to_string(int(number(part,"separationHalf")));
    for(auto field:{"plateMaterialId","tankFinish","tankMaterial","tankFrame","crewFrame","crewFinish","radiatorMaterialId","solarMaterialId","panelFrameMaterialId","panelRootSign","rcsDirectionCount","cppPanelRootSign","panelTextureOffsetM","mirrored","enabled","ammoSlots","ammo","cellCount","kkvSizeId","kkvWarheadId","vlsHatchFraction","vlsHatchFractions","crewDisabled","electronicsFailed","breached","armor","shellDamageSites","tankShell","tankShellSupport","cppFragmentClip","cppFragmentSurfaceOnly","cppFragmentVariationSeed","frameNodes","frameTaperProfile","frameBraceProfile","frameLegacyProfile","frameBeamM","frameDamage","cppArmorWreck","cppFrameOpenings","frameTornLeft","frameTornRight","frameVisualStyle","ciwsAmmoCapacity"}){
        if(shared&&std::string_view(field)=="cppFragmentClip"){shared->before_clip=std::move(key);key.clear();continue;}
        if(shared&&(std::string_view(field)=="cppFragmentSurfaceOnly"||std::string_view(field)=="cppFragmentVariationSeed"))continue;
        if(ammo_invariant&&std::string_view(field)=="ammo")continue;
        auto it=part.find(field);if(it!=part.end())key+="|"+std::string(field)+"="+it->dump();
    }
    for(auto field:{"health","gunAimAngle","laserAimAngle","infraredAimAngle"})
        if(!modules||std::string_view(field)!="health")key+="|"+std::to_string(visual_quantize(number(part,field),1000));
    key+="|battery="+std::to_string(visual_quantize(number(part,"chargeWh")/std::max(1.,number(def,"capacityWh")),200));
    if(auto it=part.find("cppTrussDamage");it!=part.end())key+="|cuts="+it->dump();
    if(auto it=part.find("cppTrussSpans");it!=part.end())key+="|spans="+it->dump();
    if(auto it=part.find("cppFusionRings");it!=part.end())key+="|fusion-cells="+it->dump();
    if(part.contains("cppFusionModules"))key+="|fusion-modules="+text(part,"cppFusionModules");
    if(flag(part,"cppFusionInert"))key+="|inert";
    size_t zone_slot=0;
    if(auto it=part.find("cppSectionDamage");it!=part.end())for(const auto& zone:*it){
        if(modules){
            ++zone_slot;
            if(engine_section(zone)||!flag(zone,"penetrated"))continue;
            key+="|vessel="+std::to_string(zone_slot);
            for(auto field:{"index","x","y","cx","cy","rx","ry","openingRadiusM","openingKind","frameCuts"})
                if(zone.contains(field))key+="/"+zone[field].dump();
            if(!zone.contains("openingRadiusM")||!zone.contains("openingKind"))key+="/wear="+std::to_string(number(zone,"damage"));
            continue;
        }
        key+="|section="+text(zone,"section");
        if(text(zone,"openingKind")=="melt")
            key+="|melt="+std::to_string(number(zone,"lastMeltS",number(zone,"openedAtS",-1.)));
        for(auto field:{"index","x","y","damage","radiusM","penetrated","openingRadiusM","openingKind","frameCuts"})if(zone.contains(field))key+="/"+zone[field].dump();
    }
    if(!modules&&part.contains("cppImpactSites"))for(const auto& site:part["cppImpactSites"]){
        if(flag(site,"tankMelt")){
            // Heating and cooling are evaluated at submission on a cached rim.
            key+="|tankMelt=";
            for(auto k:{"x","y","radiusM","penetrated"})if(site.contains(k))key+=site.at(k).dump()+",";
            continue;
        }
        for(auto k:{"x","y","radiusM","penetrated","kind","face","normalLocal","relativeVelocityLocalMS","absorbedJ","energyJ","incidentJ","damage","timeS"}){auto value=site.find(k);if(value!=site.end())key+=std::string(k)+"="+value->dump()+";";}
    }
    bool has_damage=flag(part,"breached");
    for(const char* field:{"cppImpactSites","shellDamageSites"}){auto it=part.find(field);has_damage=has_damage||(it!=part.end()&&!it->empty());}
    const auto layers=part.find("armor");if(layers!=part.end())for(const auto& layer:*layers)has_damage=has_damage||(layer.contains("damageSites")&&!layer["damageSites"].empty());
    if(has_damage)key+="|damage-seed="+text(part,"id");
    if(!modules&&flag(part,"breached")&&!part.contains("cppImpactSites"))key+="|unlocalized-damage="+text(part,"lastDamageKind")+":"+std::to_string(number(part,"lastDamageEnergyJ"));
    if(!shared)return key;
    shared->after_clip=std::move(key);shared->definition=&def;shared->scale=scale;shared->ready=true;++shared->builds;
    auto result=assemble();
    if(shared->before_clip.size()+shared->after_clip.size()>FragmentMeshKeyCache::max_static_bytes){
        shared->ready=false;std::string().swap(shared->before_clip);std::string().swap(shared->after_clip);
    }
    return result;
}


std::shared_ptr<CachedShadowRelief> shadow_relief(MoonFlightCanvas* view,const Catalog& catalog){
    auto cached=shadow_reliefs.find(view->shadow_key);
    if(cached!=shadow_reliefs.end()){cached->second->used=++shadow_relief_serial;return cached->second;}
    auto entry=std::make_shared<CachedShadowRelief>();entry->bytes=view->shadow_key.size()+512;
    // Preserve the old complete source order, including duplicate-ID overwrite
    // semantics; build the identical relief map once per full shadow scene.
    if(view->lighting_parts)for(const auto& source:*view->lighting_parts){const auto& d=catalog.definition(source);const auto kind=text(d,"category");double thickness=std::min(number(d,"width"),number(d,"height"));double height=(kind=="thermal"||number(d,"peakPowerW")>0)?.025:thickness*((kind=="tank"||kind=="crew")?.12:kind=="engine"?.16:.08);entry->values[text(source,"id")]=std::clamp(.05+height*3.,.08,7.5);}
    for(const auto& item:entry->values)entry->bytes+=item.first.size()+sizeof(item)+96;
    for(const auto& caster:*view->shadow_occluders){
        auto& boxes=entry->ring_boxes.emplace_back();
        boxes.reserve(caster.rings.size());
        for(const auto& ring:caster.rings){
            auto& box=boxes.emplace_back();
            for(auto p:ring)box.include(p.x,p.y);
        }
        entry->bytes+=sizeof(boxes)+boxes.capacity()*sizeof(ShadowProjectionBox);
    }
    entry->used=++shadow_relief_serial;++shadow_relief_builds;
    if(entry->bytes<=shadow_relief_budget){
        while(!shadow_reliefs.empty()&&(shadow_reliefs.size()>=128||shadow_relief_bytes+entry->bytes>shadow_relief_budget)){auto oldest=std::min_element(shadow_reliefs.begin(),shadow_reliefs.end(),[](const auto& a,const auto& b){return a.second->used<b.second->used;});shadow_relief_bytes-=oldest->second->bytes;shadow_reliefs.erase(oldest);}
        shadow_relief_bytes+=entry->bytes;shadow_reliefs.emplace(view->shadow_key,entry);
    }
    return entry;
}

std::shared_ptr<ShadowReceiver> shadow_receiver(MoonFlightCanvas* view,const Catalog& catalog,const Json& part,const std::string& base_key,bool profile){
    ShadowStageTimer timer(profile,shadow_stage_profile.receiver_us);std::string key=base_key+"|receiver-projection|";
    for(double value:{number(part,"x"),number(part,"y"),number(part,"angle"),view->shadow_sun.x,view->shadow_sun.y})append_shadow_bits(key,value);
    auto found=shadow_receivers.find(key);if(found!=shadow_receivers.end()){++shadow_receiver_hits;found->second->used=++shadow_receiver_serial;return found->second;}
    auto entry=std::make_shared<ShadowReceiver>();Vec2d position{number(part,"x"),number(part,"y")},across{-view->shadow_sun.y,view->shadow_sun.x};auto receivers=part_surface_geometry(catalog,part);
    std::vector<moonflight::visual::ShadowRing> receiver_rings;
    for(const auto& ring:receivers){
        PackedVector2Array poly;moonflight::visual::ShadowRing local;
        for(auto q:ring){
            entry->box.include(q.dot(view->shadow_sun),q.dot(across));
            q=rotate(q-position,-number(part,"angle"));local.push_back({float(q.x),float(q.y)});poly.push_back({float(q.x),float(q.y)});
        }
        if(poly.size()>=3){entry->local_bounds.push_back(shadow_bounds(poly));entry->local_receivers.push_back(poly);receiver_rings.push_back(std::move(local));}
    }
    // The receiver union is independent of other parts' articulation. Retain
    // the same Clipper output used by every shadow cast onto this receiver.
    moonflight::visual::shadow_union(receiver_rings,entry->region,entry->union_failure);
    entry->bytes=key.size()+entry->local_receivers.capacity()*sizeof(PackedVector2Array)+entry->local_bounds.capacity()*sizeof(ShadowBounds)+1024;for(const auto& ring:entry->local_receivers)entry->bytes+=ring.size()*sizeof(Vector2)*2;
    for(const auto& ring:entry->region.contours)entry->bytes+=ring.size()*(sizeof(moonflight::visual::ShadowPoint)+2*sizeof(double))+160;
    entry->used=++shadow_receiver_serial;++shadow_receiver_builds;
    if(entry->bytes<=shadow_receiver_budget){while(!shadow_receivers.empty()&&(shadow_receivers.size()>=384||shadow_receiver_bytes+entry->bytes>shadow_receiver_budget)){auto oldest=std::min_element(shadow_receivers.begin(),shadow_receivers.end(),[](const auto& a,const auto& b){return a.second->used<b.second->used;});shadow_receiver_bytes-=oldest->second->bytes;shadow_receivers.erase(oldest);}shadow_receiver_bytes+=entry->bytes;shadow_receivers.emplace(std::move(key),entry);}
    return entry;
}
ShadowInput shadow_input(MoonFlightCanvas* view,const Catalog& catalog,const Json& part,const std::string& base_key,double scale,bool profile){
    ShadowInput input;input.receiver=shadow_receiver(view,catalog,part,base_key,profile);const auto relief=shadow_relief(view,catalog);const auto own_id=text(part,"id");
    const auto& receiver=input.receiver->box;
    for(size_t i=0;i<view->shadow_occluders->size();++i){
        const auto& caster=(*view->shadow_occluders)[i];
        if(caster.id==own_id||caster.hi<=receiver.min_u+.0001||caster.top<receiver.min_v||caster.bottom>receiver.max_v)continue;
        const auto value=relief->values.find(caster.id);
        const double reach=value==relief->values.end()?.15:value->second;
        ShadowCandidate candidate{i,reach};
        const auto& boxes=relief->ring_boxes[i];
        for(size_t r=0;r<boxes.size();++r){
            if(moonflight::visual::shadow_ring_reaches_receiver(boxes[r],receiver,reach,scale))candidate.include(r);
            else if(profile)++shadow_rings_out_of_reach;
        }
        if(profile)shadow_rings_examined+=boxes.size();
        // Retain the complete candidate set for the original bounded fallback.
        input.candidates.push_back(std::move(candidate));
    }
    return input;
}
std::string shadow_actual_key(MoonFlightCanvas* view,const Json& part,double scale,double sun,size_t prefix,const ShadowInput& input,bool full=false){
    // Projected shadow geometry is independent of body material, health tint,
    // charge level, shader quality and definition object addresses. Receiver
    // rings and ordered caster inputs below capture their actual geometry.
    std::string key="actual-shadow-geometry-batch-v3|";append_shadow_text(key,text(part,"id"));
    for(double value:{number(part,"x"),number(part,"y"),number(part,"angle"),view->shadow_sun.x,view->shadow_sun.y,scale,sun,input.receiver->box.min_u,input.receiver->box.min_v,input.receiver->box.max_v})append_shadow_bits(key,value);
    // Prefix vertices constrain the overlay only within 8192 vertices of
    // the part mesh cap. Two different surface tessellations with the same
    // available budget use identical shadow geometry.
    const size_t cap=size_t(PartMesh::max_vertices);
    append_shadow_bits(key,prefix>cap?cap+1:std::min(size_t(8192),cap-prefix));
    append_shadow_bits(key,input.receiver->local_receivers.size());
    for(const auto& ring:input.receiver->local_receivers){append_shadow_bits(key,ring.size());for(auto point:ring){append_shadow_bits(key,point.x);append_shadow_bits(key,point.y);}}
    for(const auto& candidate:input.candidates){
        if(!full&&candidate.empty())continue;
        const auto& caster=(*view->shadow_occluders)[candidate.index];
        append_shadow_text(key,caster.id);append_shadow_bits(key,candidate.reach);
        for(size_t r=0;r<caster.rings.size();++r){
            if(!full&&!candidate.visible(r))continue;
            const auto& ring=caster.rings[r];append_shadow_bits(key,ring.size());
            for(auto point:ring){append_shadow_bits(key,point.x);append_shadow_bits(key,point.y);}
        }
        append_shadow_bits(key,size_t(0)); // Input rings have at least three points.
    }
    append_shadow_bits(key,size_t(0));
    const bool frame=is_armor_frame(part);append_shadow_bits(key,frame);
    // Keep the post-projection holes and fragment silhouette exact. These
    // affect the uploaded overlay even when its cast-shadow mask is unchanged.
    auto sites=part.find("cppImpactSites");size_t openings=0;
    if(!frame&&!modular_fusion(part)&&sites!=part.end())for(const auto& hit:*sites){
        if(!flag(hit,"penetrated"))continue;
        if(openings++>=12)break;
        append_shadow_bits(key,number(hit,"x"));append_shadow_bits(key,number(hit,"y"));
        append_shadow_bits(key,number(hit,"radiusM"));append_shadow_bits(key,flag(hit,"tankMelt"));
    }
    append_shadow_bits(key,std::min(openings,size_t(12)));
    auto fragment=part.find("cppFragmentClip");append_shadow_bits(key,fragment!=part.end());
    if(fragment!=part.end())append_shadow_text(key,fragment->dump());
    return key;
}
bool shadow_receiver_category(const std::string& category){
    return category=="tank"||category=="crew"||category=="structure"||category=="engine"||category=="thermal"||category=="power"||category=="weapon"||category=="sensor"||category=="rcs";
}
double world_sun_angle_at(Vec2d world,double t){
    const auto star=body(celestial_root_id(),t);
    const Vec2d to_sun{star.x-world.x,star.y-world.y};
    return to_sun.length()>1e-9?std::atan2(to_sun.y,to_sun.x):0.;
}
PartMesh legacy_shadow_geometry(MoonFlightCanvas* view,const Catalog& catalog,const Json& part,const std::string& category,double scale,double sun,size_t prefix_vertices,const ShadowInput& input,bool profile){
    PartMesh raw;
    if(sun>0&&shadow_receiver_category(category)){
        // Vector shadow silhouettes, unioned before compositing: resolution is
        // independent of a coarse sampling grid and overlaps do not stack black.
        Vec2d position{number(part,"x"),number(part,"y")},across{-view->shadow_sun.y,view->shadow_sun.x};const auto& local_receivers=input.receiver->local_receivers;std::vector<ShadowMask> masks;
        for(const auto& candidate:input.candidates){const auto& caster=(*view->shadow_occluders)[candidate.index];const double reach=candidate.reach;for(const auto& ring:caster.rings){const auto hull_begin=shadow_stamp(profile);if(profile)++shadow_stage_profile.candidate_rings;CollisionRing swept;for(auto q:ring){swept.push_back(q);swept.push_back({q.x-reach,q.y});}auto hull=collision_convex_hull(swept);PackedVector2Array mask;for(auto q:hull){auto local=rotate(view->shadow_sun*q.x+across*q.y-position,-number(part,"angle"));mask.push_back({float(local.x),float(local.y)});}shadow_elapsed(profile,hull_begin,shadow_stage_profile.hull_us);if(mask.size()<3)continue;
            auto bounds=shadow_bounds(mask);const auto union_begin=shadow_stamp(profile);for(size_t i=0;i<masks.size();){if(bounds.union_safe&&masks[i].bounds.union_safe&&shadow_bounds_disjoint(bounds,masks[i].bounds)){if(profile)++shadow_stage_profile.union_aabb_rejects;++i;continue;}if(profile)++shadow_stage_profile.merges;auto merged=Geometry2D::get_singleton()->merge_polygons(mask,masks[i].ring);if(merged.size()==1){mask=merged[0];bounds=shadow_bounds(mask);masks.erase(masks.begin()+i);i=0;}else ++i;}if(masks.size()<64)masks.push_back({mask,bounds});shadow_elapsed(profile,union_begin,shadow_stage_profile.union_us);
        }}
        int limit=std::min(int(PartMesh::max_vertices),int(prefix_vertices)+8192)-int(prefix_vertices);float opacity=float(.44*sun);double feather=1.75/scale+.015;
        auto composite=[&](const PackedVector2Array& mask,const ShadowBounds& bounds,const std::function<float(Vector2)>& alpha){ShadowStageTimer composite_timer(profile,shadow_stage_profile.composite_us);for(size_t receiver_index=0;receiver_index<local_receivers.size();++receiver_index){const auto& receiver=local_receivers[receiver_index];if(shadow_bounds_disjoint(bounds,input.receiver->local_bounds[receiver_index])){if(profile)++shadow_stage_profile.intersection_aabb_rejects;continue;}const auto intersect_begin=shadow_stamp(profile);if(profile)++shadow_stage_profile.intersections;auto clipped=Geometry2D::get_singleton()->intersect_polygons(mask,receiver);shadow_elapsed(profile,intersect_begin,shadow_stage_profile.intersect_us);for(int k=0;k<clipped.size();++k){PackedVector2Array ring=clipped[k];const auto triangulate_begin=shadow_stamp(profile);if(profile)++shadow_stage_profile.triangulations;auto indices=Geometry2D::get_singleton()->triangulate_polygon(ring);shadow_elapsed(profile,triangulate_begin,shadow_stage_profile.triangulate_us);if(raw.vertices.size()+indices.size()>limit)return;for(int j=0;j+2<indices.size();j+=3){auto a=ring[indices[j]],b=ring[indices[j+1]],c=ring[indices[j+2]];raw.triangle(a*Vector2(float(scale),float(-scale)),b*Vector2(float(scale),float(-scale)),c*Vector2(float(scale),float(-scale)),Color(0,0,0,alpha(a)),Color(0,0,0,alpha(b)),Color(0,0,0,alpha(c)));}}}};
        for(const auto& bounded_mask:masks){const auto& mask=bounded_mask.ring;composite(mask,bounded_mask.bounds,[&](Vector2){return opacity;});double signed_area=0;for(int i=0;i<mask.size();++i)signed_area+=mask[i].cross(mask[(i+1)%mask.size()]);for(int i=0;i<mask.size();++i){const auto feather_begin=shadow_stamp(profile);if(profile)++shadow_stage_profile.feather_edges;auto a=mask[i],b=mask[(i+1)%mask.size()],e=b-a;if(e.length()<1e-6)continue;auto outward=(signed_area>0?Vector2(e.y,-e.x):Vector2(-e.y,e.x)).normalized();PackedVector2Array strip;strip.push_back(a);strip.push_back(b);strip.push_back(b+outward*float(feather));strip.push_back(a+outward*float(feather));shadow_elapsed(profile,feather_begin,shadow_stage_profile.feather_us);composite(strip,shadow_bounds(strip),[&](Vector2 at){return opacity*float(std::clamp(1-double((at-a).dot(outward))/feather,0.,1.));});}}
    }

    return raw;
}
PartMesh cast_shadow_geometry(MoonFlightCanvas* view,const Catalog& catalog,const Json& part,const std::string& category,double scale,double sun,size_t prefix_vertices,const ShadowInput& input,bool profile,bool& used_legacy){
    using namespace moonflight::visual;PartMesh raw;if(sun<=0||!shadow_receiver_category(category))return raw;
    ShadowGeometryFailure failure=ShadowGeometryFailure::None;
    auto fallback=[&](){used_legacy=true;++shadow_batch_fallbacks;if(failure==ShadowGeometryFailure::VertexBudget)++shadow_batch_budget_fallbacks;return legacy_shadow_geometry(view,catalog,part,category,scale,sun,prefix_vertices,input,profile);};
    Vec2d position{number(part,"x"),number(part,"y")},across{-view->shadow_sun.y,view->shadow_sun.x};std::vector<ShadowRing> candidates;
    for(const auto& candidate:input.candidates){const auto& caster=(*view->shadow_occluders)[candidate.index];for(size_t r=0;r<caster.rings.size();++r){if(!candidate.visible(r))continue;const auto& ring=caster.rings[r];const auto begin=shadow_stamp(profile);if(profile)++shadow_stage_profile.candidate_rings;CollisionRing swept;for(auto q:ring){swept.push_back(q);swept.push_back({q.x-candidate.reach,q.y});}auto hull=collision_convex_hull(swept);ShadowRing mask;mask.reserve(hull.size());for(auto q:hull){auto local=rotate(view->shadow_sun*q.x+across*q.y-position,-number(part,"angle"));mask.push_back({float(local.x),float(local.y)});}shadow_elapsed(profile,begin,shadow_stage_profile.hull_us);if(mask.size()>=3)candidates.push_back(std::move(mask));}}
    shadow_batch_max_input_rings=std::max(shadow_batch_max_input_rings,uint64_t(candidates.size()));
    const auto& receiver_region=input.receiver->region;
    // One correct region union replaces the quadratic repeated pair merging.
    // The upstream authored64-caster set is unchanged. All of its silhouettes
    // survive; an intermediate64-mask cap must not discard physical shadows.
    ShadowRegion shadow_region;const auto union_begin=shadow_stamp(profile);
    if(input.receiver->union_failure!=ShadowGeometryFailure::None){failure=input.receiver->union_failure;return fallback();}
    const bool ready=shadow_union(candidates,shadow_region,failure);shadow_elapsed(profile,union_begin,shadow_stage_profile.union_us);if(!ready)return fallback();
    if(prefix_vertices>size_t(PartMesh::max_vertices)){failure=ShadowGeometryFailure::VertexBudget;return fallback();}const size_t limit=std::min(size_t(PartMesh::max_vertices),prefix_vertices+8192)-prefix_vertices;const float opacity=float(.44*sun);std::vector<ShadowTriangle> triangles;
    auto append=[&](const std::vector<ShadowTriangle>& mesh,const ShadowFeather* strip){for(const auto& t:mesh){auto color=[&](ShadowPoint q){return Color(0,0,0,opacity*(strip?shadow_feather_weight(*strip,q):1.f));};raw.triangle(Vector2(t[0].x,t[0].y)*Vector2(float(scale),float(-scale)),Vector2(t[1].x,t[1].y)*Vector2(float(scale),float(-scale)),Vector2(t[2].x,t[2].y)*Vector2(float(scale),float(-scale)),color(t[0]),color(t[1]),color(t[2]));}};
    const auto fill_begin=shadow_stamp(profile);if(profile)++shadow_stage_profile.intersections;const bool filled=shadow_region_intersection_triangles(shadow_region,receiver_region,limit,triangles,failure,true);shadow_elapsed(profile,fill_begin,shadow_batch_clip_triangulate_us);if(!filled)return fallback();if(profile)shadow_stage_profile.triangulations+=triangles.size();append(triangles,nullptr);
    // Outer and hole boundaries both fade toward unshadowed space. The same
    // physical1.75px+.015m feather and alpha are retained at every zoom.
    for(const auto& contour:shadow_region.contours)for(size_t edge=0;edge<contour.size();++edge){const auto feather_begin=shadow_stamp(profile);ShadowFeather strip;const bool valid=shadow_feather_strip(contour,edge,scale,strip);shadow_elapsed(profile,feather_begin,shadow_stage_profile.feather_us);if(!valid)continue;if(profile)++shadow_stage_profile.feather_edges;const auto clip_begin=shadow_stamp(profile);if(profile)++shadow_stage_profile.intersections;const bool clipped=shadow_intersection_triangles(receiver_region,strip.ring,limit-raw.vertices.size(),triangles,failure,true);shadow_elapsed(profile,clip_begin,shadow_batch_clip_triangulate_us);if(!clipped)return fallback();if(profile)shadow_stage_profile.triangulations+=triangles.size();append(triangles,&strip);}
    if(raw.rejected){failure=ShadowGeometryFailure::VertexBudget;return fallback();}++shadow_batch_builds;shadow_batch_holes+=shadow_region.holes;return raw;
}
std::shared_ptr<CachedShadowOverlay> shadow_overlay(MoonFlightCanvas* view,const Catalog& catalog,const Json& part,const std::string& category,const std::string& base_key,double scale,double sun,size_t prefix_vertices,bool profile){
    // The complete scene remains validated upstream. This overlay is keyed
    // by the exact ordered receiver/caster inputs that can affect its mask.
    const auto key_begin=shadow_stamp(profile);const auto input=shadow_input(view,catalog,part,base_key,scale,profile);const std::string key=shadow_actual_key(view,part,scale,sun,prefix_vertices,input);shadow_elapsed(profile,key_begin,shadow_stage_profile.key_us);
    auto found=shadow_overlays.find(key);
    if(found!=shadow_overlays.end()){
        // The legacy bounded mask path can depend on the order/count of
        // distant masks. Validate its complete input before reusing it.
        if(found->second->legacy_key.empty()||found->second->legacy_key==shadow_actual_key(view,part,scale,sun,prefix_vertices,input,true)){
            ++shadow_overlay_hits;found->second->used=++shadow_overlay_serial;return found->second;
        }
        shadow_overlay_bytes-=found->second->bytes;shadow_overlays.erase(found);
    }
    const auto begin=Time::get_singleton()->get_ticks_usec();auto entry=std::make_shared<CachedShadowOverlay>();
    bool used_legacy=false;
    entry->raw=cast_shadow_geometry(view,catalog,part,category,scale,sun,prefix_vertices,input,profile,used_legacy);
    if(used_legacy)entry->legacy_key=shadow_actual_key(view,part,scale,sun,prefix_vertices,input,true);
    PartMesh clipped=entry->raw;track_composite_peak(clipped,&entry->peak_vertices);
    const auto cuts_begin=shadow_stamp(profile);if(!is_armor_frame(part))cut_penetrations(clipped,part,scale,&entry->peak_vertices);shadow_elapsed(profile,cuts_begin,shadow_stage_profile.cuts_us);
    const auto fragment_begin=shadow_stamp(profile);clip_fragment_mesh(clipped,part,scale,&entry->peak_vertices);shadow_elapsed(profile,fragment_begin,shadow_stage_profile.fragment_us);
    const auto upload_begin=shadow_stamp(profile);entry->mesh=clipped.finish();shadow_elapsed(profile,upload_begin,shadow_stage_profile.upload_us);
    entry->bytes=key.size()+entry->legacy_key.size()+entry->raw.vertices.capacity()*sizeof(Vector3)+entry->raw.colors.capacity()*sizeof(Color)+clipped.vertices.size()*7*sizeof(float)*2+1024;
    entry->used=++shadow_overlay_serial;++shadow_overlay_builds;shadow_overlay_build_ms+=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;
    if(entry->bytes<=shadow_overlay_entry_budget){
        while(!shadow_overlays.empty()&&(shadow_overlays.size()>=shadow_overlay_entry_limit||shadow_overlay_bytes+entry->bytes>shadow_overlay_budget)){auto oldest=std::min_element(shadow_overlays.begin(),shadow_overlays.end(),[](const auto& a,const auto& b){return a.second->used<b.second->used;});shadow_overlay_bytes-=oldest->second->bytes;shadow_overlays.erase(oldest);++shadow_overlay_evictions;}
        shadow_overlay_bytes+=entry->bytes;shadow_overlays.emplace(key,entry);
    }
    // The caller retains this object even if the bounded LRU evicts its entry.
    return entry;
}
void append_part_mesh(PartMesh& destination,const PartMesh& source){
    for(size_t i=0;i+2<source.vertices.size();i+=3){const auto a=source.vertices[i],b=source.vertices[i+1],c=source.vertices[i+2];destination.triangle({a.x,a.y},{b.x,b.y},{c.x,c.y},source.colors[i],source.colors[i+1],source.colors[i+2]);}
}

struct Finish {Color base,shine,shadow,edge;};
Finish finish_for(const std::string& id){
    if(id=="orange")return {rgba(.79,.34,.11),rgba(1,.64,.25),rgba(.32,.12,.055),rgba(.65,.42,.20)};
    if(id=="metal")return {rgba(.55,.60,.62),rgba(.87,.92,.93),rgba(.20,.26,.29),rgba(.54,.61,.65)};
    return {rgba(.79,.82,.82),rgba(.96,.96,.94),rgba(.36,.43,.47),rgba(.56,.61,.63)};
}
void cylindrical_body(const PartPainter& p,double w,double h,const Finish& finish,bool crew,bool detailed){
    const double neck=crew?0:std::min(h*.036,w*.045),length=w-neck*2;
    const double cap=crew?std::min(w*.22,h*.35):std::min(h*.24,length*.45);
    const int bands=detailed?48:24;
    auto edge_x=[&](double y){return length/2-cap+cap*std::sqrt(std::max(0.,1-4*y*y/(h*h)));};
    for(int i=0;i<bands;++i){double y0=-h/2+h*i/bands,y1=-h/2+h*(i+1)/bands,mid=(y0+y1)/2/h;
        auto shade=[&](double y){double at=y/h;auto color=finish.base.lerp(finish.shine,float(std::max(0.,1-std::abs(at-.10)*3)*.66));return p.shade(color.lerp(finish.shadow,float(std::pow(std::abs(at)*2,2)*.62)));};
        p.builder->quad(p.point({-edge_x(y0),y0}),p.point({edge_x(y0),y0}),p.point({edge_x(y1),y1}),p.point({-edge_x(y1),y1}),shade(y0),shade(y0),shade(y1),shade(y1));
    }
    // Domed end seams and connector necks preserve the HTML silhouette cues.
    for(double sign:{-1.,1.}){
        double x=sign*(length/2-cap*.80);p.arc({x,0},cap*.20,h*.47,-PI/2,PI/2,finish.edge,1,16);
        if(!crew){p.rect(sign<0?-w/2:w/2-neck*1.5,-h*.10,neck*1.5,h*.20,rgba(.48,.54,.57),rgba(.72,.78,.8),.8);}
    }
    if(detailed){p.line({-length/2+cap*.7,h*.18},{length/2-cap*.7,h*.18},rgba(.95,.97,.97,.35),.8);p.line({-length/2+cap*.8,-h*.34},{length/2-cap*.8,-h*.34},rgba(.18,.24,.27,.45),.8);}
}
double tank_grain(int x,int y,int seed=0){
    uint32_t hash=uint32_t(x)*0x9e3779b9u^uint32_t(y)*0x85ebca6bu^uint32_t(seed)*0xc2b2ae35u;
    hash^=hash>>16;hash*=0x7feb352du;hash^=hash>>15;hash*=0x846ca68bu;hash^=hash>>16;
    return double(hash)/double(0xffffffffu);
}
double tank_fold(int x,int y){
    const double u=x*.23,v=y*.23,fx=u-std::floor(u),fy=v-std::floor(v);const int ix=int(std::floor(u)),iy=int(std::floor(v));
    const double a=tank_grain(ix,iy,41)*(1-fx)+tank_grain(ix+1,iy,41)*fx,b=tank_grain(ix,iy+1,41)*(1-fx)+tank_grain(ix+1,iy+1,41)*fx;
    return a*(1-fy)+b*fy;
}
Finish tank_finish(const std::string& material){
    if(material=="carbon-fiber")return {rgba(.115,.125,.13),rgba(.37,.39,.40),rgba(.025,.03,.035),rgba(.25,.28,.29)};
    if(material=="sic")return {rgba(.23,.24,.24),rgba(.51,.52,.51),rgba(.055,.065,.07),rgba(.32,.34,.34)};
    if(material=="hdpe")return {rgba(.13,.145,.15),rgba(.31,.33,.33),rgba(.035,.045,.05),rgba(.22,.25,.26)};
    if(material=="gold-foil")return {rgba(.70,.41,.055),rgba(1,.91,.60),rgba(.19,.10,.025),rgba(.72,.51,.16)};
    if(material=="aluminum-foil")return {rgba(.58,.62,.63),rgba(.98,.99,.98),rgba(.17,.21,.24),rgba(.55,.62,.66)};
    if(material=="aluminum-reinforced")return {rgba(.61,.65,.67),rgba(.98,.99,.99),rgba(.20,.25,.29),rgba(.56,.63,.67)};
    return finish_for(material);
}
// A smooth silhouette supplies the surface shader with true continuous local
// coordinates. Fine material relief belongs to fragments rather than triangles.
void tank_surface_geometry(const PartPainter& p,const Json& def,double w,double h,double tessellation_scale=0,int exact_bands=0){
    const bool capsule=text(def,"shape")=="capsule";
    const double neck=capsule?std::min(h*.036,w*.045):0,length=w-neck*2,cap=capsule?std::min(h*.24,length*.45):0;
    // Elliptic chord error <= 0.20 screen pixels, bounded even at extreme zoom.
    // Geometry carries only the silhouette; fragment details remain analytic.
    const double projected_radius=std::max(h*.5,cap)*std::max(p.scale,tessellation_scale);
    const int bands=exact_bands>0?exact_bands:capsule?std::clamp(int(std::ceil(PI*std::sqrt(std::max(0.,projected_radius)/(8*.20)))),48,1024):1;
    auto edge=[&](double y){return length/2-cap+cap*std::sqrt(std::max(0.,1-4*y*y/(h*h)));};
    for(int i=0;i<bands;++i){double y0=capsule?-h/2*std::cos(PI*i/bands):-h/2,y1=capsule?-h/2*std::cos(PI*(i+1)/bands):h/2;Color white(1,1,1,1);p.builder->quad(p.point({-edge(y0),y0}),p.point({edge(y0),y0}),p.point({edge(y1),y1}),p.point({-edge(y1),y1}),white,white,white,white);}
}
PackedVector2Array tank_surface_uv(const PartMesh& mesh,const Json& part,const Json& def,double w,double h,double scale,double reflection,PackedVector2Array* optical){
    int kind=0;for(const auto& option:tank_material_options()){if(text(option,"id")==tank_material_id(part))break;++kind;}kind=std::clamp(kind,0,8);
    const double tag=16+2*(kind+1),shape=text(def,"shape")=="capsule"?0:4;
    PackedVector2Array uv;uv.resize(mesh.vertices.size());if(optical)optical->resize(mesh.vertices.size());for(int64_t i=0;i<mesh.vertices.size();++i){const auto at=mesh.vertices[i];uv.set(i,{float(tag+.5+at.x/(w*scale)),float(shape+.5+at.y*reflection/(h*scale))});if(optical)optical->set(i,{float(at.x/scale),float(-at.y*reflection/scale)});}return uv;
}
void tank_connectors(const PartPainter& p,const Json& def,double w,double h,bool detail){
    if(text(def,"shape")!="capsule")return;const auto neck=tank_connector_profile(w,h);const double length=neck.outer-neck.root;
    if(!(length>0&&neck.radius>0))return;const int bands=detail?48:32;
    auto silver=[&](double y,double axial){double across=std::clamp(y/neck.radius,-1.,1.);double broad=std::exp(-std::pow((across-.06)/.63,2)),shine=std::exp(-std::pow((across-.025)/.20,2)),edge=std::exp(-std::pow((across+.62)/.085,2));double brightness=.050+.21*broad+.63*shine+.085*edge;
        double root=std::clamp((axial-neck.root)/length,0.,1.);brightness*=.73+.27*std::min(1.,root/.24);brightness+=.048*std::exp(-std::pow((root-.18)/.065,2));return p.shade(rgba(float(brightness*.96),float(brightness*.99),float(brightness*1.025)));};
    for(double sign:{-1.,1.}){
        // The shared outline also drives the selection contour. Its corners
        // carry a small machined bevel, never the former rectangular stub.
        p.poly(tank_connector_outline(w,h,sign,48),rgba(.055,.065,.073));
        for(int i=0;i<bands;++i){double y0=-neck.radius*std::cos(PI*i/bands),y1=-neck.radius*std::cos(PI*(i+1)/bands);double inset0=tank_connector_inset(neck,y0),inset1=tank_connector_inset(neck,y1);double left0=neck.root+inset0,left1=neck.root+inset1,right0=neck.outer-inset0,right1=neck.outer-inset1;
            const double seam=neck.root+length*.22,lip=neck.outer-neck.bevel;
            auto strip=[&](double a0,double b0,double b1,double a1,double gain0,double gain1){auto ca=silver(y0,a0),cb=silver(y0,b0),cc=silver(y1,b1),cd=silver(y1,a1);ca=ca.darkened(float(1-gain0));cb=cb.darkened(float(1-gain1));cc=cc.darkened(float(1-gain1));cd=cd.darkened(float(1-gain0));p.builder->quad(p.point({sign*a0,y0}),p.point({sign*b0,y0}),p.point({sign*b1,y1}),p.point({sign*a1,y1}),ca,cb,cc,cd);};
            strip(left0,std::max(left0,seam),std::max(left1,seam),left1,.78,1.0);
            strip(std::max(left0,seam),std::max(left0,lip),std::max(left1,lip),std::max(left1,seam),1.0,1.0);
            strip(std::max(left0,lip),right0,right1,std::max(left1,lip),1.0,.57);
        }
        // A closed, very narrow elliptical end face gives the neck depth. The
        // reference contains no threaded flange, bolt circle or dark open bore.
        const double face_x=neck.outer-neck.bevel*.83,rx=neck.bevel*.72,ry=neck.radius-neck.bevel*.58;
        for(int i=0;i<bands;++i){double a0=-PI/2+PI*i/bands,a1=-PI/2+PI*(i+1)/bands;double y0=std::sin(a0)*ry,y1=std::sin(a1)*ry,dx0=std::cos(a0)*rx,dx1=std::cos(a1)*rx;auto c0=silver(y0,neck.outer).darkened(.47),c1=silver(y1,neck.outer).darkened(.47);auto rim0=c0.lightened(.18),rim1=c1.lightened(.18);
            p.builder->quad(p.point({sign*(face_x-dx0),y0}),p.point({sign*(face_x+dx0),y0}),p.point({sign*(face_x+dx1),y1}),p.point({sign*(face_x-dx1),y1}),c0,rim0,rim1,c1);
        }
    }
}
Ref<ArrayMesh> tank_metre_mesh(const Json& part,const Json& def,double w,double h,bool detail,double tessellation_scale,bool body){
    const double length=w-2*std::min(h*.036,w*.045),cap=std::min(h*.24,length*.45);
    const int bands=body?std::clamp(int(std::ceil(PI*std::sqrt(std::max(h*.5,cap)*tessellation_scale/(8*.20)))),48,1024):detail?48:32;
    std::string key(body?"B":"C");auto append=[&](const auto& value){key.append(reinterpret_cast<const char*>(&value),sizeof(value));};append(w);append(h);append(bands);if(body)key+=tank_material_id(part);
    auto hit=tank_metre_meshes.find(key);
    if(hit==tank_metre_meshes.end()){
        PartMesh geometry;PartPainter painter{&geometry,{},1,0,1,1,0};PackedVector2Array uv,optical;
        if(body){tank_surface_geometry(painter,def,w,h,tessellation_scale,bands);uv=tank_surface_uv(geometry,part,def,w,h,1,1,&optical);}else tank_connectors(painter,def,w,h,detail);
        TankMetreMesh entry;entry.mesh=geometry.finish(uv,optical,body?Vector2(float(w),float(h)):Vector2());entry.bytes=key.size()+2048+geometry.vertices.size()*(sizeof(Vector3)+sizeof(Color)+(body?6*sizeof(float):0))*2;
        if(entry.bytes>tank_metre_budget)throw std::runtime_error("Tank surface exceeds bounded metre mesh cache");
        while(!tank_metre_meshes.empty()&&(tank_metre_meshes.size()>=tank_metre_entry_limit||tank_metre_bytes+entry.bytes>tank_metre_budget)){auto oldest=std::min_element(tank_metre_meshes.begin(),tank_metre_meshes.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});tank_metre_bytes-=oldest->second.bytes;tank_metre_meshes.erase(oldest);}
        tank_metre_bytes+=entry.bytes;hit=tank_metre_meshes.emplace(std::move(key),std::move(entry)).first;++tank_metre_builds;
    }else ++tank_metre_hits;
    hit->second.used=++tank_metre_serial;return hit->second.mesh;
}
// The samples stay in the tank's local metres. Zoom changes tessellation, never
// stretches a screenshot or exposes a repeating bitmap of the reference render.
void tank_body(const PartPainter& p,const Json& part,const Json& def,double w,double h,bool detail,double density){
    const auto material=tank_material_id(part);const auto finish=tank_finish(material);
    const bool capsule=text(def,"shape")=="capsule";
    const bool foil=material=="gold-foil"||material=="aluminum-foil",carbon=material=="carbon-fiber",ceramic=material=="sic",polymer=material=="hdpe",ribbed=material=="aluminum-reinforced";
    const bool texture=foil||carbon||ceramic||polymer||ribbed;
    const double neck=capsule?std::min(h*.036,w*.045):0,length=w-neck*2,cap=capsule?std::min(h*.24,length*.45):0;
    const double pitch=std::max(.008,std::min(w,h)*.026/std::sqrt(density*2));
    const int nx=detail&&carbon?std::clamp(int(length/pitch),12,68):detail&&foil?std::clamp(int(length/(pitch*1.3)),12,80):detail&&texture?std::clamp(int(length*p.scale/4.),12,96):12;
    const int ny=detail&&carbon?std::clamp(int(PI*h/(2*pitch)),12,40):detail&&foil?std::clamp(int(h/(pitch*.85)),16,44):detail?std::clamp(int(h*p.scale/3.),24,56):20;
    auto edge_x=[&](double y){return length/2-cap+cap*std::sqrt(std::max(0.,1-4*y*y/(h*h)));};
    auto point=[&](int x,int y){double u=double(x)/nx,v=double(y)/ny;if((foil||ceramic||polymer)&&detail){if(x>0&&x<nx)u+=(tank_grain(x,y,4)-.5)*.65/nx;if(y>0&&y<ny)v+=(tank_grain(x,y,9)-.5)*.65/ny;}double at=detail&&carbon?-h/2*std::cos(PI*v):-h/2+h*v;return Vec2d{detail&&carbon?std::clamp((2*u-1)*length/2,-edge_x(at),edge_x(at)):(2*u-1)*edge_x(at),at};};
    auto shade=[&](Vec2d q,double grain){
        const double across=2*q.y/h,roundness=std::sqrt(std::max(0.,1-across*across));
        const double capAt=std::max(0.,(std::abs(q.x)-(length/2-cap))/std::max(.0001,cap));
        const double spec=std::pow(std::max(0.,1-std::abs(across-.18)*.76),material=="metal"?5.:2.6);
        Color color=finish.base.lerp(finish.shine,float(spec*(polymer?.38:foil?.80:.74))).lerp(finish.shadow,float((1-roundness)*.74+capAt*.13));
        double gain=1;
        if(detail&&carbon)gain=grain;
        else if(detail&&ceramic)gain=.72+grain*.47;
        else if(detail&&polymer)gain=.89+grain*.13+.035*std::sin((q.y+std::sin(q.x/pitch)*pitch*.18)/pitch*PI*2);
        else if(detail&&ribbed){double projectedPitch=std::max(pitch*.55,2./p.scale);gain=.73+.29*(.5+.5*std::cos(std::asin(std::clamp(across,-1.,1.))*h/projectedPitch*PI));}
        else if(detail&&!foil)gain=.98+grain*.04;
        if(foil&&detail)gain=.62+grain*.70;
        return p.shade(Color(float(std::clamp(color.r*gain,0.,1.)),float(std::clamp(color.g*gain,0.,1.)),float(std::clamp(color.b*gain,0.,1.)),1));
    };
    for(int y=0;y<ny;++y)for(int x=0;x<nx;++x){auto a=point(x,y),b=point(x+1,y),c=point(x+1,y+1),d=point(x,y+1);double grain=tank_grain(x,y,17);
        if(carbon&&detail){
            // Each tow has its own sharp boundary and rounded highlight. The
            // two-over/two-under sequence forms the diagonal twill in the photo.
            if((x+y)%4<2){auto m=(a+d)/2.,n=(b+c)/2.;p.builder->quad(p.point(a),p.point(b),p.point(n),p.point(m),shade(a,.48),shade(b,.48),shade(n,1.22),shade(m,1.22));p.builder->quad(p.point(m),p.point(n),p.point(c),p.point(d),shade(m,1.22),shade(n,1.22),shade(c,.53),shade(d,.53));}
            else{auto m=(a+b)/2.,n=(d+c)/2.;p.builder->quad(p.point(a),p.point(m),p.point(n),p.point(d),shade(a,.39),shade(m,.91),shade(n,.91),shade(d,.39));p.builder->quad(p.point(m),p.point(b),p.point(c),p.point(n),shade(m,.91),shade(b,.43),shade(c,.43),shade(n,.91));}
        }
        else if(foil&&detail){double fold=tank_fold(x,y),other=fold*.78+tank_grain(x,y,27)*.22;grain=fold*.78+grain*.22;if(tank_grain(x,y,59)>.975)grain*=.44;Color ca=shade((a+b+c)/3.,grain),cb=shade((a+c+d)/3.,other);if(tank_grain(x,y,31)<.5){p.builder->triangle(p.point(a),p.point(b),p.point(c),ca,ca,ca);p.builder->triangle(p.point(a),p.point(c),p.point(d),cb,cb,cb);}else{p.builder->triangle(p.point(a),p.point(b),p.point(d),ca,ca,ca);p.builder->triangle(p.point(b),p.point(c),p.point(d),cb,cb,cb);}}
        else p.builder->quad(p.point(a),p.point(b),p.point(c),p.point(d),shade(a,grain),shade(b,grain),shade(c,grain),shade(d,grain));
    }
    if(capsule)for(double sign:{-1.,1.}){double x=sign*(length/2-cap*.80);p.arc({x,0},cap*.20,h*.47,-PI/2,PI/2,Color(finish.edge.r,finish.edge.g,finish.edge.b,.55),.8,16);p.rect(sign<0?-w/2:w/2-neck*1.5,-h*.10,neck*1.5,h*.20,rgba(.25,.30,.33),rgba(.60,.67,.70),.8);if(detail)p.line({sign<0?-w/2:w/2-neck,h*.065},{sign<0?-w/2+neck:w/2,h*.065},rgba(.77,.82,.83),.8);}
    else for(double sign:{-1.,1.}){p.line({-w/2,sign*h/2},{w/2,sign*h/2},finish.edge,.8);p.line({sign*w/2,-h/2},{sign*w/2,h/2},finish.edge,.8);}
}
void tank_frame(const PartPainter& p,const Json& def,double w,double h,bool detail){
    const double diameter=number(def,"tankFrameOffsetM",tank_frame_offset(w,h)),half=diameter/2;
    const double left=-w/2-half,right=w/2+half,bottom=-h/2-half,top=h/2+half;
    const double width=std::max(.8,diameter*p.scale);
    auto tube=[&](Vec2d a,Vec2d b){p.line(a,b,rgba(.025,.033,.038),width+1.1);p.line(a,b,rgba(.11,.13,.14),width*.65);if(detail&&width>2){Vec2d shift{0,diameter*.16};if(std::abs(b.y-a.y)>std::abs(b.x-a.x))shift={-diameter*.16,0};p.line(a+shift,b+shift,rgba(.27,.30,.31),std::max(.6,width*.15));}};
    for(double y:{bottom,-h*.25,h*.25,top})tube({left,y},{right,y});
    for(double x:{left,-w*.25,w*.25,right})tube({x,bottom},{x,top});
    if(detail)for(double x:{left,-w*.25,w*.25,right})for(double y:{bottom,top})p.circle({x,y},half,rgba(.075,.09,.10));
}
#include "steel_hardware.inc"
#include "separation_hardware.inc"
void separation_joint(const PartPainter& p,double w,double h,bool radial,int half,bool detail){
    if(half!=0){if(radial)h*=2.;else w*=2.;}
    for(int side:{-1,1}){
        if(half!=0&&half!=side)continue;
        auto q=p;
        // A detached part's origin is now its own midpoint. Move back to
        // the seam, then reflect the negative member along its splitting axis.
        q.origin=p.point(radial?Vec2d{0.,-half*h*.25}:Vec2d{-half*w*.25,0.});
        q.reflection*=side;
        if(radial)separation_saddle_half(q,w,h,detail);
        else{
            q.cosine*=side;q.sine*=side;
            separation_collar_half(q,w,h,detail);
        }
    }
}
// These are open structural parts. Build the material directly on the same
// beams used by the collision model, so shadows, fracture clips and previews
// all retain the openings. Light is resolved across each beam independently.
void girder_member(const PartPainter& p,const TrussBeam& beam,bool detail,Vec2d light,double sun){
    const bool brace=beam.role==TrussRole::Brace,end=beam.role==TrussRole::Crossbar;
    const double r=beam.width*.5,px=beam.width*p.scale,length=(beam.b-beam.a).length();
    if(r<=0||length<=1e-8)return;
    const Vec2d axis=(beam.b-beam.a)/length,normal{-axis.y,axis.x};
    const double incidence=normal.dot(light);
    auto metal=[&](double tone){
        const float v=float(std::clamp(tone,0.,1.)*(.20+.80*sun));
        return rgba(v*.986f,v*.992f,v);
    };
    if(px<2.8){
        // The integrated value of a polished rod is much darker than its peak.
        p.line(beam.a,beam.b,metal(brace?.462:end?.59:.53),std::max(brace?.72:1.05,px));
        return;
    }
    const bool fine=detail&&px>7.;
    const bool lower=brace&&axis.x<0;
    // Longitudinal falloff at the end shoes and contact shadow under the
    // upper diagonal. Transverse shading matches the engine's satin rods.
    const double inset=std::min(.21,(brace?6.2:1.25)*r/length);
    const double cross=std::min(.14,1.42*r/length);
    const double stations[]={0.,inset*.42,inset,.5-cross*1.45,.5-cross*.62,.5+cross*.62,.5+cross*1.45,1.-inset,1.-inset*.42,1.};
    const double occlusion[]={.48,.72,.94,1.,.38,.38,1.,.94,.72,.48};
    auto strip=[&](double lo,double hi,double left,double right,float a0=1,float a1=1){
        auto u=beam.a+normal*(r*lo),v=beam.a+normal*(r*hi);
        auto c=p.shade(metal(left*occlusion[0])),d=p.shade(metal(right*occlusion[0]));
        c.a=a0;d.a=a1;
        for(int j=1;j<10;++j){
            if(!lower&&(j==4||j==5))continue;
            if(!fine&&(j==1||j==8))continue;
            const auto step=axis*(length*stations[j]);
            auto next=beam.a+step+normal*(r*lo),opposite=beam.a+step+normal*(r*hi);
            auto e=p.shade(metal(left*occlusion[j])),f=p.shade(metal(right*occlusion[j]));
            e.a=a0;f.a=a1;
            p.builder->quad(p.point(u),p.point(next),p.point(opposite),p.point(v),c,e,f,d);
            u=next;v=opposite;c=e;d=f;
        }
    };
    if(brace){
        // A narrow mirror lobe sampled by one pixel causes a dotted diagonal.
        // Widen and lower it below 12 px, preserving the mean rod brightness.
        const double t=std::clamp((px-3.)/9.,0.,1.);
        const double peak=.17*incidence*t, crown=.34-.25*t;
        strip(-1.,-.77,.33-.10*t,.35-.05*t);
        strip(-.77,peak-crown-.17,.35-.05*t,.48);
        strip(peak-crown-.17,peak-crown,.48,.55+.18*t);
        strip(peak-crown,peak+crown,.55+.18*t,.57+.29*t);
        strip(peak+crown,peak+crown+.18,.57+.29*t,.48);
        strip(peak+crown+.18,.82,.48,.36-.08*t);
        strip(.82,1.,.36-.08*t,.39);
    }else{
        // Shallow formed channel with two turned lips, a shaded return and
        // a recessed cable bed. Keep the flange highlights narrow.
        const double web=end?.49:.39;
        strip(-1.,-.90,.20,.43);
        strip(-.90,-.82,.49-.13*incidence,.78-.12*incidence);
        strip(-.82,-.70,.72-.09*incidence,.51);
        strip(-.70,-.57,.45,.24);
        strip(-.57,-.39,.25,web-.03);
        strip(-.39,.47,web-.03,web+.08);
        strip(.47,.57,.32,.23);
        strip(.57,.69,.31,.64+.09*incidence);
        strip(.69,.78,.65,.82+.08*incidence);
        strip(.78,.92,.75+.05*incidence,.45);
        strip(.92,1.,.45,.24);
    }
    strip(-1.-1.0/px,-1.,.22,.22,0,1);
    strip(1.,1.+1.0/px,.22,.22,1,0);
    if(brace&&fine){
        // Crimped ends darken toward the web. They use the same silhouette
        // as the diagonal and cannot cover any of the clear opening.
        for(double sign:{-1.,1.}){
            const auto tip=sign<0?beam.a:beam.b;
            auto cap=[&](double a,double b,double albedo){
                auto at=[&](double x,double y){return p.point(tip-axis*(sign*r*x)+normal*(r*y));};
                for(double face:{-1.,1.}){
                    const auto rim=p.shade(metal(.27*albedo));
                    const auto crest=p.shade(metal(.82*albedo));
                    p.builder->quad(at(a,face),at(b,face),at(b,.08),at(a,.08),rim,rim,crest,crest);
                }
            };
            cap(3.,8.,.67);cap(6.4,6.72,1.04);cap(7.16,7.45,.44);cap(7.53,7.88,.93);
        }
    }
    if(!end||!fine)return;
    // Clipped splice plates and recessed bolt heads on each side of the run.
    for(double side:{-1.,1.}){
        const Vec2d tip=side<0?beam.a:beam.b;
        auto at=[&](double x,double y){return tip+normal*(r*y)-axis*(side*r*x);};
        for(double face:{-1.,1.}){
            const double t=face;
            p.poly({at(.03,.97*t),at(2.02,.97*t),at(2.57,.45*t),at(2.57,.30*t),at(.03,.30*t)},metal(.19));
            p.poly({at(.10,.89*t),at(1.96,.89*t),at(2.46,.41*t),at(.10,.41*t)},metal(.51+.07*face*incidence));
            p.line(at(.12,.87*t),at(1.94,.87*t),metal(.73),.68);
            if(px<13.)continue;
            for(double x:{.38,1.55}){
                p.ellipse(at(x,.635*t),r*.129,r*.129,metal(.17),Color(),0,8);
                p.ellipse(at(x,.635*t),r*.085,r*.085,metal(.66),Color(),0,6);
            }
        }
    }
}
// Cable and fluid runs are recessed in opposite rails. All dimensions follow
// the member widths, so the same local mesh survives mirrors and damage clips.
void truss_services(const PartPainter& p, const std::vector<TrussBeam>& beams,
                    double w, double h, Vec2d light, double sun) {
    const auto rail = std::find_if(beams.begin(),beams.end(),
                                    [](const TrussBeam& b){return b.role==TrussRole::Rail;});
    if(rail==beams.end())return;
    // Fit both services into the recessed third of the flange. At map
    // scale the rail alone represents this unresolved bundle.
    const double rail_width=rail->width, u=rail_width*.54, px=u*p.scale;
    if(px<3.2)return;
    const bool fine=px>=7, close=px>=14;
    const double edge=w*.5-rail_width*.5, half=h*.5;
    const bool tube=beams.back().role==TrussRole::Socket;
    const double port=w*(tube?.036:.048);
    const float exposure=float(.20+.80*sun);
    auto tint=[&](Color c,double t=1.){
        return rgba(c.r*exposure*t,c.g*exposure*t,c.b*exposure*t);
    };
    const auto sheath=rgba(.133,.135,.14),steel=rgba(.645,.65,.66),clamp=rgba(.40,.41,.415);
    // Dark dielectric sleeves with a tinned return. Keep the faint copper
    // of the engine windings on the crimp rings and contacts only.
    const auto insulated=rgba(.248,.237,.23), braid=rgba(.395,.40,.402);
    const auto copper=rgba(.55,.422,.337), return_line=rgba(.346,.351,.365);
    // Half-round metal or insulation profile with a dark seat, diffuse shoulder
    // and a narrow sun-facing reflection. Fall back to a single stroke at distance.
    auto run=[&](Vec2d a,Vec2d b,double width,Color material){
        const auto d=b-a; const double length=d.length();
        if(length<1e-8)return;
        const Vec2d n={-d.y/length,d.x/length};
        const double pixels=width*p.scale;
        if(pixels<2.4){p.line(a,b,tint(material,.84),std::max(.58,pixels));return;}
        const double peak=.21*n.dot(light);
        auto face=[&](double lo,double hi,double start,double end){
            const auto l=n*(width*lo),r=n*(width*hi);
            const auto c=p.shade(tint(material,start)),e=p.shade(tint(material,end));
            p.builder->quad(p.point(a+l),p.point(b+l),p.point(b+r),p.point(a+r),c,c,e,e);
        };
        face(-.50,peak-.10,.23,.91);face(peak-.10,peak+.05,.91,1.15);face(peak+.05,.50,1.15,.30);
    };
    auto collar=[&](Vec2d center,Vec2d axis,double width,Color band){
        auto ring=[&](double lo,double hi,double r,Color color){
            run(center+axis*(lo*u),center+axis*(hi*u),r*u,color);
        };
        ring(-.24,.24,width,sheath);
        ring(-.20,.20,width-.04,clamp);
        ring(-.050,.050,width-.03,band);
        if(fine){ring(-.19,-.142,width,steel);ring(.142,.19,width,steel);}
    };
    const Vec2d Y{0,1},X{1,0};
    for(double side:{-1.,1.}){
        const bool fuel=side>0;
        const double x=edge*side;
        const Color marker=fuel?clamp:copper;
        const double head=rail->b.y+(tube?0.:w*.0475);
        const double end_of_run=head-(fuel?.62*u:0.);
        // A separate liner in each longitudinal channel, with cable clips at
        // equal intervals within each bay. Do not span the open parts of the frame.
        run({x,-end_of_run},{x,end_of_run},u*.72,sheath);
        const int strands=fine?(fuel?2:3):1;
        for(int i=0;i<strands;++i){
            const double offset=!fine?0.:(fuel?(i==0?-.11:.205):.194*(i-1));
            const double diameter=!fine?.33:(fuel?(i==0?.355:.166):.144);
            const Color material=fuel?(i==0?steel:return_line):(i==0?braid:i==1?insulated:return_line);
            const double sx=x+offset*u;
            run({sx,-end_of_run},{sx,end_of_run},u*diameter,material);
        }
        double previous=-head;
        for(const auto& beam:beams)if(beam.role==TrussRole::Crossbar){
            const double y=beam.a.y;
            if(y>previous+.5*u){
                const int clips=std::clamp(int(std::round((y-previous)/(6*rail_width))),2,5);
                for(int j=1;j<clips;++j){
                    const double cy=previous+(y-previous)*j/clips;
                    run({x,cy-.114*u},{x,cy+.114*u},u*.74,sheath);
                    run({x,cy-.065*u},{x,cy+.065*u},u*.70,clamp);
                    // Short woven strain relief, visible only when the helix resolves.
                    if(close&&!fuel&&j==1){
                        for(int turn=0;turn<9;++turn){
                            const double v=cy+u*(.17+.068*turn);
                            p.line({x-.235*u,v},{x+.23*u,v+.122*u},tint(braid),.52);
                        }
                    }
                    if(close)for(double t:{-.29,.29})
                        p.ellipse({x+t*u,cy},u*.036,u*.036,tint(steel),Color(),0,6);
                }
                if(fuel||fine)for(double cy:{previous+u*1.36,y-u*1.36})
                    collar({x,cy},Y,.68,marker);
            }
            previous=y;
            const bool end=std::abs(y)>head-.1*u;
            const double dir=y>0?1.:-1.;
            const double outlet=side*port;
            // Taps cross the header web and terminate at the paired end sockets.
            // Intermediate cross ties have their own recessed distribution blocks.
            const double tap=x-(fuel&&end?.62*u:0.);
            run({tap,y},{outlet,y},.62*u,sheath);
            const double main_y=y-(fine&&fuel?dir*.11*u:0.);
            run({tap,main_y},{outlet,main_y},(fuel&&fine?.355:.25)*u,fuel?steel:braid);
            if(fine){
                const double other_y=y+dir*.205*u;
                run({tap,other_y},{outlet,other_y},(fuel?.166:.112)*u,fuel?return_line:insulated);
            }
            if(end){
                run({outlet,y},{outlet,dir*half},u*.49,sheath);
                run({outlet,y},{outlet,dir*half},u*.31,fuel?steel:braid);
                collar({outlet,dir*(half-.24*u)},Y,.53,marker);
            }else collar({outlet,y},X,.59,marker);
            if(fine){
                collar({x-side*u*1.67,y},X,.58,marker);
                collar({outlet+side*u*.77,y},X,.55,clamp);
            }
            if(fuel && end){
                // Use shared radial vertices at each step of the bend. A stack
                // of capped line segments would leave pinholes at high zoom.
                const double radius=u*.62;
                const Vec2d pivot{x-radius,y-dir*radius};
                const int steps=close?14:6;
                auto bend=[&](double offset,double width,Color material){
                    const double r=radius+offset*u, half_width=width*u*.5;
                    auto strip=[&](Vec2d a,Vec2d b,double lo,double hi,double l,double m){
                        auto v=[&](Vec2d radial,double f){return p.point(pivot+radial*(r+f*half_width));};
                        auto tone=[&](Vec2d radial,double brightness){
                            return p.shade(tint(material,brightness*(.88+.12*light.dot(radial))));
                        };
                        p.builder->quad(v(a,lo),v(b,lo),v(b,hi),v(a,hi),tone(a,l),tone(b,l),tone(b,m),tone(a,m));
                    };
                    Vec2d a{1,0};
                    for(int k=1;k<=steps;++k){
                        const double angle=.5*PI*k/steps;
                        const Vec2d b{std::cos(angle),dir*std::sin(angle)};
                        strip(a,b,-1.,.12,.32,1.11);
                        strip(a,b,.12,1.,1.11,.27);
                        a=b;
                    }
                };
                bend(0.,.65,sheath);
                bend(fine?-.11:0.,fine?.355:.33,steel);
                if(fine)bend(.205,.166,return_line);
            }else if(!fuel){
                // Junction box, cover gasket, two screws and a fine copper comb.
                p.rect(x-.40*u,y-.36*u,.80*u,.72*u,tint(sheath));
                p.rect(x-.34*u,y-.30*u,.68*u,.60*u,tint(clamp));
                p.rect(x-.23*u,y-.17*u,.46*u,.34*u,tint(insulated));
                if(close)for(int k=-1;k<=1;++k)
                    run({x+k*.14*u,y-.145*u},{x+k*.14*u,y+.145*u},.074*u,copper);
                if(close)for(double k:{-1.,1.})
                    p.ellipse({x+k*.26*u,y+k*.23*u},.045*u,.045*u,tint(steel),Color(),0,6);
            }
        }
        // Flush lateral feed-through for a perpendicular branch. Recess the
        // connector block inside the rail rather than floating in the cell.
        if(fine){
            const double rim=side*edge;
            collar({rim,0},Y,.87,clamp);
            for(double dir:{-1.,1.}){
                const double yy=dir*.40*u;
                run({rim,yy},{side*w*.5,yy},u*.30,sheath);
                run({rim+side*u*.12,yy},{side*w*.5,yy},u*.21,marker);
                if(close)for(int k=0;k<5;++k){
                    const double cy=dir*(.75+k*.097)*u;
                    run({rim,cy-.023*u},{rim,cy+.023*u},.624*u,clamp);
                }
            }
        }
    }
}
#include "armor_rims.inc"
#include "pressure_frame.inc"
#include "fusion_fracture.inc"
#include "section_visuals.inc"
#include "heavy_truss.inc"
// Compact adapters keep the crossed webs and open centre of the small
// modular girders. Services run in inclined channels, leaving the gap clear.
void girder_adapter(const PartPainter& p,const std::vector<TrussBeam>& beams,bool detail,const TrussIntervals& owned,
                    Vec2d light,double sun){
    const Steelwork k{p,.20+.80*sun,light};
    for(const auto& beam:beams){
        const auto& spans=owned[size_t(&beam-beams.data())];
        if(spans.empty())continue;
        const auto start=p.builder->vertices.size();
        girder_member(p,beam,detail,light,sun);
        if(detail&&beam.width*p.scale>=3.){
        if(beam.role==TrussRole::Rail)truss_raceway(k,beam,false);
        if(beam.role==TrussRole::Socket||beam.role==TrussRole::Crossbar){
            const double d=beam.width;
            for(double side:{-1.,1.}){
                const Vec2d c{beam.a.x,side*(beam.b.y-.47*d)};
                k.shoe(c,.98*d,.93*d,.45);
                k.shoe(c,.85*d,.84*d,.97);
                for(double x:{-.21,.21})for(double y:{-.20,.20})k.bolt(c+Vec2d{x*d,y*d},.24*d);
                if(beam.role==TrussRole::Socket){
                    const auto at=Vec2d{c.x,side*beam.b.y*.36};
                    k.bar(at-Vec2d{.34*d,0},at+Vec2d{.34*d,0},.18*d,.9);
                }
            }
        }
        }
        cut_member_surface(p,beam,spans,start,sun,detail);
        if(p.builder->rejected)return;
    }
}

// Last-resort bounded steel profile. Every surviving span retains its real
// endpoints, finish and torn edges, even if a beam has dozens of cuts.
void compact_truss(const PartPainter& p,const std::vector<TrussSpan>& spans,Vec2d light,double sun){
    const Steelwork k{p,.20+.80*sun,light};
    for(auto role:{TrussRole::Stay,TrussRole::Brace,TrussRole::Stringer,TrussRole::Rail,
                   TrussRole::Crossbar,TrussRole::Socket,TrussRole::Spine}){
        for(const auto& span:spans){
            const auto& b=span.geometry;
            if(b.role!=role)continue;
            const auto start=p.builder->vertices.size();
            const bool stay=role==TrussRole::Stay;
            if(b.width*p.scale<2.1)k.flat(b.a,b.b,std::max(b.width,.73/p.scale),stay?.43:.55);
            else k.bar(b.a,b.b,b.width,stay?.84:.97,0.,!stay&&role!=TrussRole::Brace);
            if(role==TrussRole::Spine&&b.width*p.scale>3.){
                for(double offset:{-.13,.18}){
                    const Vec2d n{0.,offset*b.width};
                    k.bar(b.a+n,b.b+n,b.width*(offset<0?.115:.21),.94,offset<0?.62:.08);
                }
            }
            const auto last=p.builder->vertices.size();
            if(span.from>0.)truss_fracture_end(p,span,start,last,-1.,sun,false);
            if(span.to<1.)truss_fracture_end(p,span,start,last,1.,sun,false);
        }
    }
}
void truss_structure(const PartPainter& p,const Json& part,double w,double h,bool detail,
                     Vec2d light,double sun,double roughness){
    const auto beams=intact_truss_beams(part,w,h);
    const auto kind=truss_kind(part);
    if(kind==TrussKind::Giant||kind==TrussKind::Adapter){
        const auto spans=truss_active_spans(part,w,h);
        TrussIntervals owned(beams.size());
        size_t edges=0;
        for(const auto& span:spans){
            owned[span.beam].push_back(span);
            edges+=(span.from>0.)+(span.to<1.);
        }
        const auto start=p.builder->vertices.size();
        auto rollback=[&]{
            p.builder->vertices.resize(start);
            p.builder->colors.resize(start);
            p.builder->rejected=false;
        };
        auto draw=[&](bool fine){
            if(kind==TrussKind::Adapter&&h<=4.)girder_adapter(p,beams,fine,owned,light,sun);
            else heavy_truss(p,beams,fine,light,sun,owned);
        };
        // Lots of broken ends can cost more than the frame. Avoid repeated
        // overflow attempts on pulverized structures, and retry only this part.
        if(edges<=96){
            if(detail&&edges<=48){
                draw(true);
                if(!p.builder->rejected)return;
                rollback();
            }
            draw(false);
            if(!p.builder->rejected)return;
            rollback();
        }
        compact_truss(p,spans,light,sun);
        return;
    }
    if(kind!=TrussKind::Tube){
        // Bracing runs behind the channels. Finish with the broad end plates.
        for(auto role:{TrussRole::Brace,TrussRole::Rail,TrussRole::Crossbar})
            for(const auto& beam:beams)
                if(beam.role==role)girder_member(p,beam,detail,light,sun);
        if(detail)truss_services(p,beams,w,h,light,sun);
        return;
    }
    const float exposure=float(.20+.80*sun);
    auto metal=[&](double value){
        float v=float(std::clamp(value,0.,1.))*exposure;
        return rgba(.97f*v,.98f*v,v);
    };
    for(const auto& beam:beams){
        const bool socket=beam.role==TrussRole::Socket;
        const bool crossbar=beam.role==TrussRole::Crossbar;
        const Vec2d delta=beam.b-beam.a;
        const double length=delta.length(),r=.5*beam.width,px=beam.width*p.scale;
        if(length<=1e-8||r<=0)continue;
        const Vec2d axis=delta/length,n{-axis.y,axis.x};
        const Vec2d centre=(beam.a+beam.b)*.5;
        // A connector is a short drum seen side-on. Its highlight runs
        // perpendicular to the rim, unlike the tubes that support it.
        const Vec2d across=socket?axis:n,along=socket?n:axis;
        const double radius=socket?length*.5:r,half=socket?r:length*.5;
        const double incidence=across.dot(light);
        if(px<2.5){
            // Resolve the subpixel specular lobe as a single AA stroke in
            // the palette and at distant flight zooms.
            p.line(beam.a,beam.b,metal(socket?.84:crossbar?.57:.77),
                   std::max(1.15,px));
            continue;
        }
        const bool round_bar=crossbar;
        const int slices=detail&&radius*p.scale>=4?16:8;
        const int spans=round_bar?6:1;
        auto vertex=[&](double u,int j){
            double t=2.*j/spans-1.;
            double inset=round_bar?radius*(1.-std::sqrt(std::max(0.,1.-u*u))):0.;
            return p.point(centre+across*(u*radius)+along*((half-inset)*t));
        };
        auto profile=[&](double u,int j){
            const double z=std::sqrt(std::max(0.,1.-u*u));
            const double diffuse=std::max(0.,.72*u*incidence+.69*z);
            const double spec=std::pow(std::max(0.,1.-std::abs(u-.34*incidence)*std::abs(u-.34*incidence)),15.*roughness);
            double v=.10+.28*diffuse+.61*spec;
            if(socket)v=.08+.23*diffuse+.66*spec;
            if(round_bar){
                const double t=2.*j/spans-1.;
                v=.083+(.17*diffuse+.55*spec)*std::exp(-4.*t*t);
            }
            return p.shade(metal(v));
        };
        for(int i=0;i<slices;++i){
            const double u=2.*i/slices-1.,v=2.*(i+1)/slices-1.;
            auto a=vertex(u,0),b=vertex(v,0);
            auto ca=profile(u,0),cb=profile(v,0);
            for(int j=1;j<=spans;++j){
                const auto c=vertex(v,j),d=vertex(u,j);
                const auto cc=profile(v,j),cd=profile(u,j);
                p.builder->quad(a,b,c,d,ca,cb,cc,cd);
                a=d;b=c;ca=cd;cb=cc;
            }
        }
        // Feather only the outside edges. Opaque channel faces stay within
        // the actual tube diameter, including on the diagonal stays.
        for(double side:{-1.,1.}){
            const auto a=vertex(side,0),b=vertex(side,spans);
            const auto offset=p.point(across*(side*.65/p.scale))-p.point({});
            auto c=profile(side,0),fade=c;fade.a=0;
            p.builder->quad(a,b,b+offset,a+offset,c,c,fade,fade);
        }
    }
    if(detail)truss_services(p,beams,w,h,light,sun);
}
// Per-triangle optical coordinates survive damage clipping. The RGBA channels
// below are temporary geometry metadata, converted to tagged UVs after clipping.
void armor_face(const PartPainter& p,PartMesh& mesh,const std::vector<Vec2d>& points,int index,int mode,double cx,double width,double height){
    PackedVector2Array polygon;for(auto at:points)polygon.push_back(p.point(at));
    mesh.polygon(polygon,Color(float(index*16+mode+1),float(cx),float(width),float(height)));
}
int armor_surface_index(const Catalog& catalog,const std::string& id){int index=0;for(const auto& item:catalog.materials.items()){if(item.key()==id)return std::min(index,98);++index;}return 0;}
// The three candidates share the same neutral steel, physical station profile
// and beam width. Only the arrangement of members changes in the preview.
void steel_frame_structure(const PartPainter& p,const Json& part){
    const auto style=frame_visual_style(part);
    auto profile=armor_frame_profile(part);const auto positive=armor_frame_side_profile(part,1,false),negative=armor_frame_side_profile(part,-1,false);const double beam=number(part,"frameBeamM",.025),length=profile.back().x-profile.front().x;
    auto radius=[&](double x,int side=1){const auto& side_profile=side<0?negative:positive;for(size_t i=1;i<side_profile.size();++i)if(x<=side_profile[i].x){auto a=side_profile[i-1],b=side_profile[i];return a.y+(b.y-a.y)*std::clamp((x-a.x)/std::max(1e-9,b.x-a.x),0.,1.);}return side_profile.back().y;};
    auto member=[&](Vec2d a,Vec2d b,double width=1.){auto delta=b-a;double distance=delta.length();if(distance<1e-10)return;Vec2d n{-delta.y/distance,delta.x/distance};const double pixels=std::max(.65,beam*p.scale*width),fa=armor_frame_offset_factor(part,a.x),fb=armor_frame_offset_factor(part,b.x);auto strip=[&](double pixels,Color color){Vec2d na=n*(pixels*.5/p.scale*fa),nb=n*(pixels*.5/p.scale*fb);std::vector<Vec2d> ring;for(auto q:std::vector<Vec2d>{a-na,b-nb,b+nb,a+na})if(ring.empty()||(q-ring.back()).length()>1e-12)ring.push_back(q);if(ring.size()>1&&(ring.front()-ring.back()).length()<1e-12)ring.pop_back();p.poly(ring,color);};strip(pixels+1.5,rgba(.14,.18,.21));strip(pixels,rgba(.46,.51,.55));strip(std::max(.45,pixels*.27),rgba(.76,.79,.80));};
    auto bolt=[&](Vec2d at){if(armor_frame_offset_factor(part,at.x)>0)p.rect(at.x-beam*.55,at.y-beam*.55,beam*1.1,beam*1.1,rgba(.37,.43,.47),rgba(.75,.79,.8),.5);};
    const int bays=std::clamp(int(std::ceil(length/std::max(.3,radius((profile.front().x+profile.back().x)/2)*1.15))),2,16);
    for(int side:{-1,1}){const auto& side_profile=side<0?negative:positive;for(size_t i=1;i<side_profile.size();++i)member({side_profile[i-1].x,side*side_profile[i-1].y},{side_profile[i].x,side*side_profile[i].y},1.4);}
    if(style=="steel-truss"){
        for(int i=0;i<bays;++i){double x=profile.front().x+length*i/bays,next=profile.front().x+length*(i+1)/bays;int sign=i%2?-1:1;member({x,sign*radius(x,sign)},{next,-sign*radius(next,-sign)});if(i)member({x,-radius(x,-1)},{x,radius(x)},.65);bolt({x,sign*radius(x,sign)});}int side=bays%2?-1:1;bolt({profile.back().x,side*radius(profile.back().x,side)});
    }else if(style=="ring-longeron"){
        for(double fraction:{-.48,0.,.48}){const auto& side_profile=fraction<0?negative:positive;for(size_t i=1;i<side_profile.size();++i)member({side_profile[i-1].x,fraction*side_profile[i-1].y},{side_profile[i].x,fraction*side_profile[i].y},.85);}
        for(int i=0;i<=bays;++i){double x=profile.front().x+length*i/bays;member({x,-radius(x,-1)},{x,radius(x)},1.3);for(int sign:{-1,1})bolt({x,sign*radius(x,sign)});}
    }else if(style=="diagonal-brace"){
        for(int i=0;i<bays;++i){double x=profile.front().x+length*i/bays,next=profile.front().x+length*(i+1)/bays;member({x,-radius(x,-1)},{next,radius(next)},.85);member({x,radius(x)},{next,-radius(next,-1)},.85);if(i)member({x,-radius(x,-1)},{x,radius(x)},.75);for(int sign:{-1,1})bolt({x,sign*radius(x,sign)});}for(size_t i=1;i<profile.size();++i)member({profile[i-1].x,0},{profile[i].x,0},.9);
    }
    std::set<double> stations;for(const auto& q:profile)stations.insert(q.x);for(double x:stations){member({x,-radius(x,-1)},{x,radius(x)},1.1);for(int sign:{-1,1})bolt({x,sign*radius(x,sign)});}
}
// Boolean the permanent openings together before touching any of the
// original faces. Re-cutting the previous triangle fan for each round
// multiplied slivers on both halves of the skin and every underlying rail.
void trim_frame_faces(PartMesh& mesh,const PartPainter& painter,const std::vector<std::vector<Vec2d>>& holes){
    using namespace moonflight::visual;
    if(mesh.vertices.empty()||mesh.rejected)return;

    if(holes.empty())return;
    std::vector<ShadowRing> loops;
    std::vector<MarkBounds> bounds;
    loops.reserve(holes.size());bounds.reserve(holes.size());
    for(const auto& hole:holes){
        MarkBounds box;
        auto& ring=loops.emplace_back();ring.reserve(hole.size());
        for(const auto& q:hole){
            const auto at=painter.point(q);
            box.left=std::min(box.left,at.x);box.right=std::max(box.right,at.x);
            box.top=std::min(box.top,at.y);box.bottom=std::max(box.bottom,at.y);
            ring.push_back({at.x,at.y});
        }
        bounds.push_back(box);
    }
    ShadowRegion cuts;ShadowGeometryFailure error;
    const bool united=shadow_union(loops,cuts,error);
    PartMesh result;
    result.vertex_limit=scar_vertex_budget;
    const size_t reserve=std::min(scar_vertex_budget,mesh.vertices.size()+holes.size()*36);
    result.vertices.reserve(reserve);result.colors.reserve(reserve);
    std::vector<ShadowTriangle> remaining;
    for(size_t i=0;i+2<mesh.vertices.size();i+=3){
        const auto a=mesh.vertices[i],b=mesh.vertices[i+1],c=mesh.vertices[i+2];
        const Vector2 x(a.x,a.y),y(b.x,b.y),z(c.x,c.y);
        const auto ca=mesh.colors[i],cb=mesh.colors[i+1],cc=mesh.colors[i+2];
        const MarkBounds span{std::min({a.x,b.x,c.x}),std::max({a.x,b.x,c.x}),std::min({a.y,b.y,c.y}),std::max({a.y,b.y,c.y})};
        auto nearby=[&](const MarkBounds& box){return span.right>=box.left&&span.left<=box.right&&span.bottom>=box.top&&span.top<=box.bottom;};
        const float turn=(y-x).cross(z-x)>=0.f?1.f:-1.f;
        auto candidate=[&](const MarkBounds& box){
            if(!nearby(box))return false;
            auto outside=[&](Vector2 p,Vector2 q){
                const auto d=q-p;
                const float nx=-d.y*turn,ny=d.x*turn;
                return nx*((nx>0?box.right:box.left)-p.x)+ny*((ny>0?box.bottom:box.top)-p.y)
                       < -.001f*(std::abs(nx)+std::abs(ny));
            };
            return !outside(x,y)&&!outside(y,z)&&!outside(z,x);
        };
        if(std::none_of(bounds.begin(),bounds.end(),candidate)){
            result.triangle(x,y,z,ca,cb,cc);
            continue;
        }
        if(std::abs((y-x).cross(z-x))<1.e-9)continue;
        if(united&&armor_subtract_triangles({{a.x,a.y},{b.x,b.y},{c.x,c.y}},cuts,scar_vertex_budget,remaining,error)){
            // Armor tags are constants, not interpolated RGB data. Preserve
            // their exact values even at coincident edges of narrow cuts.
            const bool uniform=ca==cb&&ca==cc;
            auto paint=[&](Vector2 p){return uniform?ca:triangle_color(mesh,i,p);};
            for(const auto& t:remaining){
                const Vector2 r(t[0].x,t[0].y),v(t[1].x,t[1].y),w(t[2].x,t[2].y);
                result.triangle(r,v,w,paint(r),paint(v),paint(w));
            }
        }else{
            // A degenerate tangency in a single face must not discard a
            // whole layer. Keep the fallback local to this one triangle.
            PartMesh face;
            face.triangle(x,y,z,ca,cb,cc);
            for(size_t n=0;n<loops.size()&&!face.vertices.empty();++n)if(nearby(bounds[n])){
                std::vector<Vector2> ring;
                for(auto q:loops[n])ring.emplace_back(q.x,q.y);
                cut_visual_opening(face,std::move(ring));
            }
            if(!result.reserve(int64_t(face.vertices.size())))return;
            result.vertices.insert(result.vertices.end(),face.vertices.begin(),face.vertices.end());
            result.colors.insert(result.colors.end(),face.colors.begin(),face.colors.end());
        }
        if(result.rejected)return;
    }
    mesh=std::move(result);
}
void frame_surface(const PartPainter& p,PartMesh& armor_mesh,const Catalog& catalog,const Json& part,bool cutaway,bool rear,FrameRimSource& rim_source){
    // Torn sections keep their original material origin and reference diameter.
    auto intact=part;intact.erase("frameDamage");auto profile=armor_frame_profile(part);const auto optics=frame_material_bounds(part);double radius=optics.radius,left=optics.left,right=optics.right;
    const double length=right-left,center=(left+right)/2;
    if(!rear){for(const auto& ring:armor_frame_layer_geometry(intact,-1))p.poly(ring,rgba(.35,.40,.44),rgba(.67,.73,.76),.7);steel_frame_structure(p,part);}
    // Inner material is drawn before each separately clipped outer skin. The
    // same stable jagged openings are used by indicator visibility queries.
    auto layers=part.value("armor",Json::array());
    // Each layer has a separate budget. finish() submits complete chunks,
    // including their own material and optical attributes.
    armor_mesh.vertex_limit=scar_vertex_budget*std::max<size_t>(1,layers.size());
    for(size_t i=0;i<layers.size();++i){if(number(layers[i],"thicknessMm")<=0)continue;PartMesh skin;int material=armor_surface_index(catalog,text(layers[i],"materialId"));for(auto ring:cutaway&&!rear?armor_frame_layer_geometry(part,int(i)):armor_frame_layer_projection(intact,int(i))){
        frame_visual_torn_edge(ring,part,profile,length);
        armor_face(p,skin,ring,material,4+int(i),center,length,std::max(.001,radius*2)*(1.+1e-6));
        if(cutaway&&!rear&&ring.size()>=4)p.line(ring[3],ring[2],rgba(.68,.75,.79,.72),.8);
    }
        if(!cutaway||rear){
            auto holes=frame_visual_openings(part,int(i));
            if(!rear&&i+1==layers.size()&&!holes.empty()){
                // Save the untrimmed outer layer once for both rim passes.
                rim_source.outline=skin;
                trim_frame_faces(skin,p,holes);
                rim_source.holes=std::move(holes);
            }else trim_frame_faces(skin,p,holes);
        }
        if(skin.rejected||!armor_mesh.reserve(int64_t(skin.vertices.size()))){armor_mesh.rejected=true;break;}
        armor_mesh.vertices.insert(armor_mesh.vertices.end(),skin.vertices.begin(),skin.vertices.end());
        armor_mesh.colors.insert(armor_mesh.colors.end(),skin.colors.begin(),skin.colors.end());
    }
    if(!rear)trim_frame_faces(*p.builder,p,frame_visual_openings(part,-1));
}
PackedVector2Array armor_surface_uv(PartMesh& mesh,double scale,double reflection,float brightness,const Json* frame=nullptr,PackedVector2Array* optical=nullptr,PackedVector2Array* optical_shape=nullptr){
    PackedVector2Array uv;uv.resize(mesh.vertices.size());if(frame&&optical)optical->resize(mesh.vertices.size());if(frame&&optical_shape)optical_shape->resize(mesh.vertices.size());
    if(mesh.vertices.empty())return uv;
    auto* uv_data=uv.ptrw();
    auto* optical_data=frame&&optical?optical->ptrw():nullptr;
    auto* shape_data=frame&&optical_shape?optical_shape->ptrw():nullptr;
    std::unique_ptr<FrameMaterialMapping> mapping;
    for(int64_t i=0;i<mesh.vertices.size();++i){auto metadata=mesh.colors[i];auto at=mesh.vertices[i];int packed=std::max(0,int(std::lround(metadata.r))-1),index=std::clamp(packed/16,0,98);
        int mode=packed%16;double h=std::max(.0001,double(metadata.a)),w=std::max(.0001,double(metadata.b)),radius_factor=1;
        if(frame&&mode>=4&&optical&&optical_shape){if(!mapping)mapping=std::make_unique<FrameMaterialMapping>(*frame);const int64_t begin=(i/3)*3;double triangle_y=0;for(int64_t j=begin;j<std::min(begin+3,int64_t(mesh.vertices.size()));++j)triangle_y-=mesh.vertices[size_t(j)].y*reflection;const int side=triangle_y<0?-1:1,layer=mode-4;const double x=at.x/scale,y=-at.y*reflection/scale;const auto metric=mapping->sample(layer,x,side);const double reference=metric.reference;const int code=std::clamp(int(std::lround((std::log2(reference)+12.0)*3072.0)),0,65535);uv_data[i]={float(120+index*2+.5),10.5f};optical_data[i]={float(metric.meridian),float(y)};shape_data[i]={float(metric.radius),float(x)};mesh.colors[i]=Color(brightness,float(code/256)/255.f,float(code%256)/255.f,1);continue;}
        if(frame&&mode>=4){if(!mapping)mapping=std::make_unique<FrameMaterialMapping>(*frame);const int64_t begin=(i/3)*3;double triangle_y=0;for(int64_t j=begin;j<std::min(begin+3,int64_t(mesh.vertices.size()));++j)triangle_y-=mesh.vertices[size_t(j)].y*reflection;const int side=triangle_y<0?-1:1;radius_factor=mapping->surface_radius(mode-4,at.x/scale,side)/(h*.5);mode=4;}
        double u=.5+(at.x/scale-metadata.g)/w,v=.5+at.y*reflection/(scale*h);
        int code=std::clamp(int(std::lround((std::log2(w)+12.0)*3072.0)),0,65535);
        uv_data[i]={float(120+index*2+u),float(mode*2+v)};if(frame&&optical)optical_data[i]={float(-at.y*reflection/(scale*h*.5)),float(radius_factor)};mesh.colors[i]=Color(brightness,float(code/256)/255.f,float(code%256)/255.f,1);
    }return uv;
}
void armor_ports(const PartPainter& p,PartMesh& mesh,int index,double left,double right,double radius,double thickness){
    if(radius<=0||thickness<=0)return;const double rx=std::min((right-left)*.035,radius*.12),inside=std::clamp((radius-thickness)/radius,.02,.995);
    for(double side:{-1.,1.}){double center=side<0?left+rx:right-rx;for(int i=0;i<48;++i){double a=i*2*PI/48,b=(i+1)*2*PI/48;
        auto point=[&](double theta,double r){return Vec2d{center+rx*std::cos(theta)*r,radius*std::sin(theta)*r};};
        armor_face(p,mesh,{point(a,1),point(b,1),point(b,inside),point(a,inside)},index,side<0?1:3,center,rx*2,radius*2);
    }}
}
void tank_cladding(const PartPainter& p,PartMesh& armor_mesh,const Catalog& catalog,const Json& part,const Json& def,double w,double h,bool detail){
    const auto& outer=part["armor"].back();Color surface=rgba(.54,.60,.63);auto material=catalog.materials.find(text(outer,"materialId"));if(material!=catalog.materials.end())surface=hex_color(text(*material,"color"),surface);surface.a=1;
    const double offset=number(def,"armorOuterOffsetM"),base=number(def,"tankFrameOffsetM",tank_frame_offset(w,h));
    const double endOffset=flag(def,"armorSideOnly")?0:offset;
    std::vector<Vec2d> profile={{-w/2-base-endOffset,h/2+base},{w/2+base+endOffset,h/2+base}};
    if(part.contains("tankShell")&&part["tankShell"].is_array()&&part["tankShell"].size()>=2){profile.clear();for(const auto& q:part["tankShell"])if(profile.size()<128)profile.push_back({number(q,"x"),number(q,"r")});}
    const double left=profile.front().x,right=profile.back().x;
    auto radius_at=[&](double x){for(size_t i=1;i<profile.size();++i)if(x<=profile[i].x+1e-9){auto a=profile[i-1],b=profile[i];return a.y+offset+(b.y-a.y)*std::clamp((x-a.x)/std::max(1e-9,b.x-a.x),0.,1.);}return profile.back().y+offset;};
    const int material_index=armor_surface_index(catalog,text(outer,"materialId"));
    double max_radius=0;for(auto at:profile)max_radius=std::max(max_radius,at.y+offset);
    for(size_t n=1;n<profile.size();++n){auto a=profile[n-1],b=profile[n];armor_face(p,armor_mesh,{{a.x,-a.y-offset},{b.x,-b.y-offset},{b.x,b.y+offset},{a.x,a.y+offset}},material_index,0,(left+right)*.5,right-left,max_radius*2);}
    armor_ports(p,armor_mesh,material_index,left,right,std::min(radius_at(left),radius_at(right)),offset);
    const Color seam=surface.darkened(.43),lip=surface.lightened(.18);
    for(double sign:{-1.,1.})for(size_t n=1;n<profile.size();++n)p.line({profile[n-1].x,sign*(profile[n-1].y+offset)},{profile[n].x,sign*(profile[n].y+offset)},seam,1);
    for(double x:{left,right}){double radius=radius_at(x);p.line({x,-radius},{x,radius},seam,1);}
    if(detail){const int panels=std::clamp(int(std::ceil((right-left)/std::max(.25,h*.65))),2,8);for(int i=1;i<panels;++i){double x=left+(right-left)*i/panels,radius=radius_at(x);p.line({x,-radius},{x,radius},seam,.75);p.line({x+1/p.scale,-radius},{x+1/p.scale,radius},lip,.6);}for(double at:{-.52,0.,.52})for(size_t n=1;n<profile.size();++n)p.line({profile[n-1].x,at*(profile[n-1].y+offset)},{profile[n].x,at*(profile[n].y+offset)},seam,.7);
        if(w*p.scale>80&&h*p.scale>35){double screw=std::clamp(std::min(w,h)*.006,.0015,.009);for(int i=0;i<=panels;++i){double x=std::clamp(left+(right-left)*i/panels,left+screw*3,right-screw*3),radius=radius_at(x);for(double y:{-radius+screw*3,-radius*.52+screw*3,screw*3,radius*.52+screw*3,radius-screw*3})p.circle({x,y},screw,seam,lip,.45);}}
    }
}
void engine(const PartPainter& p,const Json& part,const Json& def,double w,double h,bool detail){
    const bool nuclear=text(def,"engineKind")=="nuclear-thermal";
    const Color metal=rgba(.53,.59,.63),edge=rgba(.74,.80,.82),dark=rgba(.10,.14,.18);
    if(nuclear){p.rect(w*.10,-h*.37,w*.31,h*.74,rgba(.62,.63,.56),edge,1);if(detail)for(int i=0;i<6;++i){double x=w*(.13+i*.045);p.line({x,-h*.34},{x,h*.34},rgba(.29,.35,.34),1);}p.rect(w*.40,-h*.40,w*.10,h*.80,metal,edge,1);}
    else {p.rect(w*.41,-h*.34,w*.09,h*.68,metal,edge,1);for(double sign:{-1.,1.}){p.line({w*.45,sign*h*.27},{0,sign*h*.13},edge,std::max(1.,h*p.scale*.035));p.circle({w*.27,sign*h*.18},h*.125,metal,edge,.8);if(detail)p.circle({w*.27,sign*h*.18},h*.04,rgba(.24,.38,.44));}}
    p.poly({{-w*.105,-h*.12},{-w*.075,-h*.15},{w*.105,-h*.15},{w*.135,-h*.12},{w*.135,h*.12},{w*.105,h*.15},{-w*.075,h*.15},{-w*.105,h*.12}},rgba(.64,.71,.73),edge,.8);
    const double throat=-w*.04,tip=-w*.5,neck=h*.12,radius=h*.46;
    p.poly({{throat,-neck},{throat-w*.15,-h*.26},{tip+w*.09,-radius*.91},{tip,-radius},{tip,radius},{tip+w*.09,radius*.91},{throat-w*.15,h*.26},{throat,neck}},metal,edge,1);
    if(detail)for(int i=-5;i<=5;++i){double f=i/6.;p.line({throat,neck*f},{tip,radius*f},i%2?rgba(.83,.88,.89,.42):rgba(.16,.23,.28,.7),.8);}
    Color accent=text(part,"fuelId")=="lox-rp1"?rgba(.68,.44,.25):text(part,"fuelId")=="lox-hydrogen"?rgba(.61,.74,.83):rgba(.46,.61,.73);p.rect(w*.085,-h*.14,w*.04,h*.28,accent);
}
int panel_surface_kind(const Json& part,bool solar) {
    if(solar)return 6;
    const auto id=text(part,"radiatorMaterialId","al-white");
    return id=="al-black"?1:id=="al-polished"?2:id=="graphene-tube"?3:id=="nb-zr"?4:id=="graphite-copper"?5:0;
}
// Metadata remains constant over each face triangle. Clipping interpolates it
// unchanged; UV can then be reconstructed from real part-local metre positions.
void panel_face(const PartPainter& p,PartMesh& surface,const std::vector<Vec2d>& points,int kind,double y,double height,bool flip_v=false) {
    PackedVector2Array polygon;for(auto q:points)polygon.push_back(p.point(q));
    surface.polygon(polygon,Color(float(kind+1),float(y),float(height),flip_v?.5f:1.f));
}
void panel_perimeter(const PartPainter& p,PartMesh& surface,double w,double h,double y,bool detail) {
    // Supplied frame: two full-height plain grey side rails and four short
    // cylindrical end seats. The entire top/bottom span between seats is open.
    const double reference=std::min({2.,w,h}),beam=reference*(47.0/2048.0),inset=reference*(3.0/2048.0);
    for(double side:{-1.,1.}){
        const double x=side<0?-w/2+inset:w/2-reference*(1.0/2048.0)-beam;
        panel_face(p,surface,{{x,y-h/2},{x+beam,y-h/2},{x+beam,y+h/2},{x,y+h/2}},7,y,h);
    }
    const double seat_w=reference*(133.0/2048.0),seat_h=reference*(23.0/2048.0);
    for(double side:{-1.,1.})for(double end:{-1.,1.}){
        const double x=w*(side<0?-.24560546875:.246337890625),at=y+end*(h/2-seat_h/2);
        panel_face(p,surface,{{x-seat_w/2,at-seat_h/2},{x+seat_w/2,at-seat_h/2},{x+seat_w/2,at+seat_h/2},{x-seat_w/2,at+seat_h/2}},9,at,seat_h,end<0);
    }
}
PackedVector2Array panel_surface_uv(PartMesh& mesh,const Json& part,const Json& def,double scale,double reflection,float brightness,bool emissive=false,PackedVector2Array* optical=nullptr,double root_sign=-1) {
    const double width=number(def,"designWidth",number(def,"width"))*.88;
    const int leaves=std::clamp(int(number(def,"panelCount",1)),1,32);
    const double leaf_height=number(def,"height")/leaves*(leaves>1?.97:1);
    const double rim=text(part,"panelFrameMaterialId","aluminum")!="none"?std::min({2.,width,leaf_height})*(50.0/2048.0):0;
    const double seat_depth=rim*(23.0/50.0);
    const double inner_width=width-rim*2,inner_height=leaf_height-seat_depth*2;
    // Mesh colours are RGBA8 on some renderers. A two-byte logarithmic
    // width preserves reference proportions to <0.012% across the full size range.
    // Height is recovered from the orthogonal UV derivative ratio in GLSL.
    const int encoded=std::clamp(int(std::lround((std::log2(std::max(.0001,inner_width))+12.0)*3072.0)),0,65535);
    PackedVector2Array uv;uv.resize(mesh.vertices.size());if(optical)optical->resize(mesh.vertices.size());
    for(int64_t i=0;i<mesh.vertices.size();++i){
        const auto at=mesh.vertices[i];const auto metadata=mesh.colors[i];
        if(optical){const auto position=panel_material_position(part,def,{at.x/scale,-at.y*reflection/scale},root_sign);optical->set(i,{float(position.x),float(position.y)});}
        const int kind=std::clamp(int(std::lround(metadata.r))-1,0,9);
        const double height=std::max(.0001,double(metadata.b)),y=metadata.g;
        double face_width=kind==7?width:inner_width,center_x=0;
        if(kind==8){const double reference=std::min({2.,inner_width,inner_height});face_width=height*(73.0/60.0);center_x=(at.x>=0?1:-1)*(inner_width/2-reference*(89.0/2048.0));}
        if(kind==9){face_width=height*(133.0/23.0);center_x=width*(at.x<0?-.24560546875:.246337890625);}
        const int packed=kind==7||kind==8||kind==9?std::clamp(int(std::lround((std::log2(face_width)+12.0)*3072.0)),0,65535):encoded;
        double v=.5-(-at.y*reflection/scale-y)/height;if(kind==9&&metadata.a<.75)v=1-v;
        uv.set(i,{float((emissive?400:48)+2*kind+.5+(at.x/scale-center_x)/face_width),float(v)});
        mesh.colors[i]=emissive?Color(1,1,1,1):Color(brightness,float(packed/256)/255.f,float(packed%256)/255.f,1);
    }
    return uv;
}
void panels(const PartPainter& p,PartMesh& surface,const Json& part,const Json& def,bool solar,bool detail,double root_sign){
    const int count=std::clamp(int(number(def,"panelCount",1)),1,32);
    const double width=number(def,"designWidth",number(def,"width")),height=number(def,"height"),cy=number(def,"centerOffsetY"),pitch=height/count;
    const bool frame=text(part,"panelFrameMaterialId","aluminum")!="none";
    const int kind=panel_surface_kind(part,solar);
    for(int leaf=0;leaf<count;++leaf){double y=cy-height/2+(leaf+.5)*pitch,fw=width*.88,fh=count>1?pitch*.97:pitch;
        if(fh*p.scale<1.2)continue;
        const double rim=frame?std::min({2.,fw,fh})*(50.0/2048.0):0,face_width=fw-2*rim,face_height=fh-2*rim*(23.0/50.0);
        const double reference=std::min({2.,face_width,face_height}),margin=kind==5?reference*(89.0/2048.0):0;
        panel_face(p,surface,{{-face_width/2+margin,y-face_height/2},{face_width/2-margin,y-face_height/2},{face_width/2-margin,y+face_height/2},{-face_width/2+margin,y+face_height/2}},kind,y,face_height);
        if(kind==5&&detail&&fh*p.scale>20){
            // Reference: thirty black bands, but twelve copper return periods
            // on EACH margin, shifted by half a period on the opposite side.
            // The original 2048px render has a 73px horizontal / 60px vertical
            // outer bend. Open SDF patches need only six vertices per return.
            const double spacing=reference/12.0,rx=reference*(73.0/2048.0),ry=reference*(60.0/2048.0);
            const int all_rows=int(std::ceil(face_height/spacing))+1;
            const int budget=std::max(1,1024/count),resolved=std::max(1,int(face_height*p.scale/3));
            const int rows=std::min({all_rows,budget,resolved});
            for(double side:{-1.,1.})for(int n=0;n<rows;++n){int row=std::min(all_rows-1,int((n+.5)*all_rows/rows));double at=y+root_sign*(face_height/2-spacing*(row+(side>0?.5:0))),x=side*(face_width/2-margin);
                const double bottom=std::max(y-face_height/2,at-ry),top=std::min(y+face_height/2,at+ry);if(top<=bottom)continue;
                panel_face(p,surface,{{x,bottom},{x+side*rx,bottom},{x+side*rx,top},{x,top}},8,at,ry*2);
            }
        }
        if(frame)panel_perimeter(p,surface,fw,fh,y,detail);
    }
    // Folding hinges are real joints; the retired duplicate half-height side
    // rails are not part of the supplied frame and must not remain visible.
    const double base=cy-height/2;
    if(count>1&&detail)for(int i=1;i<count;++i)for(double side:{-1.,1.})p.rect(side*width*.32-width*.05,base+i*pitch-.012,width*.10,.024,rgba(.65,.70,.72));
    // A single substantial spar identifies the actual mounting end. It remains
    // on the root leaf, rather than being repeated on every downstream leaf.
    if(!is_panel_leaf(part)||number(part["cppPanelLeaf"],"index")==0){const double spar=std::min({.075,height*.22,width*.12}),edge=cy+root_sign*height/2,y=edge-root_sign*spar/2,span=width*.92;
        p.rect(-span/2,y-spar/2,span,spar,rgba(.31,.36,.39));p.line({-span/2,y-root_sign*spar*.31},{span/2,y-root_sign*spar*.31},rgba(.73,.78,.81),std::max(.65,spar*p.scale*.14));
    }
}

// Static material meshes retain their existing cache and draw order. This
// separate bounded overlay carries the current four-cell thermal spectrum;
// its original procedural UV keeps every tube gap and puncture transparent.
Ref<ArrayMesh> thermal_panel_emission_mesh(const Ref<ArrayMesh>& source,const Json& part,const Json& def,double scale){
    using Entry=ThermalPanelMeshEntry;auto& cache=thermal_panel_meshes;auto& bytes=thermal_panel_cache_bytes;auto& serial=thermal_panel_cache_serial;
    constexpr size_t maximum_bytes=8*1024*1024;constexpr size_t maximum_entries=128;
    Ref<ArrayMesh> empty;if(source.is_null()||source->get_surface_count()<1||scale<=0)return empty;
    auto temperatures=panel_temperature_nodes(part);double emissivity=number(def,"emissivity",.8),sign=panel_root_sign(part);
    bool visible=false;std::string key=std::to_string(source->get_rid().get_id())+":"+std::to_string(sign)+":"+std::to_string(emissivity);
    for(auto& temperature:temperatures){temperature=std::round(temperature*4)/4;visible=visible||panel_thermal_emission(temperature,emissivity).visible;key+=":"+std::to_string(temperature);}if(!visible)return empty;
    auto found=cache.find(key);if(found!=cache.end()){found->second.used=++serial;return found->second.mesh;}
    PackedVector3Array points;PackedVector2Array uv;for(int surface=0;surface<source->get_surface_count();++surface){const Array arrays=source->surface_get_arrays(surface);const PackedVector3Array surface_points=arrays[Mesh::ARRAY_VERTEX];const PackedVector2Array surface_uv=arrays[Mesh::ARRAY_TEX_UV];if(surface_points.size()!=surface_uv.size()||surface_points.size()%3)return empty;points.append_array(surface_points);uv.append_array(surface_uv);}
    const double h=std::max(1e-9,number(def,"height")),cy=number(def,"centerOffsetY"),reflection=flag(part,"mirrored")?-1.:1.;
    struct Vertex {Vector3 point;Vector2 uv;double u=0;};
    auto clip=[](const std::vector<Vertex>& polygon,double bound,bool greater){std::vector<Vertex> result;for(size_t i=0;i<polygon.size();++i){const auto& a=polygon[i];const auto& b=polygon[(i+1)%polygon.size()];double x=a.u-bound,y=b.u-bound;bool inside=greater?x>=0:x<=0,next=greater?y>=0:y<=0;if(inside)result.push_back(a);if(inside!=next){double f=x/(x-y);result.push_back({a.point.lerp(b.point,float(f)),a.uv.lerp(b.uv,float(f)),bound});}}return result;};
    auto tint=[&](double u){double at=std::clamp(u,0.,1.)*(PANEL_THERMAL_NODES-1);int i=int(at);double t=temperatures[i]*(1-(at-i))+temperatures[std::min(i+1,PANEL_THERMAL_NODES-1)]*(at-i);auto emission=panel_thermal_emission(t,emissivity);return Color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),float(emission.intensity*.85));};
    PartMesh result;PackedVector2Array result_uv,result_optical;constexpr int thermal_bands=12;result.vertex_limit=std::max(PartMesh::max_vertices,int64_t(points.size())*(2*thermal_bands+1));
    for(int64_t i=0;i<points.size();i+=3){std::vector<Vertex> triangle;for(int k=0;k<3;++k){double local_y=-points[i+k].y/(scale*reflection),u=.5+(local_y-cy)/h*(sign<0?1:-1);triangle.push_back({points[i+k],uv[i+k],u});}
        // Reconstruct the same root-relative metre coordinates as the cold
        // surface. Temperature tint can then vary independently of the mask.
        for(int band=0;band<thermal_bands;++band){auto polygon=triangle;if(band)polygon=clip(polygon,double(band)/thermal_bands,true);if(band<thermal_bands-1)polygon=clip(polygon,double(band+1)/thermal_bands,false);for(size_t k=1;k+1<polygon.size();++k){const auto& a=polygon[0];const auto& b=polygon[k];const auto& c=polygon[k+1];result.triangle({a.point.x,a.point.y},{b.point.x,b.point.y},{c.point.x,c.point.y},tint(a.u),tint(b.u),tint(c.u));result_uv.push_back(a.uv);result_uv.push_back(b.uv);result_uv.push_back(c.uv);for(const auto* vertex:{&a,&b,&c}){const auto position=panel_material_position(part,def,{vertex->point.x/scale,-vertex->point.y/(scale*reflection)},sign);result_optical.push_back({float(position.x),float(position.y)});}}}
    }
    auto mesh=result.finish(result_uv,result_optical);if(mesh.is_null())return empty;size_t size=(result.vertices.size()+points.size())*11*sizeof(float)*2+key.size()+1024;if(size>maximum_bytes)return mesh;
    while(!cache.empty()&&(cache.size()>=maximum_entries||size>maximum_bytes-bytes)){auto oldest=std::min_element(cache.begin(),cache.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});bytes-=oldest->second.bytes;cache.erase(oldest);}bytes+=size;cache.emplace(std::move(key),Entry{source,mesh,size,++serial});return mesh;
}

int vessel_surface_variant(const Json& part,const Json& def) {
    if(text(def,"category")=="crew"){
        const auto material=tank_material_id(part,"metal");
        int finish=0;for(const auto& option:tank_material_options()){if(text(option,"id")==material)break;++finish;}
        return 3+std::clamp(finish,0,8);
    }
    const int rated=int(number(def,"reactorVisualVariant",number(def,"ratedGenerationW")/1000.0));
    return rated>=500?2:rated>=100?1:0;
}
PackedVector2Array vessel_surface_uv(PartMesh& mesh,const Json& part,const Json& def,double w,double h,double scale,double reflection,float brightness,bool emissive=false,PackedVector2Array* optical=nullptr) {
    const int kind=vessel_surface_variant(part,def);
    const int code=std::clamp(int(std::lround((std::log2(std::max(.0001,w))+12.0)*3072.0)),0,65535);
    PackedVector2Array uv;uv.resize(mesh.vertices.size());if(optical)optical->resize(mesh.vertices.size());
    for(int64_t i=0;i<mesh.vertices.size();++i){auto at=mesh.vertices[i];uv.set(i,{float(80+2*kind+.5+at.x/(w*scale)),float((emissive?-1:1)*(.5+at.y*reflection/(h*scale)))});if(optical)optical->set(i,{float(at.x/scale),float(-at.y*reflection/scale)});mesh.colors[i]=emissive?Color(1,1,1,1):Color(brightness,float(code/256)/255.f,float(code%256)/255.f,1);}
    return uv;
}
void vessel_geometry(const PartPainter& p,PartMesh& body,double w,double h) {
    PackedVector2Array points;for(auto q:{Vec2d{-w/2,-h/2},Vec2d{w/2,-h/2},Vec2d{w/2,h/2},Vec2d{-w/2,h/2}})points.push_back(p.point(q));
    body.polygon(points,Color(1,1,1,1));
}

void sensors(const PartPainter& p,const Json& part,const Json& def,double w,double h,bool detail){
    Color metal=rgba(.62,.68,.69),edge=rgba(.81,.86,.85),dark=rgba(.19,.27,.30);
    if(text(def,"controllerKind")=="probe"){
        p.rect(-w*.44,-h*.44,w*.88,h*.88,rgba(.41,.47,.50),edge,1);p.rect(-w*.31,-h*.31,w*.62,h*.62,rgba(.51,.57,.59));p.circle({w*.23,h*.25},w*.06,flag(part,"electronicsFailed")?rgba(.48,.20,.19):rgba(.42,.83,.60));
    }else {p.rect(-w*.46,-h*.44,w*.92,h*.88,rgba(.22,.35,.30),edge,1);p.arc({},w*.32,h*.32,-PI*.75,PI*.75,rgba(.66,.86,.74),1);p.line({}, {w*.39,0},rgba(.66,.86,.74),1);}
}
void gun_barrel(const PartPainter& p,const Json& part,double w,double h,bool detail){
    auto aim=p.aimed(number(part,"gunAimAngle"));aim.rect(w*.07,-h*.065,w*.48,h*.13,rgba(.56,.62,.65));aim.rect(w*.13,-h*.026,w*.43,h*.052,rgba(.17,.21,.25));if(detail){aim.line({w*.18,h*.055},{w*.51,h*.055},rgba(.83,.89,.92),.8);aim.line({w*.18,-h*.055},{w*.51,-h*.055},rgba(.29,.35,.39),.8);}
}
void gun(const PartPainter& p,const Json& part,const Json& def,double w,double h,bool detail){
    Color edge=rgba(.64,.70,.73);
    p.rect(-w*.30,-h*.43,w*.60,h*.16,rgba(.39,.45,.49),edge,.8);p.rect(-w*.18,-h*.30,w*.36,h*.35,rgba(.48,.53,.56));
    auto aim=p.aimed(number(part,"gunAimAngle"));aim.rect(-w*.35,-h*.25,w*.48,h*.65,rgba(.35,.40,.44),edge,1);aim.circle({-w*.08,0},h*.18,rgba(.45,.50,.54),edge,.8);
    gun_barrel(p,part,w,h,detail);
}
void armor(const PartPainter& p,const PartPainter& mark,const Catalog& catalog,const Json& part,const Json& def,double w,double h,bool detail){
    auto layers=part.find("armor");if(layers==part.end()||!layers->is_array())return;
    bool sideOnly=flag(def,"armorSideOnly");const double frame=text(def,"category")=="tank"&&tank_has_frame(part)?number(def,"tankFrameOffsetM",tank_frame_offset(w,h)):text(def,"category")=="crew"&&crew_has_frame(part)?number(def,"crewFrameOffsetM",crew_frame_offset(w,h)):0;double offset=0;int marks=0;
    auto damageSites=[&](const Json& sites,double surface){if(!detail||!sites.is_array())return;for(const auto& site:sites){if(marks>=32)break;double damage=number(site,"damage");if(damage<=0)continue;std::string face=text(site,"face");double at=number(site,"atM"),radius=std::max(1.1/p.scale,std::min(number(site,"radiusM",.02),std::min(w,h)*.24));Vec2d center;
            if(face=="top")center={std::clamp(at,-w/2,w/2),h/2+surface};else if(face=="bottom")center={std::clamp(at,-w/2,w/2),-h/2-surface};else if(face=="front")center={w/2+surface,std::clamp(at,-h/2,h/2)};else if(face=="back")center={-w/2-surface,std::clamp(at,-h/2,h/2)};else continue;
            auto contact=site;contact["x"]=center.x;contact["y"]=center.y;contact["kind"]=text(site,"kind","impact");Vec2d normal=face=="top"?Vec2d{0,1}:face=="bottom"?Vec2d{0,-1}:face=="back"?Vec2d{-1,0}:Vec2d{1,0};contact["normalLocal"]={{"x",normal.x},{"y",normal.y}};impact_surface_scar(mark,part,contact,radius,detail);++marks;
        }};
    for(const auto& layer:*layers){double gap=number(layer,"gapMm")/1000,thickness=number(layer,"thicknessMm")/1000;offset+=gap+thickness;Color color=rgba(.54,.61,.65);auto found=catalog.materials.find(text(layer,"materialId"));if(found!=catalog.materials.end())color=hex_color(text(*found,"color"),color);double alpha=.72;color.a=float(alpha);double stroke=std::clamp(thickness*p.scale,.7,3.0);
        if(sideOnly){double cap=frame>0?-frame:text(def,"category")=="crew"?std::min(w*.22,h*.35):text(def,"category")=="tank"?std::min(h*.28,w*.45):0;for(double sign:{-1.,1.})p.line({-w/2+cap,sign*(h/2+frame+offset)},{w/2-cap,sign*(h/2+frame+offset)},color,stroke);}
        else {double outside=offset+frame;std::vector<Vec2d> edge={{-w/2-outside,-h/2-outside},{w/2+outside,-h/2-outside},{w/2+outside,h/2+outside},{-w/2-outside,h/2+outside},{-w/2-outside,-h/2-outside}};for(size_t i=1;i<edge.size();++i)p.line(edge[i-1],edge[i],color,stroke);}
        auto sites=layer.find("damageSites");if(sites!=layer.end())damageSites(*sites,offset+frame);
    }
    auto sites=part.find("shellDamageSites");if(sites!=part.end())damageSites(*sites,0);
}
}

void MoonFlightApp::prepare_ship_lighting(MoonFlightCanvas* view,const Json& parts,const State* state,bool build_shadows){
    view->lighting_parts=state?&parts:nullptr;if(!state)return;view->lighting_state=*state;
    view->lighting_com={};if(sim)for(const auto& ship:sim->ships)if(&ship.parts==&parts){auto cm=ship.stats.value("com",Json::object());view->lighting_com={number(cm,"x"),number(cm,"y")};break;}
    if(!build_shadows)return;
    const double sun_world=world_sun_angle_at({state->x,state->y},state->t);
    const double rel_sun=wrap_angle(sun_world-state->theta);
    double bucket=std::round(rel_sun*360/PI)*PI/360;view->shadow_sun=rotate({1,0},bucket);Vec2d across{-view->shadow_sun.y,view->shadow_sun.x};std::string key=std::to_string(catalog->definition_epoch())+':'+std::to_string(bucket);
    for(const auto& p:parts)if(!flag(p,"destroyed")&&flag(p,"attached",true)){const auto& d=catalog->definition(p);
        // Firing a CIWS/gun or VLS decrements ammo and allocates a new Catalog
        // definition object for updated dryMassKg/inertia, while its physical
        // cast-shadow silhouette is unchanged. Key guns/VLS by their geometric
        // parameters instead of &d so firing does not invalidate whole-ship
        // Clipper2 shadow caches on every bullet.
        if(d.contains("gunId")){
            key+='|'+text(p,"id")+":gun:"+text(p,"typeId")+':'+std::to_string(number(d,"capacityRounds"))+':'+std::to_string(number(d,"width"))+':'+std::to_string(number(d,"height"))+':'+std::to_string(number(d,"armorOuterOffsetM"));
        }else if(is_vls_definition(d)){
            key+='|'+text(p,"id")+":vls:"+text(p,"typeId")+':'+std::to_string(number(d,"cellCount"))+':'+std::to_string(number(d,"width"))+':'+std::to_string(number(d,"height"))+':'+std::to_string(number(d,"armorOuterOffsetM"));
        }else{
            key+='|'+text(p,"id")+':'+std::to_string(reinterpret_cast<std::uintptr_t>(&d));
        }
        key+=':'+std::to_string(number(p,"x"))+':'+std::to_string(number(p,"y"))+':'+std::to_string(number(p,"angle"))+':'+(flag(p,"mirrored")?"m":"n");
        if(auto cells=p.find("cppFusionRings");cells!=p.end())key+="|fusion-cells="+cells->dump();
        if(p.contains("cppFusionModules"))key+="|fusion-modules="+text(p,"cppFusionModules");
        // Quantize articulated turret angles to 5-degree buckets in the shadow
        // scene key so CIWS/laser tracking does not rebuild whole-ship Clipper2
        // cast shadows every frame.
        for(const auto* field:{"gunAimAngle","laserAimAngle","infraredAimAngle"}){auto value=p.find(field);if(value!=p.end()&&value->is_number())key+='|'+std::string(field)+'='+std::to_string(int64_t(std::llround(value->get<double>()*36./PI)));}
        for(const auto* field:{"cppFragment","fragmentPolygon","cppFragmentClip","tankShell","tankShellSupport","vlsHatchFraction","vlsHatchFractions","frameNodes","frameTaperProfile","frameBraceProfile","frameDamage","cppArmorWreck","cppFrameOpenings","frameTornLeft","frameTornRight"}){auto value=p.find(field);if(value!=p.end())key+='|'+std::string(field)+'='+value->dump();}}
    // A canvas draws several vessels. Keep each unchanged shadow geometry
    // instead of evicting the preceding vessel on every draw call.
    if(key==view->shadow_key&&view->shadow_occluders)return;view->shadow_key=key;
    auto cached=view->shadow_geometry_cache.find(key);
    if(cached!=view->shadow_geometry_cache.end()){cached->second.used=++view->shadow_use_serial;view->shadow_occluders=&cached->second.occluders;return;}
    MoonFlightCanvas::ShadowGeometry geometry;
    for(const auto& p:parts)if(!flag(p,"destroyed")&&flag(p,"attached",true)&&geometry.occluders.size()<64){
        MoonFlightCanvas::ShadowOccluder cast;cast.id=text(p,"id");cast.lo=cast.bottom=std::numeric_limits<double>::infinity();cast.hi=cast.top=-cast.lo;
        const auto& d=catalog->definition(p);
        const bool has_articulated=p.contains("gunAimAngle")||p.contains("laserAimAngle")||p.contains("infraredAimAngle");
        Json posed;
        if(has_articulated){
            posed=p;
            for(const auto* field:{"gunAimAngle","laserAimAngle","infraredAimAngle"}){auto value=posed.find(field);if(value!=posed.end()&&value->is_number())*value=std::round(value->get<double>()*36./PI)*PI/36.;}
        }
        const bool fusion=d.contains("fusionVariant");
        auto polygons=part_surface_geometry(*catalog,has_articulated?posed:p);if(text(d,"category")=="engine"&&!fusion){
            double w=number(d,"width"),h=number(d,"height");std::vector<Vec2d> ring={{-w/2,-h*.46},{-w*.04,-h*.12},{w*.5,-h*.34},{w*.5,h*.34},{-w*.04,h*.12},{-w/2,h*.46}};
            for(auto& q:ring){q.y*=flag(p,"mirrored")?-1:1;q=rotate(q,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")};}polygons={ring};
        }
        // Keep the open bays and separate nozzle ribs on the longer fusion assemblies.
        const size_t cast_limit=fusion?(fusion_piece(p)?polygons.size():48):24;
        for(const auto& polygon:polygons){if(polygon.size()<3||cast.rings.size()>=cast_limit)continue;std::vector<Vec2d> ring;size_t stride=std::max(size_t(1),(polygon.size()+63)/64);
            for(size_t i=0;i<polygon.size();i+=stride){Vec2d q{polygon[i].dot(view->shadow_sun),polygon[i].dot(across)};cast.lo=std::min(cast.lo,q.x);cast.hi=std::max(cast.hi,q.x);cast.bottom=std::min(cast.bottom,q.y);cast.top=std::max(cast.top,q.y);ring.push_back(q);}if(ring.size()>=3)cast.rings.push_back(std::move(ring));
        }if(!cast.rings.empty()){for(const auto& ring:cast.rings)geometry.bytes+=ring.size()*sizeof(Vec2d);geometry.occluders.push_back(std::move(cast));}
    }
    geometry.bytes+=key.size()+geometry.occluders.size()*sizeof(MoonFlightCanvas::ShadowOccluder);geometry.used=++view->shadow_use_serial;
    constexpr size_t budget=16*1024*1024;
    while(!view->shadow_geometry_cache.empty()&&(view->shadow_geometry_cache.size()>=128||view->shadow_cache_bytes+geometry.bytes>budget)){auto oldest=std::min_element(view->shadow_geometry_cache.begin(),view->shadow_geometry_cache.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});view->shadow_cache_bytes-=oldest->second.bytes;view->shadow_geometry_cache.erase(oldest);}
    view->shadow_cache_bytes+=geometry.bytes;auto added=view->shadow_geometry_cache.emplace(std::move(key),std::move(geometry));view->shadow_occluders=&added.first->second.occluders;
}

void clear_part_visual_cache(){clear_assembly_mesh_cache();clear_fragment_source_cache();clear_kkv_visual_cache();reset_mesh_cache();mesh_catalog=nullptr;mesh_epoch=0;configured_tank_material_id=0;configured_tank_density=configured_tank_roughness=-1;clear_tank_surface_shader_cache();}
// Smoke test the actual cached mesh input, including a zoom at which every
// fastener is visible. Reject a missing surface or fallback placeholder.
Json steel_mesh_self_test(Catalog& catalog){
    std::size_t peak=0;
    int checks=0;
    std::string largest;
    for(const auto& [id,def]:catalog.parts.items()){
        if(!def.contains("separationMode")&&text(def,"trussVariant")!="giant"&&text(def,"trussVariant")!="adapter")continue;
        const auto part=catalog.default_part(id,"sample");
        const double w=number(def,"width"),h=number(def,"height");
        for(double scale:{2.,14.,48.,512.}){
            PartMesh m;
            PartPainter p{&m,Vector2(),1,0,scale,1,0};
            if(def.contains("separationMode"))separation_joint(p,w,h,text(def,"separationMode")=="radial",0,scale>2.);
            else truss_structure(p,part,w,h,scale>2.,{.6,.8},1.,1.);
            ++checks;
            if(m.rejected||m.vertices.empty())throw std::runtime_error("Invalid steel part mesh "+id+" at "+std::to_string(scale));
            if(m.vertices.size()>peak){peak=m.vertices.size();largest=id;}
        }
    }
    if(checks<48)throw std::runtime_error("Missing steel part fixtures");
    const auto titan=catalog.default_part("structural-giant-titan","broken-steel");
    const auto& def=catalog.definition(titan);
    const double w=number(def,"width"),h=number(def,"height");
    const auto beams=intact_truss_beams(titan,w,h);
    const auto top=std::find_if(beams.begin(),beams.end(),[](const auto& b){return b.role==TrussRole::Rail&&b.a.y>0.;});
    if(top==beams.end())throw std::runtime_error("Titan rail missing from material fixture");
    size_t broken_peak=0;
    auto check_mesh=[&](const Json& part,double scale,double side){
        PartMesh m;
        PartPainter p{&m,Vector2(),1,0,scale,-1,0};
        truss_structure(p,part,w,h,true,{.6,.8},1.,1.);
        if(m.rejected||m.vertices.empty()||m.vertices.size()>size_t(PartMesh::max_vertices))
            throw std::runtime_error("Damaged truss exceeded the mesh budget");
        if(side!=0.){
            bool near_socket=false;
            for(const auto& vertex:m.vertices){
                const auto x=side*vertex.x/scale;
                if(x<-.48*w)throw std::runtime_error("Another island's hardware survived on a split truss");
                near_socket|=x>.48*w;
            }
            if(!near_socket)throw std::runtime_error("Owned socket disappeared from a split truss");
        }
        broken_peak=std::max(broken_peak,m.vertices.size());
        ++checks;
    };
    auto damaged=titan;
    if(!damage_truss_member(damaged,w,h,top->a+(top->b-top->a)*.224,.4,{1.,-1.},.09))
        throw std::runtime_error("Diagonal steel material fixture missed its rail");
    const auto groups=truss_islands(damaged,w,h);
    if(groups.size()<2)throw std::runtime_error("No separated truss for material fixture");
    std::string first_key;
    for(size_t i=0;i<2;++i){
        auto piece=damaged;
        piece["cppTrussSpans"]=truss_spans_json(groups[i]);
        auto key=part_mesh_key(piece,def,48.,&catalog);
        if(key==first_key)throw std::runtime_error("Split trusses share a visual cache entry");
        first_key=key;
        for(double scale:{2.,48.,512.})check_mesh(piece,scale,groups[i].center.x<0.?-1.:1.);
    }
    check_mesh(damaged,512.,0.);
    auto repeated=titan;
    for(int i=0;i<128;++i)
        repeated["cppTrussDamage"].push_back({{"beam",beams.size()-1},{"from",(i+.25)/128.},{"to",(i+.75)/128.}});
    check_mesh(repeated,512.,0.);
    return {{"passed",true},{"assertions",checks},{"largest",largest},{"peakVertices",peak},{"damagedPeakVertices",broken_peak}};
}
Json fragment_material_mesh_self_test(){
    FragmentClipBoundsVerification verify_clip(true);
    const auto verified_before=fragment_clip_bounds_stats.verified_calls,vertices_before=fragment_clip_bounds_stats.verified_vertices;
    int checks=0;auto require=[&](bool value,const char* reason){++checks;if(!value)throw std::runtime_error(std::string("Fragment materials: ")+reason);};
    const int engine_key_check_start=checks;
    Json engine_key_part={{"id","native-engine-light-key"},{"health",60.},{"cppImpactSites",Json::array({{{"x",.15},{"y",.10},{"radiusM",.08},{"penetrated",true},{"timeS",2.},{"kind","impact"},{"incidentJ",2e5}}})}};
    require(engine_light_key_is_invariant(engine_key_part,true,false,false),"only body-only authored engines can omit the CPU fitting light angle");
    require(!engine_light_key_is_invariant(engine_key_part,false,false,false),"generic geometry and non-engine authored families retain directional keys");
    require(!engine_light_key_is_invariant(engine_key_part,true,true,false),"legacy combined shadows retain their original full key");
    require(!engine_light_key_is_invariant(engine_key_part,true,false,true),"any CPU-lit fitting disables key normalization");
    auto excluded_engine=engine_key_part;excluded_engine["armor"]=Json::array({{{"materialId","M-14"},{"thicknessMm",20.}}});
    require(!engine_light_key_is_invariant(excluded_engine,true,false,false),"added armor uses the original directional key");
    excluded_engine=engine_key_part;excluded_engine["cppFragmentClip"]=Json::array();
    require(!engine_light_key_is_invariant(excluded_engine,true,false,false),"fragment geometry keeps its existing independent path");
    Json engine_key_def={{"category","engine"},{"width",3.5},{"height",2.0},{"hp",100.}};
    const auto retained_engine_key=part_mesh_key(engine_key_part,engine_key_def,8.);
    for(const char* field:{"health","gunAimAngle","laserAimAngle","infraredAimAngle"}){auto changed=engine_key_part;changed[field]=.123;require(part_mesh_key(changed,engine_key_def,8.)!=retained_engine_key,"actual health and articulated pose remain in the immutable geometry key");}
    auto changed_hit=engine_key_part;changed_hit["cppImpactSites"][0]["radiusM"]=.11;
    require(part_mesh_key(changed_hit,engine_key_def,8.)!=retained_engine_key,"new physical damage still invalidates the engine artwork");
    // Real authored geometry, holes, paint and optical metadata retain their
    // ordered bytes. Rotating only the unused CPU-fitting angle cannot change
    // any of these layers. The independent build-only oracle additionally
    // covers the captured C4 RS25/NTR contacts and complete source definitions.
    size_t engine_key_vertices=0;
    for(bool chemical:{false,true}){
        auto def=engine_key_def;def[chemical?"chemicalVariant":"ntrVariant"]=chemical?"rs25":"ch4-small-3p5m";
        auto prepare=[&](double cpu_angle){
            std::array<PartMesh,4> layers;auto& body=layers[0];auto& fittings=layers[1];auto& scars=layers[2];auto& emission=layers[3];
            PartPainter painter{&fittings,{},1,0,8.,1,.22f};
            for(const auto& t:chemical?chemical_engine_visual_triangles(def,true):ntr_visual_triangles(def,true)){
                auto metadata=[](const NtrVisualVertex& v){return Color(float(500+v.material*2+std::atan(v.slope)*.125),float(v.axial),float(v.across),float(v.radius));};
                body.triangle(painter.point(t[0].point),painter.point(t[1].point),painter.point(t[2].point),metadata(t[0]),metadata(t[1]),metadata(t[2]));
            }
            require(fittings.vertices.empty(),"authored chemical/NTR bodies have no CPU-lit fitting vertices");
            const double lx=std::cos(cpu_angle)*.72,ly=-std::sin(cpu_angle)*.72;
            for(size_t i=0;i<fittings.colors.size();++i){auto at=fittings.vertices[i];double nx=std::clamp(double(at.x)/(3.5*8*.5),-1.,1.)*.15,ny=std::clamp(-double(at.y)/(2.*8*.55),-1.,1.)*.8,nz=std::sqrt(std::max(.02,1-nx*nx-ny*ny));double gain=.28+.72*std::max(0.,nx*lx+ny*ly+nz*.69),spec=std::pow(std::max(0.,nx*lx*.45+ny*ly*.45+nz*.94),24.);auto c=fittings.colors[i];fittings.colors[i]=Color(float(std::clamp(c.r*gain+spec*.12,0.,1.)),float(std::clamp(c.g*gain+spec*.12,0.,1.)),float(std::clamp(c.b*gain+spec*.12,0.,1.)),c.a);}
            auto marks=painter;marks.builder=&scars;for(const auto& site:engine_key_part["cppImpactSites"])impact_surface_scar(marks,engine_key_part,site,std::max(number(site,"radiusM"),1.6/8.),true);
            scars=clip_surface_marks(scars,{&fittings,&body},&body);cut_penetrations(scars,engine_key_part,8.,nullptr,true);
            for(const auto& t:chemical?chemical_engine_visual_triangles(def,false):ntr_visual_triangles(def,false))emission.triangle(painter.point(t[0].point),painter.point(t[1].point),painter.point(t[2].point),Color(1,1,1),Color(1,1,1),Color(1,1,1));
            cut_penetrations(emission,engine_key_part,8.);cut_penetrations(body,engine_key_part,8.);return layers;
        };
        auto zero=prepare(0),turned=prepare(.61);
        for(size_t i=0;i<zero.size();++i){const auto& a=zero[i];const auto& b=turned[i];require(a.rejected==b.rejected&&a.vertex_limit==b.vertex_limit&&a.vertices.size()==b.vertices.size()&&a.colors.size()==b.colors.size(),"body-only key normalization preserves complete ordered layer budgets");require(a.vertices.empty()||(!std::memcmp(a.vertices.data(),b.vertices.data(),a.vertices.size()*sizeof(Vector3))&&!std::memcmp(a.colors.data(),b.colors.data(),a.colors.size()*sizeof(Color))),"all authored surface, scar and emission vertices and optical colors are bit-identical under the unused angle");engine_key_vertices+=a.vertices.size();}
    }
    const int engine_key_checks=checks-engine_key_check_start;
    const int ammo_key_check_start=checks;
    Catalog ammo_key_owner,other_ammo_key_owner;
    ammo_key_owner.materials={{"M-06",{{"color","#888888"}}}};
    other_ammo_key_owner.materials={{"A-FIRST",{{"color","#010101"}}},{"M-06",{{"color","#ffeedd"}}}};
    for(const char* variant:{"1130","phalanx","millennium","kashtan","railgun-sniper"}){
        Json def={{"ciwsVariant",variant},{"width",3.2},{"height",2.8},{"hp",500.},{"ciwsAmmoCapacity",1000},{"dryMassKg",1800.},{"massCenterOffsetY",-.2},{"armorFirstMomentXKgM",12.},{"dryInertiaKgM2",2400.},{"coreDryMassKg",1600.},{"futureArtworkField",Json::array({1,2,3})}};
        Json part={{"id","p-native-ammo-key"},{"health",500.},{"ammo",1000},{"ciwsAmmoCapacity",1000},{"gunAmmoType","ap"},{"ciwsMagazineResidueKg",0.},{"gunAimAngle",.2},{"cppImpactSites",Json::array({{{"x",.12},{"y",.04},{"radiusM",.025},{"penetrated",true},{"kind","impact"},{"timeS",1.}}})}};
        const auto original_def=def,original_part=part;
        const auto full_key=part_mesh_key(part,def,8.,&ammo_key_owner);
        require(part_mesh_key(part,def,8.,&other_ammo_key_owner)!=full_key,"equal definitions from distinct Catalog material namespaces cannot share artwork");
        auto ownerless=part;const auto ownerless_key=part_mesh_key(ownerless,def,8.);ownerless["ammo"]=0;require(part_mesh_key(ownerless,def,8.)!=ownerless_key,"calls without a Catalog owner preserve original pointer and raw ammunition keys");
        require(ciws_ammo_key_is_invariant(part,def),"only the five authored cannon variants use a value-based artwork identity");
        for(int rounds:{1000,999,0}){auto consumed=part;consumed["ammo"]=rounds;auto live_def=def;live_def["dryMassKg"]=1600.+rounds*.2;require(part_mesh_key(consumed,live_def,8.,&ammo_key_owner)==full_key,"ammunition consumption and relocated definition storage reuse identical cannon artwork");}
        for(const char* field:{"dryMassKg","massCenterOffsetY","armorFirstMomentXKgM","dryInertiaKgM2","coreDryMassKg"}){auto changed=def;changed[field]=number(changed,field)+7.;require(part_mesh_key(part,changed,8.,&ammo_key_owner)==full_key,"only proven nonvisual mass and inertia definition outputs are normalized");}
        for(const char* field:{"ciwsAmmoCapacity","health","gunAimAngle","laserAimAngle","infraredAimAngle","ciwsMagazineResidueKg"}){auto changed=part;changed[field]=number(changed,field)+1.;require(part_mesh_key(changed,def,8.,&ammo_key_owner)!=full_key,"capacity, health, poses and magazine residue remain real invalidation inputs");}
        auto changed_type=part;changed_type["gunAmmoType"]="he";require(part_mesh_key(changed_type,def,8.,&ammo_key_owner)!=full_key,"explicit ammunition appearance selection remains in the key");
        auto changed_hole=part;changed_hole["cppImpactSites"][0]["radiusM"]=.04;require(part_mesh_key(changed_hole,def,8.,&ammo_key_owner)!=full_key,"new actual impact geometry invalidates cannon artwork");
        for(const char* field:{"width","height","hp","ciwsAmmoCapacity"}){auto changed=def;changed[field]=number(changed,field)+1.;require(part_mesh_key(part,changed,8.,&ammo_key_owner)!=full_key,"all geometric and thermal definition fields remain in the complete identity");}
        auto changed_future=def;changed_future["futureArtworkField"].push_back(4);require(part_mesh_key(part,changed_future,8.,&ammo_key_owner)!=full_key,"unknown future definition artwork cannot alias an earlier mesh");
        auto fragment=part;fragment["cppFragmentClip"]=Json::array();require(!ciws_ammo_key_is_invariant(fragment,def),"even an empty fragment mask retains the original fragment key path");
        const auto fragment_key=part_mesh_key(fragment,def,8.,&ammo_key_owner);fragment["ammo"]=0;require(part_mesh_key(fragment,def,8.,&ammo_key_owner)!=fragment_key,"fragment source ammunition is retained verbatim");
        require(def==original_def&&part==original_part,"key normalization never modifies live physical definitions or source state");
    }
    for(const char* kind:{"small","basic","large-side","unrecognized-cannon"}){
        Json def={{"category","weapon"},{"vlsVariant",kind},{"width",2.},{"height",3.}};
        Json part={{"ammo",4},{"ammoSlots",Json::array({"kkv-small","kkv-small"})}};
        require(!ciws_ammo_key_is_invariant(part,def),"VLS and generic weapons keep their original pointer and ammunition inputs");
        const auto loaded=part_mesh_key(part,def,8.,&ammo_key_owner);part["ammo"]=0;require(part_mesh_key(part,def,8.,&ammo_key_owner)!=loaded,"visible loaded VLS contents retain ammunition invalidation");
    }
    const int ammo_key_checks=checks-ammo_key_check_start;
    Json parent_identity={{"id","shared-source"},{"typeId","tank-medium"},{"tankMaterial","metal"},{"health",70.},{"gunAimAngle",.1},{"cppImpactSites",Json::array({{{"x",.2},{"radiusM",.04},{"penetrated",true}}})},{"unknownArtworkProperty",Json::array({1,2,3})}};
    auto live_parent=parent_identity;live_parent["cppFragmentClip"]=Json::array({{{"x",0.},{"y",0.}},{{"x",1.},{"y",0.}},{{"x",0.},{"y",1.}}});live_parent["temperatureK"]=1400.;live_parent["cppFragmentOpacity"]=.3;live_parent["cppFragmentVariationSeed"]=12345u;
    require(fragment_parent_source_equal(live_parent,parent_identity),"only the exact shard clip and live thermal/submission state differ from parent artwork");
    {
        Json shard={{"cppFragmentClip",Json::array({{{"x",-1.},{"y",-1.}},{{"x",1.},{"y",-1.}},{{"x",1.},{"y",1.}},{{"x",-1.},{"y",1.}}})},{"cppFragmentVariationSeed",918273u}};
        const auto before=shard;PartMesh faces,carrier;PartPainter paint{&faces,{},1,0,40.,1,0},surface{&carrier,{},1,0,40.,1,0};
        surface.rect(-1.,-1.,.55,2.,Color(1,1,1));surface.rect(.45,-1.,.55,2.,Color(1,1,1));
        require(paint_fragment_fracture_faces(paint,shard,Json::object(),Json::object())>=2&&!faces.vertices.empty(),"main shards receive real stable fracture-face geometry");
        auto clipped=clip_surface_marks(faces,{&carrier},&carrier);clip_fragment_mesh(clipped,shard,40.,nullptr,true);
        require(!clipped.vertices.empty(),"new fracture faces retain material at the authored carrier edges");
        for(size_t i=0;i+2<clipped.vertices.size();i+=3){const double x=(clipped.vertices[i].x+clipped.vertices[i+1].x+clipped.vertices[i+2].x)/120.;require(std::abs(x)>=.45-1e-5,"fracture faces cannot paint across an actual opening");}
        PartMesh void_marks;paint.builder=&void_marks;auto empty=shard;for(auto& q:empty["cppFragmentClip"])q["x"]=number(q,"x")+100.;paint_fragment_fracture_faces(paint,empty,Json::object(),Json::object());
        const auto void_clipped=clip_surface_marks(void_marks,{&carrier},&carrier);require(void_clipped.vertices.empty(),"a proxy-only void acquires no floating fracture decoration");
        require(shard==before,"main fracture styling retains the exact physical clip and source record");
    }
    {
        auto shard=live_parent;shard["cppFragmentSurfaceOnly"]=true;Json def={{"width",1.},{"height",1.},{"hp",100.}};FragmentMeshKeyCache cache;
        const auto full=part_mesh_key(shard,def,8.);std::string fast;
        {FragmentMeshKeyScope scope(shard,cache);fast=part_mesh_key(shard,def,8.);}
        require(fast==full,"per-instance fracture seed preserves the full and shared mesh key identity");
        shard["cppFragmentVariationSeed"]=54321u;
        {FragmentMeshKeyScope scope(shard,cache);fast=part_mesh_key(shard,def,8.);}
        require(fast!=full&&fast==part_mesh_key(shard,def,8.),"a sibling cosmetic seed cannot reuse another fracture mesh");
        require(fragment_parent_source_equal(shard,parent_identity)==false,"surface-only mode remains an original parent geometry dependency");
    }
    for(const auto* field:{"id","typeId","tankMaterial","health","gunAimAngle","cppImpactSites","unknownArtworkProperty"}){auto changed=live_parent;changed[field]=nullptr;require(!fragment_parent_source_equal(changed,parent_identity),"every original source field including unknown future artwork invalidates parent geometry");}
    auto extra=live_parent;extra["futureGeometryProperty"]=true;require(!fragment_parent_source_equal(extra,parent_identity),"additional source geometry cannot reuse an earlier template");
    auto missing=live_parent;missing.erase("health");require(!fragment_parent_source_equal(missing,parent_identity),"removed source geometry cannot reuse an earlier template");
    Json evidence=Json::array();
    // Repeated overlapping authored triangles deliberately make convex clip
    // output exceed 65535, exercising the old flat-color fallback exactly.
    for(double mirror:{1.,-1.}){
        Json part;part["cppFragmentClip"]=Json::array();for(int i=0;i<10;++i){double angle=i*2*PI/10;part["cppFragmentClip"].push_back({{"x",std::cos(angle)},{"y",mirror*std::sin(angle)*.7}});}
        PartMesh source;for(int i=0;i<3000;++i){float tag=500+float(i%3)*2;auto metadata=[&](Vector2 point){return Color(tag,point.x*.02f+.5f,point.y*.03f+.5f,1);};Vector2 a(-10,-10),b(10,-10),c(0,10);source.triangle(a,b,c,metadata(a),metadata(b),metadata(c));}
        require(!source.rejected&&source.vertices.size()==9000,"bounded original surface accepted");clip_fragment_mesh(source,part,1);
        require(!source.rejected&&source.vertices.size()>size_t(PartMesh::max_vertices),"exact clipped triangles survive surface budget");
        PackedVector2Array uv,optical;for(size_t i=0;i<source.vertices.size();++i){const auto vertex=source.vertices[i];const auto tag=source.colors[i];require(vertex.x*vertex.x+vertex.y*vertex.y/(.7*.7)<1.00001,"clipped point remains in physical mask");require(std::abs(tag.r-std::round(tag.r*.5f)*2)<.0002&&tag.r>=500&&tag.r<=504,"discrete source material tag retained");require(std::abs(tag.g-(vertex.x*.02f+.5f))<.00001&&std::abs(tag.b-(vertex.y*.03f+.5f))<.00001,"source optical coordinates interpolate continuously");uv.push_back({tag.r,tag.g});optical.push_back({tag.b,tag.a});source.colors[i]=Color(1,1,1,1);}
        auto mesh=source.finish(uv,optical,{2,1.4f});require(mesh.is_valid()&&mesh->get_surface_count()>1,"complete triangles submitted as multiple surfaces");
        int64_t total=0;for(int i=0;i<mesh->get_surface_count();++i){Array arrays=mesh->surface_get_arrays(i);PackedVector3Array vertices=arrays[Mesh::ARRAY_VERTEX];PackedVector2Array stored_uv=arrays[Mesh::ARRAY_TEX_UV];require(vertices.size()<=PartMesh::max_vertices&&vertices.size()%3==0,"each surface stays in original triangle budget");require(stored_uv.size()==vertices.size()&&(uint64_t(mesh->surface_get_format(i))&uint64_t(Mesh::ARRAY_FORMAT_CUSTOM0)),"UV and full-precision optical payload on every chunk");for(int64_t k=0;k<vertices.size();++k)require(stored_uv[k].distance_to(uv[total+k])<.00001,"every chunk preserves its original tagged UV");total+=vertices.size();}require(total==int64_t(source.vertices.size()),"all clipped triangles uploaded without omission");evidence.push_back({{"mirrored",mirror<0},{"sourceVertices",9000},{"clippedVertices",total},{"surfaces",mesh->get_surface_count()}});
    }
    Json vessel_cases=Json::array();
    for(bool hot:{false,true})for(double reflection:{-1.,1.})for(bool fragment:{false,true}){
        Json part={{"tankMaterial","metal"}},def={{"category","crew"},{"width",7.},{"height",3.2}};
        if(fragment)part["cppFragmentClip"]=Json::array({{{"x",-.8},{"y",-.7}},{{"x",.65},{"y",-.4}},{{"x",.9},{"y",.65}},{{"x",-.7},{"y",.8}}});
        part["cppImpactSites"]=Json::array({{{"x",.02},{"y",.01},{"radiusM",.10},{"penetrated",true}}});
        PartMesh body;constexpr double scale=12000.;PartPainter painter{&body,{},1,0,scale,reflection,0};vessel_geometry(painter,body,7,3.2);
        cut_penetrations(body,part,scale);clip_fragment_mesh(body,part,scale);
        PackedVector2Array optical;const auto uv=vessel_surface_uv(body,part,def,7,3.2,scale,reflection,1,hot,&optical);auto mesh=body.finish(uv,optical,{7,3.2f});
        require(mesh.is_valid()&&mesh->get_surface_count()>0,"crew cold/thermal/clipped masks retain native metric mesh");
        for(int surface=0;surface<mesh->get_surface_count();++surface){const Array arrays=mesh->surface_get_arrays(surface);const PackedVector3Array vertices=arrays[Mesh::ARRAY_VERTEX];const PackedVector2Array tags=arrays[Mesh::ARRAY_TEX_UV];const PackedFloat32Array values=arrays[Mesh::ARRAY_CUSTOM0];require(values.size()==vertices.size()*4,"vessel CUSTOM0 keeps full-precision local XY and width/height");for(int64_t i=0;i<vertices.size();++i){require(std::abs(values[i*4]-vertices[i].x/scale)<.000001&&std::abs(values[i*4+1]+vertices[i].y*reflection/scale)<.000001,"clipping and mirror preserve original vessel-local metre coordinates");require(values[i*4+2]==7&&std::abs(values[i*4+3]-3.2)<.000001,"surface dimensions are constant across vessel pixels");require(tags[i].x>89.99&&tags[i].x<91.01&&(hot?tags[i].y<=0:tags[i].y>=0),"cold and hot vessel selectors remain distinguishable");}}
        vessel_cases.push_back({{"hotMask",hot},{"mirrored",reflection<0},{"fragment",fragment},{"vertices",body.vertices.size()},{"pixelsPerMetre",scale}});
    }
    Json frame_cases=Json::array();
    for(double reflection:{-1.,1.})for(bool clipped:{false,true}){
        Json frame={{"typeId","armor-frame"},{"frameBeamM",.025},{"frameNodes",Json::array({{{"x",-8.},{"r",1.5},{"base",true}},{{"x",-4.},{"r",1.5},{"base",true}},{{"x",0.},{"r",4.},{"base",false}},{{"x",4.},{"r",1.5},{"base",false}},{{"x",8.},{"r",1.5},{"base",false}}})},{"armor",Json::array({{{"materialId","M-14"},{"thicknessMm",20.},{"gapMm",10.}}})}};
        constexpr double scale=12000.;PartMesh body;auto at=[&](double x,double fraction){return Vector2(float(x*scale),float(-frame_surface_radius(frame,0,x,1)*fraction*scale*reflection));};const Color metadata(5,0,16,10);body.triangle(at(-3.8,.4),at(-1.2,.4),at(-1.2,.95),metadata,metadata,metadata);body.triangle(at(-3.8,.4),at(-1.2,.95),at(-3.8,.95),metadata,metadata,metadata);
        if(clipped){Json mask;mask["cppFragmentClip"]=Json::array({{{"x",-3.5},{"y",reflection*.7}},{{"x",-1.5},{"y",reflection*.7}},{{"x",-1.5},{"y",reflection*4.}},{{"x",-3.5},{"y",reflection*4.}}});clip_fragment_mesh(body,mask,scale);}
        PackedVector2Array optical,shape;const auto tags=armor_surface_uv(body,scale,reflection,1,&frame,&optical,&shape);const auto mesh=body.finish(tags,optical,{},shape);require(mesh.is_valid()&&mesh->get_surface_count()>0,"sloped armor remains a native metric mesh after mirror/fragment clip");
        for(int surface=0;surface<mesh->get_surface_count();++surface){Array arrays=mesh->surface_get_arrays(surface);PackedVector3Array points=arrays[Mesh::ARRAY_VERTEX];PackedVector2Array uv=arrays[Mesh::ARRAY_TEX_UV];PackedFloat32Array values=arrays[Mesh::ARRAY_CUSTOM0];require(values.size()==points.size()*4,"frame CUSTOM0 contains four full-precision metre channels");for(int64_t i=0;i<points.size();++i){const double x=points[i].x/scale,y=-points[i].y*reflection/scale;require(std::abs(values[i*4]-frame_material_meridian(frame,0,x,1))<1e-5,"clipped vertices carry the true physical shoulder meridian");require(std::abs(values[i*4+1]-y)<1e-6&&std::abs(values[i*4+2]-frame_surface_radius(frame,0,x,1))<1e-6&&std::abs(values[i*4+3]-x)<1e-6,"mirror/clip preserves metric Y, local radius and projected X");require(uv[i].y==10.5f,"new frame metric tag survives native upload");}}
        const double dx=1.,dr=frame_surface_radius(frame,0,-2.,1)-frame_surface_radius(frame,0,-3.,1);require(std::abs(frame_material_meridian(frame,0,-2.,1)-frame_material_meridian(frame,0,-3.,1)-std::hypot(dx,dr))<1e-12,"player-authored taper UV advances by physical sloped length rather than projected X");frame_cases.push_back({{"mirrored",reflection<0},{"fragmentClipped",clipped},{"vertices",body.vertices.size()},{"referenceRadiusM",frame_material_reference_radius(frame,0)}});
    }
    return {{"passed",true},{"assertions",checks},{"ciwsAmmoKeyRegression",{{"passed",true},{"assertions",ammo_key_checks},{"variants",5},{"scope","ordinary authored CIWS and railgun; original fragment and VLS keys retained"}}},{"engineLightKeyRegression",{{"passed",true},{"assertions",engine_key_checks},{"comparedVertices",engine_key_vertices},{"scope","authored chemical/NTR body-only split-shadow; original exclusions retained"}}},{"cases",evidence},{"vesselMetricCases",vessel_cases},{"frameMetricCases",frame_cases},{"clipBoundsVerifiedCalls",fragment_clip_bounds_stats.verified_calls-verified_before},{"clipBoundsVerifiedVertices",fragment_clip_bounds_stats.verified_vertices-vertices_before},{"ordinarySourceVertexLimit",PartMesh::max_vertices},{"fragmentCacheBudgetBytes",max_fragment_mesh_cache_bytes},{"fragmentCacheEntryLimit",MAX_PHYSICAL_FRAGMENTS}};
}
Json part_visual_cache_stats(){size_t unique=0,indices=0,chemical=0,rcs=0,battery=0,ciws=0,laser=0,radar=0,rtg=0,infrared=0;for(const auto& item:ntr_local_meshes){unique+=item.second.vertices;indices+=item.second.indices;if(item.second.chemical)++chemical;if(item.second.rcs)++rcs;if(item.second.battery)++battery;if(item.second.ciws)++ciws;if(item.second.laser)++laser;if(item.second.radar)++radar;if(item.second.rtg)++rtg;if(item.second.infrared)++infrared;}return {{"ciwsAmmoInvariantKeyUses",ciws_ammo_invariant_key_uses},{"ciwsAmmoInvariantMeshHits",ciws_ammo_invariant_mesh_hits},{"engineInvariantLightKeyUses",engine_invariant_light_key_uses},{"engineInvariantLightKeyChanges",engine_invariant_light_key_changes},{"engineInvariantLightKeyHits",engine_invariant_light_key_hits},{"fragmentClipBounds",{{"calls",fragment_clip_bounds_stats.calls},{"inputTriangles",fragment_clip_bounds_stats.input_triangles},{"skippedTriangles",fragment_clip_bounds_stats.skipped_triangles},{"verifiedCalls",fragment_clip_bounds_stats.verified_calls},{"verifiedVertices",fragment_clip_bounds_stats.verified_vertices}}},{"scarSupportEntries",scar_support_cache.size()},{"scarSupportBytes",scar_support_bytes},{"scarSupportBudgetBytes",scar_support_budget},{"scarSupportBuilds",scar_support_builds},{"scarSupportHits",scar_support_hits},{"scarSupportFailures",scar_support_failures},{"ntrLocalEntries",ntr_local_meshes.size()},{"ntrLocalReservedBytes",ntr_local_bytes},{"ntrLocalBudgetBytes",ntr_local_budget},{"ntrLocalEntryLimit",ntr_local_entry_limit},{"ntrLocalBuilds",ntr_local_builds},{"ntrLocalHits",ntr_local_hits},{"ntrLocalBuildMs",ntr_local_build_ms},{"ntrEmissionBuilds",ntr_emission_builds},{"engineUniqueVertices",unique},{"engineTriangleIndices",indices},{"chemicalLocalEntries",chemical},{"rcsLocalEntries",rcs},{"batteryLocalEntries",battery},{"ciwsLocalEntries",ciws},{"laserLocalEntries",laser},{"radarLocalEntries",radar},{"rtgLocalEntries",rtg},{"infraredLocalEntries",infrared},{"infraredAimUsesLayerTransforms",true},{"laserAimUsesLayerTransforms",true},{"laserGlassUsesSourceOver",true},{"ciwsAimUsesLayerTransforms",true},{"mirrorUsesSharedTemplates",true},{"fragmentMaterialEntries",fragment_part_meshes.size()},{"fragmentMaterialBytes",fragment_mesh_cache_bytes},{"fragmentMaterialBudgetBytes",max_fragment_mesh_cache_bytes},{"fragmentBuildProfileUs",fragment_build_profile_us},{"fragmentDrawProfileUs",fragment_draw_profile_us},{"fragmentMaterialEntryLimit",MAX_PHYSICAL_FRAGMENTS},{"fragmentMaterialBuilds",fragment_material_builds},{"fragmentMaterialHits",fragment_material_hits},{"fragmentMaterialEvictions",fragment_material_evictions},{"fragmentMaterialPeakBytes",fragment_material_peak_bytes},{"fragmentParentGeometry",{{"entries",fragment_parent_geometry.size()},{"bytes",fragment_parent_geometry_bytes},{"peakBytes",fragment_parent_geometry_peak},{"budgetBytes",fragment_parent_geometry_budget},{"entryLimit",fragment_parent_geometry_limit},{"builds",fragment_parent_geometry_builds},{"hits",fragment_parent_geometry_hits},{"evictions",fragment_parent_geometry_evictions},{"verifiedMeshes",fragment_parent_geometry_verified}}},{"runtimeMaterialCache",{{"entries",runtime_part_meshes.size()},{"bytes",runtime_mesh_cache_bytes},{"peakBytes",runtime_mesh_cache_peak},{"budgetBytes",runtime_mesh_cache_budget},{"entryLimit",runtime_mesh_cache_limit},{"builds",runtime_mesh_builds},{"hits",runtime_mesh_hits},{"evictions",runtime_mesh_evictions}}},{"pixelMeshEntries",part_meshes.size()},{"pixelMeshBytes",mesh_cache_bytes},{"genericBaseBuilds",generic_base_builds},{"genericBaseHits",generic_base_hits},{"genericEmissionMaskBuilds",generic_emission_builds},{"genericEmissionMaskSkipped",generic_emission_skips},{"genericCompositeFallbacks",generic_composite_fallbacks},{"shadowOverlayEntries",shadow_overlays.size()},{"shadowOverlayBytes",shadow_overlay_bytes},{"shadowOverlayBudgetBytes",shadow_overlay_budget},{"shadowOverlayEntryBudgetBytes",shadow_overlay_entry_budget},{"shadowOverlayEvictions",shadow_overlay_evictions},{"shadowBatchBuilds",shadow_batch_builds},{"shadowBatchFallbacks",shadow_batch_fallbacks},{"shadowBatchBudgetFallbacks",shadow_batch_budget_fallbacks},{"shadowBatchHoles",shadow_batch_holes},{"shadowBatchMaxInputRings",shadow_batch_max_input_rings},{"shadowOverlayBuilds",shadow_overlay_builds},{"shadowOverlayHits",shadow_overlay_hits},{"shadowOverlayBuildMs",shadow_overlay_build_ms},{"shadowReliefEntries",shadow_reliefs.size()},{"shadowReliefBytes",shadow_relief_bytes},{"shadowReliefBuilds",shadow_relief_builds},{"shadowReceiverBuilds",shadow_receiver_builds},{"shadowReceiverHits",shadow_receiver_hits},{"shadowReceiverBytes",shadow_receiver_bytes},{"shadowProfileMs",{{"receiver",shadow_stage_profile.receiver_us/1000.},{"dependencyKeyIncludingReceiver",shadow_stage_profile.key_us/1000.},{"sweepHull",shadow_stage_profile.hull_us/1000.},{"union",shadow_stage_profile.union_us/1000.},{"intersect",shadow_stage_profile.intersect_us/1000.},{"triangulate",shadow_stage_profile.triangulate_us/1000.},{"featherSetup",shadow_stage_profile.feather_us/1000.},{"compositeIncludingIntersectTriangulate",shadow_stage_profile.composite_us/1000.},{"punctures",shadow_stage_profile.cuts_us/1000.},{"fragmentClip",shadow_stage_profile.fragment_us/1000.},{"upload",shadow_stage_profile.upload_us/1000.},{"batchClipTriangulate",shadow_batch_clip_triangulate_us/1000.}}},{"shadowProfileCounts",{{"examinedRings",shadow_rings_examined},{"outOfReachRings",shadow_rings_out_of_reach},{"candidateRings",shadow_stage_profile.candidate_rings},{"merges",shadow_stage_profile.merges},{"intersections",shadow_stage_profile.intersections},{"triangulations",shadow_stage_profile.triangulations},{"featherEdges",shadow_stage_profile.feather_edges},{"unionAabbRejects",shadow_stage_profile.union_aabb_rejects},{"intersectionAabbRejects",shadow_stage_profile.intersection_aabb_rejects}}}};}
#include "impact_surface_selftest.inc"

Json infrared_visual_cache_self_test(){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(std::string("Infrared native cache: ")+why);};
    size_t bytes=0;const auto initial_builds=ntr_local_builds;
    for(const char* variant:{"small","large"})for(bool detail:{false,true}){
        const bool small=std::string(variant)=="small";Json definition={{"infraredVariant",variant},{"width",small?1.6:3.6},{"height",small?1.4:3.2}};const auto key=infrared_geometry_cache_key(definition,detail);
        for(auto layer:{InfraredLayer::BaseRear,InfraredLayer::Head,InfraredLayer::BaseFront}){auto& entry=ntr_local_mesh(definition,detail,false,-1,-1,&key,int(layer));check(entry.body.is_valid()&&entry.infrared&&entry.indices>0,"actual renderer cache contains the intended native infrared layer");bytes+=entry.bytes;}
    }
    const auto warm_builds=ntr_local_builds;
    for(int i=0;i<=32;++i)for(const char* variant:{"small","large"})for(bool detail:{false,true}){
        const bool small=std::string(variant)=="small";Json definition={{"infraredVariant",variant},{"width",small?1.6:3.6},{"height",small?1.4:3.2}};const auto limits=infrared_aim_limits(definition);const double aim=limits[0]+(limits[1]-limits[0])*i/32.;const auto key=infrared_geometry_cache_key(definition,detail);
        for(auto layer:{InfraredLayer::BaseRear,InfraredLayer::Head,InfraredLayer::BaseFront}){auto& entry=ntr_local_mesh(definition,detail,false,-1,-1,&key,int(layer));auto pose=infrared_visual_transform(definition,layer,aim);check(entry.body.is_valid()&&std::isfinite(pose[0].x),"real cached mesh survives a continuous optical slew");}
    }
    check(ntr_local_builds==warm_builds,"all optical angles reuse the same twelve immutable meshes");check(bytes<8*1024*1024&&ntr_local_bytes<=ntr_local_budget,"infrared layers and the shared hardware cache remain bounded");
    return {{"passed",true},{"assertions",assertions},{"newWarmupBuilds",warm_builds-initial_builds},{"buildsDuring33PoseSweep",ntr_local_builds-warm_builds},{"templates",12},{"reservedBytes",bytes},{"sharedBudgetBytes",ntr_local_budget}};
}

Json weapon_thermal_visual_self_test(){
    int assertions=0;auto check=[&](bool okay,const char* why){++assertions;if(!okay)throw std::runtime_error(std::string("Weapon thermal visual: ")+why);};Json inventory=Json::array();
    for(double t:{300.,350.,400.,430.,450.})check(!thermal_emission(t,.85).visible,"normal low-temperature hardware has no visible incandescence");
    const auto red=panel_thermal_emission(600,.85),warm=panel_thermal_emission(800,.85),hot=panel_thermal_emission(1100,.85);
    check(red.intensity<warm.intensity&&warm.intensity<hot.intensity,"visible thermal luminance rises with temperature");
    check(warm.rgb[0]>warm.rgb[1]&&hot.rgb[1]>=warm.rgb[1],"blackbody red develops toward orange rather than a fixed artist tint");
    for(const char* variant:{"1130","phalanx","millennium","kashtan"}){
        Json d={{"ciwsVariant",variant},{"gunId",std::string("ciws-")+variant},{"dryMassKg",1000}};const auto& geometry=ciws_geometry(d);
        const auto barrel=ciws_barrel_visual_triangles(d,true),assembly=ciws_visual_triangles(d,true,CiwsLayer::Elevating);
        check(!barrel.empty()&&barrel.size()*3<=65535,"local incandescence remains within the hard surface vertex budget");
        // Clipping may split a small surface into more triangles than its source.
        // Verify actual support and area instead of comparing tessellation counts.
        std::vector<moonflight::visual::ShadowRing> support;double source_area=0;
        for(const auto& t:assembly){moonflight::visual::ShadowRing ring;for(const auto& v:t)ring.push_back({float(v.point.x),float(v.point.y)});support.push_back(std::move(ring));const auto a=t[1].point-t[0].point,b=t[2].point-t[0].point;source_area+=std::abs(a.x*b.y-a.y*b.x)*.5;}
        moonflight::visual::ShadowRegion region;moonflight::visual::ShadowGeometryFailure failure;check(moonflight::visual::shadow_union(support,region,failure),"elevating source geometry forms a valid support union");
        double area=0,outside_area=0;for(const auto& t:barrel){const auto a=t[1].point-t[0].point,b=t[2].point-t[0].point;area+=std::abs(a.x*b.y-a.y*b.x)*.5;for(const auto& v:t)check(v.material==25||v.material==26,"barrel mask excludes white paint, radome and ammunition enclosure");moonflight::visual::ShadowRing ring;for(const auto& v:t)ring.push_back({float(v.point.x),float(v.point.y)});std::vector<moonflight::visual::ShadowTriangle> outside;check(moonflight::visual::shadow_subtract_triangles(ring,region,65535,outside,failure),"barrel support difference remains valid");for(const auto& triangle:outside){const auto x=triangle[0],y=triangle[1],z=triangle[2];outside_area+=std::abs((double(y.x)-x.x)*(double(z.y)-x.y)-(double(y.y)-x.y)*(double(z.x)-x.x))*.5;}}
        check(outside_area<=1e-6&&area<=source_area+1e-6,"barrel emission is covered by the actual elevating geometry and cannot exceed its area");
        check(area>0&&area<number(d,"width",geometry.bounds_max.x-geometry.bounds_min.x)*(geometry.bounds_max.y-geometry.bounds_min.y)*.3,"exposed barrel mask does not become an entire turret rectangle");
        auto& mesh=ntr_local_mesh(d,true,true,int(CiwsLayer::Elevating));check(mesh.local_emission.is_valid(),"local heat mesh is uploaded through the bounded hardware cache");
        for(double aim:{geometry.min_angle,0.,geometry.max_angle})for(double reflected:{-1.,1.}){
            Transform2D base(-.37f,Vector2(17,-23));base[0]*=71.f;base[1]*=float(71*reflected);const auto transform=base*ciws_local_transform(d,CiwsLayer::Elevating,aim);
            for(const auto& t:barrel)for(const auto& v:t){auto actual=transform.xform(Vector2(float(v.point.x),float(-v.point.y)));auto q=ciws_layer_point(d,CiwsLayer::Elevating,v.point,aim);q.y*=reflected;q=rotate(q,.37);auto expected=Vector2(17+float(q.x*71),-23-float(q.y*71));check(actual.distance_to(expected)<.002,"hot barrel follows the physical trunnion under mirror and rotation");}
        }
        Json part={{"temperatureK",400}};apply_weapon_local_heat(part,d,weapon_thermal_capacity(part,d),weapon_thermal_capacity(part,d)*weapon_local_fraction(d)*500);
        check(weapon_local_temperature(part,d)>800&&weapon_body_temperature(part,d)<450,"local hot barrel does not color the cold magazine or whole turret");
        Json void_part={{"cppFragmentClip",Json::array({{{"x",100.},{"y",100.}},{{"x",101.},{"y",100.}},{{"x",101.},{"y",101.}},{{"x",100.},{"y",101.}}})}};
        check(prove_fragment_artwork_void(void_part,d,32)==1,"Only independent full authored hardware proves a proxy-only void");
        const auto authored=posed_ciws_triangles(d,true,0);check(!authored.empty(),"Void oracle has real source geometry");
        const auto center=(authored[0][0].point+authored[0][1].point+authored[0][2].point)/3.;const double half=.0001;
        void_part["cppFragmentClip"]=Json::array({{{"x",center.x-half},{"y",center.y-half}},{{"x",center.x+half},{"y",center.y-half}},{{"x",center.x+half},{"y",center.y+half}},{{"x",center.x-half},{"y",center.y+half}}});
        check(prove_fragment_artwork_void(void_part,d,12000)==0,"Visible hardware cannot be labeled as empty merely because another mesh was absent");
        void_part["cppImpactSites"]=Json::array({{{"x",center.x},{"y",center.y},{"radiusM",.1},{"penetrated",true}}});
        check(prove_fragment_artwork_void(void_part,d,12000)==2,"Real removed material is distinguished from a convex proxy gap");
        inventory.push_back({{"variant",variant},{"barrelTriangles",barrel.size()},{"elevatingTriangles",assembly.size()},{"barrelAreaM2",area},{"sourceAreaM2",source_area},{"outsideSourceAreaM2",outside_area},{"localMeshBytesReserved",mesh.bytes}});
    }
    Json generic_masks=Json::array();
    auto mesh_area=[](const PartMesh& mesh){double total=0;for(size_t i=0;i+2<mesh.vertices.size();i+=3){const auto a=mesh.vertices[i],b=mesh.vertices[i+1],c=mesh.vertices[i+2];total+=std::abs((double(b.x)-a.x)*(double(c.y)-a.y)-(double(b.y)-a.y)*(double(c.x)-a.x))*.5;}return total;};
    auto covered=[](const PartMesh& mesh,Vector2 p){for(size_t i=0;i+2<mesh.vertices.size();i+=3){const auto a=mesh.vertices[i],b=mesh.vertices[i+1],c=mesh.vertices[i+2];auto cross=[&](Vector3 x,Vector3 y){return (double(y.x)-x.x)*(double(p.y)-x.y)-(double(y.y)-x.y)*(double(p.x)-x.x);};double x=cross(a,b),y=cross(b,c),z=cross(c,a);if((x>=0&&y>=0&&z>=0)||(x<=0&&y<=0&&z<=0))return true;}return false;};
    for(double aim:{0.,.55})for(double reflection:{-1.,1.}){
        Json part={{"gunAimAngle",aim}},def={{"gunId","railgun"},{"width",1.8},{"height",1.2}};PartMesh carrier,candidate;PartPainter painter{&carrier,{},1,0,64,reflection,0};gun(painter,part,def,1.8,1.2,true);painter.builder=&candidate;gun_barrel(painter,part,1.8,1.2,true);auto surfaces=partition_weapon_thermal_surfaces(carrier,candidate);const auto bounds=mark_bounds(carrier);
        PartMesh box;PackedVector2Array rectangle;rectangle.push_back({bounds.left-2,bounds.top-2});rectangle.push_back({bounds.right+2,bounds.top-2});rectangle.push_back({bounds.right+2,bounds.bottom+2});rectangle.push_back({bounds.left-2,bounds.bottom+2});box.polygon(rectangle,Color(1,1,1));const auto source_union=clip_surface_marks(box,{&carrier});
        check(std::abs(mesh_area(surfaces.body)+mesh_area(surfaces.local)-mesh_area(source_union))<.005,"generic weapon body/local heat preserves the actual carrier union area");
        int outside=0,overlap=0,gaps=0,body_pixels=0,barrel_pixels=0,source_pixels=0;
        for(int y=0;y<41;++y)for(int x=0;x<57;++x){Vector2 point(bounds.left-3+(x+.371f)*(bounds.right-bounds.left+6)/57,bounds.top-3+(y+.617f)*(bounds.bottom-bounds.top+6)/41);const bool source=covered(carrier,point),body=covered(surfaces.body,point),local=covered(surfaces.local,point);outside+=(body||local)&&!source;overlap+=body&&local;gaps+=source!=bool(body||local);body_pixels+=body;barrel_pixels+=local;source_pixels+=source;}
        check(outside==0&&gaps==0&&overlap==0,"hot generic body and local barrel cover only real source pixels and form disjoint complete surfaces");check(body_pixels>0&&barrel_pixels>0,"independent hot-body and hot-barrel cases retain visible real hardware");check(surfaces.body.vertices.size()<=65535&&surfaces.local.vertices.size()<=65535,"generic thermal masks retain the existing hard vertex budget");
        generic_masks.push_back({{"aim",aim},{"reflection",reflection},{"bodyHotK",830},{"localColdK",450},{"bodyColdK",450},{"localHotK",900},{"sourcePixels",source_pixels},{"bodyPixels",body_pixels},{"localPixels",barrel_pixels},{"outsidePixels",outside},{"overlapPixels",overlap},{"missingPixels",gaps},{"sourceAreaPx2",mesh_area(source_union)},{"emissionAreaPx2",mesh_area(surfaces.body)+mesh_area(surfaces.local)}});
    }
    Json panel={{"id","thermal-mask-check"},{"radiatorMaterialId","graphite-copper"},{"panelFrameMaterialId","none"},{"panelRootSign",-1},{"temperatureK",615},{"cppPanelThermal",{{"version",1},{"nodesK",Json::array({900.,740.,520.,300.})}}}};
    Json panel_def={{"width",2.},{"height",4.},{"panelCount",1},{"emissivity",.85}};PartMesh panel_source,panel_fittings;PartPainter painter{&panel_fittings,{},1,0,100,1,0};panels(painter,panel_source,panel,panel_def,false,false,-1);
    const auto panel_uv=panel_surface_uv(panel_source,panel,panel_def,100,1,1,true);const auto source=panel_source.finish(panel_uv),gradient=thermal_panel_emission_mesh(source,panel,panel_def,100);
    check(gradient.is_valid(),"finite panel temperatures generate a local thermal overlay");const Array arrays=gradient->surface_get_arrays(0);const PackedVector3Array vertices=arrays[Mesh::ARRAY_VERTEX];const PackedVector2Array uv=arrays[Mesh::ARRAY_TEX_UV];const PackedColorArray colors=arrays[Mesh::ARRAY_COLOR];
    check(vertices.size()==uv.size()&&vertices.size()==colors.size(),"thermal panel keeps per-vertex procedural transparency coordinates");double root_alpha=0,tip_alpha=0;
    for(int64_t i=0;i<vertices.size();++i){check(uv[i].x>=409.99&&uv[i].x<=411.01,"open copper tube gaps retain the emissive-only procedural mask tag");check(std::abs(uv[i].x-(410.5+vertices[i].x/100/1.76))<.0001,"subdividing the thermal gradient preserves continuous material coordinates");if(vertices[i].y>150)root_alpha=std::max(root_alpha,double(colors[i].a));if(vertices[i].y< -150)tip_alpha=std::max(tip_alpha,double(colors[i].a));}
    check(root_alpha>tip_alpha&&root_alpha>0&&tip_alpha==0,"a hot root and cold tip retain a real emission gradient without filling the whole plate");
    return {{"passed",true},{"assertions",assertions},{"models",inventory},{"scope","temperature-derived spectrum; local barrel surface excludes painted casing and magazine; same trunnion, mirror and bounded cache as the physical hardware"},{"glowBudget",96},{"copperTubeEmissiveMaskPreserved",true},{"panelRootTipGradient",true},{"hotGenericWeaponMasks",generic_masks}};
}

void MoonFlightApp::draw_part_detail(MoonFlightCanvas* view,const Json& part,Vector2 center,double scale,double ship_angle,bool frame_rear,const Vec2d* precise_center){
    if(!view||!catalog||!std::isfinite(scale)||scale<VIEW_SCALE_MIN||scale>VIEW_SCALE_MAX||!std::isfinite(ship_angle)||(flag(part,"destroyed")&&!flag(part,"cppArmorWreck"))||!flag(part,"attached",true))return;
    FragmentClipBoundsVerification verify_clip(part.contains("cppFragmentClip")&&flag(preferences,"verifyFragmentClipBounds"));
    const bool profile_fragment=part.contains("cppFragmentClip")&&sim&&flag(sim->settings,"profileCombatSystems");
    uint64_t fragment_phase_started=profile_fragment?Time::get_singleton()->get_ticks_usec():0;
    auto fragment_phase=[&](const char* name){if(profile_fragment){const auto now=Time::get_singleton()->get_ticks_usec();fragment_draw_profile_us[name]+=now-fragment_phase_started;fragment_phase_started=now;}};
    PartOpacityScope opacity(number(part,"cppFragmentOpacity",1));
    const double render_scale=scale;
    auto viewport=view->get_size();if(!PartMesh::valid(viewport)||viewport.x<=0||viewport.y<=0||viewport.x>32768||viewport.y>32768)return;
    const auto& def=view->context=="assembly"?readonly_visual_definition(*catalog,part):catalog->definition(part);double w=number(def,"width"),h=number(def,"height"),span=std::max(w,h)*scale;
    if(!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||w>10000||h>10000||span<4)return;
    auto displacement=rotate({number(part,"x"),number(part,"y")},ship_angle);const Vec2d exact_center=precise_center?*precise_center:Vec2d{center.x,center.y},exact_origin=exact_center+Vec2d{displacement.x*scale,-displacement.y*scale};
    if(!part_viewport_visible(exact_origin,viewport,def,scale)){view->effect_counts["culledPartDetails"]=number(view->effect_counts,"culledPartDetails")+1;return;}Vector2 origin(float(exact_origin.x),float(exact_origin.y));
    // Match the caller's ship transform: part rotation and mirroring happen locally.
    double angle=std::remainder(ship_angle+number(part,"angle"),2*PI),health=std::clamp(number(part,"health",number(def,"hp",100))/std::max(1.,number(def,"hp",100)),0.,1.);
    if(!std::isfinite(origin.x)||!std::isfinite(origin.y)||!std::isfinite(angle)||!std::isfinite(health))return;
    if(mesh_catalog!=catalog.get()||mesh_epoch!=catalog->definition_epoch()){reset_mesh_cache();mesh_catalog=catalog.get();mesh_epoch=catalog->definition_epoch();}
    const bool member_truss=sectioned_truss(part);
    if(part.contains("cppTrussDamage")||part.contains("cppTrussSpans")||part.contains("cppSectionDamage")||fusion_piece(part))health=1.;
    if(const auto sites=part.find("cppImpactSites");sites!=part.end())for(const auto& site:*sites)if(flag(site,"penetrated"))view->effect_counts["punctureHoles"]=number(view->effect_counts,"punctureHoles")+1;
    const auto quality=text(preferences,"materialDetail","high");const double density=std::clamp(number(preferences,"patternScale",.5),.125,2.);
    const bool lighting=(view->context=="laboratory_scene"?bool(get_meta("lab_shadows",true)):flag(preferences,"showShadows",true))&&view->lighting_parts;
    const double sun_world=lighting?world_sun_angle_at({view->lighting_state.x,view->lighting_state.y},view->lighting_state.t):0.;
    const double light_bucket=lighting&&!part.contains("cppFragmentClip")?std::round(wrap_angle(number(part,"angle")+view->lighting_state.theta-sun_world)*360/PI)*PI/360:0;
    const bool fragment=part.contains("cppFragmentClip");
    const double roughness=std::clamp(number(preferences,"materialRoughnessScale",1.),.55,1.4);
    double sun=1;
    if(lighting){auto world=rotate(Vec2d{number(part,"x"),number(part,"y")}-view->lighting_com,view->lighting_state.theta)/1000+Vec2d{view->lighting_state.x,view->lighting_state.y};
        sun=std::round(part_sunlight_factor(world,view->lighting_state.t)*8)/8;
    }
    std::string category=text(def,"category");bool shader_tank=false;
    const bool shader_panel=category=="thermal"||number(def,"peakPowerW")>0;
    static const Json no_mounting_parts=Json::array();
    const Json& mounting_parts=editor?editor->blueprint.at("parts"):no_mounting_parts;
    const double mounting_root=shader_panel?(view->context=="assembly"?panel_visual_roots().get(*catalog,part,mounting_parts):panel_mount_root_sign(*catalog,part,mounting_parts)):-1.;
    const bool shader_vessel=category=="crew"||text(def,"generatorKind")=="fission";
    const bool chemical_engine=is_chemical_engine_definition(def);
    const bool fusion_engine=def.contains("fusionVariant"),sphere_tank=def.contains("sphereVariant");
    const bool fusion_hardware=fusion_engine||sphere_tank;
    const bool fusion_section=fusion_engine&&fusion_piece(part);
    const bool modules=fusion_engine&&modular_fusion(part);
    if(fusion_section){
        const auto* counter=fragment?"fusionFragmentSections":"fusionStructuralSections";
        view->effect_counts[counter]=number(view->effect_counts,counter)+1;
    }
    const bool inspect_sphere=sphere_tank&&!flag(part,"cppFragment")&&
        ((view->context=="laboratory_scene"&&bool(get_meta("lab_cutaway",false)))||
         (view->context=="flight"&&bool(get_meta("fixture_vessel_frame",false))));
    const bool authored_rcs=is_rcs_definition(def),authored_battery=is_battery_definition(def),authored_ciws=is_ciws_definition(def),authored_laser=is_laser_definition(def),authored_radar=is_radar_definition(def),authored_rtg=is_rtg_definition(def),authored_vls=is_vls_definition(def),authored_infrared=is_infrared_optical_definition(def);
    const bool shader_ntr=fusion_hardware||is_ntr_definition(def)||chemical_engine||authored_rcs||authored_battery||authored_ciws||authored_laser||authored_radar||authored_rtg||authored_vls||authored_infrared;
    const char* procedural_counter=fusion_engine?"fusionProceduralEngines":sphere_tank?"sphereProceduralTanks":authored_infrared?"infraredProceduralUnits":authored_vls?"vlsProceduralUnits":authored_rtg?"rtgProceduralUnits":authored_radar?"radarProceduralUnits":authored_laser?"laserProceduralUnits":authored_ciws?"ciwsProceduralUnits":authored_rcs?"rcsProceduralUnits":authored_battery?"batteryProceduralUnits":chemical_engine?"chemicalProceduralEngines":"ntrProceduralEngines";
    const bool cutaway=part_view_cutaway(*this,view,part);
    if(frame_rear){if(!cutaway||!frame_has_cladding(part))return;view->effect_counts["frameCutawayBackdrops"]=number(view->effect_counts,"frameCutawayBackdrops")+1;}
    if(!frame_rear&&cutaway&&part.contains("armor")&&!part["armor"].empty())view->effect_counts["armorCutaways"]=number(view->effect_counts,"armorCutaways")+1;
    if(cutaway&&def.contains("weaponId"))view->effect_counts["launcherCutaways"]=number(view->effect_counts,"launcherCutaways")+1;
    if(is_armor_frame(part)||category=="tank"||shader_panel||shader_vessel||shader_ntr||part.contains("plateMaterialId")||(part.contains("armor")&&!part["armor"].empty())){auto surface=tank_surface_canvas_shader();configure_armor_surface_shader(*catalog);shader_tank=surface.is_valid();if(shader_tank){if(view->get_material().ptr()!=surface.ptr())view->set_material(surface);if(configured_tank_material_id!=surface->get_rid().get_id()||configured_tank_density!=density||configured_tank_roughness!=roughness){surface->set_shader_parameter("mf_pattern_density",density);surface->set_shader_parameter("mf_roughness_scale",roughness);configured_tank_material_id=surface->get_rid().get_id();configured_tank_density=density;configured_tank_roughness=roughness;}}}
    const bool indicator_visible=!authored_battery&&(number(def,"capacityWh")<=0||part_view_indicator_visible(*this,view,part,{-w*.33,h*.25}));
    const bool detail=!flag(part,"cppFragmentSurfaceOnly")&&quality!="low"&&(!fusion_hardware||span>=112)&&span>=(quality=="standard"?40:quality=="ultra"?12:24)&&std::min(w,h)*scale>=7;
    if(view->context=="assembly"&&shader_tank&&!sphere_tank&&category=="tank"&&text(def,"shape")=="capsule"&&!tank_has_frame(part)&&!part.contains("decals")&&ntr_shared_surface(part)){
        // These surfaces contain no pixel-width marks. Keep the original
        // tessellation bucket and continuous UV/metric payload while applying
        // arbitrary view scale and mirror in the draw transform.
        const double tessellation_scale=std::exp2(std::ceil(std::log2(render_scale)));
        Transform2D pose(float(-angle),origin);pose[0]*=float(render_scale);pose[1]*=float(render_scale*(flag(part,"mirrored")?-1.:1.));
        const float brightness=float(1-(1-health)*.55);
        submit_part_mesh(view,tank_metre_mesh(part,def,w,h,detail,tessellation_scale,true),pose,Color(brightness,1,1,1));
        submit_part_mesh(view,tank_metre_mesh(part,def,w,h,detail,tessellation_scale,false),pose,Color(brightness,brightness,brightness,1));
        view->effect_counts["tankMetreSurfaceSubmissions"]=number(view->effect_counts,"tankMetreSurfaceSubmissions")+2;view->effect_counts["tankMetreCache"]={{"entries",tank_metre_meshes.size()},{"bytes",tank_metre_bytes},{"budgetBytes",tank_metre_budget},{"builds",tank_metre_builds},{"hits",tank_metre_hits}};return;
    }
    Transform2D laser_base(float(-angle),origin);laser_base[0]*=float(render_scale);laser_base[1]*=float(render_scale*(flag(part,"mirrored")?-1.:1.));
    if(authored_infrared&&shader_tank&&ntr_shared_surface(part)){
        const auto heat=thermal_emission(weapon_body_temperature(part,def),number(def,"emissivity",.8));const bool hot=heat.visible&&(view->context=="flight"||view->context=="laboratory_scene");
        const float brightness=float((1-(1-health)*.55)*(.20+.80*sun));
        const auto mesh_key=infrared_geometry_cache_key(def,detail);const double aim=number(part,"infraredAimAngle",infrared_rest_aim(def));
        for(auto layer:{InfraredLayer::BaseRear,InfraredLayer::Head,InfraredLayer::BaseFront}){
            auto& entry=ntr_local_mesh(def,detail,hot,-1,-1,&mesh_key,int(layer));const auto pose=laser_base*infrared_visual_transform(def,layer,aim);
            submit_part_mesh(view,entry.body,pose,Color(brightness,1,1,1));
            if(hot)submit_part_mesh(view,entry.emission,pose,Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),float(heat.intensity*.85)));
            view->effect_counts["infraredStaticLayerSubmissions"]=number(view->effect_counts,"infraredStaticLayerSubmissions")+1;
        }
        view->effect_counts[procedural_counter]=number(view->effect_counts,procedural_counter)+1;return;
    }
    if(authored_laser&&shader_tank&&ntr_shared_surface(part)){
        const auto heat=thermal_emission(weapon_body_temperature(part,def),number(def,"emissivity",.8));const bool hot=heat.visible&&(view->context=="flight"||view->context=="laboratory_scene");
        const float brightness=float((1-(1-health)*.55)*(.20+.80*sun));
        const auto mesh_key=engine_geometry_cache_key(def,detail);const auto head_pose=laser_local_transform(def,LaserLayer::Head,number(part,"laserAimAngle"));
        for(auto layer:{LaserLayer::BaseRear,LaserLayer::Head,LaserLayer::Glass,LaserLayer::BaseFront}){
            const bool layer_hot=hot&&layer!=LaserLayer::Glass;
            auto& entry=ntr_local_mesh(def,detail,layer_hot,-1,int(layer),&mesh_key);const auto pose=laser_base*((layer==LaserLayer::Head||layer==LaserLayer::Glass)?head_pose:Transform2D());
            submit_part_mesh(view,entry.body,pose,Color(brightness,1,1,1));
            if(layer_hot)submit_part_mesh(view,entry.emission,pose,Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),float(heat.intensity*.85)));
            view->effect_counts["laserStaticLayerSubmissions"]=number(view->effect_counts,"laserStaticLayerSubmissions")+1;
        }
        draw_laser_aperture_glow(view,part,def,laser_base);
        view->effect_counts[procedural_counter]=number(view->effect_counts,procedural_counter)+1;return;
    }
    if(authored_ciws&&shader_tank&&ntr_shared_surface(part)){
        // The ordinary hardware pass is before the near armor skin. Below-deck
        // magazines are therefore physically hidden by solid armor, exposed by
        // the selected cutaway, and never painted on top of their protecting hood.
        Transform2D base(float(-angle),origin);base[0]*=float(scale);base[1]*=float(scale*(flag(part,"mirrored")?-1.:1.));
        const auto heat=thermal_emission(weapon_body_temperature(part,def),number(def,"emissivity",.8));const auto barrel_heat=thermal_emission(weapon_local_temperature(part,def),number(def,"emissivity",.8));const bool thermal_context=view->context=="flight"||view->context=="laboratory_scene",glow=heat.visible&&thermal_context,barrel_glow=barrel_heat.visible&&thermal_context;const float brightness=float((1-(1-health)*.55)*(.20+.80*sun));const double aim=number(part,"gunAimAngle");
        auto links=ciws_dynamic_visual_triangles(def,aim,detail);
        const auto mesh_key=engine_geometry_cache_key(def,detail);
        for(auto layer:{CiwsLayer::Magazine,CiwsLayer::BaseRear,CiwsLayer::Elevating,CiwsLayer::BaseFront}){
            if(layer==CiwsLayer::BaseRear&&!links.empty()){
                // Only the short feed neck and elevation actuator vary. Their
                // tiny upload is frame-local; no continuous-angle LRU is created.
                auto indexed=index_engine_triangles(links);auto mesh=indexed.finish();submit_part_mesh(view,mesh,base,Color(brightness,1,1,1));if(glow){auto hot=indexed.finish_emission();if(hot.is_valid())submit_part_mesh(view,hot,base,Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),float(heat.intensity*.85)));}view->effect_counts["ciwsDynamicLinkTriangles"]=number(view->effect_counts,"ciwsDynamicLinkTriangles")+links.size();
            }
            auto& entry=ntr_local_mesh(def,detail,glow||(barrel_glow&&layer==CiwsLayer::Elevating),int(layer),-1,&mesh_key);auto transform=base*ciws_local_transform(def,layer,aim);submit_part_mesh(view,entry.body,transform,Color(brightness,layer==CiwsLayer::Magazine?float(ciws_magazine_scale(def)):1.f,1,1));if(glow)submit_part_mesh(view,entry.emission,transform,Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),float(heat.intensity*.85)));if(barrel_glow&&entry.local_emission.is_valid())submit_part_mesh(view,entry.local_emission,transform,Color(float(barrel_heat.rgb[0]),float(barrel_heat.rgb[1]),float(barrel_heat.rgb[2]),float(std::max(0.,barrel_heat.intensity-heat.intensity)*.85)));view->effect_counts["ciwsStaticLayerSubmissions"]=number(view->effect_counts,"ciwsStaticLayerSubmissions")+1;
        }
        view->effect_counts[procedural_counter]=number(view->effect_counts,procedural_counter)+1;return;
    }
    const bool thermal_engine=fusion_engine||is_ntr_definition(def)||chemical_engine||authored_rcs;
    const bool shared_ntr=shader_ntr&&!inspect_sphere&&!authored_laser&&!authored_vls&&!authored_infrared&&shader_tank&&
        !(sphere_tank&&(tank_has_frame(part)||part.contains("decals")))&&ntr_shared_surface(part,thermal_engine);
    Ref<ArrayMesh> shared_ntr_emission;Transform2D local_ntr_transform;
    if(shared_ntr){
        auto heat=thermal_emission(weapon_body_temperature(part,def),number(def,"emissivity",.8));
        const bool glow=!thermal_engine&&heat.visible&&(view->context=="flight"||view->context=="laboratory_scene");
        auto& entry=ntr_local_mesh(def,detail,glow);
        local_ntr_transform=Transform2D(float(-angle),origin);local_ntr_transform[0]*=float(scale);local_ntr_transform[1]*=float(scale*(flag(part,"mirrored")?-1.:1.));
        const bool show_engine_heat=thermal_engine&&(view->context=="flight"||view->context=="laboratory_scene");
        const auto thermal_channels=engine_thermal_channels(show_engine_heat?number(part,"nozzleTemperatureK",285):0.,show_engine_heat?number(part,"engineBodyTemperatureK",number(part,"temperatureK",285)):0.);
        const float nozzle=thermal_engine?thermal_channels[0]:1.f,body_heat=thermal_engine?thermal_channels[1]:1.f;
        submit_part_mesh(view,entry.body,local_ntr_transform,Color(float((1-(1-health)*.55)*(.20+.80*sun)),nozzle,body_heat,1));
        if(show_engine_heat){view->effect_counts["engineThermalShaderParts"]=number(view->effect_counts,"engineThermalShaderParts")+1;if(number(part,"nozzleTemperatureK",285)>=680)view->effect_counts["hotEngineNozzles"]=number(view->effect_counts,"hotEngineNozzles")+1;}
        if(glow)shared_ntr_emission=entry.emission;
        view->effect_counts[procedural_counter]=number(view->effect_counts,procedural_counter)+1;
        // Intact engines have no pixel-width marks in the blueprint. In flight,
        // keep the original cast-shadow overlay when that setting is enabled.
        if(!lighting){if(glow)submit_part_mesh(view,shared_ntr_emission,local_ntr_transform,Color(float(heat.rgb[0]),float(heat.rgb[1]),float(heat.rgb[2]),float(heat.intensity*.85)));return;}
    }
    Json vls_render_part;
    if(authored_vls){vls_render_part=part;Json fractions=Json::array();const int cells=vls_module_count(def,part);const auto stored=part.find("vlsHatchFractions");const bool valid=stored!=part.end()&&stored->is_array()&&int(stored->size())==cells;for(int i=0;i<cells;++i)fractions.push_back(std::round((valid?(*stored)[size_t(i)].get<double>():vls_hatch_fraction(part,sim?sim->time:0.,i))*16)/16.);vls_render_part["vlsHatchFractions"]=std::move(fractions);}
    // Generic artwork keeps bounded local coordinates and a fixed triangle
    // budget. Magnification changes the draw transform, never mesh size.
    // Budget-critical composites retain the original combined builder. This
    // recursion is below the shared engine submission, so it never draws that
    // physical body twice. Ordinary body/UV caches do not depend on the scene.
    std::function<void(bool)> render_generic;
    bool preserve_directional_light_key=false;
    render_generic=[&](bool legacy_composite){
    fragment_phase("prepare");
    const bool flight=view->context=="flight";
    scale=bounded_pixel_mesh_scale(flight?flight_mesh_construction_scale(render_scale):render_scale,w,h);
    const double magnification=render_scale/scale,tessellation_scale=std::exp2(std::ceil(std::log2(render_scale)));
    Transform2D pixel_transform(float(-angle),origin);pixel_transform[0]*=float(magnification);pixel_transform[1]*=float(magnification);
    const bool emission_context=view->context=="flight"||view->context=="laboratory_scene";
    const auto fragment_heat=fragment?moonflight::visual::fragment_thermal_mask(part,def,shader_panel,authored_ciws,emission_context,frame_rear):moonflight::visual::FragmentThermalMask{};
    const auto emission=thermal_emission(weapon_body_temperature(part,def),number(def,"emissivity",.8));
    const bool cold_frame=emission_context&&is_armor_frame(part)&&!fragment&&(frame_rear||!emission.visible);
    const bool body_mask_needed=emission_context&&!cold_frame&&(!fragment||fragment_heat.body_needed());
    const bool local_mask_needed=emission_context&&!cold_frame&&(!fragment||fragment_heat.local_needed());
    // Authored chemical/NTR bodies carry their optical coordinates in UVs.
    // The CPU light angle only shades fittings, which this narrow branch does
    // not create. Keep actual receiver/caster angles in the separate shadow key.
    const bool invariant_light_key=!preserve_directional_light_key&&engine_light_key_is_invariant(part,category=="engine"&&shader_ntr&&(fusion_engine||chemical_engine||is_ntr_definition(def))&&!shared_ntr,legacy_composite,false);
    const double mesh_light_bucket=invariant_light_key?0:light_bucket;
    if(invariant_light_key){++engine_invariant_light_key_uses;if(light_bucket!=0)++engine_invariant_light_key_changes;}
    auto key=part_mesh_key(authored_vls?vls_render_part:part,def,scale,catalog.get())+"|zoom-bucket="+std::to_string(tessellation_scale)+"|panel-root="+std::to_string(mounting_root)+"|indicator="+(indicator_visible?"visible":"hidden")+"|"+quality+"|"+std::to_string(density)+"|"+std::to_string(roughness)+"|"+std::to_string(mesh_light_bucket)+"|"+(lighting?"lit":"flat")+"|"+std::to_string(sun)+"|armor-view="+(cutaway?"xray":"solid")+(frame_rear?"|rear":"|front");key+=emission_context?"|emission-mask=on":"|emission-mask=off";key+=legacy_composite?"|combined-shadow":"|split-shadow";if(legacy_composite&&lighting)key+="|scene="+view->shadow_key+"|receiver="+text(part,"id")+":"+std::to_string(number(part,"x"))+":"+std::to_string(number(part,"y"))+":"+std::to_string(number(part,"angle"));
    if(cold_frame)key+="|cold-frame";
    if(inspect_sphere)key+="|tank-structure";
    if(fragment)key+="|fragment-thermal-channels="+std::to_string(fragment_heat.channels);
    if(fragment)key+=flag(preferences,"fragmentVariation",true)?"|fracture-faces=on":"|fracture-faces=off";
    if(flight){key+=detail?"|detailed":"|coarse";if(flag(part,"breached")&&!part.contains("cppImpactSites"))key+=span>=12?"|scar-visible":"|scar-hidden";}
    auto draw_emission=[&](const Ref<ArrayMesh>& mesh){if(frame_rear)return;if(view->context!="flight"&&view->context!="laboratory_scene")return;if(shared_ntr){if(emission.visible&&shared_ntr_emission.is_valid())submit_part_mesh(view,shared_ntr_emission,local_ntr_transform,Color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),float(emission.intensity*.85)));return;}if(shader_panel){auto thermal_mesh=thermal_panel_emission_mesh(mesh,part,def,scale);if(thermal_mesh.is_valid())submit_part_mesh(view,thermal_mesh,pixel_transform);}else if(emission.visible&&mesh.is_valid())submit_part_mesh(view,mesh,pixel_transform,Color(float(emission.rgb[0]),float(emission.rgb[1]),float(emission.rgb[2]),float(emission.intensity*.85)));};const bool profile_shadows=(sim&&flag(sim->settings,"profileCombatSystems"))||flag(preferences,"profileShadowStages");const bool shadow_enabled=lighting&&!fragment&&sun>0&&shadow_receiver_category(category);auto overlay_for=[&](size_t prefix){return shadow_enabled?shadow_overlay(view,*catalog,part,category,key,scale,sun,prefix,profile_shadows):std::shared_ptr<CachedShadowOverlay>();};
    auto submit_cached=[&](const CachedPartMesh& entry,const std::shared_ptr<CachedShadowOverlay>& overlay){
        // Painted parts require the independent shadow draw above the ink.
        // Each split surface has already passed its own bounded mesh upload.
        // A cut truss carries its own fracture artwork in the fittings mesh.
        // Its separate shadow submission need not fit inside the same buffer.
        if(!member_truss&&!modules&&!fragment&&!legacy_composite&&entry.decals.empty()&&entry.composite_peak_vertices+(overlay?overlay->peak_vertices:0)>size_t(PartMesh::max_vertices)){
            ++generic_composite_fallbacks;render_generic(true);return;
        }
        const bool visible=entry.mesh.is_valid()||entry.interior.is_valid()||entry.annotations.is_valid()||entry.masked_scars.is_valid()||entry.scars.is_valid()||entry.body.is_valid()||entry.armor.is_valid()||(!legacy_composite&&overlay&&overlay->mesh.is_valid());
        if(!visible){if(entry.fragment_void){const char* field=entry.fragment_void==1?"proxyOnlyVoidPhysicalFragments":"punctureRemovedPhysicalFragments";view->effect_counts[field]=number(view->effect_counts,field)+1;}return;}
        if(entry.interior.is_valid())submit_part_mesh(view,entry.interior,pixel_transform);
        if(entry.body.is_valid())submit_part_mesh(view,entry.body,pixel_transform);
        if(!is_armor_frame(part)&&entry.armor.is_valid())submit_part_mesh(view,entry.armor,pixel_transform);
        if(entry.mesh.is_valid())submit_part_mesh(view,entry.mesh,pixel_transform);
        auto draw_paint=[&]{
            const float light=float((1-(1-health)*.55)*(.20+.80*sun));
            draw_part_decals(this,view,entry.decals,pixel_transform,light,submitted_part_opacity,fragment);
        };
        if(!entry.decals.empty()&&!is_armor_frame(part))draw_paint();
        if(!is_armor_frame(part)&&!legacy_composite&&overlay&&overlay->mesh.is_valid())submit_part_mesh(view,overlay->mesh,pixel_transform);
        if(modules&&!fragment)submit_part_mesh(view,fusion_module_marks(entry,part,def,scale,sun),pixel_transform);
        if(entry.scars.is_valid())submit_part_mesh(view,entry.scars,pixel_transform);
        if(entry.masked_scars.is_valid())submit_part_mesh(view,entry.masked_scars,pixel_transform);
        if(entry.annotations.is_valid())submit_part_mesh(view,entry.annotations,pixel_transform);
        if(is_armor_frame(part)&&entry.armor.is_valid()){
            if(view->context=="laboratory_scene"&&part.contains("frameDamage")){
                int64_t vertices=0;
                for(int i=0;i<entry.armor->get_surface_count();++i)vertices+=entry.armor->surface_get_array_len(i);
                view->effect_counts["damagedArmorVertices"]=number(view->effect_counts,"damagedArmorVertices")+vertices;
                view->effect_counts["damagedArmorMeshes"]=number(view->effect_counts,"damagedArmorMeshes")+1;
            }
            submit_part_mesh(view,entry.armor,pixel_transform);
        }
        if(!entry.decals.empty()&&is_armor_frame(part))draw_paint();
        if(is_armor_frame(part)&&!legacy_composite&&overlay&&overlay->mesh.is_valid())submit_part_mesh(view,overlay->mesh,pixel_transform);
        if(entry.rims.is_valid())submit_part_mesh(view,entry.rims,pixel_transform);
        if(!entry.tank_rims.empty()&&emission_context){
            const double now=view->context=="laboratory_scene"?lab_elapsed:(sim?sim->time:0.);
            const auto& sites=part.at("cppImpactSites");
            for(const auto& [index,rim]:entry.tank_rims){
                if(index>=sites.size())continue;
                const auto& site=sites.at(index);
                const double age=now-number(site,"timeS",-100.);
                if(age<-.001||age>=3.2)continue;
                const auto peak=thermal_emission(number(site,"temperatureK",285.),.75);
                if(!peak.visible)continue;
                const auto h=float(std::exp(-std::max(0.,age)/1.06));
                const auto alpha=float(peak.intensity)*std::clamp(1.43f*h-.069f,0.f,1.f);
                if(rim.is_valid())submit_part_mesh(view,rim,pixel_transform,Color(1.f,.12f+.88f*h,h*h,alpha));
                // For unresolved openings only, a faint optical halo survives
                // the initial flash. Do not enlarge the silhouette or decal cut.
                const auto bloom=std::clamp(1.-number(site,"radiusM")*render_scale/3.,0.,1.);
                // In the lab cutaway a screen-sized halo fills an open
                // pinhole long after the ray has moved to the opposite wall.
                // Keep the cooling metal rim, leaving the aperture clear.
                if(bloom>0.&&!(view->context=="laboratory_scene"&&cutaway&&flag(site,"penetrated"))){
                    const auto at=pixel_transform.xform(Vector2(float(number(site,"x")*scale),float(-number(site,"y")*scale)));
                    Transform2D halo;halo[0]*=5.f;halo[1]*=5.f;halo[2]=at;
                    submit_part_mesh(view,laser_aperture_glow_mesh(),halo,
                                     Color(1.f,.12f+.39f*h,.052f,float(.54*alpha*bloom)));
                }
                view->effect_counts["tankMeltGlow"]=number(view->effect_counts,"tankMeltGlow")+1;
            }
        }
        if(!entry.hot_rims.empty()&&emission_context){
            const double now=view->context=="laboratory_scene"?lab_elapsed:(sim?sim->time:0.);
            for(const auto& rim:entry.hot_rims){
                double stamp=rim.first;
                if(modules){
                    const auto& zone=part.at("cppSectionDamage").at(size_t(rim.first));
                    stamp=number(zone,"lastMeltS",number(zone,"openedAtS",-100.));
                }
                const auto age=now-stamp;
                if(age<0.||age>=3.2)continue;
                const float h=float(std::exp(-age/1.06));
                submit_part_mesh(view,rim.second,pixel_transform,
                    Color(1.f,.12f+.88f*h,h*h,std::clamp(1.43f*h-.069f,0.f,1.f)));
            }
        }
        const auto before_body=view->part_visual_meshes.size();draw_emission(entry.emission);const auto after_body=view->part_visual_meshes.size();
        if(emission_context&&entry.local_emission.is_valid()){auto local=thermal_emission(weapon_local_temperature(part,def),number(def,"emissivity",.8));if(local.visible)submit_part_mesh(view,entry.local_emission,pixel_transform,Color(float(local.rgb[0]),float(local.rgb[1]),float(local.rgb[2]),float((authored_ciws?std::max(0.,local.intensity-emission.intensity):local.intensity)*.85)));}
        if(fragment&&flag(preferences,"verifyFragmentThermalMasks")){
            auto& examples=view->effect_counts["fragmentThermalMaskExamples"];if(examples.is_null())examples=Json::array();
            if(examples.size()<16)examples.push_back({{"id",text(part,"id")},{"typeId",text(part,"typeId")},{"channels",fragment_heat.channels},{"bodyVisible",fragment_heat.body.visible},{"localVisible",fragment_heat.local.visible},{"bodyMaskValid",entry.emission.is_valid()},{"localMaskValid",entry.local_emission.is_valid()},{"bodySubmitted",after_body-before_body},{"localSubmitted",view->part_visual_meshes.size()-after_body}});
        }
        if(authored_laser)draw_laser_aperture_glow(view,part,def,laser_base);
    };
    const bool runtime_material=!fragment&&(view->context=="flight"||view->context=="laboratory_scene");
    auto& material_cache=fragment?fragment_part_meshes:runtime_material?runtime_part_meshes:part_meshes;
    auto& material_bytes=fragment?fragment_mesh_cache_bytes:runtime_material?runtime_mesh_cache_bytes:mesh_cache_bytes;
    const size_t entry_limit=fragment?MAX_PHYSICAL_FRAGMENTS:runtime_material?runtime_mesh_cache_limit:384;
    const size_t byte_limit=fragment?max_fragment_mesh_cache_bytes:runtime_material?runtime_mesh_cache_budget:max_mesh_cache_bytes;
    fragment_phase("keyAndHeat");
    auto cached=material_cache.find(key);
    fragment_phase("cacheLookup");
    if(cached!=material_cache.end()){if(authored_ciws&&!fragment)++ciws_ammo_invariant_mesh_hits;if(invariant_light_key)++engine_invariant_light_key_hits;if(fragment)++fragment_material_hits;if(runtime_material)++runtime_mesh_hits;++generic_base_hits;cached->second.used=++mesh_use_serial;auto overlay=legacy_composite?std::shared_ptr<CachedShadowOverlay>():overlay_for(cached->second.shadow_prefix_vertices);submit_cached(cached->second,overlay);fragment_phase("cacheHitSubmission");return;}
    ++generic_base_builds;if(fragment)++fragment_material_builds;if(runtime_material)++runtime_mesh_builds;
    const bool profile_mesh=sim&&flag(sim->settings,"profileCombatSystems");
    const uint64_t mesh_started=profile_mesh?Time::get_singleton()->get_ticks_usec():0;uint64_t mesh_phase_started=mesh_started;Json mesh_phases=Json::object();
    auto mesh_phase=[&](const char* name){if(profile_mesh){auto now=Time::get_singleton()->get_ticks_usec();mesh_phases[name]=(now-mesh_phase_started)/1000.;if(fragment)fragment_build_profile_us[name]+=now-mesh_phase_started;mesh_phase_started=now;}};
    FrameRimSource frame_rims;
    PartMesh fittings_builder,mesh_builder,body_builder,armor_builder,scars_builder,legacy_carrier;size_t fittings_peak=0,scars_peak=0,shadow_prefix_vertices=0;std::shared_ptr<CachedShadowOverlay> overlay;PartPainter p{&mesh_builder,Vector2(),1,0,scale,flag(part,"mirrored")?-1.:1.,float((1-health)*.55)};PartPainter marks=p;marks.builder=&scars_builder;
    std::unique_ptr<FusionMask> fusion_clip;
    if(fusion_section){
        fusion_clip=std::make_unique<FusionMask>(part,def,p);
        body_builder.vertex_limit=scars_builder.vertex_limit=PartMesh::max_vertices*8;
    }
    std::shared_ptr<FragmentParentGeometry> parent_geometry;std::string parent_geometry_key;bool reuse_parent_geometry=false;
    const bool verify_parent_geometry=flag(preferences,"verifyFragmentParentGeometry");
    if(fragment&&!legacy_composite){
        parent_geometry_key=key;const auto clip_field=std::string("|cppFragmentClip=")+part.at("cppFragmentClip").dump();
        const auto clip_at=parent_geometry_key.find(clip_field);if(clip_at!=std::string::npos)parent_geometry_key.erase(clip_at,clip_field.size());
        if(part.contains("cppFragmentVariationSeed")){const auto seed_field=std::string("|cppFragmentVariationSeed=")+part.at("cppFragmentVariationSeed").dump();const auto at=parent_geometry_key.find(seed_field);if(at!=std::string::npos)parent_geometry_key.erase(at,seed_field.size());}
        const auto& source=authored_vls?vls_render_part:part;
        const Json configuration=Json::array({scale,tessellation_scale,w,h,health,quality,density,roughness,light_bucket,lighting,sun,cutaway,frame_rear,detail,mounting_root,indicator_visible});
        const auto old=fragment_parent_geometry.find(parent_geometry_key);
        if(old!=fragment_parent_geometry.end()&&old->second->configuration==configuration&&fragment_parent_source_equal(source,old->second->source)){
            parent_geometry=old->second;reuse_parent_geometry=true;parent_geometry->used=++fragment_parent_geometry_serial;++fragment_parent_geometry_hits;
        }else{
            parent_geometry=std::make_shared<FragmentParentGeometry>();parent_geometry->source=source;
            for(const auto* field:{"cppFragmentClip","temperatureK","cppFragmentOpacity","cppFragmentVariationSeed"})parent_geometry->source.erase(field);
            parent_geometry->configuration=configuration;++fragment_parent_geometry_builds;
        }
    }
    if(!reuse_parent_geometry||verify_parent_geometry){
    const bool solid_armor=!cutaway;
    const bool open_truss=category=="structure"&&is_truss(part);
    const bool collar=def.contains("separationMode");
    const bool radial_joint=collar&&text(def,"separationMode")=="radial";
    const int joint_half=collar?int(number(part,"separationHalf")):0;
    const bool clad_tank=category=="tank"&&tank_has_frame(part)&&part.contains("armor")&&part["armor"].is_array()&&!part["armor"].empty()&&solid_armor;
    // Cache the same collision silhouette formerly triangulated by draw_ship on
    // every frame. Undo the blueprint transform; draw_mesh applies the current
    // part/ship transform, including moving and rotating ships, at draw time.
    if(!collar&&std::set<std::string>{"tank","crew","engine","thermal","power","sensor","rcs","weapon","structure","control"}.count(category)==0){
        Color fill=hull_color(category).darkened(float(std::clamp(1-health,0.,.8)));
        Vec2d position{number(part,"x"),number(part,"y")};
        for(const auto& ring:part_surface_geometry(*catalog,part,false)){
            PackedVector2Array points;for(auto point:ring){auto local=rotate(point-position,-number(part,"angle"));points.push_back(Vector2(float(local.x*scale),float(-local.y*scale)));}
            mesh_builder.polygon(points,fill);
            for(int i=0;i<points.size();++i)mesh_builder.line(points[i],points[(i+1)%points.size()],Color(.76,.77,.78),1);
        }
    }
    if(category=="tank"&&!sphere_tank){if(!clad_tank){if(shader_tank){auto surface=p;surface.builder=&body_builder;tank_surface_geometry(surface,def,w,h,tessellation_scale);tank_connectors(p,def,w,h,detail);}else tank_body(p,part,def,w,h,detail,density);if(tank_has_frame(part))tank_frame(p,def,w,h,detail);}}
    else if(category=="crew"){
        vessel_geometry(p,body_builder,w,h);
        if(crew_has_frame(part)){Json frame=def;frame["tankFrameOffsetM"]=number(def,"crewFrameOffsetM",crew_frame_offset(w,h));tank_frame(p,frame,w,h,detail);}
    }else if(shader_ntr){
        if(modules)append_fusion_modules(body_builder,part,def,p,detail,false);
        else if(!shared_ntr&&!clad_tank)for(const auto& t:fusion_hardware?fusion_visual_triangles(def,detail):authored_infrared?posed_infrared_visual_triangles(def,detail,number(part,"infraredAimAngle",infrared_rest_aim(def))):authored_vls?kkv_surface_triangles(vls_visual_geometry(def,vls_render_part,detail,cutaway,0)):authored_rtg?rtg_visual_triangles(def,detail):authored_radar?radar_visual_triangles(def,detail):authored_laser?posed_laser_triangles(def,detail,number(part,"laserAimAngle")):authored_ciws?posed_ciws_triangles(def,detail,number(part,"gunAimAngle")):authored_rcs?rcs_visual_triangles(def,detail):authored_battery?battery_visual_triangles(def,detail):chemical_engine?chemical_engine_visual_triangles(def,detail):ntr_visual_triangles(def,detail)){
            auto metadata=[](const NtrVisualVertex& v){return Color(float(500+v.material*2+std::atan(v.slope)*.125),float(v.axial),float(v.across),float(v.radius));};
            body_builder.triangle(p.point(t[0].point),p.point(t[1].point),p.point(t[2].point),metadata(t[0]),metadata(t[1]),metadata(t[2]));
        }
        if(sphere_tank&&!clad_tank&&tank_has_frame(part))tank_frame(p,def,w,h,detail);
        if(!shared_ntr)view->effect_counts[procedural_counter]=number(view->effect_counts,procedural_counter)+1;
    }else if(category=="engine")engine(p,part,def,w,h,detail);
    else if(def.contains("gunId"))gun(p,part,def,w,h,detail);
    else if(category=="thermal")panels(p,body_builder,part,def,false,detail,mounting_root);
    else if(number(def,"peakPowerW")>0)panels(p,body_builder,part,def,true,detail,mounting_root);
    else if(category=="sensor"||text(def,"controllerKind")=="probe")sensors(p,part,def,w,h,detail);
    else if(def.contains("weaponId")){
        int count=std::clamp(int(number(def,"cellCount",number(part,"cellCount",1))),1,16);double pitch=h/count;
        p.rect(-w/2,-h/2,w,h,rgba(.32,.38,.41),rgba(.63,.69,.72),1);
        for(int i=0;i<count;++i){double y=-h/2+pitch*(i+.5);bool loaded=part.contains("ammoSlots")&&part["ammoSlots"].is_array()&&size_t(i)<part["ammoSlots"].size()?part["ammoSlots"][i].get<bool>():i<number(part,"ammo",count);
            if(cutaway){
                p.rect(-w*.46,y-pitch*.43,w*.92,pitch*.86,rgba(.10,.15,.18),rgba(.56,.66,.70,.8),.8);
                if(loaded){p.rect(-w*.33,y-pitch*.19,w*.61,pitch*.38,rgba(.66,.72,.75),rgba(.84,.89,.91),.8);p.poly({{w*.28,y-pitch*.19},{w*.43,y},{w*.28,y+pitch*.19}},rgba(.45,.53,.57),rgba(.73,.80,.83),.8);p.poly({{-w*.34,y-pitch*.30},{-w*.17,y-pitch*.18},{-w*.17,y+pitch*.18},{-w*.34,y+pitch*.30}},rgba(.39,.46,.49));p.rect(-w*.38,y-pitch*.12,w*.06,pitch*.24,rgba(.07,.10,.12),rgba(.63,.69,.72),.7);p.rect(w*.08,y-pitch*.18,w*.04,pitch*.36,rgba(.77,.65,.31));}
                else if(detail){p.line({-w*.27,y},{w*.27,y},rgba(.43,.51,.55,.65),.8);p.line({0,y-pitch*.20},{0,y+pitch*.20},rgba(.43,.51,.55,.65),.8);}
                // A translucent hatch keeps the bay envelope readable while the
                // actual loaded/empty slot state remains visible underneath.
                p.rect(-w*.46,y-pitch*.43,w*.92,pitch*.86,rgba(.66,.76,.80,.10));
            }else{p.rect(-w*.46,y-pitch*.43,w*.92,pitch*.86,loaded?rgba(.51,.57,.59):rgba(.16,.21,.24),rgba(.69,.75,.77),.8);if(detail){p.line({-w*.08,y-pitch*.38},{-w*.08,y+pitch*.38},rgba(.22,.28,.31),1);p.rect(w*.27,y-pitch*.08,w*.11,pitch*.16,loaded?rgba(.60,.73,.46):rgba(.38,.30,.23));}}
        }
    }else if(category=="rcs"){
        // Generic user-authored RCS retain their own configured valve geometry.
        p.rect(-w*.22,-h*.26,w*.44,h*.52,rgba(.59,.64,.66),rgba(.82,.86,.88),.8);
        if(def.contains("nozzleAngles"))for(const auto& a:def["nozzleAngles"]){double angle=a.get<double>()+PI;Vec2d d{std::cos(angle),std::sin(angle)},n{-d.y,d.x};double r=std::min(w,h)*.15;Vec2d neck=d*(std::min(w,h)*.20),exit=d*(std::min(w,h)*.48);p.poly({neck-n*r*.4,exit-n*r,exit+n*r,neck+n*r*.4},rgba(.36,.43,.48),rgba(.70,.76,.79),.8);}
    }else if(number(def,"capacityWh")>0){
        p.rect(-w/2,-h/2,w,h,rgba(.29,.34,.37),rgba(.56,.61,.63),1);double fraction=std::clamp(number(part,"chargeWh",number(def,"capacityWh"))/number(def,"capacityWh"),0.,1.);
        p.rect(w*.30,-h*.34,w*.08,h*.68,rgba(.11,.17,.12));p.rect(w*.30,-h*.34,w*.08,h*.68*fraction,rgba(.56,.78,.27));if(indicator_visible)p.circle({-w*.33,h*.25},std::min(w,h)*.055,flag(part,"electronicsFailed")?rgba(.36,.16,.15):rgba(.91,.20,.16));
        if(detail){p.line({-w*.37,-h*.32},{w*.15,-h*.32},rgba(.53,.59,.61),.8);p.line({-w*.37,h*.34},{w*.15,h*.34},rgba(.53,.59,.61),.8);}
    }else if(text(def,"generatorKind")=="fission"){
        vessel_geometry(p,body_builder,w,h);
    }else if(def.contains("generatorKind")){
        p.rect(-w*.46,-h*.44,w*.92,h*.88,rgba(.54,.57,.53),rgba(.74,.77,.71),1);if(detail)for(int i=0;i<7;++i){double x=-w*.36+i*w*.12;p.line({x,-h*.37},{x,h*.37},rgba(.27,.34,.32),1.3);}p.circle({},std::min(w,h)*.13,rgba(.21,.26,.24),rgba(.68,.67,.39),1);
    }else if(is_armor_frame(part)){frame_surface(p,armor_builder,*catalog,part,cutaway,frame_rear,frame_rims);
    }else if(collar){
        separation_joint(p,w,h,radial_joint,joint_half,detail);
    }else if(open_truss){
        const Vec2d light=lighting?Vec2d{std::cos(light_bucket),-std::sin(light_bucket)*p.reflection}:Vec2d{-.18,.12};
        truss_structure(p,part,w,h,detail,light,sun,roughness);
    }else if(category=="structure"){
        if(part.contains("plateMaterialId")){int index=armor_surface_index(*catalog,text(part,"plateMaterialId"));armor_face(p,armor_builder,{{-w*.46,-h*.48},{w*.46,-h*.48},{w*.46,h*.48},{-w*.46,h*.48}},index,2,0,w*.92,h*.96);p.rect(-w*.46,-h*.48,w*.92,h*.96,Color(0,0,0,0),rgba(.68,.73,.76),.8);}else p.rect(-w*.46,-h*.48,w*.92,h*.96,hex_color(text(def,"materialColor"),rgba(.52,.56,.59)),rgba(.68,.73,.76),.8);if(detail)for(double sign:{-1.,1.})p.circle({0,sign*h*.42},std::min(.035,w*.15),rgba(.20,.24,.27));
    }
    if(!open_truss&&!is_armor_frame(part)&&part.contains("armor")&&!part["armor"].empty()){
        const bool solid=solid_armor;
        if(solid&&category=="tank"&&tank_has_frame(part))tank_cladding(p,armor_builder,*catalog,part,def,w,h,detail);
        else if(solid&&category=="crew"&&crew_has_frame(part)){Json frame=def;frame["tankFrameOffsetM"]=number(def,"crewFrameOffsetM",crew_frame_offset(w,h));tank_cladding(p,armor_builder,*catalog,part,frame,w,h,detail);}
        else if(solid){const auto& outer=part["armor"].back();int index=armor_surface_index(*catalog,text(outer,"materialId"));
            double offset=number(def,"armorOuterOffsetM");bool side=flag(def,"armorSideOnly");double cap=side?std::min(h*.24,w*.35):0;
            if(side){std::vector<Vec2d> profile={{-w/2+cap,h/2},{w/2-cap,h/2}};if(part.contains("tankShell")&&part["tankShell"].is_array()&&part["tankShell"].size()>=2){profile.clear();for(const auto& q:part["tankShell"])if(profile.size()<128)profile.push_back({number(q,"x"),number(q,"r")});}
                double left=profile.front().x,right=profile.back().x,radius=0;for(auto q:profile)radius=std::max(radius,q.y+offset);
                for(size_t n=1;n<profile.size();++n){auto a=profile[n-1],b=profile[n];armor_face(p,armor_builder,{{a.x,-a.y-offset},{b.x,-b.y-offset},{b.x,b.y+offset},{a.x,a.y+offset}},index,0,(left+right)*.5,right-left,radius*2);}
                armor_ports(p,armor_builder,index,left,right,radius,offset);
            }else armor_face(p,armor_builder,{{-w/2-offset,-h/2-offset},{w/2+offset,-h/2-offset},{w/2+offset,h/2+offset},{-w/2-offset,h/2+offset}},index,2,0,w+2*offset,h+2*offset);
        }
        armor(p,marks,*catalog,part,def,w,h,detail);
    }
    if(detail&&category=="structure"&&!open_truss&&!collar&&!is_armor_frame(part)){
        const int grain=std::clamp(int(w*density*(quality=="ultra"?12:6)),1,64);
        for(int i=1;i<grain;++i){const double x=-w*.39+w*.78*i/grain;p.line({x,-h*.34},{x,h*.34},rgba(.93,.95,.96,.055),.55);}
    }
    if(invariant_light_key&&!mesh_builder.vertices.empty()){
        // Future authored fittings must take the original directional path.
        // No candidate entry has been stored or submitted at this point.
        preserve_directional_light_key=true;render_generic(legacy_composite);preserve_directional_light_key=false;return;
    }
    if(lighting&&!open_truss){
        const double lx=std::cos(light_bucket)*.72,ly=-std::sin(light_bucket)*.72,lz=.69;
        // Resolve normals in the original profile even when each side is
        // submitted separately, so separation cannot recenter the highlight.
        const int half_x=radial_joint?0:joint_half,half_y=radial_joint?joint_half:0;
        const double offset_x=half_x*w*scale*.5,offset_y=half_y*h*scale*.5*p.reflection;
        const double radius_x=w*scale*(half_x?1.:.5),radius_y=h*scale*(half_y?1.10:.55);
        for(int i=0;i<mesh_builder.colors.size();++i){auto at=mesh_builder.vertices[i];double ny=std::clamp((offset_y-double(at.y))/radius_y,-1.,1.)*.8,nx=std::clamp((offset_x+double(at.x))/radius_x,-1.,1.)*.15,nz=std::sqrt(std::max(.02,1-nx*nx-ny*ny));double diffuse=std::max(0.,nx*lx+ny*ly+nz*lz),spec=std::pow(std::max(0.,nx*lx*.45+ny*ly*.45+nz*.94),24*roughness);auto color=mesh_builder.colors[i];
            double gain=(.28+.72*diffuse)*(.20+.80*sun);Color shade(float(std::clamp(color.r*gain+spec*.12/roughness*sun,0.,1.)),float(std::clamp(color.g*gain+spec*.12/roughness*sun,0.,1.)),float(std::clamp(color.b*gain+spec*.12/roughness*sun,0.,1.)),color.a);mesh_builder.colors[i]=shade;}
    }
    if(parent_geometry){
        if(reuse_parent_geometry){verify_fragment_parent_mesh(mesh_builder,parent_geometry->fittings);verify_fragment_parent_mesh(body_builder,parent_geometry->body);verify_fragment_parent_mesh(armor_builder,parent_geometry->armor);verify_fragment_parent_mesh(scars_builder,parent_geometry->marks);}
        else{parent_geometry->fittings=mesh_builder;parent_geometry->body=body_builder;parent_geometry->armor=armor_builder;parent_geometry->marks=scars_builder;}
    }
    }
    if(reuse_parent_geometry){mesh_builder=parent_geometry->fittings;body_builder=parent_geometry->body;armor_builder=parent_geometry->armor;scars_builder=parent_geometry->marks;if(shader_ntr&&!shared_ntr&&!verify_parent_geometry)view->effect_counts[procedural_counter]=number(view->effect_counts,procedural_counter)+1;}
    shadow_prefix_vertices=mesh_builder.vertices.size();if(legacy_composite)legacy_carrier=mesh_builder;overlay=overlay_for(shadow_prefix_vertices);
    mesh_phase("geometryLightingShadowMs");
    if(legacy_composite){if(overlay)append_part_mesh(mesh_builder,overlay->raw);}
    else{fittings_builder=std::move(mesh_builder);mesh_builder=PartMesh{};track_composite_peak(fittings_builder,&fittings_peak);}
    if(!member_truss&&!modules&&flag(part,"breached")&&!part.contains("cppImpactSites")&&span>=12){double r=std::min(w,h)*.10;impact_surface_scar(marks,part,{{"x",0.},{"y",0.},{"kind",text(part,"lastDamageKind","collision")},{"energyJ",number(part,"lastDamageEnergyJ")}},r,detail);}
    const bool shared_fragment_support=fragment&&category=="structure"&&!is_armor_frame(part)&&!legacy_composite&&!shader_panel&&!shader_vessel;
    PartMesh uncut_fragment_fittings;if(shared_fragment_support)uncut_fragment_fittings=fittings_builder;
    if(!is_armor_frame(part)){cut_penetrations(mesh_builder,part,scale,legacy_composite?nullptr:&scars_peak);if(!legacy_composite&&(!reuse_parent_geometry||verify_parent_geometry))cut_penetrations(fittings_builder,part,scale,&fittings_peak);}
    PartPainter scar=marks;scar.reflection=1;
    std::vector<std::pair<size_t,PartMesh>> tank_hot;
    if(!reuse_parent_geometry||verify_parent_geometry){
        if(fusion_engine&&!modules)torn_engine_sections(scar,part,sun);
        // Loose chips get the existing per-fragment fracture faces below.
        if(fusion_clip&&!fragment)fusion_clip->faces(scars_builder,def,p,sun,modules);
        if(!modules&&!is_armor_frame(part)&&(!member_truss||!part.contains("cppTrussDamage"))&&part.contains("cppImpactSites"))for(size_t index=0;index<part.at("cppImpactSites").size();++index){
            const auto& site=part.at("cppImpactSites").at(index);
            if(fusion_hardware&&has_engine_tear(part,site))continue;
            if(category=="tank"&&!sphere_tank&&flag(site,"tankMelt")){
                if(!fragment&&emission_context)tank_hot.emplace_back(index,PartMesh{});
                tank_melt_art(scar,site,fragment||!emission_context?nullptr:&tank_hot.back().second,sun);
                continue;
            }
            double r=std::max(number(site,"radiusM"),1.6/scale);
            impact_surface_scar(scar,part,site,r,detail);
        }
    }
    if(parent_geometry){
        if(reuse_parent_geometry){if(verify_parent_geometry){verify_fragment_parent_mesh(fittings_builder,parent_geometry->cut_fittings);verify_fragment_parent_mesh(scars_builder,parent_geometry->full_marks);}fittings_builder=parent_geometry->cut_fittings;scars_builder=parent_geometry->full_marks;fittings_peak=std::max(fittings_peak,parent_geometry->fittings_peak);}
        else{parent_geometry->cut_fittings=fittings_builder;parent_geometry->full_marks=scars_builder;parent_geometry->fittings_peak=fittings_peak;}
    }
    if(flag(part,"cppArmorWreck")){
        // Split and darken the carrier itself. A shallow, asymmetric fold ends
        // in a ripped seam at the last wound; no new world body or sprite.
        const double unit=std::min(w,h);
        double x=category=="crew"?-.09*w:.12*w,sign=category=="crew"?-1.:1.;
        if(part.contains("cppImpactSites")&&!part.at("cppImpactSites").empty()){
            const auto& last=part.at("cppImpactSites").back();
            x=std::clamp(number(last,"x"),-.28*w,.28*w);sign=number(last,"y")<0?-1.:1.;
        }
        uint32_t seed=2166136261u;
        for(unsigned char c:text(part,"id"))seed=(seed^c)*16777619u;
        auto noise=[&](){seed=seed*1664525u+1013904223u;return double(seed>>8)/16777216.;};
        const double skew=.15*(noise()-.5),reach=.72+.5*noise(),breadth=.72+.38*noise();
        const auto fold=[&](Vec2d q){return Vec2d{x+unit*(q.x*breadth+skew*q.y),sign*(h*.5+unit*q.y*reach)};};
        std::vector<Vector2> rip;
        for(Vec2d q:std::array<Vec2d,7>{{{-.16,.03},{-.124,-.112},{-.047,-.204},{.032,-.232},{.119,-.182},{.151,-.072},{.15,.03}}})rip.push_back(scar.point(fold(q)));
        for(auto* carrier:{&body_builder,&fittings_builder,&mesh_builder,&armor_builder})cut_visual_opening(*carrier,rip);
        for(double side:{-1.,1.}){
            Vec2d a=fold({.032,-.232});
            double u=.032,v=-.232;
            for(int k=1;k<=9;++k){
                u+=side*(.065*noise()-.011);v-=.010+.028*noise();
                Vec2d b=fold({u,v});
                scar.line(a,b,Color(.03,.028,.023,.87),std::max(.65,scale*unit*.009*(10-k)/9));
                const Vec2d glint{.003*unit,0};
                scar.line(a+glint,b+glint,Color(.82,.79,.73,.52),std::max(.42,scale*unit*.002));
                a=b;
            }
        }
        // Vary the roll and exposure of the lip around the torn perimeter.
        for(size_t i=1;i<rip.size();++i){
            const Vector2 from=rip[i-1],to=rip[i],tangent=(to-from).normalized();
            const Vector2 outside=Vector2(-tangent.y,tangent.x)*float(sign);
            Vector2 last=from;
            for(int k=1;k<=7;++k){
                const auto at=from.lerp(to,float(k)/7.f);
                const auto next=at+outside*float(k==7?0.:noise()*unit*scale*.023);
                const double c=.25+.53*noise();
                scars_builder.line(last,next,Color(.04,.038,.032,.6),std::max(.9,unit*scale*(.044+.045*noise())));
                scars_builder.line(last,next,Color(c,c*.98,c*.92,.88),std::max(.65,unit*scale*(.004+.007*noise())));
                last=next;
            }
        }
    }
    mesh_phase("puncturesAndScarsMs");
    PartMesh emissive,local_emissive;Ref<ArrayMesh> emission_mesh,local_emission_mesh;
    if(body_mask_needed||local_mask_needed){++generic_emission_builds;PartPainter ep{&emissive,{},1,0,scale,flag(part,"mirrored")?-1.:1.,0};
    if(def.contains("gunId")){
        auto barrel=ep;barrel.builder=&local_emissive;
        if(authored_ciws){for(const auto& t:posed_ciws_barrel_triangles(def,false,number(part,"gunAimAngle"))){local_emissive.triangle(barrel.point(t[0].point),barrel.point(t[1].point),barrel.point(t[2].point),Color(1,1,1),Color(1,1,1),Color(1,1,1));}}
        else gun_barrel(barrel,part,w,h,detail);
        cut_penetrations(local_emissive,part,scale);clip_fragment_mesh(local_emissive,part,scale);
    }
    if(shader_panel)panels(ep,emissive,part,def,number(def,"peakPowerW")>0,detail,mounting_root);
    else if(shader_vessel)vessel_geometry(ep,emissive,w,h);
    else if(modules)append_fusion_modules(emissive,part,def,ep,false,true);
    else if(shader_ntr){if(!shared_ntr&&(view->context=="flight"||view->context=="laboratory_scene"))for(const auto& t:fusion_hardware?fusion_visual_triangles(def,false):authored_infrared?posed_infrared_visual_triangles(def,false,number(part,"infraredAimAngle",infrared_rest_aim(def))):authored_vls?kkv_surface_triangles(vls_visual_geometry(def,vls_render_part,false,cutaway,0)):authored_rtg?rtg_visual_triangles(def,false):authored_radar?radar_visual_triangles(def,false):authored_laser?posed_laser_triangles(def,false,number(part,"laserAimAngle"),true):authored_ciws?posed_ciws_triangles(def,false,number(part,"gunAimAngle")):authored_rcs?rcs_visual_triangles(def,false):authored_battery?battery_visual_triangles(def,false):chemical_engine?chemical_engine_visual_triangles(def,false):ntr_visual_triangles(def,false))emissive.triangle(ep.point(t[0].point),ep.point(t[1].point),ep.point(t[2].point),Color(1,1,1),Color(1,1,1),Color(1,1,1));}
    else if(def.contains("gunId"))gun(ep,part,def,w,h,detail);
    else if(category=="engine")ep.poly({{-w/2,-h*.46},{-w*.04,-h*.12},{w*.5,-h*.34},{w*.5,h*.34},{-w*.04,h*.12},{-w/2,h*.46}},Color(1,1,1));
    else{auto rings=part_surface_geometry(*catalog,part);for(const auto& ring:rings){std::vector<Vec2d> local;for(auto at:ring)local.push_back(rotate(at-Vec2d{number(part,"x"),number(part,"y")},-number(part,"angle")));auto mask=ep;mask.reflection=1;mask.poly(local,Color(1,1,1));}}
    cut_penetrations(emissive,part,scale);clip_fragment_mesh(emissive,part,scale);
    if(fusion_clip&&!modules)fusion_clip->clip(emissive);
    if(def.contains("gunId")){
        // Keep both original candidates for the exact disjoint partition, even
        // if only one of the two channels currently emits visible light.
        if(!authored_ciws){auto surfaces=partition_weapon_thermal_surfaces(emissive,local_emissive);emissive=std::move(surfaces.body);local_emissive=std::move(surfaces.local);}
        if(local_mask_needed)local_emission_mesh=local_emissive.finish();
    }
    if(body_mask_needed){PackedVector2Array emission_uv,emission_optical;if(shader_panel)emission_uv=panel_surface_uv(emissive,part,def,scale,ep.reflection,1,true);else if(shader_vessel)emission_uv=vessel_surface_uv(emissive,part,def,w,h,scale,ep.reflection,1,true,&emission_optical);emission_mesh=emissive.finish(emission_uv,emission_optical,shader_vessel?Vector2(float(w),float(h)):Vector2());}
    }else ++generic_emission_skips;
    mesh_phase("thermalGeometryMs");
    if(fragment&&part.contains("cppFragmentVariationSeed")&&flag(preferences,"fragmentVariation",true)){
        // New fracture faces are per-instance marks, added after immutable
        // parent reuse. The existing carrier/holes/alpha-mask path below clips
        // them to actual material; physical clips, UVs and artwork stay intact.
        view->effect_counts["randomFractureFacetBuilds"]=number(view->effect_counts,"randomFractureFacetBuilds")+paint_fragment_fracture_faces(marks,part,def,catalog->materials);
    }
    // Intersect each damage decal with its actual carrier before the fracture
    // mask. Alpha-masked surfaces reuse the thermal pass's coverage-only UVs:
    // its tint is the scar color here, not a newly invented emission source.
    PartMesh clipped_scars;MaskedSurfaceMarks masked_scars;
    const auto original_scar_bounds=mark_bounds(scars_builder);
    prune_fragment_marks(scars_builder,part,scale);
    if(modules){
        // These marks are cut against the surviving disjoint module faces
        // below. A second Clipper union of the entire PBR mesh is redundant.
        clipped_scars=std::move(scars_builder);
        if(fragment)clip_fragment_mesh(clipped_scars,part,scale,nullptr,true);
    }else if(!scars_builder.vertices.empty()){
        bool shared_clipped=false;
        if(shared_fragment_support)shared_clipped=clip_fragment_surface_marks(scars_builder,{&uncut_fragment_fittings,&body_builder,&armor_builder},&body_builder,part,scale,original_scar_bounds,clipped_scars);
        if(!shared_clipped){
            if(legacy_composite&&!is_armor_frame(part))cut_penetrations(legacy_carrier,part,scale);
            const auto* fittings=legacy_composite?&legacy_carrier:&fittings_builder;
            if(shader_panel||shader_vessel){moonflight::visual::ShadowRegion covered;clipped_scars=clip_surface_marks(scars_builder,{fittings,&armor_builder},nullptr,&covered,&original_scar_bounds);masked_scars=project_surface_marks(scars_builder,body_builder);exclude_covered_marks(masked_scars,covered);}
            else clipped_scars=clip_surface_marks(scars_builder,{fittings,&body_builder,&armor_builder},&body_builder,nullptr,&original_scar_bounds);
            for(auto* marks_mesh:{&clipped_scars,&masked_scars.marks,&masked_scars.metadata}){cut_penetrations(*marks_mesh,part,scale,nullptr,true);clip_fragment_mesh(*marks_mesh,part,scale,nullptr,true);}
        }
    }
    PackedVector2Array scar_uv,scar_optical;
    if(!masked_scars.marks.vertices.empty()){
        if(shader_panel)scar_uv=panel_surface_uv(masked_scars.metadata,part,def,scale,p.reflection,1,true,&scar_optical,mounting_root);
        else scar_uv=vessel_surface_uv(masked_scars.metadata,part,def,w,h,scale,p.reflection,1,true,&scar_optical);
    }
    auto masked_scar_mesh=masked_scars.marks.finish(scar_uv,scar_optical,shader_vessel?Vector2(float(w),float(h)):Vector2());
    mesh_phase("scarClippingAndUploadMs");
    if(!fusion_section&&!fragment&&!flag(part,"enabled",true)&&category=="engine"){p.line({-w*.25,-h*.25},{w*.25,h*.25},rgba(.93,.53,.43),1.5);}
    clip_fragment_mesh(mesh_builder,part,scale,legacy_composite?nullptr:&scars_peak);if(!legacy_composite)clip_fragment_mesh(fittings_builder,part,scale,&fittings_peak);
    // Keep shader body triangles independent of fittings and marks. Coordinates
    // are reconstructed after clipping, so holes and real shard silhouettes keep
    // the identical continuous material instead of restarting UV on each piece.
    CachedPartMesh entry;
    for(auto& [index,hot]:tank_hot){
        const auto* fittings=legacy_composite?&legacy_carrier:&fittings_builder;
        auto trimmed=clip_surface_marks(hot,{fittings,&body_builder,&armor_builder},&body_builder);
        cut_penetrations(trimmed,part,scale,nullptr,true);
        entry.rim_bytes+=trimmed.vertices.size()*sizeof(float)*14;
        entry.tank_rims.emplace_back(index,trimmed.finish());
    }
    if(!reuse_parent_geometry||verify_parent_geometry)cut_penetrations(body_builder,part,scale);
    PartMesh interior;
    interior.vertex_limit=PartMesh::max_vertices*5;
    if(inspect_sphere){
        auto frame_painter=p;
        frame_painter.builder=&interior;
        pressure_frame::build(frame_painter,{},Vec2d{w*.5,h*.5},.38+.62*sun,detail,part,0);
        body_builder=PartMesh{};
    }else if(modules&&!fragment&&part.contains("cppSectionDamage")){
        // The pressure renderer groups molten rims by time. Give it stable
        // section slots for this mesh, then read the live time on submission.
        // A laser dwelling on a fixed aperture only changes its glow.
        const auto& zones=part.at("cppSectionDamage");
        Json pressure=Json::object();
        for(size_t i=0;i<zones.size();++i){
            if(text(zones[i],"section")!="vessel"||!flag(zones[i],"penetrated"))continue;
            auto& list=pressure["cppSectionDamage"];
            list.push_back(zones[i]);
            list.back()["lastMeltS"]=double(i);
        }
        if(!pressure.empty())torn_pressure_shell(p,body_builder,interior,clipped_scars,pressure,sun,detail,entry,fusion_clip.get());
    }else if((fusion_engine||sphere_tank)&&part.contains("cppSectionDamage"))
        torn_pressure_shell(p,body_builder,interior,clipped_scars,part,sun,detail,entry,fusion_clip.get());
    if(fusion_clip){
        if(!modules&&(!reuse_parent_geometry||verify_parent_geometry))fusion_clip->clip(body_builder);
        for(auto* layer:{&interior,&clipped_scars,&mesh_builder,&fittings_builder,&armor_builder})
            fusion_clip->clip(*layer);
    }
    if(parent_geometry){if(reuse_parent_geometry){if(verify_parent_geometry)verify_fragment_parent_mesh(body_builder,parent_geometry->cut_body);body_builder=parent_geometry->cut_body;}else parent_geometry->cut_body=body_builder;}
    clip_fragment_mesh(body_builder,part,scale);
    float brightness=float((1-(1-health)*.55)*(.20+.80*sun));
    PackedVector2Array body_uv,ntr_optical;
    if(shader_ntr){for(auto& color:body_builder.colors){body_uv.push_back({color.r,color.g});ntr_optical.push_back({color.b,color.a});color=Color(brightness,1,1,1);}}
    else if(shader_vessel)body_uv=vessel_surface_uv(body_builder,part,def,w,h,scale,p.reflection,brightness,false,&ntr_optical);
    else if(shader_panel)body_uv=panel_surface_uv(body_builder,part,def,scale,p.reflection,brightness,false,&ntr_optical,mounting_root);
    else {for(int64_t i=0;i<body_builder.colors.size();++i)body_builder.colors[i]=Color(brightness,1,1,1);body_uv=tank_surface_uv(body_builder,part,def,w,h,scale,p.reflection,&ntr_optical);}
    auto body_mesh=body_builder.finish(body_uv,ntr_optical,(category=="tank"||shader_vessel)?Vector2(float(w),float(h)):Vector2());
    if(!is_armor_frame(part)&&(!reuse_parent_geometry||verify_parent_geometry))cut_penetrations(armor_builder,part,scale);
    if(parent_geometry){if(reuse_parent_geometry){if(verify_parent_geometry)verify_fragment_parent_mesh(armor_builder,parent_geometry->cut_armor);armor_builder=parent_geometry->cut_armor;}else parent_geometry->cut_armor=armor_builder;}
    clip_fragment_mesh(armor_builder,part,scale);
    PackedVector2Array frame_optical,frame_shape;auto armor_uv=armor_surface_uv(armor_builder,scale,p.reflection,brightness*(frame_rear?.34f:1.f),is_armor_frame(part)?&part:nullptr,&frame_optical,&frame_shape);auto armor_mesh=armor_builder.finish(armor_uv,frame_optical,Vector2(),frame_shape);
    mesh_phase("surfaceClippingAndUploadMs");
    if(member_truss&&(mesh_builder.rejected||fittings_builder.rejected)){
        // The receiver may have its own budget, but no truss may become an
        // opaque bounding box. Preserve any independent fragment mask.
        mesh_builder=PartMesh{};
        auto* carrier=legacy_composite?&mesh_builder:&fittings_builder;
        if(legacy_composite||carrier->rejected){
            *carrier=PartMesh{};
            auto steel=p;
            steel.builder=carrier;
            const Vec2d light=lighting?Vec2d{std::cos(light_bucket),-std::sin(light_bucket)*p.reflection}:Vec2d{-.18,.12};
            compact_truss(steel,truss_active_spans(part,w,h),light,sun);
            clip_fragment_mesh(*carrier,part,scale);
        }
    }else if(mesh_builder.rejected&&!fusion_section){
        // A visible bounded placeholder is preferable to uploading an incomplete
        // or nonfinite surface. Reuse it through the same cache on later draws.
        mesh_builder=PartMesh{};
        PackedVector2Array box;box.push_back({float(-w*scale/2),float(-h*scale/2)});box.push_back({float(w*scale/2),float(-h*scale/2)});box.push_back({float(w*scale/2),float(h*scale/2)});box.push_back({float(-w*scale/2),float(h*scale/2)});
        mesh_builder.polygon(box,Color(.55,.20,.18));
        if(!has_meta("part_mesh_budget_warning")){set_meta("part_mesh_budget_warning",true);show_message(String::utf8("部件预览超过绘制限制或包含无效坐标，已显示简化占位图。"));}
    }
    if(parent_geometry&&!reuse_parent_geometry)store_fragment_parent_geometry(parent_geometry_key,parent_geometry);
    if(is_armor_frame(part)&&!frame_rear&&!cutaway&&!fragment)
        plate_fracture_art(entry,p,armor_builder,part,sun,frame_rims);
    if(!frame_rear&&!(cutaway&&is_armor_frame(part))&&part.contains("decals"))
        entry.decals=build_part_decals(*catalog,part,cutaway,scale);
    entry.mesh=legacy_composite?mesh_builder.finish():fittings_builder.finish();entry.scars=clipped_scars.finish();entry.masked_scars=masked_scar_mesh;entry.annotations=legacy_composite?Ref<ArrayMesh>():mesh_builder.finish();
    entry.interior=interior.finish();
    entry.emission=emission_mesh;entry.local_emission=local_emission_mesh;entry.body=body_mesh;entry.armor=armor_mesh;entry.shadow_prefix_vertices=shadow_prefix_vertices;
    entry.composite_peak_vertices=legacy_composite?0:fittings_peak+scars_peak;
    if(fragment&&entry.mesh.is_null()&&entry.scars.is_null()&&entry.masked_scars.is_null()&&entry.annotations.is_null()&&entry.body.is_null()&&entry.armor.is_null())entry.fragment_void=prove_fragment_artwork_void(part,def,scale);
    submit_cached(entry,legacy_composite?std::shared_ptr<CachedShadowOverlay>():overlay);
    // Conservative CPU/GPU accounting includes both static ordered layers.
    entry.bytes=entry.rim_bytes+size_t(interior.vertices.size()+fittings_builder.vertices.size()+mesh_builder.vertices.size()+emissive.vertices.size()+local_emissive.vertices.size()+clipped_scars.vertices.size())*7*sizeof(float)*2+size_t(body_builder.vertices.size()+armor_builder.vertices.size()+masked_scars.marks.vertices.size())*9*sizeof(float)*2+size_t(frame_optical.size()*(frame_shape.is_empty()?2:4)+scar_optical.size()*(shader_vessel?4:2)+(shader_vessel?emissive.vertices.size()*4:0)+ntr_optical.size()*((category=="tank"||shader_vessel)?4:2))*sizeof(float)*2+key.size()+2048;
    if(modules&&!fragment)entry.bytes+=module_mark_limit*7*sizeof(float)*2+4096;
    for(const auto& layer:entry.decals)entry.bytes+=layer.bytes;
    while(!material_cache.empty()&&(material_cache.size()>=entry_limit||entry.bytes>byte_limit-material_bytes)){
        auto oldest=std::min_element(material_cache.begin(),material_cache.end(),[](const auto& a,const auto& b){return a.second.used<b.second.used;});material_bytes-=oldest->second.bytes;material_cache.erase(oldest);if(fragment)++fragment_material_evictions;if(runtime_material)++runtime_mesh_evictions;
    }
    if(entry.bytes<=byte_limit){material_bytes+=entry.bytes;if(fragment)fragment_material_peak_bytes=std::max(fragment_material_peak_bytes,material_bytes);if(runtime_material)runtime_mesh_cache_peak=std::max(runtime_mesh_cache_peak,material_bytes);entry.used=++mesh_use_serial;material_cache.emplace(std::move(key),std::move(entry));}
    mesh_phase("submissionAndCacheMs");
    if(profile_mesh){const double elapsed=(Time::get_singleton()->get_ticks_usec()-mesh_started)/1000.;if(elapsed>25.)probe_event("slow_part_mesh",{{"milliseconds",elapsed},{"phases",mesh_phases},{"fragment",fragment},{"typeId",text(part,"typeId")},{"part",part},{"renderScale",render_scale},{"meshScale",scale},{"detail",detail},{"legacyComposite",legacy_composite},{"bodyVertices",body_builder.vertices.size()},{"fittingsVertices",fittings_builder.vertices.size()},{"scarVertices",clipped_scars.vertices.size()},{"emissionVertices",emissive.vertices.size()}});}

    };
    render_generic(false);
}
}
