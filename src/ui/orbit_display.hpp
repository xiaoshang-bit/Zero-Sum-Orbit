#pragma once
#include "core/orbit.hpp"
#include "core/celestial_system.hpp"
#include <array>
#include <unordered_map>

namespace moonflight {
// A view of the CURRENT osculating conic, not a future three-body prediction.
// Fixed inertial angles avoid rotating a polygon grid with the ship's anomaly.
struct OrbitDisplayCurve {
    std::vector<Vec2d> points;
    std::string reference;
    double eccentricity=0,periapsis_radius=0,apoapsis_radius=0;
    bool closed=false,impacted=false;
    Vec2d impact;
};
struct OrbitDisplayApsides {
    Vec2d periapsis,apoapsis;
    double eccentricity=0,radial_span_pixels=0;
    bool resolved=false,has_apoapsis=false;
};
struct OrbitDisplayTrace {
    std::array<Vec2d,3> previous{};
    double last_time=NAN,maximum_step_pixels=0;
    uint64_t draw_frames=0,advancing_frames=0,changed_frames=0,plateau_frames=0,plateau_run=0,maximum_plateau_run=0;
    void observe(const OrbitDisplayCurve& curve,double now,double pixels_per_km){
        if(curve.points.size()<4)return;
        if(std::isfinite(last_time)&&now<last_time-1e-8)*this=OrbitDisplayTrace();
        ++draw_frames;std::array<Vec2d,3> samples;
        // Pairwise differences cancel the body's translating barycentric focus.
        for(size_t i=0;i<3;++i)samples[i]=curve.points[(curve.points.size()-1)*i/4]-curve.points[(curve.points.size()-1)*(i+1)/4];
        if(std::isfinite(last_time)&&now>last_time+1e-10){
            ++advancing_frames;double step=0;for(size_t i=0;i<3;++i)step=std::max(step,(samples[i]-previous[i]).length()*pixels_per_km);maximum_step_pixels=std::max(maximum_step_pixels,step);
            if(step>1e-7){++changed_frames;plateau_run=0;}else{++plateau_frames;++plateau_run;maximum_plateau_run=std::max(maximum_plateau_run,plateau_run);}
        }
        previous=samples;last_time=now;
    }
};
namespace orbit_display_detail {
struct Elements {Body focus;std::string reference;Vec2d position;double p=0,e=0,ex=0,ey=0,rp=0,ra=0,h=0,r=0,radial=0;bool finite=false;};
inline Elements elements(State source,double now){
    Elements out;out.reference=primary_body(source);auto origin=body(out.reference,source.t);out.focus=body(out.reference,now);
    const double x=source.x-origin.x,y=source.y-origin.y,vx=source.vx-origin.vx,vy=source.vy-origin.vy,r=std::hypot(x,y),h=x*vy-y*vx;
    if(!(r>0)||!std::isfinite(r+h))return out;out.position={x,y};out.r=r;out.h=h;out.radial=x*vx+y*vy;
    out.p=h*h/origin.mu;out.ex=vy*h/origin.mu-x/r;out.ey=-vx*h/origin.mu-y/r;out.e=std::hypot(out.ex,out.ey);out.rp=out.p/(1+out.e);out.ra=out.e<1?out.p/(1-out.e):INFINITY;
    out.finite=std::isfinite(out.p+out.e+out.rp)&&out.p>0;return out;
}

// A single revision-bounded tree: no per-projectile body cache accumulates as
// players add or reload catalogs. Extents contain every descendant orbit.
struct BodyEnvelope {
    std::string parent;size_t depth=0;double extent=0,speed=0,acceleration=0;
    std::vector<std::string> children;
};
inline const std::unordered_map<std::string,BodyEnvelope>& collision_catalog(){
    struct Cache {uint64_t revision=0;std::unordered_map<std::string,BodyEnvelope> entries;};
    static thread_local Cache cache;
    if(cache.revision!=celestial_catalog_revision()){
        cache.entries.clear();std::vector<const CelestialBody*> order;order.reserve(celestial_bodies().size());
        for(const auto& d:celestial_bodies()){
            BodyEnvelope item;item.parent=d.parent;item.depth=d.depth;item.extent=d.radius_km;item.children=celestial_children(d.id);
            if(!d.parent.empty()){
                const double n=2*PI/d.orbit_period_s,remaining=1-d.eccentricity;
                item.speed=n*d.orbit_radius_km*std::sqrt((1+d.eccentricity)/remaining);
                item.acceleration=n*n*d.orbit_radius_km/(remaining*remaining);
            }
            cache.entries.emplace(d.id,std::move(item));order.push_back(&d);
        }
        std::sort(order.begin(),order.end(),[](const CelestialBody* a,const CelestialBody* b){return a->depth>b->depth;});
        for(const auto* d:order)if(!d->parent.empty()){
            auto& parent=cache.entries.at(d->parent);
            parent.extent=std::max(parent.extent,d->orbit_radius_km*(1+d->eccentricity)+cache.entries.at(d->id).extent);
        }
        cache.revision=celestial_catalog_revision();
    }
    return cache.entries;
}
struct RelativeMotionBound {double speed=0,acceleration=0;};
inline RelativeMotionBound relative_motion_bound(std::string a,std::string b){
    RelativeMotionBound result;const auto& catalog=collision_catalog();
    // Common ancestor translations cancel in a relative collision query.
    while(a!=b){
        const auto& left=catalog.at(a);const auto& right=catalog.at(b);
        if(left.depth>=right.depth){result.speed+=left.speed;result.acceleration+=left.acceleration;a=left.parent;}
        else{result.speed+=right.speed;result.acceleration+=right.acceleration;b=right.parent;}
    }
    return result;
}
inline double local_domain(const Elements& el,bool bound,double prospective_extent){
    const auto& d=require_celestial_body(el.reference);
    const double finite_limit=std::numeric_limits<double>::max()/128.;
    double domain=std::isfinite(d.soi_radius_km)?d.soi_radius_km*.98:finite_limit;
    const double low=std::max(el.focus.r,bound||el.radial<0?el.rp:el.r),high=bound?el.ra:prospective_extent;
    for(const auto& id:celestial_children(el.reference)){
        const auto& child=require_celestial_body(id);const double shell=std::max(child.soi_radius_km,child.radius_km);
        const double inner=child.orbit_radius_km*(1-child.eccentricity)-shell,outer=child.orbit_radius_km*(1+child.eccentricity)+shell;
        // Entire rp..ra band, not just the current ship radius. A root orbit
        // beyond a child's complete outer shell need not be cut at that child.
        if(high>=inner&&low<=outer)domain=std::min(domain,inner*.98);
    }
    return domain;
}
inline std::vector<std::string> collision_candidates(State source,const std::string& reference,double horizon,double conic_speed){
    const auto& catalog=collision_catalog();std::vector<std::string> result,pending{celestial_root_id()};
    for(size_t i=0;i<pending.size();++i){
        const auto& id=pending[i];const auto& envelope=catalog.at(id);const auto center=body(id,source.t);
        const double distance=std::hypot(source.x-center.x,source.y-center.y);
        const auto motion=relative_motion_bound(reference,id);const double reach=(conic_speed+motion.speed)*horizon;
        if(distance>envelope.extent+reach)continue;
        if(distance<=center.r+reach)result.push_back(id);
        pending.insert(pending.end(),envelope.children.begin(),envelope.children.end());
    }
    return result;
}
inline const std::vector<Vec2d>& directions(int count){
    // The four bounded resolutions are shared by all ships and all frames.
    static const auto tables=[](){std::array<std::vector<Vec2d>,4> result;int index=0;for(int n:{128,256,512,768}){auto& table=result[size_t(index++)];table.reserve(size_t(n+1));for(int i=0;i<n;++i){const double a=2*PI*i/n;table.push_back({std::cos(a),std::sin(a)});}table.push_back(table.front());}return result;}();
    return tables[count<=128?0:count<=256?1:count<=512?2:3];
}
}
inline bool orbit_display_conic(State source,double now,double pixels_per_km,OrbitDisplayCurve& out){
    out.points.clear();out.closed=out.impacted=false;const auto el=orbit_display_detail::elements(source,now);out.reference=el.reference;out.eccentricity=el.e;out.periapsis_radius=el.rp;out.apoapsis_radius=el.ra;
    if(!el.finite||el.r<=el.focus.r||std::abs(el.h)<1e-9)return false;
    // Transfers and possible secondary-body encounters retain the complete
    // time-of-flight/event forecast. The cheap local leg cannot cross its
    // primary's guarded domain or erase a later SOI/secondary-impact forecast.
    const bool bound=el.e<1-1e-8,impact=el.rp<=el.focus.r&&(bound||el.radial<0);
    const double prospective_extent=el.r+std::max(el.r,2048/std::max(1e-9,pixels_per_km));
    const double domain=orbit_display_detail::local_domain(el,bound,prospective_extent);
    if(domain<=el.focus.r||(bound&&el.ra>=domain)||(!bound&&el.r>=domain))return false;
    // The local osculating conic remains useful while burning on an escape
    // path. A visible finite leg is drawn, never an invented closed ellipse.
    const double extent=bound?el.ra:std::min(domain,prospective_extent);
    const double projected=extent*std::max(0.,pixels_per_km);const int count=projected<300?128:projected<1200?256:projected<5000?512:768;
    const auto& angles=orbit_display_detail::directions(count);out.points.reserve(angles.size()+2);
    if(bound&&!impact){
        for(const auto& unit:angles){const double radius=el.p/(1+el.ex*unit.x+el.ey*unit.y);out.points.push_back({el.focus.x+unit.x*radius,el.focus.y+unit.y*radius});}
        out.points.back()=out.points.front();out.closed=true;return true;
    }
    const double sense=el.h<0?-1:1,argument=std::atan2(el.ey,el.ex),at=std::atan2(el.position.y,el.position.x),start=std::remainder((at-argument)*sense,2*PI);
    double stop;
    if(impact){
        stop=-std::acos(std::clamp((el.p/el.focus.r-1)/el.e,-1.,1.));while(stop<=start+1e-12)stop+=2*PI;
        if(!bound&&stop>PI)return false;out.impacted=true;
    }else stop=std::acos(std::clamp((el.p/extent-1)/el.e,-1.,1.));
    if(!(stop>start))return false;
    const double theta0=argument+sense*start,theta1=argument+sense*stop,step=2*PI/count;
    auto append=[&](double theta){const double radius=el.p/(1+el.ex*std::cos(theta)+el.ey*std::sin(theta));out.points.push_back({el.focus.x+std::cos(theta)*radius,el.focus.y+std::sin(theta)*radius});};
    out.points.push_back({el.focus.x+el.position.x,el.focus.y+el.position.y});
    double theta=sense>0?(std::floor(theta0/step)+1)*step:(std::ceil(theta0/step)-1)*step;
    for(int i=0;i<count&&sense*(theta1-theta)>1e-12;++i,theta+=sense*step)append(theta);
    append(theta1);if(out.impacted)out.impact=out.points.back();return out.points.size()>1;
}
inline OrbitDisplayApsides orbit_display_apsides(State source,double now,double pixels_per_km){
    OrbitDisplayApsides out;const auto el=orbit_display_detail::elements(source,now);out.eccentricity=el.e;
    if(!el.finite||el.e<=1e-8)return out;
    out.has_apoapsis=std::isfinite(el.ra);out.radial_span_pixels=out.has_apoapsis?(el.ra-el.rp)*std::max(0.,pixels_per_km):INFINITY;
    // A nearly circular conic whose entire radial variation is sub-pixel has
    // no useful displayed apsidal direction. Never substitute the ship angle.
    if(out.has_apoapsis&&el.e<1e-3&&out.radial_span_pixels<2.)return out;
    const Vec2d direction{el.ex/el.e,el.ey/el.e};out.periapsis={el.focus.x+direction.x*el.rp,el.focus.y+direction.y*el.rp};
    if(out.has_apoapsis)out.apoapsis={el.focus.x-direction.x*el.ra,el.focus.y-direction.y*el.ra};out.resolved=true;return out;
}
// Bright immediately behind the moving object, dark immediately ahead.
// The phase follows angular momentum, including retrograde orbits, and never
// changes any physical trajectory or the stable inertial sampling grid.
struct OrbitDirectionGradient {
    Vec2d focus,position;double sense=1;bool valid=false;
    OrbitDirectionGradient(Vec2d at,Vec2d relative,double momentum):focus(at),position(relative),sense(momentum<0?-1:1),valid(relative.length()>0){}
    OrbitDirectionGradient(State source,double now){if(now>source.t)source=conic_state_at(source,now);const auto el=orbit_display_detail::elements(source,now);focus={el.focus.x,el.focus.y};position=el.position;sense=el.h<0?-1:1;valid=el.finite;}
    double luminance(Vec2d point) const {if(!valid)return .55;const auto q=point-focus;double forward=std::atan2(position.x*q.y-position.y*q.x,position.dot(q))*sense;if(forward<0)forward+=2*PI;return .36+.64*std::pow(std::clamp(forward/(2*PI),0.,1.),.7);}
};
inline double orbit_direction_luminance(State source,Vec2d point,double now){return OrbitDirectionGradient(source,now).luminance(point);}
inline OrbitPath orbit_display_kkv_forward(State source,double now,int count=64){
    OrbitPath out;out.reference=primary_body(source);out.closed=false;
    if(now>=source.t)source=conic_state_at(source,now,out.reference);else now=source.t;
    const auto focus=body(out.reference,now);const auto elements=orbital_elements(source,out.reference);
    const double period=number(elements,"period",INFINITY);
    const double horizon=std::isfinite(period)?std::clamp(period*.18,1e-6,900.):900.;
    count=std::clamp(count,16,128);out.points.reserve(size_t(count+1));
    const double minimum_radius=std::max(focus.r,number(elements,"rp",focus.r));
    const double conic_acceleration=focus.mu/(minimum_radius*minimum_radius);
    const double relative_speed=std::hypot(source.vx-focus.vx,source.vy-focus.vy);
    const double conic_speed=std::sqrt(std::max(0.,relative_speed*relative_speed+2*focus.mu*(1/minimum_radius-1/std::hypot(source.x-focus.x,source.y-focus.y))));
    const auto candidates=orbit_display_detail::collision_candidates(source,out.reference,horizon,conic_speed);
    auto displayed=[&](State state){const auto future=body(out.reference,state.t);state.x+=focus.x-future.x;state.y+=focus.y-future.y;return state;};
    out.points.push_back(displayed(source));State before=source;
    for(int i=1;i<=count;++i){
        const auto next=conic_state_at(source,now+horizon*i/count,out.reference);double first=INFINITY;
        for(const auto& name:candidates){
            const auto a=body(name,before.t),b=body(name,next.t);const Vec2d p{before.x-a.x,before.y-a.y},q{next.x-b.x,next.y-b.y},delta=q-p;
            const double acceleration_bound=conic_acceleration+orbit_display_detail::relative_motion_bound(out.reference,name).acceleration;
            if(p.length()<=a.r){first=std::min(first,before.t);continue;}
            const double fraction=delta.dot(delta)>0?std::clamp(-p.dot(delta)/delta.dot(delta),0.,1.):0;
            // Outside-body acceleration bounds enclose the complete curved
            // segment, so a fast grazing entry cannot fall between samples.
            if((p+delta*fraction).length()>a.r+acceleration_bound*std::pow(next.t-before.t,2)/8.)continue;
            auto clearance=[&](double epoch){const auto point=conic_state_at(source,epoch,out.reference);const auto center=body(name,epoch);return std::hypot(point.x-center.x,point.y-center.y)-center.r;};
            double inside=next.t;
            if(clearance(inside)>0){
                double lo=before.t,hi=next.t;for(int k=0;k<48;++k){double x=lo+(hi-lo)/3,y=hi-(hi-lo)/3;if(clearance(x)<clearance(y))hi=y;else lo=x;}
                inside=(lo+hi)*.5;if(clearance(inside)>0)continue;
            }
            double lo=before.t,hi=inside;for(int k=0;k<48;++k){double mid=(lo+hi)*.5;if(clearance(mid)<=0)hi=mid;else lo=mid;}
            first=std::min(first,hi);
        }
        if(std::isfinite(first)){out.impacted=true;out.impact=displayed(conic_state_at(source,first,out.reference));out.points.push_back(out.impact);break;}
        out.points.push_back(displayed(next));before=next;
    }
    return out;
}
}
