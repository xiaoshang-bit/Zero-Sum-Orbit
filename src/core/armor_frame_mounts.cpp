#include <limits>
#include <cstring>
#include "armor_frame.hpp"
#include "collision.hpp"
#include "panels.hpp"
#include "topology_geometry.hpp"
#include <set>
#include <unordered_map>

namespace moonflight {
namespace {
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true)&&(!p.contains("health")||number(p,"health")>0);}
Vec2d local(const Json& frame,Vec2d point){auto p=rotate(point-Vec2d{number(frame,"x"),number(frame,"y")},-number(frame,"angle"));if(flag(frame,"mirrored"))p.y=-p.y;return p;}
struct Bounds{double left=INFINITY,right=-INFINITY,bottom=INFINITY,top=-INFINITY;};
Bounds envelope(const Catalog& c,const Json& part){Bounds b;auto visit=[&](const auto& rings){for(const auto& ring:rings)for(auto q:ring){b.left=std::min(b.left,q.x);b.right=std::max(b.right,q.x);b.bottom=std::min(b.bottom,q.y);b.top=std::max(b.top,q.y);}};if(const auto* cached=scoped_topology_collision_geometry(c,part))visit(*cached);else visit(part_collision_geometry(c,part));return b;}
bool overlaps(const Bounds& a,const Bounds& b){constexpr double margin=.010001001;return a.right+margin>=b.left&&b.right+margin>=a.left&&a.top+margin>=b.bottom&&b.top+margin>=a.bottom;}
struct IndexedPart{const Json* part;Bounds bounds;};
struct MountIndex{std::vector<IndexedPart> frames,accessories;};
MountIndex mounting_index(const Catalog& c,const Json& parts){MountIndex result;for(const auto& p:parts)if(live(p)){if(is_armor_frame(p))result.frames.push_back({&p,envelope(c,p)});else if(!armor_frame_host_eligible(c,p))result.accessories.push_back({&p,envelope(c,p)});}return result;}

bool identical_geometry_bits(const CollisionGeometry& a,const CollisionGeometry& b){
    if(a.size()!=b.size())return false;
    for(size_t i=0;i<a.size();++i){if(a[i].size()!=b[i].size())return false;
        for(size_t j=0;j<a[i].size();++j)if(std::memcmp(&a[i][j].x,&b[i][j].x,sizeof(double))||std::memcmp(&a[i][j].y,&b[i][j].y,sizeof(double)))return false;
    }return true;
}
// The caller only needs min(pair gap) < -0.010001, rather than its numeric
// value. A pair's gap is a monotone maximum over the original ordered axes.
// Once it reaches the threshold the pair cannot be a deep overlap. A witness
// above the contact margin also proves the original contact SAT will reject.
// Keep exact edge division/projection order; do not introduce AABB padding
// approximations for very acute polygons or near-threshold contacts.
bool seat_overlap_check(const CollisionGeometry& frame,const CollisionGeometry& hardware,std::vector<unsigned char>& rejected){
    rejected.reserve(frame.size()*hardware.size());
    for(const auto& pa:frame)for(const auto& pb:hardware){
        double gap=-std::numeric_limits<double>::infinity();bool settled=false;
        for(const auto* poly:{&pa,&pb}){
            for(size_t i=0;i<poly->size();++i){
                const auto e=(*poly)[(i+1)%poly->size()]-(*poly)[i];if(e.length()<1e-12)continue;
                const Vec2d axis{-e.y/e.length(),e.x/e.length()};
                double amin=1e100,amax=-1e100,bmin=1e100,bmax=-1e100;
                for(auto q:pa){amin=std::min(amin,q.dot(axis));amax=std::max(amax,q.dot(axis));}
                for(auto q:pb){bmin=std::min(bmin,q.dot(axis));bmax=std::max(bmax,q.dot(axis));}
                gap=std::max({gap,bmin-amax,amin-bmax});
                if(gap>=-.010001){settled=true;break;}
            }
            if(settled)break;
        }
        if(gap<-.010001)return false;
        rejected.push_back(gap>.010000001);
    }
    return true;
}

bool seat_contact(const Catalog& c,const Json& frame,const Json& part,Vec2d& point){
    if(!live(part)||is_armor_frame(part)||armor_frame_host_eligible(c,part)||!panel_connection_allowed(frame,part))return false;
    // Historical import seats are explicit single-point brackets. A torn
    // bracket must not be silently replaced by a new weld on a nearby edge.
    for(const auto& seat:frame.value("frameLegacyMounts",Json::array()))if(text(seat,"partId")==text(part,"id")){
        auto origin=Vec2d{number(part,"x"),number(part,"y")};
        if(part.contains("cppPanelLeaf")&&number(part["cppPanelLeaf"],"index")==0)origin={number(part["cppPanelLeaf"],"originX"),number(part["cppPanelLeaf"],"originY")};
        auto at=local(frame,origin);const auto& old=seat.at("relativePose");
        if((at-Vec2d{number(old,"x"),number(old,"y")}).length()<=.010001&&std::abs(wrap_angle(number(part,"angle")-number(frame,"angle")-number(old,"angle")))<=1e-6&&(flag(part,"mirrored")!=flag(frame,"mirrored"))==flag(old,"mirrored"))return false;
        // A player who physically moves the hardware has authored a new seat;
        // only the old, unchanged bracket remains import-seat controlled.
    }
    const auto frame_rings=part_collision_geometry(c,frame);
    // Match the original outer loop: an empty frame never evaluates hardware.
    if(frame_rings.empty())return false;
    const auto hardware_rings=part_collision_geometry(c,part);
    std::vector<unsigned char> rejected;
    if(!seat_overlap_check(frame_rings,hardware_rings,rejected))return false;
    // Magnetic placement and physical collision use these same polygons. A
    // hollow centre, armor gap or an ablated patch has no mounting material.
    double best=1e100;bool touching=false;
    // Preserve the original separation -> manifold geometry lookup order.
    // Its bounded cache may purge between these phases; six-decimal aim keys
    // can then resolve to different point bits. Reuse witnesses only when the
    // actual second-phase geometry is identical, otherwise do every old SAT.
    const auto contact_frame_rings=part_collision_geometry(c,frame);
    if(contact_frame_rings.empty())return false;
    const auto contact_hardware_rings=part_collision_geometry(c,part);
    const bool reuse_witnesses=identical_geometry_bits(frame_rings,contact_frame_rings)&&identical_geometry_bits(hardware_rings,contact_hardware_rings);
    size_t pair_index=0;
    for(const auto& rail:contact_frame_rings)for(const auto& surface:contact_hardware_rings){
        if(reuse_witnesses&&rejected[pair_index++])continue;
        SurfaceContact contact;if(!convex_surface_contact(rail,surface,contact,.010000001)||contact.depth>.010001)continue;
        double distance=(contact.point-Vec2d{number(part,"x"),number(part,"y")}).length();
        if(distance<best){best=distance;point=local(frame,contact.point);touching=true;}
    }return touching;
}
bool supported(const Catalog& c,const Json& frame,const Json& parts){
    if(!armor_frame_anchor(c,frame,parts).empty())return true;
    // A hull break may remove the original host before its fairing is clipped.
    // The remaining protected hulls then carry the resulting torn sections.
    if(!frame.contains("frameProtectedIds"))return false;
    if(flag(frame,"cppFrameSection"))return true;
    if(text(frame,"frameHostId").empty())return false;
    for(const auto& p:parts)if(text(p,"id")==text(frame,"frameHostId"))return !live(p);
    return true;
}
size_t component_of(const std::vector<Json>& groups,const std::string& id){for(size_t i=0;i<groups.size();++i)for(const auto& p:groups[i])if(text(p,"id")==id)return i;return groups.size();}
bool has_vessel(const Catalog& c,const Json& group){for(const auto& p:group)if(live(p)&&armor_frame_host_eligible(c,p))return true;return false;}
size_t owner_at(const Catalog& c,const Json& frame,const Json& parts,const std::vector<Json>& groups,const std::unordered_map<std::string,size_t>& component_indices,double station){
    std::set<std::string> ids;for(const auto& id:frame.value("frameProtectedIds",Json::array()))if(id.is_string())ids.insert(id.get<std::string>());
    auto anchor=armor_frame_anchor(c,frame,parts);if(!anchor.empty())ids.insert(anchor);
    double nearest=1e100;size_t selected=groups.size();auto profile=armor_frame_profile(frame);
    for(const auto& p:parts)if(live(p)&&ids.count(text(p,"id"))&&armor_frame_host_eligible(c,p)){
        const auto& d=c.definition(p);auto at=local(frame,{number(p,"x"),number(p,"y")});double half=number(d,"width")/2;
        if(at.x+half<profile.front().x||at.x-half>profile.back().x)continue;
        double distance=std::max(0.,std::abs(station-at.x)-half);auto located=component_indices.find(text(p,"id"));size_t index=located==component_indices.end()?groups.size():located->second;
        if(index<groups.size()&&distance<nearest){nearest=distance;selected=index;}
    }return selected;
}
}
void append_armor_surface_connections(const Catalog& c,const Json& parts,Json& edges){
    const auto index=mounting_index(c,parts);
    for(const auto& indexed:index.frames){const auto& frame=*indexed.part;if(!supported(c,frame,parts))continue;
        for(const auto& accessory:index.accessories)if(overlaps(indexed.bounds,accessory.bounds)){Vec2d point;if(seat_contact(c,frame,*accessory.part,point))edges.push_back(Json::array({text(frame,"id"),text(*accessory.part,"id")}));}
    }
}
void attach_armor_surface_components(const Catalog& c,const Json& parts,std::vector<Json>& groups){
    const auto index=mounting_index(c,parts);std::unordered_map<std::string,size_t> components;std::vector<bool> vessels(groups.size(),false);
    for(size_t i=0;i<groups.size();++i){vessels[i]=has_vessel(c,groups[i]);for(const auto& p:groups[i])components.emplace(text(p,"id"),i);}
    for(const auto& indexed:index.frames){const auto& frame=*indexed.part;if(!supported(c,frame,parts))continue;
        for(const auto& accessory:index.accessories){if(!overlaps(indexed.bounds,accessory.bounds))continue;const auto& p=*accessory.part;auto found=components.find(text(p,"id"));if(found==components.end())continue;size_t from=found->second;if(groups[from].empty()||vessels[from])continue;
            Vec2d point;if(!seat_contact(c,frame,p,point))continue;
            size_t to=owner_at(c,frame,parts,groups,components,point.x);if(to==groups.size()||to==from)continue;
            // The same owner rule is retained: accessories may be carried by a
            // shell, while independent pressure vessels are never welded by it.
            for(auto& part:groups[from]){components[text(part,"id")]=to;groups[to].push_back(std::move(part));}vessels[to]=vessels[to]||vessels[from];groups[from]=Json::array();
        }
    }
    groups.erase(std::remove_if(groups.begin(),groups.end(),[](const Json& group){return group.empty();}),groups.end());
}
}
