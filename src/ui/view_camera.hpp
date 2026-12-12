#pragma once
#include "core/common.hpp"
#include "core/view_zoom.hpp"
#include "core/ciws_geometry.hpp"
#include <godot_cpp/variant/vector2.hpp>

namespace godot {
inline double bounded_pixel_mesh_scale(double view_scale,double width,double height){return std::min({view_scale,4096.,262144./std::max(width,height)});}
// Pan is in screen pixels in the editor and world metres in flight.
inline void zoom_blueprint_camera(double& scale,moonflight::Vec2d& pan,Vector2 pointer,Vector2 viewport,double factor){
    const double previous=moonflight::clamp_view_scale(scale),next=moonflight::clamp_view_scale(previous*factor);
    const double x=double(pointer.x)-double(viewport.x)*.5,y=double(pointer.y)-double(viewport.y)*.5;
    pan={x-(x-pan.x)*next/previous,y-(y-pan.y)*next/previous};scale=next;
}
inline bool part_viewport_visible(moonflight::Vec2d origin,Vector2 viewport,const moonflight::Json& definition,double scale){
    // Authored fittings and armour may overhang the nominal body. Keep a
    // conservative margin; unlike a centre test this retains enlarged hulls.
    double metres=std::hypot(moonflight::number(definition,"width"),moonflight::number(definition,"height"))*1.5+.03;
    if(moonflight::is_ciws_definition(definition)){
        // Capacity changes the magazine below the fixed mount, never the
        // neutral catalog dimensions used by the shared layer mesh cache.
        const auto& g=moonflight::ciws_geometry(definition);double moving=0;for(const auto& ring:g.moving_collision)for(auto p:ring)moving=std::max(moving,(p-g.pivot).length());metres=std::max(metres,g.pivot.length()+moving+.03);
        const double top=g.magazine_top,bottom=top-g.magazine_height*moonflight::ciws_magazine_scale(definition);metres=std::max(metres,std::hypot(std::abs(g.magazine_center.x)+g.magazine_width*.5,std::max(std::abs(top),std::abs(bottom)))+.03);
    }
    const double radius=metres*scale+16.;
    return std::isfinite(origin.x)&&std::isfinite(origin.y)&&std::isfinite(radius)&&origin.x+radius>=0&&origin.y+radius>=0&&origin.x-radius<=viewport.x&&origin.y-radius<=viewport.y;
}
}
