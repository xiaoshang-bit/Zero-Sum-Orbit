#include "orbit.hpp"
#include "celestial_system.hpp"
#include "orbit_map_coast.hpp"
#include "shape_forecast.hpp"
#include <limits>
#include <stdexcept>
#include <chrono>
#include <set>
#include <array>
namespace moonflight {
Body body(const std::string& id,double t){
    const auto& def=require_celestial_body(id);const auto state=celestial_ephemeris(id,t);
    return {state.position.x,state.position.y,state.velocity.x,state.velocity.y,def.mu,def.radius_km};
}
State circular_state(const std::string& id,double altitude,double phase){auto b=body(id,0);double r=b.r+altitude;if(r<=b.r)throw std::invalid_argument("Orbit is below surface");double v=std::sqrt(b.mu/r);return {b.x+r*std::cos(phase),b.y+r*std::sin(phase),b.vx-v*std::sin(phase),b.vy+v*std::cos(phase),phase+PI/2,0,0};}
State conic_state_at(State s,double time){return conic_state_at(s,time,primary_body(s));}
State conic_state_at(State s,double time,const std::string& reference){
    if(!std::isfinite(time)||std::abs(time-s.t)>1e12)throw std::invalid_argument("Conic propagation exceeds range");
    return sample_conic(s,time,reference,body(reference,s.t),orbital_elements(s,reference));
}
State sample_conic(State s,double time,const std::string& reference,const Body& b,const Json& el){
    if(!std::isfinite(time)||std::abs(time-s.t)>1e12)throw std::invalid_argument("Conic propagation exceeds range");
    const auto future=body(reference,time);
    double a=number(el,"a"),e=number(el,"e"),h=number(el,"h"),dt=time-s.t;
    if(a>0&&e<1-1e-8&&std::abs(h)>1e-9){
        Vec2d direction=e>1e-8?Vec2d{number(el,"ex")/e,number(el,"ey")/e}:Vec2d{s.x-b.x,s.y-b.y}/number(el,"r");
        Vec2d tangent{-direction.y*(h<0?-1:1),direction.x*(h<0?-1:1)},r{s.x-b.x,s.y-b.y};
        double minor=std::sqrt(1-e*e),E0=std::atan2(r.dot(tangent)/(a*minor),r.dot(direction)/a+e),n=std::sqrt(b.mu/(a*a*a));
        double M=std::remainder(E0-e*std::sin(E0)+n*dt,2*PI),E=M,low=-PI,high=PI;
        for(int i=0;i<48;++i){double residual=E-e*std::sin(E)-M;if(residual>0)high=E;else low=E;double next=E-residual/(1-e*std::cos(E));if(next<low||next>high||!std::isfinite(next))next=(low+high)/2;if(std::abs(next-E)<1e-13){E=next;break;}E=next;}
        auto p=direction*(a*(std::cos(E)-e))+tangent*(a*minor*std::sin(E));
        auto v=(direction*(-a*std::sin(E))+tangent*(a*minor*std::cos(E)))*(n/(1-e*std::cos(E)));
        return {future.x+p.x,future.y+p.y,future.vx+v.x,future.vy+v.y,s.theta,s.omega,time};
    }
    if(a<0&&e>1+1e-7&&std::abs(h)>1e-9){
        double A=-a,minor=std::sqrt(e*e-1),n=std::sqrt(b.mu/(A*A*A));Vec2d direction{number(el,"ex")/e,number(el,"ey")/e},tangent{-direction.y*(h<0?-1:1),direction.x*(h<0?-1:1)};
        double H0=std::asinh(Vec2d{s.x-b.x,s.y-b.y}.dot(tangent)/(A*minor)),M=e*std::sinh(H0)-H0+n*dt,H=std::asinh(M/e);
        for(int i=0;i<24;++i){double change=(e*std::sinh(H)-H-M)/(e*std::cosh(H)-1);H-=std::clamp(change,-1.,1.);if(std::abs(change)<1e-12)break;}
        auto p=direction*(A*(e-std::cosh(H)))+tangent*(A*minor*std::sinh(H));auto v=(direction*(-A*std::sinh(H))+tangent*(A*minor*std::cosh(H)))*(n/(e*std::cosh(H)-1));
        return {future.x+p.x,future.y+p.y,future.vx+v.x,future.vy+v.y,s.theta,s.omega,time};
    }
    // Nearly parabolic/radial paths remain open, with bounded integration.
    State q=s;Vec2d p{s.x-b.x,s.y-b.y},v{s.vx-b.vx,s.vy-b.vy};double elapsed=0;
    auto acceleration=[&](Vec2d x){double r=std::max(1.,x.length());return x*(-b.mu/(r*r*r));};
    int budget=8192;
    while(std::abs(dt-elapsed)>1e-7&&budget--){double step=std::copysign(std::min(std::abs(dt-elapsed),std::max(1.,std::abs(dt)/2048)),dt);auto a0=acceleration(p),p2=p+v*(step/2),v2=v+a0*(step/2),p3=p+v2*(step/2),v3=v+acceleration(p2)*(step/2),p4=p+v3*step,v4=v+acceleration(p3)*step;p=p+(v+v2*2+v3*2+v4)*(step/6);v=v+(a0+acceleration(p2)*2+acceleration(p3)*2+acceleration(p4))*(step/6);elapsed+=step;}
    q.x=future.x+p.x;q.y=future.y+p.y;q.vx=future.vx+v.x;q.vy=future.vy+v.y;q.t=time;return q;
}
static OrbitPath orbit_path_in_frame(State s,int samples,double maximum_seconds,const std::string& reference,double stop){
    OrbitPath out;out.reference=reference;samples=std::clamp(samples,32,768);
    auto origin=body(out.reference,s.t);auto el=orbital_elements(s,out.reference);double period=number(el,"period",maximum_seconds);
    bool bound=std::isfinite(period)&&period>0&&number(el,"e")<1-1e-8;
    double open_horizon=std::min(maximum_seconds,172800.);
    if(!bound){
        const auto& def=require_celestial_body(out.reference);
        if(std::isfinite(def.soi_radius_km)&&def.soi_radius_km>0){
            const double speed=std::max(0.05,number(el,"v",1.0));
            const double soi_span=std::clamp(def.soi_radius_km/speed*2.5,172800.,1e8);
            open_horizon=std::min(maximum_seconds,soi_span);
        }else{
            open_horizon=std::min(maximum_seconds,3.15576e7);
        }
    }
    // A finite stop comes from the maneuver map and can be farther away
    // than the legacy open-orbit sample window.
    if(!bound&&std::isfinite(stop))open_horizon=std::min(stop-s.t,1e11);
    double horizon=bound?std::min(period,1e11):open_horizon;
    out.closed=bound&&period<=1e11&&s.t+period<=stop;
    horizon=std::min(horizon,stop-s.t);
    double e=number(el,"e"),a=number(el,"a"),E0=0,M0=0,n=0,surface_time=std::numeric_limits<double>::infinity();
    if(bound&&e>1e-8){E0=std::atan2(((s.x-origin.x)*(s.vx-origin.vx)+(s.y-origin.y)*(s.vy-origin.vy))/(e*std::sqrt(origin.mu*a)),(1-number(el,"r")/a)/e);M0=E0-e*std::sin(E0);n=std::sqrt(origin.mu/(a*a*a));
        if(!irregular_celestial_shape(out.reference)&&number(el,"rp")<origin.r&&number(el,"r")>origin.r){double entry=2*PI-std::acos(std::clamp((1-origin.r/a)/e,-1.,1.)),mean=entry-e*std::sin(entry),elapsed=std::fmod(mean-M0+4*PI,2*PI);surface_time=s.t+elapsed/n;}
    }
    std::vector<std::string> check_bodies;check_bodies.push_back(out.reference);
    for(const auto& child:celestial_children(out.reference))check_bodies.push_back(child);
    if(out.reference=="earth"||out.reference=="moon")for(const auto& id:active_celestial_bodies())if(std::find(check_bodies.begin(),check_bodies.end(),id)==check_bodies.end())check_bodies.push_back(id);
    const ShapeForecast shapes(out.reference,number(el,"rp"),number(el,"ra",std::numeric_limits<double>::infinity()));
    check_bodies.erase(std::remove_if(check_bodies.begin(),check_bodies.end(),irregular_celestial_shape),check_bodies.end());
    const auto at=[&](double time){return sample_conic(s,time,out.reference,origin,el);};
    auto collision=[&](State q){for(const auto& id:check_bodies){auto b=body(id,q.t);if(std::hypot(q.x-b.x,q.y-b.y)<=b.r)return true;}return false;};
    auto display=[&](State q){auto center=body(out.reference,q.t);q.x+=origin.x-center.x;q.y+=origin.y-center.y;return q;};
    State before=s;out.points.push_back(display(s));
    for(int i=1;i<=samples;++i){
        double t=s.t+horizon*i/samples;
        if(bound&&out.closed&&e>1e-8){double E=E0+2*PI*i/samples;t=s.t+(E-e*std::sin(E)-M0)/n;}
        t=std::min({t,surface_time,stop});auto q=at(t);
        double impact_time=shapes.first_impact(before,q,at);
        if(collision(q)||t>=surface_time){
            double low=before.t,high=t;for(int k=0;k<32;++k){double mid=(low+high)/2;if(collision(at(mid)))high=mid;else low=mid;}
            impact_time=std::min(impact_time,(low+high)/2);
        }
        if(std::isfinite(impact_time)){
            out.impact=display(at(impact_time));out.points.push_back(out.impact);out.impacted=true;out.closed=false;break;
        }
        out.points.push_back(display(q));before=q;
    }
    if(out.closed&&!out.points.empty()){out.points.back().x=out.points.front().x;out.points.back().y=out.points.front().y;}
    return out;
}
OrbitPath orbit_path(State s,int samples,double maximum_seconds){
    return orbit_path_in_frame(s,samples,maximum_seconds,primary_body(s),std::numeric_limits<double>::infinity());
}

// Search only the outward branch. A very eccentric *bound* conic can leave
// the sphere before apoapsis and be back inside by the end of one period.
static double outward_crossing(State start,const std::string& reference,double stop){
    const double never=std::numeric_limits<double>::infinity();
    const auto& def=require_celestial_body(reference);
    const double radius=def.soi_radius_km;
    if(def.parent.empty()||!(radius>0)||!std::isfinite(radius)||stop<=start.t)return never;
    const auto el=orbital_elements(start,reference);
    if(number(el,"ra",never)<=radius)return never;
    // Allow time for an inward leg followed by escape, even at zero excess speed.
    const double span=4*std::sqrt(radius*radius*radius/def.mu);
    double lo=start.t,hi=std::min(stop,start.t+std::min({span,number(el,"toApo",never),1e11}));
    auto outside=[&](double t){
        auto p=conic_state_at(start,t,reference);auto center=body(reference,t);
        return std::hypot(p.x-center.x,p.y-center.y)>radius;
    };
    if(!(hi>lo)||!outside(hi))return never;
    for(int i=0;i<48&&hi-lo>1e-6;++i){
        const double mid=lo+(hi-lo)*.5;
        if(outside(mid))hi=mid;else lo=mid;
    }
    return hi;
}

MapCoast planned_map_coast(State start,const std::string& reference,double stop){
    const double crossing=outward_crossing(start,reference,stop);
    const double until=std::min(stop,crossing);
    // Open solar orbits have a finite display horizon. Open local orbits
    // must first reach the parent boundary, even on a slow departure.
    const double span=std::isfinite(until)?until-start.t:3.15576e7;
    auto path=orbit_path_in_frame(start,384,span,reference,until);
    const bool exits=!path.impacted&&std::isfinite(crossing)&&path.points.back().t>=crossing-1e-5;
    const auto end=conic_state_at(start,exits?crossing:path.points.back().t,reference);
    return {std::move(path),end,exits};
}

State planned_coast_state_at(State start,double time){
    // A new node picked on the solar continuation must use that same patch.
    auto reference=primary_body(start);
    while(time>start.t){
        const double crossing=outward_crossing(start,reference,time);
        if(!std::isfinite(crossing))break;
        start=conic_state_at(start,crossing,reference);
        reference=celestial_frame_parent(reference);
    }
    return conic_state_at(start,time,reference);
}

namespace {
std::string& frame_slot(){static thread_local std::string frame="earth";return frame;}
}
void set_gravity_frame(const std::string& frame){if(!celestial_frame_known(frame))throw std::invalid_argument("Unknown gravity frame: "+frame);frame_slot()=frame;}
std::string gravity_frame(){return frame_slot();}
Vec2d gravity(double x,double y,double t){
    const auto central=body(soi_body(x,y,t),t);const Vec2d offset{central.x-x,central.y-y};
    const double r2=offset.dot(offset);Vec2d acceleration=offset*(central.mu/std::max(1.,r2*std::sqrt(r2)));
    // The integrator solves relative to a moving Kepler focus and adds that
    // focus back at the new epoch. Root-frame derivatives (particles and
    // relative-navigation force queries) must include the same transported
    // acceleration, including every ancestor of a nested satellite.
    for(auto at=soi_body(x,y,t);!require_celestial_body(at).parent.empty();at=require_celestial_body(at).parent){
        const auto& definition=require_celestial_body(at);const auto relative=celestial_relative_ephemeris(at,t).position;
        const double radius=relative.length(),frequency=2*PI/definition.orbit_period_s;
        const double effective_mu=frequency*frequency*definition.orbit_radius_km*definition.orbit_radius_km*definition.orbit_radius_km;
        acceleration=acceleration-relative*(effective_mu/(radius*radius*radius));
    }
    return acceleration;
}
State rk4_thrust(State state,double h,const std::function<Vec2d(double)>& thrust){
    if(!std::isfinite(h))throw std::invalid_argument("Invalid integration time");
    // Only orbital integration uses a local frame. Parts, sensors, thermal
    // helpers and collisions always see the same root-inertial state.
    const auto reference=primary_body(state);const auto initial=body(reference,state.t);
    State s=state;s.x-=initial.x;s.y-=initial.y;s.vx-=initial.vx;s.vy-=initial.vy;
    auto f=[&](State q,double t){Vec2d r{q.x,q.y};double r2=r.dot(r);auto a=r*(-initial.mu/std::max(1.,r2*std::sqrt(r2)))+thrust(t);return State{q.vx,q.vy,a.x,a.y};};
    auto offset=[](State q,State k,double d){q.x+=k.x*d;q.y+=k.y*d;q.vx+=k.vx*d;q.vy+=k.vy*d;return q;};
    auto k1=f(s,s.t),k2=f(offset(s,k1,h/2),s.t+h/2),k3=f(offset(s,k2,h/2),s.t+h/2),k4=f(offset(s,k3,h),s.t+h);
    s.x+=h*(k1.x+2*k2.x+2*k3.x+k4.x)/6;s.y+=h*(k1.y+2*k2.y+2*k3.y+k4.y)/6;
    s.vx+=h*(k1.vx+2*k2.vx+2*k3.vx+k4.vx)/6;s.vy+=h*(k1.vy+2*k2.vy+2*k3.vy+k4.vy)/6;s.t+=h;
    const auto next=body(reference,s.t);s.x+=next.x;s.y+=next.y;s.vx+=next.vx;s.vy+=next.vy;return s;
}
State rk4(State s,double h,Vec2d acceleration){return rk4_thrust(s,h,[=](double){return acceleration;});}
double lunar_soi_radius(){return celestial_soi_radius("moon");}
std::string primary_body(State s){return soi_body(s.x,s.y,s.t);}
Json orbital_elements(State s,const std::string& id){auto b=body(id,s.t);double x=s.x-b.x,y=s.y-b.y,vx=s.vx-b.vx,vy=s.vy-b.vy,r=std::hypot(x,y),v=std::hypot(vx,vy),vr=(x*vx+y*vy)/std::max(r,1e-20),h=x*vy-y*vx,energy=v*v/2-b.mu/r,a=energy==0?std::numeric_limits<double>::infinity():-b.mu/(2*energy),ex=(v*v-b.mu/r)*x/b.mu-(x*vx+y*vy)*vx/b.mu,ey=(v*v-b.mu/r)*y/b.mu-(x*vx+y*vy)*vy/b.mu,e=std::hypot(ex,ey),p=h*h/b.mu,rp=p/(1+e),ra=e<1?p/(1-e):std::numeric_limits<double>::infinity(),period=std::numeric_limits<double>::infinity(),apo=period,peri=period;
    if(e<1&&a>0){double n=std::sqrt(b.mu/(a*a*a));period=2*PI/n;if(e>1e-7){double E=std::atan2(vr*r/(e*std::sqrt(b.mu*a)),(1-r/a)/e);if(E<0)E+=2*PI;double M=E-e*std::sin(E);apo=std::fmod(PI-M+2*PI,2*PI)/n;peri=std::fmod(2*PI-M,2*PI)/n;}}
    return {{"body",id},{"x",x},{"y",y},{"vx",vx},{"vy",vy},{"r",r},{"v",v},{"vr",vr},{"h",h},{"vt",h/r},{"angle",std::atan2(y,x)},{"a",a},{"e",e},{"ex",ex},{"ey",ey},{"rp",rp},{"ra",ra},{"period",period},{"toApo",apo},{"toPeri",peri},{"altitudeKm",r-b.r},{"periapsisAltitudeKm",rp-b.r},{"apoapsisAltitudeKm",ra-b.r},{"speedKmS",v}};
}
Json state_to_json(State s){Json out=Json::object();out["x"]=s.x;out["y"]=s.y;out["vx"]=s.vx;out["vy"]=s.vy;out["theta"]=s.theta;out["omega"]=s.omega;out["t"]=s.t;return out;}
State state_from_json(const Json& j){
    if(!j.is_object())throw std::invalid_argument("State must be an object");
    // Canonical state objects are emitted throughout integration. Traverse the
    // seven ordered map nodes once; optional imported metadata uses the normal
    // lookup path. Validation order and every numeric bound remain unchanged.
    const Json* fields[7]={};bool canonical=j.size()==7;
    if(canonical){const auto& object=j.get_ref<const Json::object_t&>();auto item=object.begin();size_t i=0;
        constexpr const char* sorted[]={"omega","t","theta","vx","vy","x","y"};constexpr size_t index[]={5,6,4,2,3,0,1};
        for(;i<7;++i,++item){if(item->first!=sorted[i]){canonical=false;break;}fields[index[i]]=&item->second;}
    }
    double values[7];size_t index=0;for(auto key:{"x","y","vx","vy","theta","omega","t"}){
        const Json* item=nullptr;if(canonical)item=fields[index];else{auto found=j.find(key);if(found!=j.end())item=&*found;}
        if(!item||!item->is_number())throw std::invalid_argument(std::string("Invalid state ")+key);double value=item->get<double>();if(!std::isfinite(value)||std::abs(value)>1e12)throw std::invalid_argument(std::string("Invalid state ")+key);values[index++]=value;
    }
    if(values[6]<0)throw std::invalid_argument("Negative simulation time");return {values[0],values[1],values[2],values[3],values[4],values[5],values[6]};
}
double safe_step(State s,double cap,double curvatureFactor){
    if(!std::isfinite(curvatureFactor)||curvatureFactor<=0)curvatureFactor=.006;curvatureFactor=std::clamp(curvatureFactor,.001,.12);
    const auto central=body(primary_body(s),s.t);const Vec2d r{s.x-central.x,s.y-central.y},v{s.vx-central.vx,s.vy-central.vy};
    const double distance=std::max(1.,r.length());
    double step=std::min({cap,curvatureFactor*std::sqrt(distance*distance*distance/central.mu),.04*distance/std::max(v.length(),.1)});
    // Do not step over an entire small child's SOI during high time warp.
    for(const auto& id:celestial_children(primary_body(s))){const auto b=body(id,s.t);const double gap=std::hypot(s.x-b.x,s.y-b.y)-celestial_soi_radius(id);const double speed=std::hypot(s.vx-b.vx,s.vy-b.vy);if(gap>0&&speed>1e-9)step=std::min(step,std::max(.002,(gap+celestial_soi_radius(id)*.02)/speed*.25));}
    return std::max(.002,step);
}
Json lunar_approach(State source,double horizon_s,int point_budget,const Json& proposed_burns){
    if(!std::isfinite(horizon_s)||horizon_s<=0)throw std::invalid_argument("Invalid lunar forecast horizon");
    horizon_s=std::min(horizon_s,1209600.);point_budget=std::clamp(point_budget,64,640);
    if(!proposed_burns.is_array()||proposed_burns.size()>12)throw std::invalid_argument("Lunar forecast supports at most 12 burns");
    const double soi=lunar_soi_radius(),end=source.t+horizon_s;
    auto radius=[&](State q,const std::string& id){auto b=body(id,q.t);return std::hypot(q.x-b.x,q.y-b.y);};
    auto radial=[&](State q){auto b=body("moon",q.t);return ((q.x-b.x)*(q.vx-b.vx)+(q.y-b.y)*(q.vy-b.vy))/std::max(1.,radius(q,"moon"));};
    bool inMoon=radius(source,"moon")<soi;
    Json result={{"currentBody",inMoon?"moon":"earth"},{"soiRadiusKm",soi},{"inMoonSOI",inMoon},{"encounterFound",inMoon},{"encounterTimeS",inMoon?Json(0):Json(nullptr)},{"entryState",inMoon?state_to_json(source):Json(nullptr)},{"periapsisFound",false},{"periapsisState",nullptr},{"periapsisTimeS",nullptr},{"periapsisAltitudeKm",nullptr},{"apoapsisAltitudeKm",nullptr},{"speedAtPeriapsisMS",nullptr},{"bound",false},{"captureDvMS",nullptr},{"circularizeDvMS",nullptr},{"capturePlanSafe",false},{"capturePlanReason","预测期内未发现月球近月点"},{"events",Json::array()},{"segments",Json::array()},{"incomplete",false},{"reason","horizon"},{"integrationSteps",0},{"appliedBurns",Json::array()},{"endState",state_to_json(source)}};
    Json burns=Json::array();
    if(proposed_burns.is_array())for(const auto& b:proposed_burns)if(b.is_object()&&number(b,"time",-1)>=source.t-1e-7&&number(b,"time")<=end&&std::isfinite(number(b,"dvx"))&&std::isfinite(number(b,"dvy")))burns.push_back(b);
    std::sort(burns.begin(),burns.end(),[](const Json& a,const Json& b){return number(a,"time")<number(b,"time");});
    // A low, closed Earth conic cannot approach the lunar SOI. Keep this common
    // map refresh analytic instead of integrating hundreds of needless orbits.
    auto earth=orbital_elements(source,"earth");
    const double earthOnlyApogee=.5*(EARTH_MOON_DISTANCE-soi);
    if(!inMoon&&burns.empty()&&number(earth,"e")<1&&number(earth,"ra",1e20)<earthOnlyApogee){
        auto curve=orbit_path(source,std::min(point_budget-1,384),horizon_s);Json points=Json::array();auto now=body(curve.reference,source.t);
        for(auto q:curve.points){auto future=body(curve.reference,q.t);q.x+=future.x-now.x;q.y+=future.y-now.y;points.push_back(state_to_json(q));}
        result["segments"].push_back({{"body","earth"},{"points",points},{"closed",curve.closed},{"stage",0},{"planned",false}});
        result["reason"]="earth-orbit-outside-lunar-soi";result["endState"]=points.back();
        if(curve.impacted){auto impact=curve.impact;auto future=body(curve.reference,impact.t);impact.x+=future.x-now.x;impact.y+=future.y-now.y;result["events"].push_back({{"kind","impact"},{"body","earth"},{"time",impact.t},{"state",state_to_json(impact)}});result["reason"]="impact";}
        return result;
    }
    State s=source,pe{};bool foundPe=false,passedApo=false;double firstPeTime=0,localOrbitStart=source.t;int stage=0,attempts=0;size_t burnIndex=0;
    Json segment={{"body",inMoon?"moon":"earth"},{"points",Json::array({state_to_json(s)})},{"closed",false},{"stage",stage},{"planned",stage>0}};
    auto append=[&](State q){auto& p=segment["points"];if(p.empty()||std::abs(number(p.back(),"t")-q.t)>1e-7||std::hypot(number(p.back(),"vx")-q.vx,number(p.back(),"vy")-q.vy)>1e-10)p.push_back(state_to_json(q));};
    auto split=[&](State q){append(q);result["segments"].push_back(segment);segment={{"body",inMoon?"moon":"earth"},{"points",Json::array({state_to_json(q)})},{"closed",false},{"stage",stage},{"planned",stage>0}};};
    auto event=[&](const std::string& kind,State q,const std::string& frame){result["events"].push_back({{"kind",kind},{"body",frame},{"time",q.t},{"state",state_to_json(q)}});};
    // Refine events in the same inertial state, without patching position or
    // velocity at the reference-frame change.
    auto refine=[&](State a,double h,const std::function<double(State)>& f){double low=0,high=h,sign0=f(a);for(int i=0;i<26;++i){double mid=(low+high)/2;if((f(rk4(a,mid))>=0)==(sign0>=0))low=mid;else high=mid;}return rk4(a,(low+high)/2);};
    double spacing=horizon_s/std::max(32,point_budget-32),nextSample=source.t+spacing,step=60.;
    const auto wallStart=std::chrono::steady_clock::now();
    while(s.t<end-1e-7){
        if(++attempts>8192){result["incomplete"]=true;result["reason"]="integration-step-budget";break;}
        if((attempts&63)==0&&std::chrono::steady_clock::now()-wallStart>std::chrono::milliseconds(120)){result["incomplete"]=true;result["reason"]="integration-time-budget";break;}
        while(burnIndex<burns.size()&&number(burns[burnIndex],"time")<=s.t+1e-6){
            append(s);auto before=s;const auto& b=burns[burnIndex++];Vec2d delta{number(b,"dvx"),number(b,"dvy")};
            if(b.contains("prograde")||b.contains("vector")){Vec2d impulse;if(b.contains("vector")&&b["vector"].is_object())impulse={number(b["vector"],"x"),number(b["vector"],"y")};else{auto el=orbital_elements(s,primary_body(s));double v=std::max(1e-12,number(el,"v")),sense=number(el,"h")<0?-1:1;Vec2d pro{number(el,"vx")/v,number(el,"vy")/v},rad{number(el,"vy")/v*sense,-number(el,"vx")/v*sense};impulse=pro*number(b,"prograde")+rad*number(b,"radial");}delta=(impulse-Vec2d{number(b,"deliveredX"),number(b,"deliveredY")})/1000.;}
            s.vx+=delta.x;s.vy+=delta.y;localOrbitStart=s.t;passedApo=false;++stage;split(s);
            result["appliedBurns"].push_back({{"id",b.value("id",Json(nullptr))},{"time",s.t},{"before",state_to_json(before)},{"after",state_to_json(s)}});
        }
        if(stage>0&&burnIndex==burns.size()&&!inMoon&&!flag(result,"encounterFound")){
            auto el=orbital_elements(s,"earth");
            if(number(el,"e")<1&&number(el,"ra",1e20)<earthOnlyApogee){
                auto curve=orbit_path(s,std::min(point_budget-32,384));auto from=body("earth",s.t);
                for(auto q:curve.points){auto future=body("earth",q.t);q.x+=future.x-from.x;q.y+=future.y-from.y;append(q);s=q;}
                segment["closed"]=curve.closed;result["reason"]="post-burn-earth-orbit-outside-lunar-soi";
                if(curve.impacted){event("impact",s,"earth");result["reason"]="impact";}
                break;
            }
        }
        double cap=1200.;for(auto id:{"earth","moon"}){auto b=body(id,s.t);double r=std::max(1.,radius(s,id));cap=std::min(cap,.2*std::sqrt(r*r*r/b.mu));}
        if(inMoon){double r=std::max(1.,radius(s,"moon"));cap=std::min(cap,.05*std::sqrt(r*r*r/MU_MOON));}
        double h=std::min({step,cap,end-s.t,nextSample-s.t,burnIndex<burns.size()?std::max(0.,number(burns[burnIndex],"time")-s.t):1e30});
        if(h<1e-7){if(nextSample<=s.t+1e-7){append(s);nextSample+=spacing;continue;}break;}
        auto full=rk4(s,h),half=rk4(rk4(s,h/2),h/2);double distance=std::min(radius(s,"earth"),radius(s,"moon"));
        double posError=std::hypot(full.x-half.x,full.y-half.y)/(15*(.001+distance*1e-8)),velError=std::hypot(full.vx-half.vx,full.vy-half.vy)/(15*2e-7),error=std::max(posError,velError);
        if(!std::isfinite(error)){result["incomplete"]=true;result["reason"]="non-finite-integration";break;}
        if(error>1&&h>.01){step=std::max(.01,h*std::clamp(.9*std::pow(error,-.2),.1,.8));continue;}
        State q=half;step=std::min(1200.,h*std::clamp(error>1e-12?.9*std::pow(error,-.2):2.,.5,2.));
        bool impacted=false;for(auto id:{"earth","moon"})if(radius(q,id)<=body(id,q.t).r){q=refine(s,h,[&](State p){return radius(p,id)-body(id,p.t).r;});append(q);event("impact",q,id);result["reason"]="impact";s=q;impacted=true;break;}
        if(impacted)break;
        bool nextMoon=radius(q,"moon")<soi;
        if(nextMoon!=inMoon){
            q=refine(s,h,[&](State p){return radius(p,"moon")-soi;});
            append(q);std::string from=inMoon?"moon":"earth",to=nextMoon?"moon":"earth";inMoon=nextMoon;
            event(inMoon?"soi-entry":"soi-exit",q,"moon");auto& e=result["events"].back();e["from"]=from;e["to"]=to;split(q);
            if(inMoon&&!flag(result,"encounterFound")){result["encounterFound"]=true;result["encounterTimeS"]=q.t-source.t;result["entryState"]=state_to_json(q);}
            s=q;if(inMoon)localOrbitStart=q.t;step=std::min(step,60.);
            if(!inMoon&&foundPe&&burnIndex>=burns.size()){result["reason"]="post-encounter-escape";break;}
            // Event rounding may leave a state nanometres outside the new
            // frame. Track the explicit crossing, not equality at the surface.
            continue;
        }
        if(inMoon&&radial(s)<-1e-8&&radial(q)>=0){
            auto p=refine(s,h,radial);event("periapsis",p,"moon");append(p);
            if(!foundPe){foundPe=true;pe=p;firstPeTime=p.t;}
            else if(passedApo&&burnIndex>=burns.size()){s=p;result["reason"]="complete-lunar-orbit";break;}
        }else if(inMoon&&foundPe&&radial(s)>1e-8&&radial(q)<=0){auto p=refine(s,h,radial);event("apoapsis",p,"moon");append(p);passedApo=true;}
        s=q;double localSpacing=spacing;if(inMoon){double r=radius(s,"moon");localSpacing=std::min(spacing,.05*std::sqrt(r*r*r/MU_MOON));}
        if(inMoon||s.t>=nextSample-1e-7||s.t-number(segment["points"].back(),"t")>=localSpacing)append(s);
        if(s.t>=nextSample-1e-7)nextSample+=spacing;
        // A nearly circular lunar orbit has no numerically distinct apsides;
        // one full local period suffices for a useful map instead of seven days.
        if(inMoon&&burnIndex>=burns.size()){auto el=orbital_elements(s,"moon");double period=number(el,"period",1e30);if(s.t-localOrbitStart>period*1.1&&period<172800&&number(el,"ra",1e30)<soi){result["reason"]="complete-lunar-orbit";break;}}
    }
    append(s);if(!segment["points"].empty())result["segments"].push_back(segment);result["endState"]=state_to_json(s);result["integrationSteps"]=std::min(attempts,8192);
    // Uniform time samples alone under-resolve a short lunar periapsis. Sample
    // that curvature locally, then decimate in linear time if necessary while
    // preserving every segment endpoint, maneuver and apsis/impact marker.
    std::set<long long> markedTimes;for(const auto& e:result["events"])markedTimes.insert(std::llround(number(e,"time")*1e5));for(const auto& b:result["appliedBurns"])markedTimes.insert(std::llround(number(b,"time")*1e5));
    auto marked=[&](const Json& points,size_t i){return i==0||i+1==points.size()||markedTimes.count(std::llround(number(points[i],"t")*1e5))!=0;};
    size_t totalPoints=0,pins=0;for(const auto& seg:result["segments"]){const auto& points=seg["points"];totalPoints+=points.size();for(size_t i=0;i<points.size();++i)if(marked(points,i))++pins;}
    if(totalPoints>size_t(point_budget)){
        size_t free=totalPoints-pins,keep=size_t(point_budget)>pins?size_t(point_budget)-pins:0,index=0;
        for(auto& seg:result["segments"]){Json selected=Json::array();const auto& points=seg["points"];for(size_t i=0;i<points.size();++i){bool retain=marked(points,i);if(!retain){retain=free&&((index+1)*keep/free>index*keep/free);++index;}if(retain)selected.push_back(points[i]);}seg["points"]=std::move(selected);}
    }
    auto moonOrbit=orbital_elements(s,"moon");bool endBound=number(moonOrbit,"e",2)<1&&number(moonOrbit,"ra",1e30)<soi;
    auto currentMoon=orbital_elements(source,"moon");result["currentBound"]=flag(result,"inMoonSOI")&&number(currentMoon,"e",2)<1;
    result["bound"]=endBound&&radius(s,"moon")<soi;result["predictedBound"]=result["bound"];
    if(foundPe){
        auto b=body("moon",pe.t);auto el=orbital_elements(pe,"moon");double r=number(el,"r"),speed=number(el,"v"),alt=r-R_MOON,circular=std::sqrt(MU_MOON/r),apo=std::max(r*1.01,soi*.5),capture=std::sqrt(MU_MOON*(2/r-2/(r+apo)));
        result["periapsisFound"]=true;result["periapsisState"]=state_to_json(pe);result["periapsisTimeS"]=firstPeTime-source.t;result["periapsisAltitudeKm"]=alt;result["speedAtPeriapsisMS"]=speed*1000;
        result["apoapsisAltitudeKm"]=flag(result,"bound")?Json(number(moonOrbit,"ra")-R_MOON):number(el,"e",2)<1?Json(number(el,"ra")-R_MOON):Json(nullptr);
        result["captureDvMS"]=std::max(0.,speed-capture)*1000;result["circularizeDvMS"]=std::max(0.,speed-circular)*1000;
        result["capturePlanSafe"]=alt>=100&&firstPeTime-source.t>=1&&!flag(result,"incomplete");
        result["capturePlanReason"]=alt<100?"预测近月点低于100km默认捕获高度":firstPeTime-source.t<1?"近月点已到达，请手动制动":flag(result,"incomplete")?"预测尚未完成":"可在近月点沿月球相对速度反向制动";
        result["periapsisBound"]=number(el,"e",2)<1;
    }
    return result;
}
bool segment_occluded(Vec2d a,Vec2d b,double t){
    const auto d=b-a;const double length=d.dot(d);if(length<1e-20)return false;
    for(const auto& definition:celestial_bodies()){auto center=body(definition.id,t);const double u=std::clamp((Vec2d{center.x,center.y}-a).dot(d)/length,0.,1.);if(u>0&&u<1&&(a+d*u-Vec2d{center.x,center.y}).length()<center.r)return true;}return false;
}
double sunlight_visibility(Vec2d p,double t){const auto star=body(celestial_root_id(),t);return segment_occluded(p,{star.x,star.y},t)?0.:1.;}
}



