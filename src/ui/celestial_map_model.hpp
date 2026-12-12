#pragma once
#include "core/common.hpp"
#include <stdexcept>

namespace moonflight::celestial_map {
inline double planet_draw_radius(double physical_radius,double viewport_width,double viewport_height,bool focused){
    if(!std::isfinite(physical_radius)||physical_radius<=0)return 0;
    // Keep the physical projection until the body is genuinely tiny.  The
    // focus body must not receive a larger icon than its neighbours: at full
    // system framing that made Earth look comparable to the Sun.  All bodies
    // share the same sub-pixel visibility floor, so zooming out shrinks them
    // together and focus only changes the camera/label, not the scale.
    (void)focused;
    const double minimum=1.25;
    // No viewport-sized ceiling: a body keeps growing as the map is zoomed
    // until it naturally leaves the frame.
    return std::max(minimum,physical_radius);
}
// Camera math stays double precision until the final CanvasItem submission.
// No body count, identifier, Sun name, or astronomical distance is hardcoded.
struct Projection {
    Vec2d center;double width=1,height=1,span=1;
    double scale()const{return std::min(width,height)/std::max(1e-9,span);}
    Vec2d project(Vec2d world)const{const auto relative=world-center;return {width*.5+relative.x*scale(),height*.5-relative.y*scale()};}
    Vec2d unproject(Vec2d point)const{return center+Vec2d{(point.x-width*.5)/scale(),-(point.y-height*.5)/scale()};}
    bool visible(Vec2d at,double radius=0,double margin=16)const{return std::isfinite(at.x)&&std::isfinite(at.y)&&at.x+radius>=-margin&&at.y+radius>=-margin&&at.x-radius<=width+margin&&at.y-radius<=height+margin;}
};
inline double framed_span(double radius,double children_extent){return std::max({20.,radius*12.,children_extent*2.6});}
inline std::vector<Vec2d> stable_ellipse(double a,double e,double argument,int samples=256){
    std::vector<Vec2d> result;if(!(a>0)||e<0||e>=1||!std::isfinite(a)||!std::isfinite(e))return result;
    samples=std::clamp(samples,32,1024);result.reserve(size_t(samples)+1);const double b=a*std::sqrt((1-e)*(1+e));
    for(int i=0;i<=samples;++i){const double E=2*PI*double(i)/double(samples);result.push_back(rotate({a*(std::cos(E)-e),b*std::sin(E)},argument));}
    return result;
}
inline double zoom_span(double current,double factor,double maximum){
    if(!std::isfinite(factor)||factor<=0)throw std::invalid_argument("Invalid celestial zoom factor");
    return std::clamp(current/factor,1e-6,std::max(1e-6,maximum));
}
inline Vec2d anchored_zoom_center(const Projection& old,Vec2d pointer,double next_span){
    auto next=old;next.span=next_span;return old.center+(old.unproject(pointer)-next.unproject(pointer));
}
inline bool segment_intersects(Vec2d a,Vec2d b,double width,double height,double margin=32){
    if(!std::isfinite(a.x)||!std::isfinite(a.y)||!std::isfinite(b.x)||!std::isfinite(b.y))return false;
    return std::max(a.x,b.x)>=-margin&&std::max(a.y,b.y)>=-margin&&std::min(a.x,b.x)<=width+margin&&std::min(a.y,b.y)<=height+margin;
}
inline bool clip_segment(Vec2d& a,Vec2d& b,double width,double height,double margin=32){
    if(!segment_intersects(a,b,width,height,margin))return false;
    const auto delta=b-a;double low=0,high=1;
    auto edge=[&](double p,double q){if(p==0)return q>=0;const double ratio=q/p;if(p<0)low=std::max(low,ratio);else high=std::min(high,ratio);return low<=high;};
    if(!edge(-delta.x,a.x+margin)||!edge(delta.x,width+margin-a.x)||!edge(-delta.y,a.y+margin)||!edge(delta.y,height+margin-a.y))return false;
    b=a+delta*high;a=a+delta*low;
    a.x=std::clamp(a.x,-margin,width+margin);a.y=std::clamp(a.y,-margin,height+margin);
    b.x=std::clamp(b.x,-margin,width+margin);b.y=std::clamp(b.y,-margin,height+margin);return true;
}
// An ellipse far larger than the screen must be sampled around the visible
// eccentric anomaly, not by joining a few whole-orbit chords. The normalized
// camera ball bounds a conservative E range using the *minor* axis; a nearly
// degenerate ellipse therefore falls back to the whole parameter interval.
// Exact sine/cosine extrema bound each interval before screen-space refinement.
inline std::vector<Vec2d> ellipse_arc(const Projection& camera,Vec2d origin,double a,double e,double argument,double* maximum_visible_error_bound=nullptr,bool* limited=nullptr){
    if(maximum_visible_error_bound)*maximum_visible_error_bound=0;if(limited)*limited=false;
    std::vector<Vec2d> result;if(!(a>0)||e<0||e>=1||!std::isfinite(a)||!std::isfinite(e))return result;
    const double b=a*std::sqrt((1-e)*(1+e)),scale=camera.scale(),diagonal=std::hypot(camera.width,camera.height);
    double middle=0,half=PI;
    if(a*scale>diagonal*4&&b>0){
        const auto c=rotate(camera.center-origin,-argument);const Vec2d q{c.x/a+e,c.y/b};
        const double radius=(diagonal*.75+64)/std::max(1e-300,b*scale),distance=q.length();
        if(std::isfinite(radius)&&std::isfinite(distance)&&distance>radius){middle=std::atan2(q.y,q.x);half=std::min(PI,std::asin(std::min(1.,radius/distance))+1e-10);}
    }
    auto local=[&](double E){return rotate({a*(std::cos(E)-e),b*std::sin(E)},argument);};
    auto screen=[&](double E){return camera.project(origin+local(E));};
    const double cs=std::cos(argument),sn=std::sin(argument),x_extreme=std::atan2(-b*sn,a*cs),y_extreme=std::atan2(-b*cs,-a*sn);
    auto visible_interval=[&](double lo,double hi){
        auto p=screen(lo),q=screen(hi);double left=std::min(p.x,q.x),right=std::max(p.x,q.x),top=std::min(p.y,q.y),bottom=std::max(p.y,q.y);
        for(double phase:{x_extreme,y_extreme})for(double E=phase+std::ceil((lo-phase)/PI)*PI;E<=hi+1e-15;E+=PI){auto r=screen(E);left=std::min(left,r.x);right=std::max(right,r.x);top=std::min(top,r.y);bottom=std::max(bottom,r.y);}
        return right>=-64&&bottom>=-64&&left<=camera.width+64&&top<=camera.height+64;
    };
    auto refine=[&](auto&& self,double lo,double hi,int depth)->void{
        const double mid=(lo+hi)*.5;auto p=screen(lo),q=screen(hi),r=screen(mid);const auto chord=q-p;
        const double length2=chord.dot(chord);const auto nearest=p+chord*(length2>0?std::clamp((r-p).dot(chord)/length2,0.,1.):0.);
        // |d² position/dE²| <= a. This bounds the complete arc/chord error,
        // including extrema between the midpoint samples of a thin ellipse.
        const double error=std::max((r-nearest).length(),a*scale*(hi-lo)*(hi-lo)/8.);
        const bool visible=visible_interval(lo,hi);
        if(depth<32&&mid>lo&&mid<hi&&visible&&(!std::isfinite(error)||error>.25)){self(self,lo,mid,depth+1);self(self,mid,hi,depth+1);}
        else{if(visible){if(maximum_visible_error_bound)*maximum_visible_error_bound=std::max(*maximum_visible_error_bound,error);if(limited&&(!std::isfinite(error)||error>.25))*limited=true;}result.push_back(local(hi));}
    };
    constexpr int sectors=32;result.push_back(local(middle-half));
    for(int i=0;i<sectors;++i)refine(refine,middle-half+2*half*i/sectors,middle-half+2*half*(i+1)/sectors,0);
    return result;
}
}
