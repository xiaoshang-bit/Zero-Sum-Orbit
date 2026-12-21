#include "core/projectiles.hpp"
#include "godot/app.hpp"
#include "core/navigation.hpp"
#include "navigation_lunar.hpp"
#include "navigation_scene.hpp"
#include "orbit_display.hpp"
#include "maneuver_drag.hpp"
#include "navigation_display.hpp"
#include "key_bindings.hpp"
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/input.hpp>

using namespace moonflight;
namespace godot {
namespace {
String ns(const std::string& s){return String::utf8(s.c_str());}
std::string raw(const String& s){return s.utf8().get_data();}
Json metadata_json(MoonFlightApp* app,String key,Json fallback=Json::object()){if(!app->has_meta(key))return fallback;return Json::parse(raw(String(app->get_meta(key))));}
Vector2 metadata_vector(MoonFlightApp* app,String key,Vector2 fallback={}){return app->has_meta(key)?Vector2(app->get_meta(key)):fallback;}
bool metadata_flag(MoonFlightApp* app,String key,bool fallback=false){return app->has_meta(key)?bool(app->get_meta(key)):fallback;}
const Json& array_field(const Json& data,const char* key){static const Json empty=Json::array();auto found=data.find(key);return found!=data.end()&&found->is_array()?*found:empty;}
struct Projection {
    Vector2 center;Vec2d base;double scale;
    Vector2 operator()(double x,double y)const{return center+Vector2(float((x-base.x)*scale),float(-(y-base.y)*scale));}
    Vec2d precise(const Json& p)const{if(p.contains("screenX"))return {number(p,"screenX"),number(p,"screenY")};return {center.x+(number(p,"x")-base.x)*scale,center.y-(number(p,"y")-base.y)*scale};}
    Vector2 operator()(const Json& p)const{auto at=precise(p);return {float(at.x),float(at.y)};}
};
Projection projection(MoonFlightApp* app,MoonFlightCanvas* view){auto b=app->map_reference();return {view->get_size()*.5,{b.x+app->camera.x,b.y+app->camera.y},std::min(view->get_size().x,view->get_size().y)/std::max(1e-9,app->span_km)};}
Json common_map_site(MoonFlightApp* app,Json site){if(!site.is_object())return site;auto frame=app->map_frame_body();auto at=body(frame,number(site,"t")),now=body(frame,app->sim->time);site["x"]=(number(site,"x")-at.x)+now.x;site["y"]=(number(site,"y")-at.y)+now.y;return site;}
Json node_site(MoonFlightApp* app,const Json& info,bool lunar_map=false){
    (void)lunar_map;
    return common_map_site(app,info.value("before",info.value("point",info.value("site",Json::object()))));
}
Json lunar_periapsis_site(MoonFlightApp* app,const Json& forecast){auto site=forecast.value("periapsisState",Json());if(!site.is_object()||number(forecast,"periapsisTimeS",-1)<1)return Json();return common_map_site(app,std::move(site));}
Json impact_map_site(MoonFlightApp* app,const Json& impact,const Json& data){
    const double epoch=number(impact,"t",app->sim->time);
    for(const auto& segment:array_field(data,"displaySegments"))if(flag(segment,"planned")&&segment.contains("start")){
        const auto source=state_from_json(segment["start"]);const auto reference=text(segment,"reference");
        if(epoch>=source.t-1e-6&&epoch<=number(segment,"endTime",source.t)+1e-6&&celestial_known(reference))return common_map_site(app,state_to_json(conic_state_at(source,epoch,reference)));
    }
    // Legacy display impacts were anchored to the patch body's current epoch.
    // Undo that presentation shift before applying the selected map frame.
    auto reference=primary_body(app->sim->player()->state);
    for(const auto& node:array_field(data,"nodes"))if(flag(node,"committed")&&flag(node,"reachable")&&number(node,"time")<=epoch&&node.contains("after"))reference=primary_body(state_from_json(node["after"]));
    auto state=impact;const auto before=body(reference,app->sim->time),future=body(reference,epoch);
    state["x"]=(number(impact,"x")-before.x)+future.x;state["y"]=(number(impact,"y")-before.y)+future.y;
    return common_map_site(app,std::move(state));
}
// Drawing and pointer picking use the same refined screen samples. Numerical
// source states remain untouched; map/frame changes rebuild presentation only.
const NavigationPath& navigation_map_preview(MoonFlightApp* app,NavigationScene& scene,const Projection& project){
    auto& path=scene.path;
    const auto& forecast=scene.map_forecast();
    const auto& burn=forecast.burn;
    const bool powered=flag(forecast.data,"powered");
    const navigation_display::Frame frame{{project.base,project.center.x*2,project.center.y*2,app->span_km},app->map_frame_body(),app->sim->time};
    // Only translation changes when tracking a ship in the same map frame.
    // Keep within the sampler's 32 px offscreen guard, including hit radius.
    const auto center=body(frame.reference,frame.epoch);
    const Vec2d origin{(center.x-project.base.x)*project.scale,(project.base.y-center.y)*project.scale};
    const auto offset=origin-path.origin;
    if((powered||scene.drag_node.is_object())&&path.revision==scene.revision&&path.reference==frame.reference&&
        path.span==app->span_km&&path.width==frame.camera.width&&path.height==frame.camera.height&&
        offset.length()<=16.){
        path.delta=offset;
        path.hit=true;
        return path;
    }
    path.hit=false;
    auto data=forecast.data;
    const auto primary=primary_body(app->sim->player()->state);
    const bool in_earth_moon=primary=="earth"||primary=="moon";
    navigation_display::Curve curve;bool lunar_map=false;
    if(powered){
        curve=navigation_display::node_path(data,burn,frame);
    }else if(in_earth_moon){const auto& lunar=navigation_lunar_preview(app);
        // A long period alone is not a lunar encounter. An empty worker
        // result must never erase the resolved post-burn map.
        lunar_map=!array_field(lunar,"segments").empty()&&
            (flag(lunar,"encounterFound")||flag(lunar,"inMoonSOI")||
             (flag(data,"longTransfer")&&text(lunar,"reason")=="impact"));
        if(lunar_map){
            data["lunarMap"]=true;Json impacts=Json::array();
            for(const auto& segment:array_field(lunar,"segments")){auto points=array_field(segment,"points");for(auto& point:points){point["stage"]=number(segment,"stage");point["planned"]=flag(segment,"planned");}navigation_display::concatenate(curve,navigation_display::numerical(points,frame));}
            for(const auto& event:array_field(lunar,"events"))if(text(event,"kind")=="impact"){auto site=common_map_site(app,event.at("state"));site["planned"]=!app->sim->nodes.empty();impacts.push_back(std::move(site));}
            data["impacts"]=std::move(impacts);
        }
    }
    if(!powered&&!lunar_map)curve=navigation_display::maneuver(data,frame);
    if(!powered&&(text(burn,"reason")=="unpowered"||text(burn,"reason")=="fuel")){
        curve.points.erase(std::remove_if(curve.points.begin(),curve.points.end(),[](const auto& sample){return sample.planned;}),curve.points.end());
        data["impacts"]=Json::array();
    }
    data.erase("points");data.erase("displayPoints");
    data["screenSampling"]={{"points",curve.points.size()},{"evaluations",curve.evaluations},{"errorBoundPixels",curve.maximum_visible_error_bound},{"limited",curve.limited},{"reference",frame.reference}};
    auto& stats=data["screenSampling"];
    if(!curve.points.empty())stats["endTime"]=curve.points.back().time;
    stats["simulationEndTime"]=number(data,"end");
    const auto& legs=array_field(data,"displaySegments");
    if(powered){
        const auto& last=burn.at("legs").back();
        stats["endReason"]=last.contains("impact")?"impact":text(last,"reason");
        stats["segments"]=burn.at("legs").size();
    }else if(!lunar_map&&!legs.empty()){
        stats["endReason"]=text(legs.back(),"endReason");
        stats["finalBody"]=text(legs.back(),"reference");
        stats["segments"]=legs.size();
    }else if(lunar_map)stats["endReason"]="lunar-forecast";
    path.revision=scene.revision;path.reference=frame.reference;
    path.span=app->span_km;path.width=frame.camera.width;path.height=frame.camera.height;
    path.origin=origin;path.delta={};
    path.curve=std::move(curve);path.data=std::move(data);
    return path;
}
Json* raw_node(MoonFlightApp* app,const std::string& id){for(auto& n:app->sim->nodes)if(text(n,"id")==id)return &n;return nullptr;}
constexpr float plan_line_width=1.25f;
constexpr float node_radius=3.5f;
constexpr float grip_radius=8.5f;
constexpr float handle_distance=44.f;
constexpr float handle_radius=7.f;
constexpr float center_hit_radius=17.f,handle_hit_radius=16.f;
// Keep the larger pointer targets without letting a handle steal a center drag.
static_assert(handle_distance>center_hit_radius+handle_hit_radius);
struct VisibleSegments {int burn=0,coast=0;};
VisibleSegments draw_planned_path(MoonFlightCanvas* view,const NavigationPath& track,const Projection& project,Color coast){
    const auto& points=track.curve.points;
    const Color thrust(1.f,.16f,.16f,coast.a);
    VisibleSegments visible;
    bool powered=false;
    PackedVector2Array path;
    // A closed final coast can come back over its own ignition arc. Submit
    // those thrust spans last so their red line survives at distant zooms.
    std::vector<PackedVector2Array> thrust_paths;
    auto flush=[&](){
        if(path.size()>1){
            if(powered)thrust_paths.push_back(path);
            else view->draw_polyline(path,coast,plan_line_width,true);
        }
        path=PackedVector2Array();
    };
    for(size_t i=1;i<points.size();++i){const auto& before=points[i-1];const auto& after=points[i];
        if(!before.planned||!after.planned||before.stage!=after.stage){flush();continue;}
        const bool burning=before.powered&&after.powered;
        if(powered!=burning){flush();powered=burning;}
        auto a=before.screen+track.delta,b=after.screen+track.delta;
        if(!celestial_map::clip_segment(a,b,project.center.x*2,project.center.y*2)){flush();continue;}
        if((b-a).length()<1e-7)continue;
        if(powered)++visible.burn;else ++visible.coast;
        const Vector2 first(float(a.x),float(a.y)),last(float(b.x),float(b.y));
        if(!path.is_empty()&&path[path.size()-1].distance_to(first)>.01f)flush();
        if(path.is_empty())path.push_back(first);path.push_back(last);
    }flush();
    for(const auto& span:thrust_paths)view->draw_polyline(span,thrust,plan_line_width,true);
    return visible;
}
navigation_display::Hit nearest_point(const NavigationPath& track,Vector2 pointer,double now,int stage=-1){
    return navigation_display::nearest(track.curve,Vec2d{pointer.x,pointer.y}-track.delta,now,stage);
}
bool on_original_orbit(MoonFlightApp* app,MoonFlightCanvas* view,const Projection& project,Vector2 pointer){
    OrbitDisplayCurve display;const bool continuous=orbit_display_conic(app->sim->player()->state,app->sim->time,project.scale,display);
    const celestial_map::Projection camera{project.base,project.center.x*2,project.center.y*2,app->span_km};
    auto hit=[&](Vec2d before,Vec2d after){auto p=camera.project(before),q=camera.project(after);if(!celestial_map::clip_segment(p,q,camera.width,camera.height))return false;return navigation_display::distance_to_segment({pointer.x,pointer.y},p,q)<=14;};
    if(continuous){const auto visible=navigation_display::current_curve(app->sim->player()->state,app->sim->time,camera,display);for(size_t i=1;i<visible.points.size();++i)if(hit(visible.points[i-1],visible.points[i]))return true;return false;}
    // Open/high-transfer fallback picking uses the same cached curve actually
    // rendered, rather than the old event-only simulation.prediction snapshot.
    const auto* geometry_view=view->render_target?view->render_target:view;
    for(const auto& entry:geometry_view->contact_orbits)if(entry.key=="ship:"+app->sim->player_id){const auto visible=navigation_display::current_curve(entry.path,camera);for(size_t i=1;i<visible.points.size();++i)if(hit(visible.points[i-1],visible.points[i]))return true;return false;}
    for(size_t i=1;i<app->sim->prediction.size();++i){const auto& a=app->sim->prediction[i-1];const auto& b=app->sim->prediction[i];if(hit({a.x,a.y},{b.x,b.y}))return true;}return false;
}
bool near_target(MoonFlightApp* app,const Projection& project,Vector2 pointer){for(const auto& contact:known_contacts(*app->sim)){if(text(contact,"id")==app->sim->player_id)continue;if(project(contact["state"]).distance_to(pointer)<18)return true;}return false;}
bool over_body(MoonFlightApp* app,const Projection& project,Vector2 pointer){for(const auto& name:celestial_map_bodies()){auto b=body(name,app->sim->time);if(project(b.x,b.y).distance_to(pointer)<std::max(4.,b.r*project.scale)+24)return true;}return false;}
int committed_stage(const Json& preview,size_t before=1000){int result=0;const auto& nodes=array_field(preview,"nodes");for(size_t i=0;i<std::min(before,nodes.size());++i)if(flag(nodes[i],"committed")&&flag(nodes[i],"reachable",true))++result;return result;}
// Use the incoming trajectory, never the burn being edited. Keep the
// click offset on the ring so pressing its rim does not relocate the node.
void move_grip(MoonFlightApp* app,const Projection& project,const Json& drag,Vector2 position){
    auto& sim=*app->sim;
    const auto& scene=navigation_scene(app);
    const auto& forecast=scene.forecast;
    const auto& nodes=array_field(forecast.data,"nodes");
    const auto id=text(drag,"id");
    size_t index=0;
    while(index<nodes.size()&&text(nodes[index],"id")!=id)++index;
    if(index==nodes.size()||!nodes[index].contains("before"))return;
    const State ship=sim.player()->state;
    const auto& incoming=scene.display_node(nodes[index]);
    const State site=state_from_json(incoming.at("before"));
    const double current=number(incoming,"time");
    double earliest=ship.t+2,latest=std::min(1e11,ship.t+2e9);
    if(index>0){
        const auto& previous=nodes[index-1];
        earliest=std::max(earliest,number(previous,"time")+2);
        for(const auto& leg:array_field(forecast.burn,"legs"))
            if(text(leg,"id")==text(previous,"id"))earliest=std::max(earliest,number(leg,"end"));
    }
    if(index+1<nodes.size())latest=std::min(latest,number(nodes[index+1],"time")-2);
    if(earliest>latest)return;

    const Vec2d cursor{position.x-number(drag,"startX")+number(drag,"x"),
                       position.y-number(drag,"startY")+number(drag,"y")};
    const auto frame=app->map_frame_body();
    const auto source=index==0?ship:site;
    const auto el=orbit_display_detail::elements(source,sim.time);
    double target=current;
    if(maneuver_drag::closed(el,frame)){
        const Vec2d focus{project.center.x+(el.focus.x-project.base.x)*project.scale,
                          project.center.y-(el.focus.y-project.base.y)*project.scale};
        const Vec2d pointer{cursor.x-focus.x,focus.y-cursor.y};
        if(pointer.length()<1.)return; // No angular direction at the focus.
        target=maneuver_drag::ellipse_time(el,pointer,source.t,current,
            number(drag,"initialTime")-number(drag,"startEpoch"),latest,index==0);
    }else{
        // Open and multi-body trajectories still advance along the local
        // tangent. Re-evaluate it at the *current* node for every motion.
        const auto reference=body(frame,site.t);
        const Vec2d speed{(site.vx-reference.vx)*project.scale,(reference.vy-site.vy)*project.scale};
        const double speed2=speed.dot(speed);
        if(speed2<1e-18)return;
        const auto center=project.precise(node_site(app,incoming));
        target+=(cursor-center).dot(speed)/speed2;
    }
    if(!std::isfinite(target))return;
    target=std::clamp(target,earliest,latest);
    if(std::abs(target-current)>.0001)maneuver_edit_node(sim,id,{{"time",target}});
}
void refresh_controls(MoonFlightApp* app){app->update_navigation_panel();if(app->canvas)app->canvas->queue_redraw();}
void update_spins(MoonFlightApp* app,const Json& node){for(const auto& item:std::vector<std::pair<String,std::string>>{{"navigation_delay_spin","delay"},{"navigation_prograde_spin","prograde"},{"navigation_radial_spin","radial"}}){if(!app->has_meta(item.first))continue;Object* object=app->get_meta(item.first);auto* spin=Object::cast_to<SpinBox>(object);if(!spin)continue;bool was=app->refreshing;app->refreshing=true;app->set_spin_canonical(spin,"navigation/"+ns(item.second),item.second=="delay"?std::max(0.,number(node,"time")-app->sim->time):number(node,item.second));app->refreshing=was;}}
void dashed(MoonFlightCanvas* view,const PackedVector2Array& points,Color color,float width=1.5f){bool on=true;double remaining=7;for(int i=1;i<points.size();++i){auto a=points[i-1],b=points[i],d=b-a;double length=d.length(),done=0;if(length<1e-6)continue;while(done<length){double step=std::min(remaining,length-done);if(on)view->draw_line(a+d*float(done/length),a+d*float((done+step)/length),color,width,true);done+=step;remaining-=step;if(remaining<1e-6){on=!on;remaining=on?7:5;}}}}
}

void MoonFlightApp::draw_navigation_overlay(MoonFlightCanvas* view){if(!map_view||!sim||!sim->player()||bool(get_meta("cinematic_clear_screen",false)))return;try{
    auto project=projection(this,view);
    const auto current_primary=primary_body(sim->player()->state);
    const bool in_earth_moon=current_primary=="earth"||current_primary=="moon";
    const Json empty_lunar=Json::object();const auto& lunar=in_earth_moon?navigation_lunar_preview(this):empty_lunar;
    set_meta("navigation_lunar_hit",String("{}"));
    if(in_earth_moon){
        auto lunar_site=lunar_periapsis_site(this,lunar);
        if(lunar_site.is_object()){auto at=project(lunar_site);if(at.x>=-15&&at.y>=-15&&at.x<=view->get_size().x+15&&at.y<=view->get_size().y+15){Color color=number(lunar,"periapsisAltitudeKm")<30?Color(1,.42,.28):Color(.66,.84,.93);view->draw_arc(at,6,0,float(PI*2),24,color,1.7,true);view->draw_line(at-Vector2(9,0),at+Vector2(9,0),color,1.2,true);view->draw_string(ui_font,at+Vector2(11,-8),tr_text("月 Pe ")+unit_value(number(lunar,"periapsisAltitudeKm"),"km",0),HORIZONTAL_ALIGNMENT_LEFT,-1,11,color);set_meta("navigation_lunar_hit",ns(Json{{"x",at.x},{"y",at.y},{"time",number(lunar_site,"t")}}.dump()));}}
    }
    if(sim->nodes.empty()&&!metadata_flag(this,"navigation_selected")){set_meta("navigation_hits",String("[]"));return;}
    const auto begin=Time::get_singleton()->get_ticks_usec();
    auto& scene=navigation_scene(this);
    const auto& track=navigation_map_preview(this,scene,project);
    const auto& data=track.data;
    set_meta("nav_map_prepare_ms",(Time::get_singleton()->get_ticks_usec()-begin)/1000.);
    set_meta("nav_map_cache_hit",track.hit);
    auto& plan=maneuver_plan(*sim->player());
    const auto selected=text(plan,"selectedId");
    const bool editing=scene.drag_node.is_object();
    const Color planned(1.f,.55f,.16f,editing?.45f:1.f);
    const bool lunar_map=flag(data,"lunarMap");
    const auto visible=draw_planned_path(view,track,project,planned);
    set_meta("navigation_display_stats",ns(data.at("screenSampling").dump()));
    auto draw_impact=[&](const Json& impact){const auto screen=project.precise(impact);if(!std::isfinite(screen.x+screen.y)||screen.x< -24||screen.y< -24||screen.x>view->get_size().x+24||screen.y>view->get_size().y+24)return;Vector2 at{float(screen.x),float(screen.y)};view->draw_arc(at,9,0,float(2*PI),24,Color(1,.35,.17),2,true);view->draw_line(at-Vector2(5,5),at+Vector2(5,5),Color(1,.35,.17),2);view->draw_line(at+Vector2(-5,5),at+Vector2(5,-5),Color(1,.35,.17),2);view->draw_string(ui_font,at+Vector2(16,25),tr_text("预计撞击"),HORIZONTAL_ALIGNMENT_LEFT,-1,12,Color(1,.5,.3));};
    if(!editing)for(const auto& impact:array_field(data,"impacts")){
        if(flag(data,"powered"))draw_impact(common_map_site(this,impact));
        else if(lunar_map)draw_impact(impact);
        else if(flag(impact,"planned"))draw_impact(impact_map_site(this,impact,data));
    }
    if(editing&&scene.intermediate&&!track.hit)
        set_meta("nav_drag_intermediate_draws",int64_t(get_meta("nav_drag_intermediate_draws",int64_t(0)))+1);
    const auto& burn=scene.map_forecast().burn;
    const auto& legs=array_field(burn,"legs");
    const auto& samples=track.curve.points;
    double anchor_error=0,first_epoch=-1;
    int stage_count=0;
    const auto& nodes=array_field(data,"nodes");
    for(const auto& leg:legs){
        auto start=project.precise(common_map_site(this,leg.at("points").front()));
        const auto stage=number(leg,"stage");
        for(const auto& point:samples)if(point.planned&&point.stage==stage){
            ++stage_count;
            if(first_epoch<0)first_epoch=point.time;
            anchor_error=std::max(anchor_error,(point.screen+track.delta-start).length());
            break;
        }
        for(const auto& info:nodes)if(text(info,"id")==text(leg,"id"))
            anchor_error=std::max(anchor_error,(project.precise(node_site(this,info))-start).length());
    }
    set_meta("burn_preview_stats",ns(Json{{"editing",editing},{"plannedStages",stage_count},{"firstTime",first_epoch},{"maxNodeGapPx",anchor_error},
        {"legs",legs.size()},{"reason",text(burn,"reason")},{"displaySamples",samples.size()},{"lineWidthPx",plan_line_width},{"nodeRadiusPx",node_radius},{"visibleBurnSegments",visible.burn},{"visibleCoastSegments",visible.coast}}.dump()));
    Json hits=Json::array();
    for(const auto& stored:nodes){
        const auto& info=scene.display_node(stored);
        auto id=text(info,"id");auto* node=raw_node(this,id);if(!node)continue;
        const auto precise=project.precise(node_site(this,info,lunar_map));
        if(!std::isfinite(precise.x+precise.y)||precise.x< -96||precise.y< -96||precise.x>view->get_size().x+96||precise.y>view->get_size().y+96)continue;
        Vector2 center{float(precise.x),float(precise.y)};
        const bool editable=id==selected&&maneuver_node_editable(*sim,id);
        const Vector2 cursor=view->get_local_mouse_position();
        const bool hover=cursor.distance_to(center)<center_hit_radius;
        const Color marker=flag(info,"committed")?Color(1.f,.77f,.34f):Color(.55,.78,1);
        const Color white(1,1,1),disk(.025,.055,.105,.98);
        hits.push_back({{"kind","center"},{"id",id},{"x",center.x},{"y",center.y},
                        {"time",number(*node,"time")},{"prograde",number(*node,"prograde")},{"radial",number(*node,"radial")}});
        if(!editable){
            view->draw_circle(center,hover?node_radius+1.f:node_radius,hover?white:marker,true,-1.f,true);
            continue;
        }

        const auto axes=info.value("axes",Json::object());
        for(const auto kind:{"prograde","radial"}){
            const auto axis=axes.value(kind,Json::object());
            const Vector2 unit{float(number(axis,"x")),float(-number(axis,"y"))};
            if(unit.length()<.5)continue;
            const Color accent=std::string(kind)=="prograde"?Color(.38,1,.55):Color(.28,.85,1);
            for(double sign:{-1.,1.}){
                const Vector2 dir=unit*float(sign),at=center+dir*handle_distance;
                const bool hot=cursor.distance_to(at)<handle_hit_radius;
                view->draw_line(center+dir*(grip_radius+1.f),at-dir*handle_radius,accent,hot?1.6f:1.f,true);
                view->draw_circle(at,handle_radius,disk,true,-1.f,true);
                view->draw_arc(at,handle_radius,0,2*PI,32,hot?white:accent,hot?2.f:1.4f,true);
                view->draw_line(at-Vector2(3.8f,0),at+Vector2(3.8f,0),accent,1.5f,true);
                if(sign>0)view->draw_line(at-Vector2(0,3.8f),at+Vector2(0,3.8f),accent,1.5f,true);
                hits.push_back({{"kind",kind},{"id",id},{"x",at.x},{"y",at.y},
                    {"axis",{{"x",unit.x},{"y",unit.y}}},{"sign",sign}});
            }
        }
        // The whole white grip uses the existing center drag, including its rim.
        view->draw_circle(center,grip_radius+1.f,disk,true,-1.f,true);
        view->draw_arc(center,grip_radius,0,2*PI,40,white,hover?2.2f:1.6f,true);
        view->draw_circle(center,hover?3.4f:2.7f,marker,true,-1.f,true);
    }
    if(!editing&&!flag(data,"powered")&&data.contains("closest")&&data["closest"].is_object()){
        const auto& close=data["closest"];if(close.contains("own")&&close.contains("target")){
            auto first=project.precise(common_map_site(this,close["own"])),last=project.precise(common_map_site(this,close["target"]));
            if(celestial_map::clip_segment(first,last,view->get_size().x,view->get_size().y)){
                Vector2 a{float(first.x),float(first.y)},b{float(last.x),float(last.y)};PackedVector2Array pair;pair.push_back(a);pair.push_back(b);dashed(view,pair,Color(.69,.58,.65),1);
                for(auto at:{a,b})view->draw_arc(at,5,0,float(PI*2),24,Color(.78,.67,.74),1,true);
            }
        }
    }
    set_meta("navigation_hits",ns(hits.dump()));
    auto now=Time::get_singleton()->get_ticks_msec();double last=has_meta("navigation_label_time")?double(get_meta("navigation_label_time")):0;if(now-last>250){set_meta("navigation_label_time",double(now));update_navigation_panel();}
}catch(const std::exception& e){view->draw_string(ui_font,{16,56},ns(e.what()),HORIZONTAL_ALIGNMENT_LEFT,-1,12,Color(1,.5,.4));}}

bool MoonFlightApp::canvas_navigation_input(MoonFlightCanvas* view,const Ref<InputEvent>& event){
    if(!map_view||!sim||!sim->player())return false;try{
        Ref<InputEventKey> key=event;if(key.is_valid()&&key->is_pressed()&&!key->is_echo()){
            auto phys=key->get_physical_keycode(),logical=key->get_keycode();
            auto code=phys!=KEY_NONE?phys:logical;
            auto& plan=maneuver_plan(*sim->player());
            const bool has_selection=!text(plan,"selectedId").empty()&&raw_node(this,text(plan,"selectedId"))!=nullptr;
            const bool is_delete=key_matches_binding(preferences,"delete_node",code)||(logical!=KEY_NONE&&key_matches_binding(preferences,"delete_node",logical));
            if(is_delete&&has_selection){
                if(sim->executing){show_message(tr_text("请先停止自动执行再删除节点。"));if(view)view->accept_event();return true;}
                navigation_action("delete");set_meta("navigation_selected",false);if(view)view->accept_event();return true;
            }
            if(code==KEY_ESCAPE&&(metadata_flag(this,"navigation_selected")||has_selection)){navigation_action("collapse");if(view)view->accept_event();return true;}
            return false;
        }
        Ref<InputEventMouseButton> button=event;Ref<InputEventMouseMotion> motion=event;auto project=projection(this,view);
        if(button.is_valid()){
            if(button->get_button_index()!=MOUSE_BUTTON_LEFT)return false;auto position=button->get_position();auto& plan=maneuver_plan(*sim->player());
            if(button->is_pressed()){
                auto hits=metadata_json(this,"navigation_hits",Json::array());Json hit;double best=1e100;for(const auto& candidate:hits){auto id=text(candidate,"id");if(!raw_node(this,id))continue;Vector2 at{float(number(candidate,"x")),float(number(candidate,"y"))};double distance=at.distance_to(position),radius=text(candidate,"kind")=="center"?center_hit_radius:handle_hit_radius;if(distance<radius&&distance<best){best=distance;hit=candidate;}}
                if(!hit.empty()){
                    if(!maneuver_node_editable(*sim,text(hit,"id"))){
                        show_message(tr_text("AI 正在执行当前节点，只能调整后续节点。"));
                        view->accept_event();return true;
                    }
                    const bool close_drawer=!flight_drawer.is_empty();
                    plan["selectedId"]=hit["id"];flight_drawer="";set_meta("navigation_selected",true);
                    set_meta("navigation_drag_serial",int64_t(get_meta("navigation_drag_serial",int64_t(0)))+1);
                    Json drag=hit;drag["shipId"]=sim->player_id;drag["closeDrawer"]=close_drawer;
                    drag["startX"]=position.x;drag["startY"]=position.y;
                    const auto* node=raw_node(this,text(hit,"id"));
                    if(text(hit,"kind")=="center"){
                        drag["initialTime"]=number(*node,"time");
                        drag["startEpoch"]=sim->player()->state.t;
                    }else drag["initial"]=number(*node,text(hit,"kind"));
                    set_meta("navigation_drag",ns(drag.dump()));set_meta("navigation_dragging",true);
                    set_meta("navigation_drag_moved",false);view->grab_focus();view->accept_event();
                    refresh_controls(this);return true;
                }
                // A second click on a body must reach the normal contact and
                // physical silhouette tests before any orbit-site action.
                // Explicit node handles above retain their drag priority.
                if(button->is_double_click())return false;
                auto lunar_site=lunar_periapsis_site(this,navigation_lunar_preview(this));if((primary_body(sim->player()->state)=="earth"||primary_body(sim->player()->state)=="moon")&&lunar_site.is_object()&&!sim->executing&&project(lunar_site).distance_to(position)<=11){set_meta("navigation_pending",ns(Json{{"startX",position.x},{"startY",position.y},{"shipId",sim->player_id},{"kind","lunar-periapsis"}}.dump()));set_meta("navigation_has_pending",true);view->accept_event();return true;}
                if(near_target(this,project,position))return false;const auto& track=navigation_map_preview(this,navigation_scene(this),project);const auto& data=track.data;auto nearest=nearest_point(track,position,sim->time);int stage=committed_stage(data);auto point=nearest_point(track,position,sim->time,stage);Json pending={{"startX",position.x},{"startY",position.y},{"shipId",sim->player_id}};
                if(nearest.distance>14){if(over_body(this,project,position)||on_original_orbit(this,view,project,position))return false;pending["kind"]="blank";}
                else{if(sim->executing||point.distance>14)return false;
                    if(flag(data,"powered")&&point.time<number(data,"cutoffTime")-1.){
                        show_message(tr_text("此处仍在燃烧，请在橙色滑行段添加节点。"));view->accept_event();return true;
                    }
                    const auto& nodes=array_field(data,"nodes");if(!nodes.empty()&&(!flag(nodes.back(),"committed")||number(nodes.back(),"dv")<.01))pending["kind"]="blocked";else{for(int earlier=0;earlier<stage;++earlier){auto other=nearest_point(track,position,sim->time,earlier);if(other.distance+.35<point.distance)return false;}pending["kind"]="add";pending["time"]=point.time;pending["parentId"]=nodes.empty()?"":text(nodes.back(),"id");}}
                set_meta("navigation_pending",ns(pending.dump()));set_meta("navigation_has_pending",true);return false;
            }
            if(metadata_flag(this,"navigation_dragging")){
                auto drag=metadata_json(this,"navigation_drag");
                const bool moved=metadata_flag(this,"navigation_drag_moved");
                set_meta("navigation_dragging",false);set_meta("navigation_has_pending",false);dragging=false;
                if(text(drag,"shipId")==sim->player_id){
                    // A paused scene may reuse a completed matching job. In
                    // live flight anchor the release to the current ship state.
                    navigation_maneuver_summary(this,moved&&(!sim->paused||sim->executing));
                    // A grip edit changes the HUD values and button states,
                    // not the layout. Rebuilding all panels stalls button-up.
                    if(flag(drag,"closeDrawer"))call_deferred("rebuild");
                    else update_flight_hud();
                    view->queue_redraw();
                }
                view->accept_event();return true;
            }
            if(metadata_flag(this,"navigation_has_pending")){auto pending=metadata_json(this,"navigation_pending");set_meta("navigation_has_pending",false);Vector2 start{float(number(pending,"startX")),float(number(pending,"startY"))};if(text(pending,"shipId")!=sim->player_id||start.distance_to(position)>6)return false;auto kind=text(pending,"kind");dragging=false;if(kind=="lunar-periapsis")navigation_action("lunar_periapsis");else if(kind=="blank")navigation_action("collapse");else if(kind=="blocked")show_message(tr_text("请先拖动当前选址的拉杆，产生机动轨道后再添加下一节点。"));else{auto n=maneuver_add_node(*sim,number(pending,"time"),text(pending,"parentId"));plan["selectedId"]=n["id"];flight_drawer="";set_meta("navigation_selected",true);navigation_maneuver_summary(this);call_deferred("rebuild");}view->accept_event();refresh_controls(this);return true;}
        }
        if(motion.is_valid()){
            auto position=motion->get_position();if(metadata_flag(this,"navigation_has_pending")){auto p=metadata_json(this,"navigation_pending");Vector2 start{float(number(p,"startX")),float(number(p,"startY"))};if(start.distance_to(position)>6)set_meta("navigation_has_pending",false);}
            if(!metadata_flag(this,"navigation_dragging"))return false;auto drag=metadata_json(this,"navigation_drag");if(text(drag,"shipId")!=sim->player_id){set_meta("navigation_dragging",false);return false;}Vector2 start{float(number(drag,"startX")),float(number(drag,"startY"))};if(start.distance_to(position)<3&&!metadata_flag(this,"navigation_drag_moved")){view->accept_event();return true;}
            auto id=text(drag,"id"),kind=text(drag,"kind");
            if(!maneuver_node_editable(*sim,id)){
                // The prior burn can finish while the mouse is held.
                set_meta("navigation_dragging",false);set_meta("navigation_drag_moved",false);
                set_meta("navigation_has_pending",false);dragging=false;
                view->queue_redraw();view->accept_event();return true;
            }
            set_meta("navigation_drag_moved",true);
            if(kind=="center")move_grip(this,project,drag,position);
            else{auto axis=drag.value("axis",Json::object());Vector2 unit{float(number(axis,"x")),float(number(axis,"y"))};// Shift scales subsequent motion without jumping when toggled during a drag.
                Vector2 previous(float(number(drag,"lastX",start.x)),float(number(drag,"lastY",start.y)));
                double delta=number(drag,"delta")+(position-previous).dot(unit)*(motion->is_shift_pressed()?.2:2.);
                drag["lastX"]=position.x;drag["lastY"]=position.y;drag["delta"]=delta;set_meta("navigation_drag",ns(drag.dump()));
                const double value=std::round((number(drag,"initial")+delta)*10)/10;maneuver_edit_node(*sim,id,{{kind,std::clamp(value,-50000.,50000.)}});}if(auto* node=raw_node(this,id))update_spins(this,*node);refresh_controls(this);view->accept_event();return true;
        }
    }catch(const std::exception& e){set_meta("navigation_has_pending",false);set_meta("navigation_dragging",false);dragging=false;show_message(ns(e.what()));view->accept_event();return true;}
    return false;
}
}
