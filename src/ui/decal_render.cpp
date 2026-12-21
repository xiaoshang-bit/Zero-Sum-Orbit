#include "decal_render.hpp"
#include "assembly_draw_cache.hpp"
#include "core/decals.hpp"
#include "decal_assets.hpp"
#include "frame_visual_geometry.hpp"
#include "part_view.hpp"
#include "shadow_union_backend.hpp"
#include "tank_surface_shader.hpp"
#include <godot_cpp/variant/packed_float32_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <godot_cpp/variant/packed_vector3_array.hpp>

using namespace moonflight;
namespace godot {
namespace {
using namespace moonflight::visual;

// The material mesh already uses screen-oriented local pixels. Fracture masks
// and hit coordinates include the part reflection, while artwork does not.
struct DecalSpace {
    double scale,reflection;
    ShadowPoint pixel(Vec2d p) const {return {float(p.x*scale),float(-p.y*reflection*scale)};}
    Vec2d local(ShadowPoint p) const {return {p.x/scale,-p.y*reflection/scale};}
    ShadowRing ring(const std::vector<Vec2d>& contour) const {
        ShadowRing result;
        result.reserve(contour.size());
        for(auto p:contour)result.push_back(pixel(p));
        return result;
    }
};

bool decal_region(const Catalog& catalog,const Json& part,bool cutaway,DecalSpace space,ShadowRegion& region,const Json* applied=nullptr){
    std::vector<ShadowRing> surfaces,holes;
    float bound=1;
    // Project the intact outer skin first. The renderer cuts jagged openings
    // from it below, whereas simulation profiles omit a whole axial interval.
    Json intact;
    if(!cutaway&&is_armor_frame(part)&&part.contains("frameDamage")){
        intact=part;
        intact.erase("frameDamage");
    }
    auto contours=decal_surfaces(catalog,intact.is_null()?part:intact,cutaway);
    if(is_armor_frame(part)&&(flag(part,"frameTornLeft")||flag(part,"frameTornRight"))){
        const auto profile=armor_frame_profile(part);
        const auto bounds=frame_material_bounds(part);
        for(auto& contour:contours)frame_visual_torn_edge(contour,part,profile,bounds.right-bounds.left);
    }
    for(const auto& contour:contours){
        if(contour.size()<3)continue;
        surfaces.push_back(space.ring(contour));
        for(auto p:surfaces.back())bound=std::max({bound,std::abs(p.x)+1.f,std::abs(p.y)+1.f});
    }
    ShadowGeometryFailure error;
    if(surfaces.empty()||!shadow_union(surfaces,region,error))return false;
    const DecalSpace damage{space.scale,1.};
    ShadowRing clip;
    if(part.contains("cppFragmentClip")){
        for(const auto& p:part["cppFragmentClip"])clip.push_back(damage.pixel({number(p,"x"),number(p,"y")}));
        if(clip.size()<3)return false;
    }
    if(is_armor_frame(part)){
        if(!cutaway&&part.contains("armor")){
            const auto& layers=part["armor"];
            for(int i=int(layers.size())-1;i>=0;--i){
                if(number(layers[i],"thicknessMm")<=0)continue;
                // Installed artwork cannot be affected by a hole outside
                // every rotated decal. Preview still needs the entire surface.
                struct Bounds {double left,right,bottom,top;};
                std::vector<Bounds> ink;
                if(applied){
                    const double radius=decal_radius(catalog,part);
                    for(const auto& decal:*applied){
                        const double x=number(decal,"x"),y=number(decal,"y"),a=number(decal,"angle");
                        const double w=number(decal,"width"),h=number(decal,"height");
                        const double c=std::abs(std::cos(a)),s=std::abs(std::sin(a));
                        const double dx=(w*c+h*s)*.5,dy=(h*c+w*s)*.5;
                        const double arc=decal_arc(y,radius);
                        ink.push_back({x-dx,x+dx,radius>0?decal_project(arc-dy,radius):y-dy,
                                                  radius>0?decal_project(arc+dy,radius):y+dy});
                    }
                }
                const double pad=.002/space.scale;
                for(const auto& opening:frame_visual_openings(part,i)){
                    if(applied&&!opening.empty()){
                        auto a=opening.front(),b=a;
                        for(auto v:opening){
                            a.x=std::min(a.x,v.x);a.y=std::min(a.y,v.y);
                            b.x=std::max(b.x,v.x);b.y=std::max(b.y,v.y);
                        }
                        if(std::none_of(ink.begin(),ink.end(),[&](const Bounds& d){
                            return a.x<=d.right+pad&&b.x>=d.left-pad&&a.y<=d.top+pad&&b.y>=d.bottom-pad;
                        }))continue;
                    }
                    holes.push_back(space.ring(opening));
                }
                break;
            }
        }
    }else if(part.contains("cppImpactSites")){
        // Match the shell cut exactly, even for subpixel thermal holes.
        for(const auto& hit:part["cppImpactSites"]){
            if(holes.size()==12)break;
            if(!flag(hit,"penetrated"))continue;
            const auto center=damage.pixel({number(hit,"x"),number(hit,"y")});
            const double radius=std::max(flag(hit,"tankMelt")?0.:1.6,number(hit,"radiusM")*space.scale);
            auto& opening=holes.emplace_back();
            for(int i=0;i<12;++i){
                const double a=i*2*PI/12;
                opening.push_back({center.x+float(radius*std::cos(a)),center.y+float(radius*std::sin(a))});
            }
        }
    }
    if(clip.empty()&&holes.empty())return true;
    if(clip.empty())clip={{-bound,-bound},{bound,-bound},{bound,bound},{-bound,bound}};
    // The shared clipper accepts 144 opening vertices per pass. Frames may
    // have more than twelve openings, so subtract additional ones in batches.
    size_t next=0;
    do{
        size_t vertices=0;
        std::vector<ShadowRing> batch;
        while(next<holes.size()&&vertices+holes[next].size()<=144){
            vertices+=holes[next].size();
            batch.push_back(std::move(holes[next++]));
        }
        if(batch.empty()&&next<holes.size())return false;
        ShadowRegion clipped;
        if(!shadow_fragment_region(region,clip,batch,clipped,error)||clipped.contours.empty())return false;
        region=std::move(clipped);
    }while(next<holes.size());
    return true;
}

// These dimensions belong to the intact source even for a tiny shard.
// They match the normals in the tank and pressure-vessel surface programs.
struct DecalProjection {
    double radius=0,cap=0,straight=0;
    std::unique_ptr<FrameMaterialMapping> frame;
    int layer=-1;
    DecalProjection(const Catalog& catalog,const Json& part,bool cutaway):radius(decal_radius(catalog,part)){
        if(radius>0){
            const auto& def=catalog.definition(part);
            const double w=number(def,"width"),h=number(def,"height");
            if(text(def,"category")=="crew"){
                const double length=std::max(.10,w/h)*1014.,neck=std::min(36.,length*.08);
                cap=std::clamp((length-2*neck)*.4,1.,253.)*h/1014.;
                straight=(length*.5-31.)*h/1014.-cap;
            }else if(text(def,"shape")=="capsule"){
                const double length=w-2*std::min(h*.036,w*.045);
                cap=std::min(h*.24,length*.45);
                straight=length*.5-cap;
            }
        }else if(!cutaway&&is_armor_frame(part)&&part.contains("armor")){
            const auto& layers=part["armor"];
            for(int i=int(layers.size())-1;i>=0;--i)if(number(layers[i],"thicknessMm")>0){
                frame=std::make_unique<FrameMaterialMapping>(part);
                layer=i;
                break;
            }
        }
    }
};

enum class DecalPass {Surface,PreviewOutside};
void append_decal(PartDecalLayers& result,const Json& decal,const ShadowRegion& region,DecalSpace space,
                  const DecalProjection& surface,DecalPass pass=DecalPass::Surface){
    const auto id=text(decal,"id");
    const Vec2d center{number(decal,"x"),number(decal,"y")};
    const double w=number(decal,"width"),h=number(decal,"height"),angle=number(decal,"angle");
    const bool outside=pass==DecalPass::PreviewOutside;
    const float opacity=float(std::clamp(number(decal,"opacity",1),0.,1.))*(outside?.38f:1.f);
    if(id.empty()||!(w>0&&h>0&&opacity>0)||!std::isfinite(w+h+angle+center.x+center.y))return;
    ShadowRing quad;
    const double r=surface.radius,arc=decal_arc(center.y,r);
    const bool curved=r>0,frame=surface.frame&&!outside;
    if(curved){
        // The inverse projection in the shader clips the rotated edges exactly.
        // Use its tight axis-aligned bounds so it only shades the local patch.
        const double c=std::abs(std::cos(angle)),s=std::abs(std::sin(angle));
        const double dx=(w*c+h*s)*.5,dy=(h*c+w*s)*.5;
        const double lo=decal_project(arc-dy,r),hi=decal_project(arc+dy,r);
        quad={space.pixel({center.x-dx,lo}),space.pixel({center.x+dx,lo}),
              space.pixel({center.x+dx,hi}),space.pixel({center.x-dx,hi})};
    }else for(Vec2d p:{Vec2d{-w,-h},Vec2d{w,-h},Vec2d{w,h},Vec2d{-w,h}})quad.push_back(space.pixel(center+rotate(p*.5,angle)));
    ShadowGeometryFailure error;
    std::vector<ShadowTriangle> triangles;
    const bool clipped=outside?shadow_subtract_triangles(quad,region,65535,triangles,error)
                              :shadow_intersection_triangles(region,quad,65535,triangles,error,true);
    if(!clipped||triangles.empty())return;

    // Always invert the original projection. Re-normalizing to the surviving
    // bounds here would stamp a complete copy of the image on every shard.
    const auto count=int64_t(triangles.size()*3);
    PackedVector3Array vertices;
    PackedVector2Array uvs;
    PackedFloat32Array shape,projection;
    if(curved||frame){shape.resize(count*4);projection.resize(count*4);}
    auto* metric=(curved||frame)?shape.ptrw():nullptr;
    auto* axis=(curved||frame)?projection.ptrw():nullptr;
    vertices.resize(count);
    uvs.resize(count);
    auto* positions=vertices.ptrw();
    auto* texcoords=uvs.ptrw();
    const double flip=flag(decal,"mirrored")?-1.:1.;
    const auto transverse=rotate({0,r},-angle);
    for(const auto& triangle:triangles)for(auto p:triangle){
        const auto local=space.local(p);
        const auto q=rotate({local.x-center.x,curved?-arc:local.y-center.y},-angle);
        *positions++=Vector3(p.x,p.y,0);
        *texcoords++=Vector2(float(.5+q.x/w),float(.5-flip*q.y/h));
        if(curved||frame){
            if(frame){
                const double radius=surface.frame->surface_radius(surface.layer,local.x,local.y<0?-1:1);
                *metric++=float(local.y);*metric++=float(std::max(radius,1e-6));
                *metric++=-1.f;*metric++=1.f;
            }else{
                *metric++=float(local.y/r);
                *metric++=surface.cap>0?float(local.x/surface.cap):0.f;
                *metric++=surface.cap>0?float(std::max(0.,surface.straight/surface.cap)):0.f;
                *metric++=outside?0.f:surface.cap>0?float(r/surface.cap):1.f;
            }
            *axis++=float(transverse.x/w);*axis++=float(-flip*transverse.y/h);
            *axis++=0.f;*axis++=-2.f;
        }
    }
    Array arrays;
    arrays.resize(Mesh::ARRAY_MAX);
    arrays[Mesh::ARRAY_VERTEX]=vertices;
    arrays[Mesh::ARRAY_TEX_UV]=uvs;
    BitField<Mesh::ArrayFormat> flags(0);
    if(curved||frame){
        arrays[Mesh::ARRAY_CUSTOM0]=shape;
        arrays[Mesh::ARRAY_CUSTOM1]=projection;
        flags=BitField<Mesh::ArrayFormat>(uint64_t(Mesh::ARRAY_FORMAT_CUSTOM0)|uint64_t(Mesh::ARRAY_FORMAT_CUSTOM1)|
            (uint64_t(Mesh::ARRAY_CUSTOM_RGBA_FLOAT)<<Mesh::ARRAY_FORMAT_CUSTOM0_SHIFT)|
            (uint64_t(Mesh::ARRAY_CUSTOM_RGBA_FLOAT)<<Mesh::ARRAY_FORMAT_CUSTOM1_SHIFT));
    }
    Ref<ArrayMesh> mesh;
    mesh.instantiate();
    mesh->add_surface_from_arrays(Mesh::PRIMITIVE_TRIANGLES,arrays,Array(),Dictionary(),flags);
    result.push_back({mesh,id,opacity,size_t(count)*(curved||frame?13:5)*sizeof(float)*2+id.size()+2048,space.scale*std::max(w,h)});
}

bool submit_layers(MoonFlightApp* app,MoonFlightCanvas* view,const PartDecalLayers& layers,
                   const Transform2D& pose,float brightness,float opacity,const char* counter){
    size_t drawn=0;
    for(const auto& layer:layers){
        const auto texture=decal_texture(app,layer.id,layer.pixel_extent*pose[0].length());
        if(texture.is_null())continue;
        // The assembly recorder currently only stores untextured mesh draws.
        if(!drawn)assembly_mesh_capture_nonmesh(view);
        view->part_visual_meshes.push_back(layer.mesh);
        view->draw_mesh(layer.mesh,texture,pose,Color(brightness,brightness,brightness,opacity*layer.opacity));
        ++drawn;
    }
    if(drawn)view->effect_counts[counter]=number(view->effect_counts,counter)+drawn;
    return drawn>0;
}
}

PartDecalLayers build_part_decals(const Catalog& catalog,const Json& part,bool cutaway,double scale){
    PartDecalLayers layers;
    const auto decals=part.find("decals");
    if(decals==part.end()||!decals->is_array()||decals->empty()||!(scale>0))return layers;
    const DecalSpace space{scale,flag(part,"mirrored")?-1.:1.};
    ShadowRegion region;
    if(!decal_region(catalog,part,cutaway,space,region,&*decals))return layers;
    const DecalProjection surface(catalog,part,cutaway);
    const auto count=std::min(decals->size(),MAX_PART_DECALS);
    for(size_t i=0;i<count;++i)append_decal(layers,(*decals)[i],region,space,surface);
    return layers;
}

bool draw_part_decals(MoonFlightApp* app,MoonFlightCanvas* view,const PartDecalLayers& layers,
                      const Transform2D& pose,float brightness,float opacity,bool fragment){
    return submit_layers(app,view,layers,pose,brightness,opacity,fragment?"fragmentDecalDraws":"decalSurfaceDraws");
}

bool draw_part_decal_preview(MoonFlightApp* app,MoonFlightCanvas* view,const Json& part,
                             const Json& decal,Vec2d ship_center,double scale,double ship_angle){
    if(!app||!app->catalog||!view||!(scale>0))return false;
    const DecalSpace space{scale,flag(part,"mirrored")?-1.:1.};
    ShadowRegion region;
    const bool cutaway=part_view_cutaway(*app,view,part);
    if(cutaway&&is_armor_frame(part))return false;
    if(!decal_region(*app->catalog,part,cutaway,space,region))return false;
    const DecalProjection surface(*app->catalog,part,cutaway);
    if(surface.radius>0||surface.frame){
        const auto material=tank_surface_canvas_shader();
        if(view->get_material().ptr()!=material.ptr())view->set_material(material);
    }
    PartDecalLayers layers;
    append_decal(layers,decal,region,space,surface);
    // A disjoint complement keeps the configured surface alpha unchanged,
    // including when the projection straddles an opening in the hull.
    append_decal(layers,decal,region,space,surface,DecalPass::PreviewOutside);
    const auto offset=rotate({number(part,"x"),number(part,"y")},ship_angle);
    const Vector2 center(float(ship_center.x+offset.x*scale),float(ship_center.y-offset.y*scale));
    const Transform2D pose(float(-ship_angle-number(part,"angle")),center);
    return submit_layers(app,view,layers,pose,1,1,"decalPreviewDraws");
}
}
