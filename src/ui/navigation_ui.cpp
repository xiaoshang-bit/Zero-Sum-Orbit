#include "core/celestial_transfer.hpp"
#include "core/projectiles.hpp"
#include "core/celestial_system.hpp"
#include "godot/app.hpp"
#include "compact_numbers.hpp"
#include "core/navigation.hpp"
#include "core/systems.hpp"
#include "navigation_lunar.hpp"
#include "flight_hud_shared.hpp"
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <chrono>
#include <future>

using namespace moonflight;
namespace godot {
namespace {
String ns(const std::string& s){return String::utf8(s.c_str());}
String cnum(double value,int digits=2){return ns(compact_number(value,digits));}
std::string raw(const String& s){return s.utf8().get_data();}
Json* selected_node(MoonFlightApp* app){if(!app->sim||!app->sim->player())return nullptr;auto id=text(maneuver_plan(*app->sim->player()),"selectedId");for(auto& node:app->sim->nodes)if(text(node,"id")==id)return &node;return nullptr;}
Json selected_info(MoonFlightApp* app,const Json& preview){auto* node=selected_node(app);if(node)for(const auto& info:preview.value("nodes",Json::array()))if(info["id"]==(*node)["id"])return info;return Json::object();}
Button* nav_button(MoonFlightApp* app,Control* parent,String title,String action){auto* button=memnew(Button);parent->add_child(button);button->set_text(app->tr_text(raw(title)));button->set_custom_minimum_size({0,32});button->set_focus_mode(Control::FOCUS_NONE);button->connect("pressed",callable_mp(app,&MoonFlightApp::navigation_action).bind(action));return button;}
OptionButton* nav_option(MoonFlightApp* app,Control* parent,String field){auto* option=memnew(OptionButton);parent->add_child(option);option->set_custom_minimum_size({140,32});option->connect("item_selected",callable_mp(app,&MoonFlightApp::navigation_option).bind(field));return option;}
SpinBox* nav_spin(MoonFlightApp* app,Control* parent,String title,String field,double value,double lo,double hi,double step){return app->spin(parent,app->tr_text(raw(title)),"navigation/"+field,value,lo,hi,step);}
void save_label(MoonFlightApp* app,Control* parent,String key,String caption,int size=13){auto* label=app->label(parent,caption,size);label->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);app->set_meta(key,label);}
void set_label(MoonFlightApp* app,String key,String caption){if(!app->has_meta(key))return;Object* object=app->get_meta(key);auto* label=Object::cast_to<Label>(object);if(label&&label->get_text()!=caption)label->set_text(caption);}
void force_preview(MoonFlightApp* app){navigation_maneuver_summary(app,true);if(app->canvas)app->canvas->queue_redraw();app->update_navigation_panel();}
void frame_transfer_preview(MoonFlightApp* app,const Json& plan){
    const auto central=text(plan,"central");const auto samples=plan.find("points");
    if(!celestial_known(central)||samples==plan.end()||!samples->is_array()||samples->empty()){app->enter_player_map();return;}
    const auto anchor=body(central,app->sim->time);double left=INFINITY,right=-INFINITY,bottom=INFINITY,top=-INFINITY;
    for(const auto& sample:*samples){const auto at=body(central,number(sample,"t",app->sim->time));
        const double x=number(sample,"x")-at.x,y=number(sample,"y")-at.y;
        left=std::min(left,x);right=std::max(right,x);bottom=std::min(bottom,y);top=std::max(top,y);
    }
    if(!std::isfinite(left+right+bottom+top))return;
    app->flight_zoom_motion.cancel();app->map_view=true;app->map_focus="body:"+central;
    const auto size=app->get_size();const double usable_width=std::max(200.f,size.x-420),usable_height=std::max(200.f,size.y-200),minimum=std::min(size.x,size.y);
    app->span_km=std::max({20.,(right-left)*minimum/usable_width,(top-bottom)*minimum/usable_height})*1.18;
    const double scale=minimum/app->span_km;const auto origin=app->map_reference();
    app->camera={(left+right)*.5+(anchor.x-origin.x)-150/scale,(bottom+top)*.5+(anchor.y-origin.y)};
    app->flight_drawer="";app->set_meta("navigation_selected",true);app->sync_scene();
}
String node_status(const Json& n){if(!flag(n,"committed",number(n,"prograde")!=0||number(n,"radial")!=0||n.contains("vector")))return ns("临时选址");auto state=text(n,"state","pending");return state=="done"?ns("已完成"):state=="executing"?ns("执行中"):state=="missed"?ns("已错过"):ns("已规划");}
template<class T> T* lunar_control(MoonFlightApp* app,const char* key){return app->has_meta(key)?Object::cast_to<T>(app->get_meta(key).get_validated_object()):nullptr;}
String lunar_countdown(double seconds){if(!std::isfinite(seconds))return ns("—");seconds=std::max(0.,seconds);if(seconds>=86400)return cnum(seconds/86400,1)+ns(" d");if(seconds>=3600)return cnum(seconds/3600,1)+ns(" h");if(seconds>=60)return cnum(seconds/60,1)+ns(" min");return cnum(seconds,0)+ns(" s");}
struct LunarForecastCache {
    const Simulation* simulation=nullptr;std::string player,key;State observed,source,pending_source,display_source;uint64_t tick=0,generation=0,pending_generation=0;
    Json result=Json::object();std::future<Json> worker;double encounter_base=-1,periapsis_base=-1;bool ready=false,display_valid=false,display_computing=false;
    const Simulation* summary_simulation=nullptr;std::string summary_player,summary_key;State summary_source;uint64_t summary_tick=0;bool summary_ready=false;Json summary=Json::object();
};
std::map<uint64_t,LunarForecastCache>& lunar_forecast_caches(){static std::map<uint64_t,LunarForecastCache> caches;return caches;}
bool same_orbit_state(State a,State b){return a.x==b.x&&a.y==b.y&&a.vx==b.vx&&a.vy==b.vy&&a.t==b.t;}
}

const Json& navigation_lunar_preview(MoonFlightApp* app,bool force,bool wait_for_result){
    static const Json empty=Json::object();if(!app||!app->sim||!app->sim->player())return empty;
    auto& caches=lunar_forecast_caches();auto& cache=caches[uint64_t(app->get_instance_id())];auto* own=app->sim->player();auto now=Time::get_singleton()->get_ticks_msec();auto state=own->state;auto key=app->sim->nodes.dump()+Json::array({app->sim->engine_latched,app->sim->throttle,app->sim->input_axial,app->sim->input_lateral}).dump();bool identity=cache.simulation==app->sim.get()&&cache.player==own->id;
    const bool reset=!identity||cache.key!=key||state.t<cache.observed.t||(state.t==cache.observed.t&&!same_orbit_state(state,cache.observed))||primary_body(state)!=primary_body(cache.observed);
    if(reset){++cache.generation;cache.result=Json::object();cache.ready=cache.display_valid=false;cache.encounter_base=cache.periapsis_base=-1;force=true;}cache.simulation=app->sim.get();cache.player=own->id;cache.key=key;cache.observed=state;
    auto collect=[&](bool wait){
        if(!cache.worker.valid())return;if(wait)cache.worker.wait();if(cache.worker.wait_for(std::chrono::milliseconds(0))!=std::future_status::ready)return;
        try{auto result=cache.worker.get();if(cache.pending_generation==cache.generation){cache.result=std::move(result);cache.source=cache.pending_source;cache.result["forecastEpoch"]=cache.source.t;cache.encounter_base=number(cache.result,"encounterTimeS",-1);cache.periapsis_base=number(cache.result,"periapsisTimeS",-1);cache.ready=true;cache.display_valid=false;}}
        catch(const std::exception& error){if(cache.pending_generation==cache.generation){cache.result={{"error",error.what()}};cache.source=cache.pending_source;cache.encounter_base=cache.periapsis_base=-1;cache.ready=true;cache.display_valid=false;}}
    };
    collect(wait_for_result);const bool unchanged=cache.ready&&same_orbit_state(state,cache.source);bool due=force||!cache.ready||(!unchanged&&now-cache.tick>=750);
    if(due&&!cache.worker.valid()){
        // The worker owns only a cheap, immutable numerical snapshot. It never
        // reads a live Simulation, Catalog, Godot Object or UI control.
        auto request=lunar_navigation_request(*app->sim);cache.tick=now;cache.pending_source=state;cache.pending_generation=cache.generation;cache.worker=std::async(std::launch::async,[request=std::move(request)]{return lunar_navigation_forecast(request);});collect(wait_for_result);
    }
    const bool computing=cache.worker.valid();
    if(!cache.display_valid||!same_orbit_state(state,cache.display_source)||computing!=cache.display_computing){
        double elapsed=cache.ready?state.t-cache.source.t:0;if(cache.encounter_base>=0)cache.result["encounterTimeS"]=std::max(0.,cache.encounter_base-elapsed);if(cache.periapsis_base>=0)cache.result["periapsisTimeS"]=std::max(0.,cache.periapsis_base-elapsed);
        const auto current_body=primary_body(state);cache.result["currentBody"]=current_body;cache.result["inMoonSOI"]=current_body=="moon";cache.result["currentBound"]=current_body=="moon"&&number(orbital_elements(state,"moon"),"e",2)<1;cache.result["computing"]=computing;cache.display_source=state;cache.display_computing=computing;cache.display_valid=true;
    }
    return cache.result;
}

const Json& navigation_maneuver_summary(MoonFlightApp* app,bool force){
    static const Json empty=Json::object();if(!app||!app->sim||!app->sim->player())return empty;auto& cache=lunar_forecast_caches()[uint64_t(app->get_instance_id())];auto* ship=app->sim->player();auto now=Time::get_singleton()->get_ticks_msec();auto key=app->sim->nodes.dump()+app->sim->target_id;bool identity=cache.summary_simulation==app->sim.get()&&cache.summary_player==ship->id;
    bool changed=key!=cache.summary_key,reset=!identity||ship->state.t<cache.summary_source.t||(ship->state.t==cache.summary_source.t&&!same_orbit_state(ship->state,cache.summary_source));
    if(!force&&cache.summary_ready&&!reset&&!(changed&&!app->sim->executing)&&(now-cache.summary_tick<250||!changed&&same_orbit_state(ship->state,cache.summary_source)))return cache.summary;
    auto preview=maneuver_preview(*app->sim,force);Json summary=Json::object();for(const char* field:{"nodes","totalDv","availableDv","unsafe","closest","fuelKg","seconds","power","longTransfer","forecastIncomplete"}){auto found=preview.find(field);if(found!=preview.end())summary[field]=*found;}
    cache.summary=std::move(summary);cache.summary_simulation=app->sim.get();cache.summary_player=ship->id;cache.summary_key=app->sim->nodes.dump()+app->sim->target_id;cache.summary_source=ship->state;cache.summary_tick=now;cache.summary_ready=true;return cache.summary;
}

void clear_lunar_navigation_preview(MoonFlightApp* app){if(!app)return;auto& caches=lunar_forecast_caches();auto found=caches.find(uint64_t(app->get_instance_id()));if(found==caches.end())return;++found->second.generation;if(found->second.worker.valid())found->second.worker.wait();caches.erase(found);}

void build_lunar_navigation_controls(MoonFlightApp* app,Control* parent){
    auto* block=memnew(VBoxContainer);parent->add_child(block);block->set_name("FlightLunarNavigation");block->add_theme_constant_override("separation",3);app->set_meta("flight_lunar_block",block);block->hide();
    auto* information=app->label(block,"",10);information->set_name("FlightLunarSummary");information->set_autowrap_mode(TextServer::AUTOWRAP_OFF);information->set_clip_text(true);information->set_custom_minimum_size({0,28});app->set_meta("flight_lunar_summary",information);
    auto* row=memnew(HBoxContainer);block->add_child(row);row->add_theme_constant_override("separation",5);
    auto* periapsis=nav_button(app,row,ns("近月点节点"),"lunar_periapsis");periapsis->set_name("FlightLunarPeriapsis");periapsis->set_custom_minimum_size({92,24});flight_ui::button_style(periapsis,10);app->set_meta("flight_lunar_periapsis_button",periapsis);
    auto* capture=nav_button(app,row,ns("规划制动捕获"),"lunar_capture");capture->set_name("FlightLunarCapture");capture->set_custom_minimum_size({110,24});flight_ui::button_style(capture,10);app->set_meta("flight_lunar_capture_button",capture);
}

void update_lunar_navigation_controls(MoonFlightApp* app){
    auto* block=lunar_control<Control>(app,"flight_lunar_block");if(!block||!app->sim||!app->sim->player())return;const auto current=primary_body(app->sim->player()->state);const bool in_earth_moon=current=="earth"||current=="moon";const auto& forecast=navigation_lunar_preview(app);const bool relevant=in_earth_moon&&(app->sim->target_id=="body:moon"||flag(forecast,"inMoonSOI")||flag(forecast,"encounterFound"));block->set_visible(!bool(app->get_meta("cinematic_clear_screen",false))&&relevant);
    if(auto* strip=lunar_control<Control>(app,"flight_planning_strip")){float extra=relevant?58.f:0.f;auto position=strip->get_position(),size=strip->get_size();position.y=float(app->get_meta("flight_planning_base_y",position.y))-extra;size.y=136+extra;strip->set_position(position);strip->set_size(size);if(auto* column=lunar_control<Control>(app,"flight_planning_column"))column->set_size({size.x-20,size.y-16});}
    if(!relevant)return;const bool encounter=flag(forecast,"encounterFound"),inside=flag(forecast,"inMoonSOI"),bound=flag(forecast,"currentBound");auto* summary=lunar_control<Label>(app,"flight_lunar_summary");String info=ns("参考系 ")+ns(text(forecast,"currentBody")=="moon"?"月球":"地球")+ns(" · ")+(bound?ns("月球束缚轨道"):inside?ns("飞掠 · 尚未捕获"):encounter?ns("预计月球遭遇"):flag(forecast,"computing")?ns("正在计算月球遭遇…"):ns("尚无月球遭遇"));
    if(!inside&&encounter)info+=ns(" · 入 SOI T−")+lunar_countdown(number(forecast,"encounterTimeS"));else if(inside){auto events=forecast.find("events");if(events!=forecast.end())for(const auto& event:*events)if(text(event,"kind")=="soi-exit"){info+=ns(" · 出 SOI T−")+lunar_countdown(number(event,"time")-app->sim->time);break;}}
    if(forecast.contains("periapsisState")&&forecast["periapsisState"].is_object())info+=ns("\n月 Pe ")+app->unit_value(number(forecast,"periapsisAltitudeKm"),"km",0)+ns(" / Ap ")+(forecast.contains("apoapsisAltitudeKm")&&!forecast["apoapsisAltitudeKm"].is_null()?app->unit_value(number(forecast,"apoapsisAltitudeKm"),"km",0):ns("∞"))+ns(" · T−")+lunar_countdown(number(forecast,"periapsisTimeS"))+ns(" · Δv ")+app->unit_value(number(forecast,"circularizeDvMS",number(forecast,"captureDvMS")),"m/s",0);
    else info+=ns("\n在地球轨道添加顺行节点，调整至出现月球遭遇。");if(summary){summary->set_text(info);summary->set_tooltip_text(info+ns("\n进入月球作用范围只切换参考系；需要真实逆行制动才能形成束缚轨道。规划后点击执行节点，沿用有限时长点火与自动加速。"));}
    const bool has_pe=forecast.contains("periapsisState")&&forecast["periapsisState"].is_object()&&number(forecast,"periapsisTimeS",-1)>1;const bool editing=!app->sim->executing;String reason=!has_pe?ns("当前预测没有可用的未来近月点"):!editing?ns("先中止节点执行再修改计划"):ns("在近月点建立节点；不会立即改变飞船速度或位置");if(auto* button=lunar_control<Button>(app,"flight_lunar_periapsis_button")){button->set_disabled(!has_pe||!editing);button->set_tooltip_text(reason);}
    bool unsafe=!flag(forecast,"capturePlanSafe",number(forecast,"periapsisAltitudeKm",-1)>=100);if(auto* button=lunar_control<Button>(app,"flight_lunar_capture_button")){button->set_text(bound?ns("规划近月点圆化"):ns("规划制动捕获"));button->set_disabled(!has_pe||!editing||unsafe);button->set_tooltip_text(unsafe?ns(text(forecast,"capturePlanReason","预测近月点低于月面安全高度，请先调整转移节点")):reason+ns("\n添加真实主发动机逆行制动节点；需要足够 Δv、RCS 与供电。"));}
}

void MoonFlightApp::build_navigation_panel(Control* parent){
    auto* own=sim?sim->player():nullptr;if(!own)return;auto& plan=maneuver_plan(*own);Json preview;
    try{preview=maneuver_preview(*sim);}catch(const std::exception& e){label(parent,ns(e.what()),12);preview=Json::object();}
    auto* map_row=memnew(HBoxContainer);parent->add_child(map_row);nav_button(this,map_row,ns("在地图选取节点"),"map");nav_button(this,map_row,ns("清除临时选址"),"collapse");
    auto* instructions=label(parent,ns("点击轨道选址，拖动绿色顺 / 逆行拉杆或金色径向拉杆设置 Δv。拖动节点中心可沿轨道改变点火时刻。临时节点不消耗燃料，点击空白可取消。"),12);instructions->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    auto* target_row=memnew(HBoxContainer);parent->add_child(target_row);label(target_row,tr_text("目标"),13);auto* targets=nav_option(this,target_row,"target");Json target_ids=Json::array({""});targets->add_item(tr_text("无目标"));for(const auto& ship:sim->ships)if(ship.id!=own->id&&!ship.crashed){target_ids.push_back("ship:"+ship.id);targets->add_item(ns(ship.name));}for(const auto& missile:sim->projectiles)if(selectable_projectile(missile)){target_ids.push_back("missile:"+text(missile,"id"));targets->add_item(ns("弹体 "+text(missile,"id")));}for(size_t i=0;i<target_ids.size();++i)if(target_ids[i]==sim->target_id||(target_ids[i].is_string()&&target_ids[i].get<std::string>()=="ship:"+sim->target_id))targets->select(int(i));set_meta("navigation_target_ids",ns(target_ids.dump()));
    auto* transfer_row=memnew(VBoxContainer);parent->add_child(transfer_row);label(transfer_row,ns("天体轨道转移"),14);auto* planets=nav_option(this,transfer_row,"transfer_planet");Json planet_ids=Json::array();std::string selected=raw(get_meta("selected_celestial_body",get_meta("transfer_body_id",String(""))));const auto current=primary_body(own->state);int choice=0;for(const auto& id:celestial_map_bodies())if(id!=current){if(id==selected)choice=int(planet_ids.size());planet_ids.push_back(id);planets->add_item(tr_text(celestial_name(id)));}if(!planet_ids.empty()){planets->select(choice);set_meta("transfer_body_id",ns(planet_ids[choice].get<std::string>()));}set_meta("transfer_planet_ids",ns(planet_ids.dump()));set_meta("transfer_planet_index",int64_t(choice));nav_button(this,transfer_row,ns("预览转移路线"),"transfer_plan");nav_button(this,transfer_row,ns("执行转移（AI 点火）"),"transfer_go");
    if(own->runtime.contains("celestialTransfer")){const auto& mission=own->runtime["celestialTransfer"];label(transfer_row,ns(text(mission,"status",text(mission,"phase",""))),12);}

auto* nodes=nav_option(this,parent,"selected");nodes->add_item(tr_text("未选择节点"));Json ids=Json::array({""});int index=1;for(const auto& node:sim->nodes){ids.push_back(text(node,"id"));nodes->add_item(ns(std::to_string(index))+ns(" · ")+tr_text(raw(node_status(node)))+ns(" · T+")+cnum(std::max(0.,number(node,"time")-sim->time),0)+" s");if(text(plan,"selectedId")==text(node,"id"))nodes->select(index);++index;}set_meta("navigation_node_ids",ns(ids.dump()));
    auto* add_row=memnew(HBoxContainer);parent->add_child(add_row);nav_button(this,add_row,tr_text("增加临时节点"),"add");auto* remove=nav_button(this,add_row,tr_text("删除节点及后续"),"delete");remove->set_disabled(!selected_node(this)||sim->executing);
    auto* node=selected_node(this);if(node){bool disabled=sim->executing||text(*node,"state")=="done";auto* values=memnew(VBoxContainer);parent->add_child(values);auto* delay=nav_spin(this,values,tr_text("点火延时 / s"),"delay",std::max(0.,number(*node,"time")-sim->time),2,2e9,.1);delay->set_editable(!disabled);auto* prograde=nav_spin(this,values,tr_text("顺行 Δv / m/s"),"prograde",number(*node,"prograde"),-50000,50000,.1);prograde->set_editable(!disabled);auto* radial=nav_spin(this,values,tr_text("径向 Δv / m/s"),"radial",number(*node,"radial"),-50000,50000,.1);radial->set_editable(!disabled);set_meta("navigation_delay_spin",delay);set_meta("navigation_prograde_spin",prograde);set_meta("navigation_radial_spin",radial);
        auto* adjustments=memnew(VBoxContainer);parent->add_child(adjustments);for(auto item:std::vector<std::pair<String,String>>{{ns("顺行 +10"),"adjust:prograde:10"},{ns("逆行 +10"),"adjust:prograde:-10"},{ns("径向外 +10"),"adjust:radial:10"},{ns("径向内 +10"),"adjust:radial:-10"},{ns("清零 Δv"),"zero"}}){auto* b=nav_button(this,adjustments,item.first,item.second);b->set_disabled(disabled);}
    }
    auto* execution=memnew(VBoxContainer);parent->add_child(execution);auto* execute=nav_button(this,execution,sim->executing?tr_text("执行中"):tr_text("批量执行全部节点"),"execute");execute->set_disabled(sim->executing||sim->nodes.empty());auto* manual=nav_button(this,execution,tr_text("手动对准所选节点"),"manual");auto info=selected_info(this,preview);manual->set_disabled(sim->executing||!flag(info,"committed")||!flag(info,"reachable"));nav_button(this,execution,tr_text("中止执行，保留节点"),"stop");
    save_label(this,parent,"navigation_budget_label","",13);save_label(this,parent,"navigation_detail_label","",12);save_label(this,parent,"navigation_status_label","",12);
    auto* auto_row=memnew(VBoxContainer);parent->add_child(auto_row);nav_spin(this,auto_row,tr_text("转移时间 / s"),"transfer_seconds",transfer_seconds,15,172800,60);nav_button(this,auto_row,tr_text("自动规划到目标"),"route");
    update_navigation_panel();
}

void MoonFlightApp::navigation_action(String command){if(!sim||!sim->player())return;try{auto c=raw(command);auto& plan=maneuver_plan(*sim->player());
    if(c=="map"){enter_player_map();flight_drawer="";set_meta("navigation_selected",true);sync_scene();call_deferred("rebuild");return;}
    if(c=="execute"){
        if(sim->nodes.empty()){
            auto target=navigation_target_state(*sim,sim->target_id);if(target.is_null()||!target_orbit_available(*sim,sim->target_id)||text(target,"kind")=="body")throw std::runtime_error("请先规划节点或选择已解算的交汇目标");
            auto state=state_from_json(target["state"]);auto own=sim->player()->state;
            if(std::hypot(state.x-own.x,state.y-own.y)<5){start_rendezvous(*sim,sim->player_id,sim->target_id);set_friendly_ai_proxy_for_plan(*sim,sim->player_id);sim->paused=false;paused_before_menu=false;show_message(tr_text("AI 代理 · 自动对准、减速并接近目标"));rebuild();force_preview(this);return;}
            plan_transfer(*sim,sim->target_id,transfer_seconds);
        }
        maneuver_execute(*sim);set_friendly_ai_proxy_for_plan(*sim,sim->player_id);sim->paused=false;paused_before_menu=false;set_meta("flight_coast_manual_override",false);show_message(tr_text("AI 代理 · 自动对准、滑行加速、执行节点；目标路线完成后自动交汇"));rebuild();}
    else if(c=="stop"){stop_celestial_transfer(*sim,"手动中止轨道转移");maneuver_stop(*sim,"手动停止 · 保留机动节点");}
    else if(c=="route"||c=="agent_route"){auto result=plan_transfer(*sim,sim->target_id,transfer_seconds);if(c=="agent_route"){maneuver_execute(*sim);set_friendly_ai_proxy_for_plan(*sim,sim->player_id);sim->paused=false;paused_before_menu=false;show_message(ns("AI 代理 · 已规划并执行目标路线"));rebuild();}else show_message(ns(text(result,"status","自动路径已规划")));}
    else if(c=="lunar_periapsis"||c=="lunar_capture"){
        auto result=c=="lunar_capture"?plan_lunar_capture(*sim):plan_lunar_periapsis(*sim);map_view=true;map_focus="moon";flight_drawer="";auto lunar_anchor=result.value("anchor",Json::object());camera={};span_km=std::clamp(3.2*std::hypot(number(lunar_anchor,"x"),number(lunar_anchor,"y")),6000.,300000.);set_meta("navigation_selected",true);navigation_lunar_preview(this,true);sync_scene();rebuild();show_message(c=="lunar_capture"?ns("已规划近月点制动 · 点击执行节点进行真实点火"):ns("已在近月点建立临时节点 · 拖动拉杆规划制动"));
    }
    else if(c=="add"){double time=sim->time+120;std::string parent;for(const auto& n:sim->nodes)if(text(n,"state")!="done"){time=std::max(time,number(n,"time")+120);parent=text(n,"id");}auto n=maneuver_add_node(*sim,time,parent);plan["selectedId"]=n["id"];enter_player_map();}
    else if(c=="transfer_plan"||c=="transfer_go"){
        const auto ids=Json::parse(raw(get_meta("transfer_planet_ids",String("[]"))));const size_t index=size_t(int64_t(get_meta("transfer_planet_index",int64_t(0))));
        if(index>=ids.size())throw std::invalid_argument("请先选择目标天体");const auto target=ids[index].get<std::string>();
        auto estimate=interplanetary_transfer_plan(*sim,target);
        if(c=="transfer_go"){interplanetary_transfer_assist(*sim,target);set_friendly_ai_proxy_for_plan(*sim,sim->player_id);sim->paused=false;paused_before_menu=false;}
        else {auto& mission=sim->player()->runtime["celestialTransfer"];if(flag(mission,"active"))throw std::invalid_argument("请先中止当前转移");mission={{"plan",estimate},{"active",false},{"status","转移路线预览"}};}
        String note=ns(c=="transfer_go"?"已开始分阶段转移：":"转移估算：")+ns(celestial_name(target))+ns(" · 出发 ")+cnum(number(estimate,"departureDvMS")+number(estimate,"intermediateDvMS"),0)+ns(" m/s · 捕获 ")+cnum(number(estimate,"captureDvMS"),0)+ns(" m/s · ")+cnum(number(estimate,"timeOfFlightS")/86400.,1)+ns(" 天");
        if(!flag(estimate,"reachable"))note+=ns(" · 警告：Δv余量不足");show_message(note);frame_transfer_preview(this,estimate);
    }
else if(c=="delete"){auto* node=selected_node(this);if(node){const auto id=text(*node,"id");maneuver_delete_node(*sim,id);set_meta("navigation_selected",false);set_meta("navigation_dragging",false);set_meta("navigation_has_pending",false);if(canvas)canvas->queue_redraw();}}
    else if(c=="collapse"){if(!sim->executing){std::vector<std::string> temporary;for(const auto& n:sim->nodes)if(text(n,"state")!="done"&&!flag(n,"committed",n.contains("vector")||std::hypot(number(n,"prograde"),number(n,"radial"))>=.01))temporary.push_back(text(n,"id"));for(auto it=temporary.rbegin();it!=temporary.rend();++it)maneuver_delete_node(*sim,*it);}set_meta("navigation_selected",false);plan["selectedId"]=nullptr;plan["status"]="临时选址已取消 · 点击轨道重新选址";}
    else if(c=="zero"){if(auto* n=selected_node(this))maneuver_edit_node(*sim,text(*n,"id"),{{"prograde",0},{"radial",0}});}
    else if(c.rfind("adjust:",0)==0){auto split=c.find(':',7);auto field=c.substr(7,split-7);double amount=std::stod(c.substr(split+1));if(auto* n=selected_node(this))maneuver_edit_node(*sim,text(*n,"id"),{{field,std::clamp(number(*n,field)+amount,-20000.,20000.)}});}
    else if(c=="manual"){auto* n=selected_node(this);if(!n)throw std::runtime_error("请先选择节点");maneuver_manual_align(*sim,text(*n,"id"));show_message(tr_text("姿态已对准机动方向；按点火倒计时使用主发动机"));}
    force_preview(this);if(flight_drawer=="navigation")call_deferred("rebuild");
}catch(const std::exception& e){show_message(ns(e.what()));update_navigation_panel();}}

void MoonFlightApp::navigation_numeric(double value,String field){if(refreshing||!sim||!sim->player())return;try{auto f=raw(field);if(f.rfind("navigation/",0)==0)f=f.substr(11);if(f=="transfer_seconds"){transfer_seconds=value;return;}auto* n=selected_node(this);if(!n)return;if(f=="delay")maneuver_edit_node(*sim,text(*n,"id"),{{"time",sim->time+value}});else if(f=="prograde"||f=="radial")maneuver_edit_node(*sim,text(*n,"id"),{{f,value}});force_preview(this);}catch(const std::exception& e){show_message(ns(e.what()));}}

void MoonFlightApp::navigation_option(int64_t index,String field){if(refreshing||index<0||!sim||!sim->player())return;try{auto f=raw(field);if(f=="selected"){auto ids=Json::parse(raw(get_meta("navigation_node_ids",String("[]"))));if(size_t(index)<ids.size())maneuver_plan(*sim->player())["selectedId"]=index==0?Json(nullptr):ids[size_t(index)];}
    else if(f=="transfer_planet"){set_meta("transfer_planet_index",int64_t(index));auto ids=Json::parse(raw(get_meta("transfer_planet_ids",String("[]"))));if(index>=0&&size_t(index)<ids.size())set_meta("transfer_body_id",ns(ids[size_t(index)].get<std::string>()));}
else if(f=="target"){auto ids=Json::parse(raw(get_meta("navigation_target_ids",String("[]"))));if(size_t(index)<ids.size()){auto target=ids[size_t(index)].get<std::string>();if(target!=sim->target_id)navigation_manual_takeover(*sim,"目标已变更 · 自动执行停止");sim->target_id=target;}}
    force_preview(this);call_deferred("rebuild");
}catch(const std::exception& e){show_message(ns(e.what()));}}

void MoonFlightApp::update_navigation_panel(){if(!sim||!sim->player())return;update_lunar_navigation_controls(this);if(sim->nodes.empty()){
    auto rv=sim->player()->runtime.value("rendezvous",Json::object());set_label(this,"flight_node_summary",flag(rv,"active")?ns(text(rv,"reason","自动接近目标")):tr_text("未规划机动 · 点击轨道添加节点"));set_label(this,"flight_dv_summary",flag(rv,"active")?tr_text("末段自主交汇中"):tr_text("预计 Δv —"));
    if(has_meta("flight_dv_summary"))if(auto* l=Object::cast_to<Label>(get_meta("flight_dv_summary").get_validated_object()))l->add_theme_color_override("font_color",flight_ui::secondary);return;}try{const auto& preview=navigation_maneuver_summary(this);auto info=selected_info(this,preview);if(info.empty()){auto nodes=preview.find("nodes");if(nodes!=preview.end())for(const auto& n:*nodes)if(text(n,"state")!="done"){info=n;break;}}double total=number(preview,"totalDv"),available=number(preview,"availableDv");String budget=tr_text("计划 Δv")+" "+unit_value(total,"m/s",1)+" / "+unit_value(available,"m/s",1)+ns("　推进剂约 ")+cnum(number(preview,"fuelKg"),1)+" kg";set_label(this,"navigation_budget_label",budget);String detail;
    if(!info.empty()){detail=tr_text("此节点 Δv")+" "+unit_value(number(info,"dv"),"m/s",1)+ns("　点火约 ")+cnum(number(info,"seconds"),1)+ns(" s\n点火倒计时 ")+cnum(std::max(0.,number(info,"time")-sim->time-number(info,"seconds")/2),1)+" s";if(info.contains("after")){auto after=state_from_json(info["after"]);auto elements=orbital_elements(after,primary_body(after));detail+=ns("　近地点 ")+unit_value(number(elements,"periapsisAltitudeKm",number(elements,"rp")-body(primary_body(after),after.t).r),"km",1);}}
    if(preview.contains("closest")&&preview["closest"].is_object()){auto closest=preview["closest"];detail+=ns("\n预计最近距离 ")+unit_value(number(closest,"distanceKm"),"km",2)+ns("　相对 ")+unit_value(number(closest,"speedMS"),"m/s",1)+ns(" · T+")+cnum(std::max(0.,number(closest,"time")-sim->time),0)+" s";}set_label(this,"navigation_detail_label",detail);String compact=info.empty()?tr_text("未选择机动节点"):tr_text("点火倒计时 ")+cnum(std::max(0.,number(info,"time")-sim->time-number(info,"seconds")/2),1)+ns(" s · 燃烧 ")+cnum(number(info,"seconds"),1)+ns(" s");if(flag(preview,"unsafe"))compact+=tr_text(" · 路径进入危险区");set_label(this,"flight_node_summary",compact);
    const bool insufficient=total>available*.98;set_label(this,"flight_dv_summary",tr_text("预计 Δv ")+unit_value(total,"m/s",1)+ns(" / ")+unit_value(available*.98,"m/s",1)+(insufficient?tr_text(" · 不足"):String()));
    if(has_meta("flight_dv_summary"))if(auto* l=Object::cast_to<Label>(get_meta("flight_dv_summary").get_validated_object())){l->add_theme_color_override("font_color",insufficient?Color(1,.28,.28):flight_ui::secondary);l->set_tooltip_text(tr_text("可执行预算保留 2% 推进余量"));}
    auto& plan=maneuver_plan(*sim->player());String status=ns(text(plan,"status","点击轨道选址 · 拖动拉杆规划"));if(flag(preview,"unsafe"))status=tr_text("计划进入地球大气 / 月面安全区，自动执行被阻止");else if(total>available*.98)status=tr_text("Δv 不足；节点已保留");else if(preview.contains("power")&&!flag(preview["power"],"adequate",true))status=tr_text("预计供电续航不足")+ns(" · ")+cnum(number(preview["power"],"shortfallWh"),0)+" Wh";set_label(this,"navigation_status_label",status);
}catch(const std::exception& e){set_label(this,"navigation_status_label",ns(e.what()));}}
}
