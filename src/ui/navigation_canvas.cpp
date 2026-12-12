#include "core/projectiles.hpp"
#include "godot/app.hpp"
#include "core/navigation.hpp"
#include "navigation_lunar.hpp"
#include "orbit_display.hpp"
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
void draw_future_gradient(MoonFlightCanvas* view,const PackedVector2Array& path,Color ink,float width){PackedColorArray colors;for(int i=0;i<path.size();++i){const float light=.78f-.42f*float(i)/float(std::max(1,int(path.size())-1));auto color=ink;color.r*=light;color.g*=light;color.b*=light;colors.push_back(color);}if(path.size()>1)view->draw_polyline_colors(path,colors,width,true);}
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
Json navigation_map_preview(MoonFlightApp* app,const Projection* viewport=nullptr){
    auto data=maneuver_preview(*app->sim);
    const auto project=viewport?*viewport:projection(app,app->canvas);
    const navigation_display::Frame frame{{project.base,project.center.x*2,project.center.y*2,app->span_km},app->map_frame_body(),app->sim->time};
    const auto primary=primary_body(app->sim->player()->state);
    const bool in_earth_moon=primary=="earth"||primary=="moon";
    navigation_display::Curve curve;bool lunar_map=false;
    if(in_earth_moon){const auto& lunar=navigation_lunar_preview(app);
        lunar_map=flag(lunar,"encounterFound")||flag(lunar,"inMoonSOI")||flag(data,"longTransfer");
        if(lunar_map){
            data["lunarMap"]=true;Json impacts=Json::array();
            for(const auto& segment:array_field(lunar,"segments")){auto points=array_field(segment,"points");for(auto& point:points){point["stage"]=number(segment,"stage");point["planned"]=flag(segment,"planned");}navigation_display::concatenate(curve,navigation_display::numerical(points,frame));}
            for(const auto& event:array_field(lunar,"events"))if(text(event,"kind")=="impact"){auto site=common_map_site(app,event.at("state"));site["planned"]=!app->sim->nodes.empty();impacts.push_back(std::move(site));}
            data["impacts"]=std::move(impacts);
        }
    }
    if(!lunar_map){const auto& descriptions=array_field(data,"displaySegments");
        curve=descriptions.empty()?navigation_display::numerical(array_field(data,"points"),frame):navigation_display::segments(descriptions,frame);
    }
    data["displayPoints"]=navigation_display::point_json(curve);
    data["screenSampling"]={{"points",curve.points.size()},{"evaluations",curve.evaluations},{"errorBoundPixels",curve.maximum_visible_error_bound},{"limited",curve.limited},{"reference",frame.reference}};
    return data;
}
Json* raw_node(MoonFlightApp* app,const std::string& id){for(auto& n:app->sim->nodes)if(text(n,"id")==id)return &n;return nullptr;}
void draw_planned_path(MoonFlightCanvas* view,const Json& points,const Projection& project,Color ink){
    PackedVector2Array path;auto flush=[&]{if(path.size()>1)draw_future_gradient(view,path,ink,1.15f);path=PackedVector2Array();};
    for(size_t i=1;i<points.size();++i){const auto& before=points[i-1];const auto& after=points[i];
        if(!flag(before,"planned")||!flag(after,"planned")||number(before,"stage")!=number(after,"stage")){flush();continue;}
        auto a=project.precise(before),b=project.precise(after);
        if(!celestial_map::clip_segment(a,b,project.center.x*2,project.center.y*2)){flush();continue;}
        if((b-a).length()<1e-7)continue;
        const Vector2 first(float(a.x),float(a.y)),last(float(b.x),float(b.y));
        if(!path.is_empty()&&path[path.size()-1].distance_to(first)>.01f)flush();
        if(path.is_empty())path.push_back(first);path.push_back(last);
    }flush();
}
struct Nearest {double distance=1e100,time=0;int stage=-1;};
Nearest nearest_point(const Json& data,const Projection& project,Vector2 pointer,double now,int stage=-1){Nearest best;const Vec2d cursor{pointer.x,pointer.y};const auto& points=array_field(data,data.contains("displayPoints")?"displayPoints":"points");for(size_t i=1;i<points.size();++i){const auto& before=points[i-1];const auto& after=points[i];int a=int(number(before,"stage")),b=int(number(after,"stage"));if(a!=b||(stage>=0&&a!=stage)||number(after,"t")<now+2)continue;auto p=project.precise(before),q=project.precise(after),d=q-p;const double length=d.dot(d);double fraction=length>0?std::clamp((cursor-p).dot(d)/length,0.,1.):0,time=number(before,"t")+(number(after,"t")-number(before,"t"))*fraction;if(time<now+2)continue;double distance=(cursor-p-d*fraction).length();if(distance<best.distance)best={distance,time,a};}return best;}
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
    bool lunar_map=in_earth_moon&&(flag(lunar,"encounterFound")||flag(lunar,"inMoonSOI"));
    if(in_earth_moon&&!lunar_map)for(const auto& node:sim->nodes)if(!text(node,"lunarAction").empty()||(node.contains("anchor")&&text(node["anchor"],"body")=="moon"&&current_primary!="moon")||(number(node,"time")>sim->time+172800&&number(node,"time")<=sim->time+604800)){lunar_map=true;break;}
    const auto data=navigation_map_preview(this,&project);auto& plan=maneuver_plan(*sim->player());auto selected=text(plan,"selectedId");Color planned=flag(data,"unsafe")?Color(.91,.43,.34):Color(.875,.745,.514);
    lunar_map=flag(data,"lunarMap",lunar_map);
    draw_planned_path(view,array_field(data,"displayPoints"),project,planned);
    if(data.contains("screenSampling"))set_meta("navigation_display_stats",ns(data["screenSampling"].dump()));
    auto draw_impact=[&](const Json& impact){const auto screen=project.precise(impact);if(!std::isfinite(screen.x+screen.y)||screen.x< -24||screen.y< -24||screen.x>view->get_size().x+24||screen.y>view->get_size().y+24)return;Vector2 at{float(screen.x),float(screen.y)};view->draw_arc(at,9,0,float(2*PI),24,Color(1,.35,.17),2,true);view->draw_line(at-Vector2(5,5),at+Vector2(5,5),Color(1,.35,.17),2);view->draw_line(at+Vector2(-5,5),at+Vector2(5,-5),Color(1,.35,.17),2);view->draw_string(ui_font,at+Vector2(12,-10),tr_text("预计撞击"),HORIZONTAL_ALIGNMENT_LEFT,-1,12,Color(1,.5,.3));};if(lunar_map){for(const auto& event:array_field(lunar,"events"))if(text(event,"kind")=="impact"&&!sim->nodes.empty())draw_impact(common_map_site(this,event.at("state")));}else for(const auto& impact:array_field(data,"impacts"))if(flag(impact,"planned"))draw_impact(impact_map_site(this,impact,data));
    Json hits=Json::array();int index=0;for(const auto& info:array_field(data,"nodes")){
        auto id=text(info,"id");auto* node=raw_node(this,id);if(!node)continue;auto site=node_site(this,info,lunar_map);const auto precise=project.precise(site);if(!std::isfinite(precise.x+precise.y)||precise.x< -96||precise.y< -96||precise.x>view->get_size().x+96||precise.y>view->get_size().y+96)continue;Vector2 center{float(precise.x),float(precise.y)};bool is_selected=id==selected;bool temporary=!flag(info,"committed");Color color=temporary?Color(.62,.69,.76):is_selected?Color(1,.90,.68):text(*node,"state")=="done"?Color(.42,.68,.58):planned;
        view->draw_circle(center,is_selected?7:4,color);if(temporary)view->draw_arc(center,10,0,float(PI*2),28,Color(.75,.81,.87),1,true);view->draw_string(ui_font,center+Vector2(11,-9),ns(std::to_string(++index))+(temporary?ns(" · ")+tr_text("临时"):String()),HORIZONTAL_ALIGNMENT_LEFT,-1,11,color);hits.push_back({{"kind","center"},{"id",id},{"x",center.x},{"y",center.y}});if(!is_selected)continue;
        auto axes=info.value("axes",Json::object());for(auto kind:{"prograde","radial"}){auto axis=axes.value(kind,Json::object());Vector2 unit{float(number(axis,"x")),float(-number(axis,"y"))};if(unit.length()<.5)continue;unit=unit.normalized();Color handle=std::string(kind)=="prograde"?Color(.61,.86,.56):Color(.88,.73,.40);for(double sign:{-1.,1.}){auto point=center+unit*float(48*sign);view->draw_line(center,point,handle,1.5,true);view->draw_circle(point,5.5,handle);auto text=std::string(kind)=="prograde"?(sign>0?ns("顺行"):ns("逆行")):(sign>0?ns("径向外"):ns("径向内"));view->draw_string(ui_font,point+Vector2(8,4),tr_text(raw(text)),HORIZONTAL_ALIGNMENT_LEFT,-1,11,handle);hits.push_back({{"kind",kind},{"id",id},{"x",point.x},{"y",point.y},{"axis",{{"x",unit.x},{"y",unit.y}}},{"sign",sign}});}}
        auto vector=info.value("vector",Json::object());double magnitude=std::hypot(number(vector,"x"),number(vector,"y"));if(magnitude>.01){Vector2 direction{float(number(vector,"x")/magnitude),float(-number(vector,"y")/magnitude)};view->draw_line(center,center+direction*70,Color(.9,.91,1,.75),2,true);view->draw_string(ui_font,center+Vector2(12,24),unit_value(magnitude,"m/s",1),HORIZONTAL_ALIGNMENT_LEFT,-1,11,Color(.86,.88,.96));}
    }
    if(data.contains("closest")&&data["closest"].is_object()){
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
                auto hits=metadata_json(this,"navigation_hits",Json::array());Json hit;double best=1e100;for(const auto& candidate:hits){auto id=text(candidate,"id");if(!raw_node(this,id))continue;Vector2 at{float(number(candidate,"x")),float(number(candidate,"y"))};double distance=at.distance_to(position),radius=text(candidate,"kind")=="center"?11:16;if(distance<radius&&distance<best){best=distance;hit=candidate;}}
                if(!hit.empty()){plan["selectedId"]=hit["id"];flight_drawer="";set_meta("navigation_selected",true);Json drag=hit;drag["shipId"]=sim->player_id;drag["startX"]=position.x;drag["startY"]=position.y;auto* n=raw_node(this,text(hit,"id"));drag["initial"]=n?number(*n,text(hit,"kind")):0;if(text(hit,"kind")=="center"&&n){drag["initialTime"]=number(*n,"time");drag["lastTime"]=number(*n,"time");auto preview=navigation_map_preview(this);for(const auto& info:array_field(preview,"nodes"))if(text(info,"id")==text(hit,"id")){auto state=info.value("before",info.value("point",Json::object()));auto b=body(map_frame_body(),number(state,"t",sim->time));const Vec2d velocity{number(state,"vx")-b.vx,number(state,"vy")-b.vy};double speed=velocity.length();Vector2 tangent{float(velocity.x),float(-velocity.y)};if(tangent.length()>1e-9)tangent=tangent.normalized();drag["tangentX"]=tangent.x;drag["tangentY"]=tangent.y;drag["timeRate"]=1./std::max(1e-9,project.scale*std::max(1e-6,speed));break;}}set_meta("navigation_drag",ns(drag.dump()));set_meta("navigation_dragging",true);set_meta("navigation_drag_moved",false);view->grab_focus();view->accept_event();refresh_controls(this);return true;}
                auto lunar_site=lunar_periapsis_site(this,navigation_lunar_preview(this));if((primary_body(sim->player()->state)=="earth"||primary_body(sim->player()->state)=="moon")&&lunar_site.is_object()&&!sim->executing&&project(lunar_site).distance_to(position)<=11){set_meta("navigation_pending",ns(Json{{"startX",position.x},{"startY",position.y},{"shipId",sim->player_id},{"kind","lunar-periapsis"}}.dump()));set_meta("navigation_has_pending",true);view->accept_event();return true;}
                if(near_target(this,project,position))return false;auto data=navigation_map_preview(this);auto nearest=nearest_point(data,project,position,sim->time);int stage=committed_stage(data);auto point=nearest_point(data,project,position,sim->time,stage);Json pending={{"startX",position.x},{"startY",position.y},{"shipId",sim->player_id}};
                if(nearest.distance>14){if(over_body(this,project,position)||on_original_orbit(this,view,project,position))return false;pending["kind"]="blank";}
                else{if(sim->executing||point.distance>14)return false;const auto& nodes=array_field(data,"nodes");if(!nodes.empty()&&(!flag(nodes.back(),"committed")||number(nodes.back(),"dv")<.01))pending["kind"]="blocked";else{for(int earlier=0;earlier<stage;++earlier){auto other=nearest_point(data,project,position,sim->time,earlier);if(other.distance+.35<point.distance)return false;}pending["kind"]="add";pending["time"]=point.time;pending["parentId"]=nodes.empty()?"":text(nodes.back(),"id");}}
                set_meta("navigation_pending",ns(pending.dump()));set_meta("navigation_has_pending",true);return false;
            }
            if(metadata_flag(this,"navigation_dragging")){auto drag=metadata_json(this,"navigation_drag");set_meta("navigation_dragging",false);set_meta("navigation_has_pending",false);dragging=false;if(text(drag,"shipId")==sim->player_id){maneuver_preview(*sim,true);call_deferred("rebuild");refresh_controls(this);}view->accept_event();return true;}
            if(metadata_flag(this,"navigation_has_pending")){auto pending=metadata_json(this,"navigation_pending");set_meta("navigation_has_pending",false);Vector2 start{float(number(pending,"startX")),float(number(pending,"startY"))};if(text(pending,"shipId")!=sim->player_id||start.distance_to(position)>6)return false;auto kind=text(pending,"kind");dragging=false;if(kind=="lunar-periapsis")navigation_action("lunar_periapsis");else if(kind=="blank")navigation_action("collapse");else if(kind=="blocked")show_message(tr_text("请先拖动当前选址的拉杆，产生机动轨道后再添加下一节点。"));else{auto n=maneuver_add_node(*sim,number(pending,"time"),text(pending,"parentId"));plan["selectedId"]=n["id"];flight_drawer="";set_meta("navigation_selected",true);maneuver_preview(*sim,true);call_deferred("rebuild");}view->accept_event();refresh_controls(this);return true;}
        }
        if(motion.is_valid()){
            auto position=motion->get_position();if(metadata_flag(this,"navigation_has_pending")){auto p=metadata_json(this,"navigation_pending");Vector2 start{float(number(p,"startX")),float(number(p,"startY"))};if(start.distance_to(position)>6)set_meta("navigation_has_pending",false);}
            if(!metadata_flag(this,"navigation_dragging"))return false;auto drag=metadata_json(this,"navigation_drag");if(text(drag,"shipId")!=sim->player_id){set_meta("navigation_dragging",false);return false;}Vector2 start{float(number(drag,"startX")),float(number(drag,"startY"))};if(start.distance_to(position)<3&&!metadata_flag(this,"navigation_drag_moved")){view->accept_event();return true;}set_meta("navigation_drag_moved",true);if(sim->executing)maneuver_stop(*sim,"手动调整机动 · 自动执行已停止");auto id=text(drag,"id"),kind=text(drag,"kind");if(kind=="center"){auto data=navigation_map_preview(this);const auto& nodes=array_field(data,"nodes");size_t index=0;for(size_t i=0;i<nodes.size();++i)if(text(nodes[i],"id")==id)index=i;if(index<nodes.size()){double earliest=index>0?number(nodes[index-1],"time")+2:sim->time+2,latest=index+1<nodes.size()?number(nodes[index+1],"time")-2:sim->time+2e9;double initial=number(drag,"initialTime",number(nodes[index],"time")),rate=number(drag,"timeRate",0.5);Vector2 tangent{float(number(drag,"tangentX")),float(number(drag,"tangentY"))};if(tangent.length()<.5)tangent=Vector2(1,0);double along=(position-start).dot(tangent);double target=std::clamp(initial+along*rate,earliest,latest);double last=number(drag,"lastTime",initial);if(std::abs(target-last)>.05){maneuver_edit_node(*sim,id,{{"time",target}});drag["lastTime"]=target;set_meta("navigation_drag",ns(drag.dump()));}}}
            else{auto axis=drag.value("axis",Json::object());Vector2 unit{float(number(axis,"x")),float(number(axis,"y"))};double delta=(position-start).dot(unit)*2,value=std::round((number(drag,"initial")+delta)*10)/10;maneuver_edit_node(*sim,id,{{kind,std::clamp(value,-50000.,50000.)}});}if(auto* node=raw_node(this,id))update_spins(this,*node);maneuver_preview(*sim,true);refresh_controls(this);view->accept_event();return true;
        }
    }catch(const std::exception& e){set_meta("navigation_has_pending",false);set_meta("navigation_dragging",false);dragging=false;show_message(ns(e.what()));view->accept_event();return true;}
    return false;
}
}
