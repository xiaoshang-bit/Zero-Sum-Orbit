#pragma once
#include "core/flight_optical_sink.hpp"
#include "core/ciws_munition.hpp"
#include "flight_round_visual.hpp"
#include <vector>
#include <deque>

namespace moonflight {
struct FlightRoundStroke {
    Vec2d start,end;
    double start_t,end_t,diameter_m;
    bool tracer;
    std::array<double,3> rgb;
    double optical_age,first_draw_s=-1;
};
inline bool railgun_optical_round(const Json& shot){return text(shot,"gunId")=="railgun"||text(shot,"kind")=="railgun";}
inline bool chemical_optical_tracer(const Json& shot){
    return !railgun_optical_round(shot)&&number(shot,"tracerBurnS")>0&&number(shot,"tracerMassKg")>0&&number(shot,"tracerRadiusM")>0;
}
inline ThermalEmission gun_optical_emission(const Json& shot,double age){
    // The coilgun uses the same adjustable magazine and payload serializer
    // as the CIWS. Its genuine AP round has all three tracer quantities zero.
    if(!railgun_optical_round(shot)&&shot.contains("tracerBurnS"))return projectile_tracer_emission(shot,age);
    // Short muzzle-heated optical signature for the unpowered railgun slug.
    // Its disappearance has no effect on ballistic lifetime or damage.
    return thermal_emission(285.+5300.*std::exp(-std::max(0.,age)/.85),.82);
}
struct FlightContactLight {
    Vec2d position,velocity_ms,normal;
    double time,energy,first_draw_s=-1;
};
class FlightOpticalFrame final : public FlightOpticalSink {
    const Simulation* world=nullptr;
    State eye{};
    Vec2d pan{},viewport{};
    double scale=0,last_time=-1;
    bool has_tick=false,clear_display=false;
    static Vec2d point(const Json& q){return {number(q,"x"),number(q,"y")};}
public:
    bool show_contacts=true;
    static constexpr size_t max_strokes=2048,max_lights=64;
    static constexpr double shutter_seconds=.11;
    std::deque<FlightRoundStroke> strokes;
    std::vector<FlightContactLight> lights;
    unsigned sampled=0,dropped=0,culled=0,contacts_sampled=0,contacts_dropped=0;
    Vec2d project_at(Vec2d p,double t)const{
        const double dt=t-eye.t;
        return {viewport.x*.5+(((p.x-eye.x)-eye.vx*dt)*1000.-pan.x)*scale,
                viewport.y*.5-(((p.y-eye.y)-eye.vy*dt)*1000.-pan.y)*scale};
    }
    void camera(State observed,Vec2d offset,Vec2d size,double px_m){eye=observed;pan=offset;viewport=size;scale=px_m;}
    void begin(const Simulation& scene,State observed,Vec2d offset,Vec2d size,double px_m,double now_s){
        if(world!=&scene||observed.t<last_time-1e-6){strokes.clear();lights.clear();clear_display=false;has_tick=false;}
        if(!has_tick)sampled=dropped=culled=contacts_sampled=contacts_dropped=0;
        world=&scene;last_time=observed.t;camera(observed,offset,size,px_m);has_tick=true;
        while(!strokes.empty()&&strokes.front().first_draw_s>=0&&now_s-strokes.front().first_draw_s>=shutter_seconds)strokes.pop_front();
        lights.erase(std::remove_if(lights.begin(),lights.end(),[&](const auto& flash){return flash.first_draw_s>=0&&now_s-flash.first_draw_s>=.32;}),lights.end());
    }
    bool captured_tick()const{return has_tick;}
    bool needs_draw()const{return clear_display||!strokes.empty()||!lights.empty();}
    double presented_age(FlightContactLight& flash,double now_s){
        if(flash.first_draw_s<0)flash.first_draw_s=now_s;
        return std::max(0.,now_s-flash.first_draw_s);
    }
    void presented(){clear_display=!strokes.empty()||!lights.empty();has_tick=false;}
    void round_segment(const Json& shot,const State& from,const State& to)override{
        ++sampled;
        const Vec2d start{from.x,from.y},end{to.x,to.y};
        const double diameter=2.*number(shot,"radiusM",.01);
        if(!clip_round_segment(project_at(start,from.t),project_at(end,to.t),viewport,std::clamp(diameter*scale,2.,8.)).visible){++culled;return;}
        const bool tracer=chemical_optical_tracer(shot);
        const double age=std::max(0.,(from.t+to.t)*.5-number(shot,"firedAtS",to.t-number(shot,"age")));
        const auto heat=gun_optical_emission(shot,age);if(!heat.visible)return;
        std::array<double,3> rgb;for(size_t i=0;i<3;++i)rgb[i]=heat.rgb[i]*std::clamp(heat.intensity,0.,1.);
        if(strokes.size()>=max_strokes){strokes.pop_front();++dropped;}
        strokes.push_back({start,end,from.t,to.t,diameter,tracer,rgb,age});
    }
    void contact(const Json& event)override{
        if(!show_contacts)return;
        const double energy=number(event,"depositedEnergyJ",number(event,"opticalEnergyScaleJ"));
        if(energy<=0||!event.contains("position")||!event.contains("normal"))return;
        const auto position=point(event.at("position"));const double t=number(event,"time");
        const auto screen=project_at(position,t);
        if(screen.x<-30||screen.x>viewport.x+30||screen.y<-30||screen.y>viewport.y+30)return;
        ++contacts_sampled;if(lights.size()>=max_lights){++contacts_dropped;return;}
        const auto v=event.find("targetSurfaceVelocityMS");
        lights.push_back({position,v==event.end()?Vec2d{}:point(*v),point(event.at("normal")),t,energy});
    }
};
}
