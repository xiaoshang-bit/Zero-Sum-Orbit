#include "collision_overlay.hpp"
#include "view_camera.hpp"
#include "core/catalog.hpp"
#include "core/rcs_geometry.hpp"

using namespace moonflight;
namespace godot {
namespace {
bool clipped_edge(Vec2d a,Vec2d b,Vector2 viewport,std::array<Vector2,2>& edge){
    if(!std::isfinite(a.x)||!std::isfinite(a.y)||!std::isfinite(b.x)||!std::isfinite(b.y))return false;
    const auto delta=b-a;double lo=0,hi=1;
    auto clip=[&](double p,double q){if(std::abs(p)<1e-20)return q>=0;const double at=q/p;if(p<0)lo=std::max(lo,at);else hi=std::min(hi,at);return lo<=hi;};
    if(!clip(-delta.x,a.x+2)||!clip(delta.x,viewport.x+2-a.x)||!clip(-delta.y,a.y+2)||!clip(delta.y,viewport.y+2-a.y))return false;
    const auto from=a+delta*lo,to=a+delta*hi;edge={Vector2(float(from.x),float(from.y)),Vector2(float(to.x),float(to.y))};return true;
}
}
CollisionOverlayProjection project_collision_overlay(const Catalog& catalog,const Json& parts,Vec2d origin,Vector2 viewport,double scale,double angle){
    CollisionOverlayProjection out;if(!std::isfinite(scale)||scale<VIEW_SCALE_MIN||scale>VIEW_SCALE_MAX||!std::isfinite(angle))return out;
    for(const auto& part:parts){
        if(flag(part,"destroyed")||!flag(part,"attached",true))continue;
        const auto& definition=catalog.definition(part);const auto offset=rotate({number(part,"x"),number(part,"y")},angle);
        if(!part_viewport_visible(origin+Vec2d{offset.x*scale,-offset.y*scale},viewport,definition,scale))continue;
        const bool rcs=is_rcs_definition(definition);const auto rings=catalog.collision_polygons(part,true);if(rings.empty())continue;
        ++out.parts;if(rcs)++out.rcs_parts;
        for(const auto& ring:rings){if(ring.size()<3)continue;++out.rings;if(rcs)++out.rcs_rings;
            for(size_t i=0;i<ring.size();++i){auto a=rotate(ring[i],angle),b=rotate(ring[(i+1)%ring.size()],angle);std::array<Vector2,2> edge;
                if(clipped_edge(origin+Vec2d{a.x*scale,-a.y*scale},origin+Vec2d{b.x*scale,-b.y*scale},viewport,edge)){out.segments.push_back(edge);if(rcs)++out.rcs_segments;}
            }
        }
    }return out;
}
void draw_collision_overlay(MoonFlightApp& app,MoonFlightCanvas* view,const Json& parts,Vec2d origin,double scale,double angle){
    if(!view||(view->context!="flight"&&view->context!="assembly")||!flag(app.preferences,"showPartBoxes"))return;
    const auto overlay=project_collision_overlay(*app.catalog,parts,origin,view->get_size(),scale,angle);
    // This pass follows all shells, so later hardware cannot cover the debug
    // contour. Physics and this drawing consume the very same transformed rings.
    for(const auto& edge:overlay.segments)view->draw_line(edge[0],edge[1],Color(.25,1.,.84,.95),1.4f,true);
    for(const auto& field:std::vector<std::pair<const char*,size_t>>{{"collisionOverlayParts",overlay.parts},{"collisionOverlayRings",overlay.rings},{"collisionOverlaySegments",overlay.segments.size()},{"rcsCollisionParts",overlay.rcs_parts},{"rcsCollisionRings",overlay.rcs_rings},{"rcsCollisionSegments",overlay.rcs_segments}})view->effect_counts[field.first]=number(view->effect_counts,field.first)+field.second;
}
}
