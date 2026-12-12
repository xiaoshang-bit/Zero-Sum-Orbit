#include "godot/app.hpp"
#include "core/celestial.hpp"
#include "core/navigation.hpp"
#include "navigation_lunar.hpp"
using namespace moonflight;
namespace godot {
bool apply_celestial_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind.rfind("earth-",0)!=0&&kind.rfind("moon-",0)!=0&&kind!="lunar-tli")return false;
    bool lunar=kind.rfind("moon-",0)==0;std::string id=lunar?"moon":"earth";double epoch=kind.find("quarter")!=std::string::npos?celestial_spin_period(id)*.25:kind.find("period")!=std::string::npos?celestial_spin_period(id):0;
    app.sim->reset(app.catalog->presets[0],false);app.sim->time=epoch;auto s=circular_state(id,400,.4);auto initial=body(id,0),current=body(id,epoch);s.x+=current.x-initial.x;s.y+=current.y-initial.y;s.vx+=current.vx-initial.vx;s.vy+=current.vy-initial.vy;s.t=epoch;app.sim->player()->state=s;
    app.map_view=true;app.map_focus=id;app.camera={};app.span_km=lunar?6500:23000;app.page="flight";app.started=true;app.sim->paused=true;app.paused_before_menu=true;app.flight_drawer="";app.preferences["showOrbit"]=true;
    Json evidence={{"case",kind},{"body",id},{"simulationTimeS",epoch},{"spinPeriodS",celestial_spin_period(id)},{"spinRad",celestial_spin_angle(id,epoch)},{"lunarSoiKm",lunar_soi_radius()}};
    if(kind=="moon-orbit-off"){app.preferences["showOrbit"]=false;app.map_focus="earth";app.span_km=900000;app.camera={EARTH_MOON_DISTANCE*.30,0};}
    else if(kind=="lunar-tli"){
        app.sim->player()->state=circular_state("earth",400,.08993599303419941);app.map_focus="earth";app.sim->target_id="body:moon";app.span_km=900000;app.camera={EARTH_MOON_DISTANCE*.42,0};auto node=maneuver_add_node(*app.sim,120);maneuver_edit_node(*app.sim,text(node,"id"),{{"prograde",3083.774061200613}});auto approach=navigation_lunar_preview(&app,true,true);if(!flag(approach,"encounterFound"))throw std::runtime_error("LEO injection fixture did not find lunar encounter");evidence["encounterFound"]=true;evidence["periapsisAltitudeKm"]=number(approach,"periapsisAltitudeKm");evidence["periapsisTimeS"]=number(approach,"periapsisTimeS");evidence["segments"]=approach["segments"].size();
    }else if(kind=="moon-soi-flyby"||kind=="moon-soi-capture"||kind=="moon-capture-close"){
        double pe_epoch=70000,r=R_MOON+200;auto m=body("moon",pe_epoch);State start{m.x+r,m.y,m.vx,m.vy+std::sqrt(MU_MOON*2.5/r),0,0,pe_epoch};while(start.t>1e-9)start=rk4(start,-std::min(10.,start.t));app.sim->player()->state=start;app.sim->time=start.t;app.sim->target_id="body:moon";app.map_focus="earth";app.span_km=850000;app.camera={EARTH_MOON_DISTANCE*.45,0};
        auto approach=navigation_lunar_preview(&app,true,true);if(!flag(approach,"encounterFound"))throw std::runtime_error("Lunar capture fixture did not find the physical encounter");evidence["encounterFound"]=true;evidence["encounterTimeS"]=number(approach,"encounterTimeS");evidence["periapsisAltitudeKm"]=number(approach,"periapsisAltitudeKm");evidence["segments"]=approach["segments"].size();
        if(kind=="moon-soi-capture"||kind=="moon-capture-close"){auto node=plan_lunar_capture(*app.sim);app.set_meta("navigation_selected",true);approach=navigation_lunar_preview(&app,true,true);app.map_focus="moon";app.camera={};app.span_km=kind=="moon-capture-close"?8500:140000;evidence["predictedBound"]=flag(approach,"predictedBound");evidence["captureNode"]=node;evidence["segments"]=approach["segments"].size();}
    }
    app.set_meta("fixture_verification",String::utf8(evidence.dump().c_str()));app.rebuild();
    if(kind=="earth-hover"||kind=="moon-hover"||kind=="earth-hover-leave"){Ref<InputEventMouseMotion> motion;motion.instantiate();motion->set_position(app.canvas->get_size()*.5);app.canvas_input(app.canvas,"flight",motion);if(kind=="earth-hover-leave")app.canvas->emit_signal("mouse_exited");}
    return true;
}
}
