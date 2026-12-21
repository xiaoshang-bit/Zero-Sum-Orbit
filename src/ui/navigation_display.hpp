#pragma once
#include "orbit_display.hpp"
#include "core/orbit_map_coast.hpp"
#include "celestial_map_model.hpp"
#include <functional>
#include <climits>

namespace moonflight::navigation_display {
// Future states remain root-inertial. Only the selected map body's translation
// is removed, in double precision, before converting to viewport coordinates.
struct Frame {
    celestial_map::Projection camera;
    std::string reference;
    double epoch=0;
    Vec2d screen(State state) const {
        const auto at=body(reference,state.t),anchor=body(reference,epoch);
        const Vec2d local{state.x-at.x,state.y-at.y};
        const Vec2d offset{anchor.x-camera.center.x,anchor.y-camera.center.y};
        const auto relative=local+offset;const auto scale=camera.scale();
        return {camera.width*.5+relative.x*scale,camera.height*.5-relative.y*scale};
    }
};
struct Sample {Vec2d screen;double time=0;int stage=0;bool planned=false,powered=false;};
struct Curve {
    std::vector<Sample> points;
    size_t evaluations=0;
    bool limited=false;
    double maximum_visible_error_bound=0;
};
struct CurrentCurve {
    std::vector<Vec2d> points;
    bool adaptive=false,limited=false;
    double maximum_visible_error_bound=0;
};
// The fixed grid still certifies the local physical domain and feeds burn
// continuity diagnostics. Display closed conics using only their visible arc;
// no event endpoint or open-path forecast is replaced by a fabricated ellipse.
inline CurrentCurve current_curve(State source,double now,const celestial_map::Projection& camera,const OrbitDisplayCurve& guarded){
    CurrentCurve out;if(!guarded.closed){out.points=guarded.points;return out;}
    const auto el=orbit_display_detail::elements(source,now);
    if(!el.finite||el.e>=1){out.points=guarded.points;return out;}
    const Vec2d origin{el.focus.x,el.focus.y};const double a=el.p/((1-el.e)*(1+el.e));
    out.points=celestial_map::ellipse_arc(camera,origin,a,el.e,std::atan2(el.ey,el.ex),&out.maximum_visible_error_bound,&out.limited);
    for(auto& point:out.points)point=origin+point;
    out.adaptive=true;return out;
}
inline CurrentCurve current_curve(const OrbitPath& forecast,const celestial_map::Projection& camera){
    OrbitDisplayCurve guard;guard.closed=forecast.closed&&!forecast.impacted;
    guard.points.reserve(forecast.points.size());for(const auto& point:forecast.points)guard.points.push_back({point.x,point.y});
    if(forecast.points.empty())return {};
    // A cached fallback is anchored at its original forecast epoch. Retain
    // that epoch and its already-checked event/closed decision exactly.
    return current_curve(forecast.points.front(),forecast.points.front().t,camera,guard);
}
inline double distance_to_segment(Vec2d point,Vec2d a,Vec2d b){
    const auto delta=b-a;const double length=delta.dot(delta);
    return (point-a-delta*(length>0?std::clamp((point-a).dot(delta)/length,0.,1.):0.)).length();
}
namespace detail {
inline bool outside(const Frame& frame,Vec2d middle,double reach){
    return std::isfinite(reach)&&(middle.x+reach< -32||middle.y+reach< -32||middle.x-reach>frame.camera.width+32||middle.y-reach>frame.camera.height+32);
}
template<class Evaluate,class Acceleration>
void append(Curve& out,const Frame& frame,double begin,double end,int stage,bool planned,
            Evaluate&& evaluate,Acceleration&& acceleration,double maximum_speed,int sectors,
            double tolerance=.3,size_t limit=8192){
    if(!(end>begin)||!std::isfinite(begin+end))return;
    auto sample=[&](double time){++out.evaluations;return evaluate(time);};
    auto emit=[&](State state){out.points.push_back({frame.screen(state),state.t,stage,planned});};
    const auto initial=sample(begin);emit(initial);
    auto refine=[&](auto&& self,State left,State right,int depth)->void{
        const double duration=right.t-left.t,mid=left.t+duration*.5;
        const auto middle=sample(mid);const auto screen=frame.screen(middle);
        const double reach=maximum_speed*duration*.5*frame.camera.scale();
        if(outside(frame,screen,reach)){emit(right);return;}
        const double error=acceleration(left,middle,right)*duration*duration*.125*frame.camera.scale();
        if((!std::isfinite(error)||error>tolerance)&&depth<30&&mid>left.t&&mid<right.t&&out.points.size()+2<limit){
            self(self,left,middle,depth+1);self(self,middle,right,depth+1);
        }else{
            if(!std::isfinite(error)||error>tolerance)out.limited=true;
            else out.maximum_visible_error_bound=std::max(out.maximum_visible_error_bound,error);
            emit(right);
        }
    };
    auto left=initial;
    for(int i=1;i<=sectors;++i){auto right=sample(begin+(end-begin)*double(i)/sectors);refine(refine,left,right,0);left=right;}
}
}
inline Curve conic(State source,const std::string& reference,double end,const Frame& frame,int stage=1,bool planned=true){
    Curve out;if(!(end>source.t)||!celestial_known(reference)||!celestial_known(frame.reference))return out;
    const auto focus=body(reference,source.t);const auto elements=orbital_elements(source,reference);
    const double radius=std::hypot(source.x-focus.x,source.y-focus.y);
    const double periapsis=std::max(1e-6,std::min(radius,number(elements,"rp",radius)));
    const double energy=std::pow(std::hypot(source.vx-focus.vx,source.vy-focus.vy),2)*.5-focus.mu/radius;
    const double speed=std::sqrt(std::max(0.,2*(energy+focus.mu/periapsis)));
    const auto motion=orbit_display_detail::relative_motion_bound(reference,frame.reference);
    auto evaluate=[&](double time){return sample_conic(source,time,reference,focus,elements);};
    auto acceleration=[&](State left,State mid,State right){
        const auto center=body(reference,mid.t);
        const double local_radius=std::hypot(mid.x-center.x,mid.y-center.y);
        // A speed enclosure supplies a conservative local minimum radius;
        // unlike a global point count, refinement follows visible curvature.
        const double low=std::max(periapsis,local_radius-speed*(right.t-left.t)*.5);
        return focus.mu/(low*low)+motion.acceleration;
    };
    detail::append(out,frame,source.t,end,stage,planned,evaluate,acceleration,speed+motion.speed,32);
    return out;
}
inline void append_hermite(Curve& out,State a,State b,const Frame& frame,int stage,bool planned){
    const double duration=b.t-a.t;if(!(duration>0))return;
    const Vec2d position{a.x,a.y},delta{b.x-a.x,b.y-a.y},va{a.vx,a.vy},vb{b.vx,b.vy};
    const auto acceleration_a=(delta*(6/duration)-va*4-vb*2)/duration;
    const auto acceleration_b=(delta*(-6/duration)+va*2+vb*4)/duration;
    const double physical_acceleration=std::max(acceleration_a.length(),acceleration_b.length());
    const auto motion=orbit_display_detail::relative_motion_bound(frame.reference,celestial_root_id());
    const double speed=std::max({va.length(),vb.length(),(delta*(3/duration)-va-vb).length()})+motion.speed;
    auto evaluate=[&](double time){
        const double u=std::clamp((time-a.t)/duration,0.,1.),u2=u*u,u3=u2*u;
        const auto p=position+delta*(-2*u3+3*u2)+va*(duration*(u3-2*u2+u))+vb*(duration*(u3-u2));
        auto state=a;state.x=p.x;state.y=p.y;state.t=time;return state;
    };
    auto acceleration=[&](State,State,State){return physical_acceleration+motion.acceleration;};
    // This interpolates the existing numerical samples and their velocities.
    // It never substitutes a Sun conic for an integrated local trajectory.
    detail::append(out,frame,a.t,b.t,stage,planned,evaluate,acceleration,speed,1);
}
inline void concatenate(Curve& to,Curve from){
    to.evaluations+=from.evaluations;to.limited=to.limited||from.limited;
    to.maximum_visible_error_bound=std::max(to.maximum_visible_error_bound,from.maximum_visible_error_bound);
    to.points.insert(to.points.end(),from.points.begin(),from.points.end());
}
inline Curve segments(const Json& descriptions,const Frame& frame,int first_stage=0){
    Curve out;if(!descriptions.is_array())return out;
    for(const auto& segment:descriptions){
        if(number(segment,"stage")<first_stage||!segment.contains("start")||!segment["start"].is_object())continue;
        const auto source=state_from_json(segment["start"]);const auto reference=text(segment,"reference");
        concatenate(out,conic(source,reference,number(segment,"endTime",source.t),frame,int(number(segment,"stage")),flag(segment,"planned")));
    }
    return out;
}
inline Curve numerical(const Json& points,const Frame& frame,int stop_stage=INT_MAX){
    Curve out;if(!points.is_array())return out;
    for(size_t i=1;i<points.size();++i){
        const auto& left=points[i-1];const auto& right=points[i];
        if(number(right,"stage")>=stop_stage)break;
        if(number(left,"stage")!=number(right,"stage"))continue;
        append_hermite(out,state_from_json(left),state_from_json(right),frame,int(number(right,"stage")),flag(right,"planned"));
    }
    return out;
}
inline Curve maneuver(const Json& preview,const Frame& frame){
    auto descriptions=preview.find("displaySegments");
    if(descriptions==preview.end()||descriptions->empty())return numerical(preview.at("points"),frame);
    const int first_stage=int(number(preview,"numericalBeforeStage",0));
    if(!first_stage)return segments(*descriptions,frame);
    auto curve=numerical(preview.at("points"),frame,first_stage);
    concatenate(curve,segments(*descriptions,frame,first_stage));
    return curve;
}
// The same samples drive the amber plan, hover readout and mouse hits.
// Once a plan exists, the original orbit is drawn separately. Do not
// make hidden pre-burn chords into selectable parts of the new route.
inline Curve node_path(const Json& preview,const Json& burn,const Frame& frame){
    if(!burn.contains("legs")||burn.at("legs").empty())return maneuver(preview,frame);
    Curve curve;
    for(const auto& leg:burn.at("legs")){
        // The integrator ends its last sample precisely at cutoff. The
        // following coast starts at the same state, even for partial burns.
        auto thrust=numerical(leg.at("points"),frame);
        for(auto& sample:thrust.points)sample.powered=true;
        concatenate(curve,std::move(thrust));
        if(leg.contains("coastPoints"))concatenate(curve,numerical(leg.at("coastPoints"),frame));
        else concatenate(curve,segments(leg.at("coast"),frame));
    }
    return curve;
}
inline Curve transfer(const Json& plan,const Frame& frame){
    const auto descriptions=plan.find("displaySegments");
    if(descriptions!=plan.end()&&!descriptions->empty())return segments(*descriptions,frame);
    // Older saves retain complete Lambert states and their explicit central
    // body. Recover that same conic, preserving compatibility with those saves.
    const auto points=plan.find("points");if(points==plan.end()||!points->is_array()||points->size()<2)return {};
    return conic(state_from_json(points->front()),text(plan,"central"),number(points->back(),"t"),frame);
}
inline Json point_json(const Curve& curve){
    Json points=Json::array();for(const auto& p:curve.points)points.push_back({{"screenX",p.screen.x},{"screenY",p.screen.y},{"t",p.time},{"stage",p.stage},{"planned",p.planned}});return points;
}
struct Hit {double distance=INFINITY,time=0;int stage=-1;};
inline Hit nearest(const Curve& curve,Vec2d pointer,double now,int stage=-1){
    Hit best;for(size_t i=1;i<curve.points.size();++i){const auto& a=curve.points[i-1];const auto& b=curve.points[i];
        if(a.stage!=b.stage||(stage>=0&&a.stage!=stage)||b.time<now+2)continue;
        const auto delta=b.screen-a.screen;const double square=delta.dot(delta);
        const double fraction=square>0?std::clamp((pointer-a.screen).dot(delta)/square,0.,1.):0.;
        const double time=a.time+(b.time-a.time)*fraction;if(time<now+2)continue;
        const double distance=(pointer-a.screen-delta*fraction).length();if(distance<best.distance)best={distance,time,a.stage};
    }return best;
}
}
