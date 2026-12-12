#include "kkv_control.hpp"
#include "core/kkv.hpp"
#include "core/navigation.hpp"
#include "core/systems.hpp"
#include "flight_hud_shared.hpp"
#include "flight_warp_caption.hpp"
#include "plume_control_preview.hpp"
#include <godot_cpp/classes/h_slider.hpp>
using namespace moonflight;
namespace godot {
using namespace flight_ui;
namespace {
bool manual_available(const Json& p){return !kkv_ai_enabled(p)&&flag(p,"linkConnected");}
void clear_owner_input(Simulation& sim){sim.input_turn=sim.input_axial=sim.input_lateral=0;sim.engine_latched=sim.fire_latched=false;}
void release_commands(Json& p){p["commandThrottle"]=p["commandTurn"]=p["commandRcsX"]=p["commandRcsY"]=0.;}
void stop_manual(Simulation& sim){if(auto* p=find_kkv(sim,sim.controlled_kkv_id);p&&!kkv_ai_enabled(*p)){release_commands(*p);(*p)["manualEngineLatched"]=false;}}
Json memory(const Json& p){auto value=p.value("targetMemory",Json::object());return value.contains("state")?value["state"]:value;}
double setting(const Json& p){return std::clamp(number(p,"manualThrottleSetting",1.),0.,1.);}
std::string vehicle_key(const Simulation& sim){return sim.controlled_kkv_id.empty()?sim.player_id:"missile:"+sim.controlled_kkv_id;}
}
Json* controlled_kkv(MoonFlightApp* app){if(!app||!app->sim||app->sim->controlled_kkv_id.empty())return nullptr;auto* p=find_kkv(*app->sim,app->sim->controlled_kkv_id);return p&&controllable_kkv(*app->sim,*p)?p:nullptr;}
State controlled_vehicle_state(MoonFlightApp* app){if(auto* p=controlled_kkv(app))return state_from_json(p->value("state",p->value("s",Json::object())));return app&&app->sim&&app->sim->player()?app->sim->player()->state:State{};}
bool select_flight_vehicle(MoonFlightApp& app,const std::string& key){
    auto& sim=*app.sim;const bool missile=key.rfind("missile:",0)==0;const auto id=missile?key.substr(8):key;
    if(missile){auto* p=find_kkv(sim,id);if(!p||!controllable_kkv(sim,*p))return false;}
    else{auto* ship=sim.ship(id);if(!ship||ship->faction!="friendly"||ship->crashed||!sim.controllable(*ship))return false;}
    app.flight_zoom_motion.cancel();stop_manual(sim);clear_owner_input(sim);app.flight_keys.clear();app.set_meta("keyboard_started_engine",false);
    app.kkv_link_lost_elapsed=0.;app.selected_kkv_key.clear();
    if(missile){if(auto* owner=sim.player();owner&&!friendly_ai_proxy_enabled(*owner)){navigation_manual_takeover(sim,"切换到 KKV · 母船手动指令已释放");sim.mode="manual";owner->runtime["mode"]="manual";owner->runtime["brake"]=false;owner->runtime["commandThrottle"]=0.;owner->runtime["turn"]=0.;owner->runtime["rcsAxial"]=owner->runtime["rcsLateral"]=0.;}sim.controlled_kkv_id=id;app.set_meta("flight_projectile_id",s(id));}
    else{sim.controlled_kkv_id.clear();sim.switch_player(id);}
    app.flight_part_id.clear();app.flight_drawer="";app.camera={};app.close_contact_menu();app.sync_scene();return true;
}
void populate_flight_vehicles(MoonFlightApp& app,OptionButton* picker){
    Json ids=Json::array();std::vector<String> names;const auto selected=vehicle_key(*app.sim);int current=-1;
    for(const auto& ship:app.sim->ships)if(ship.faction=="friendly"&&!ship.crashed&&app.sim->controllable(ship)){if(ship.id==selected)current=int(ids.size());ids.push_back(ship.id);names.push_back(s((primary_body(ship.state)=="moon"?"月球 · ":"地球 · ")+ship.name));}
    for(const auto& p:app.sim->projectiles)if(controllable_kkv(*app.sim,p)){const auto key="missile:"+text(p,"id");if(key==selected)current=int(ids.size());ids.push_back(key);names.push_back(s(text(p,"name","KKV")+" · "+text(p,"id")+(kkv_ai_enabled(p)?" · AI":" · 手动")+(flag(p,"linkConnected")?"":" · 断联")));}
    const auto signature=s(ids.dump());Json labels=Json::array();for(const auto& name:names)labels.push_back(raw(name));const auto label_signature=s(labels.dump());
    if(picker->get_item_count()!=int(std::max(size_t(1),names.size()))||!app.has_meta("flight_ship_ids")||String(app.get_meta("flight_ship_ids"))!=signature||!app.has_meta("flight_vehicle_names")||String(app.get_meta("flight_vehicle_names"))!=label_signature){picker->clear();for(const auto& name:names)picker->add_item(name);if(names.empty())picker->add_item(app.tr_text("没有可控制的飞行器"));remember_ids(&app,"flight_ship_ids",ids);app.set_meta("flight_vehicle_names",label_signature);}
    picker->set_disabled(ids.empty());if(current>=0&&picker->get_selected()!=current)picker->select(current);
}
void update_kkv_controls(MoonFlightApp& app,double dt){
    if(!app.sim||app.sim->controlled_kkv_id.empty()){app.kkv_link_lost_elapsed=0.;return;}
    auto& sim=*app.sim;auto* p=controlled_kkv(&app);
    auto return_to_ship=[&](const char* reason){
        sim.controlled_kkv_id.clear();clear_owner_input(sim);
        if(!sim.player()||sim.player()->crashed||!sim.controllable(*sim.player()))for(const auto& ship:sim.ships)if(ship.faction=="friendly"&&!ship.crashed&&sim.controllable(ship)){sim.switch_player(ship.id);break;}
        app.flight_keys.clear();app.camera={};app.flight_drawer="";app.flight_part_id.clear();app.kkv_link_lost_elapsed=0.;
        if(app.has_meta("controlled_vehicle_snapshot"))app.remove_meta("controlled_vehicle_snapshot");
        if(reason&&*reason)app.show_message(app.tr_text(reason));
        app.call_deferred("rebuild");
    };
    if(!p){return_to_ship("KKV 已摧毁或失控，已自动返回飞船");return;}
    if(dt>0&&!sim.paused){
        if(!flag(*p,"linkConnected")){
            app.kkv_link_lost_elapsed+=dt;
            if(app.kkv_link_lost_elapsed>=2.5){return_to_ship("KKV 失去控制链路，已自动返回飞船");return;}
        }else app.kkv_link_lost_elapsed=0.;
    }
    if(sim.player_controls_locked()){app.flight_keys.clear();release_commands(*p);return;}clear_owner_input(sim);auto down=[&](Key key){return app.flight_keys.count(int64_t(key))!=0;};
    if(!manual_available(*p)||sim.paused){if(!kkv_ai_enabled(*p)){release_commands(*p);if(!flag(*p,"linkConnected")){(*p)["manualEngineLatched"]=false;app.flight_keys.clear();}}return;}
    if(dt>0){double delta=(down(KEY_SHIFT)?1.:0.)-(down(KEY_CTRL)?1.:0.);(*p)["manualThrottleSetting"]=std::clamp(setting(*p)+delta*dt*.5,0.,1.);}
    double turn=(down(KEY_A)||down(KEY_LEFT)?1.:0.)-(down(KEY_D)||down(KEY_RIGHT)?1.:0.);
    const auto state=state_from_json(p->at("state"));const auto mode=text(*p,"manualAttitudeMode","manual");
    if(turn==0&&mode!="manual"){
        auto orbit=orbital_elements(state,primary_body(state));double desired=state.theta;bool valid=true;
        if(mode=="hold")desired=number(*p,"manualHoldAngle",state.theta);
        else if(mode=="prograde"||mode=="retrograde")desired=std::atan2(number(orbit,"vy"),number(orbit,"vx"))+(mode=="retrograde"?PI:0);
        else if(mode=="radial-out"||mode=="radial-in")desired=number(orbit,"angle")+(mode=="radial-in"?PI:0);
        else{auto target=memory(*p);valid=target.contains("x")&&target.contains("y");desired=std::atan2(number(target,"y")-state.y,number(target,"x")-state.x)+(mode=="anti-target"?PI:mode=="target-normal"?PI/2:0);}
        if(valid)turn=std::clamp(wrap_angle(desired-state.theta)*2.-state.omega*1.5,-1.,1.);
    }
    Vec2d rcs{};if(app.translation_mode){rcs.x=(down(KEY_I)?1.:0.)-(down(KEY_K)?1.:0.);rcs.y=(down(KEY_J)?1.:0.)-(down(KEY_L)?1.:0.);}if(down(KEY_S)||down(KEY_DOWN))rcs.x=-1.;
    const bool burning=flag(*p,"manualEngineLatched")||down(KEY_W)||down(KEY_UP);
    command_kkv(sim,text(*p,"id"),burning?setting(*p):0.,turn,rcs);
}
bool kkv_control_numeric(MoonFlightApp& app,double value,const String& field){if(field!="throttle"||!controlled_kkv(&app))return false;auto* p=controlled_kkv(&app);if(!app.sim->player_controls_locked()&&manual_available(*p)){(*p)["manualThrottleSetting"]=std::clamp(value,0.,1.);update_kkv_controls(app);}return true;}
bool kkv_control_key(MoonFlightApp& app,int64_t code,bool pressed,bool first){
    auto* p=controlled_kkv(&app);if(!p)return false;
    const bool control=code==KEY_A||code==KEY_D||code==KEY_LEFT||code==KEY_RIGHT||code==KEY_W||code==KEY_UP||code==KEY_S||code==KEY_DOWN||code==KEY_I||code==KEY_J||code==KEY_K||code==KEY_L||code==KEY_SHIFT||code==KEY_CTRL;
    if(app.sim->player_controls_locked()){app.flight_keys.clear();if(control)release_commands(*p);return control;}
    if(first&&code==KEY_SPACE){kkv_control_action(app,"engine");return true;}
    if(first&&(code==KEY_X||code==KEY_Z)){if(manual_available(*p)){(*p)["manualThrottleSetting"]=code==KEY_X?0.:1.;if(code==KEY_X)(*p)["manualEngineLatched"]=false;update_kkv_controls(app);}return true;}
    if(!control)return false;if(!pressed)app.flight_keys.erase(code);else if(manual_available(*p)&&!app.sim->paused){app.flight_keys.insert(code);if(code==KEY_A||code==KEY_D||code==KEY_LEFT||code==KEY_RIGHT)(*p)["manualAttitudeMode"]="manual";}update_kkv_controls(app);return true;
}
bool kkv_control_action(MoonFlightApp& app,const String& command){
    auto c=raw(command);if(!app.sim)return false;
    if(c=="flight_cycle_ship"){
        Json choices=flight_ui::ids(&app,"flight_ship_ids");if(choices.empty())return true;size_t index=0;for(size_t i=0;i<choices.size();++i)if(choices[i]==vehicle_key(*app.sim))index=(i+1)%choices.size();if(select_flight_vehicle(app,choices[index].get<std::string>()))app.rebuild();return true;
    }
    if(c=="flight_kkv_return_ship"){
        std::string target_ship=app.sim->player_id;
        if(!app.sim->player()||app.sim->player()->crashed||!app.sim->controllable(*app.sim->player())){
            target_ship.clear();
            for(const auto& ship:app.sim->ships)if(ship.faction=="friendly"&&!ship.crashed&&app.sim->controllable(ship)){target_ship=ship.id;break;}
        }
        if(!target_ship.empty()&&select_flight_vehicle(app,target_ship))app.rebuild();
        else{app.sim->controlled_kkv_id.clear();app.rebuild();}
        return true;
    }
    auto* p=controlled_kkv(&app);if(!p)return false;
    if(c=="flight_kkv_ai"){
        if(flag(*p,"linkConnected")){const auto id=text(*p,"id");set_kkv_ai(*app.sim,id,!kkv_ai_enabled(*p));(*p)["manualEngineLatched"]=false;app.flight_keys.clear();update_kkv_controls(app);app.rebuild();}else app.show_message(app.tr_text("KKV 通信断联，无法发送代理切换指令。"));return true;
    }
    if(c.rfind("flight_set_contact:",0)==0||c=="flight_clear_target"){if(flag(*p,"linkConnected")){auto key=c=="flight_clear_target"?std::string():c.substr(19);if(key.empty()||!known_contact(*app.sim,key).is_null()){set_kkv_target(*app.sim,text(*p,"id"),key);app.rebuild();}}return true;}
    if(c=="flight_kkv_detonate"){if(flag(*p,"linkConnected")&&kkv_warhead_id(*p)!="kinetic")detonate_projectile(*app.sim,text(*p,"id"));return true;}
    if(c=="rcs_forward"){if(manual_available(*p)){app.flight_keys.insert(KEY_I);app.translation_mode=true;update_kkv_controls(app);}return true;}
    if(c=="engine"){if(manual_available(*p)){(*p)["manualEngineLatched"]=!flag(*p,"manualEngineLatched");update_kkv_controls(app);app.rebuild();}return true;}
    if(c=="translation"){app.translation_mode=!app.translation_mode;app.flight_keys.clear();update_kkv_controls(app);app.sync_scene();app.rebuild();return true;}
    if(c.rfind("rcs_hold:",0)==0||c.rfind("rcs_release:",0)==0){const bool hold=c.rfind("rcs_hold:",0)==0;const int64_t key=std::stoll(c.substr(hold?9:12));kkv_control_key(app,key,hold,true);return true;}
    if(c=="rcs_stop"){app.flight_keys.clear();update_kkv_controls(app);return true;}
    if(c.rfind("mode:",0)==0){if(manual_available(*p)){(*p)["manualAttitudeMode"]=c.substr(5);(*p)["manualHoldAngle"]=controlled_vehicle_state(&app).theta;app.flight_keys.clear();update_kkv_controls(app);}return true;}
    if(c=="refit"||c=="plan"||c=="flight_route"||c.rfind("flight_node_",0)==0||c=="flight_coast_warp"||c=="flight_abort"){if(c=="flight_abort"){app.flight_keys.clear();(*p)["manualEngineLatched"]=false;update_kkv_controls(app);}return true;}
    if(c=="flight_sensor_power"||c=="flight_unlock"||c=="flight_hostility"||c=="flight_launcher_fire"||c.rfind("flight_lock_contact:",0)==0)return true;
    return false;
}
void build_kkv_status(MoonFlightApp& app,Control* parent){
    app.target_picker=nullptr;label(&app,parent,app.tr_text("KKV 状态"),15);label(&app,parent,"",11,"flight_kkv_status");
    auto* back=action(&app,parent,app.tr_text("返回飞船"),"flight_kkv_return_ship",{0,32},11);back->set_name("FlightKkvReturnShip");
    auto* toggle=action(&app,parent,app.tr_text("AI 代理"),"flight_kkv_ai",{0,30},11);app.set_meta("flight_kkv_status_ai",toggle);
    if(auto* p=controlled_kkv(&app);p&&kkv_warhead_id(*p)!="kinetic")app.set_meta("flight_kkv_detonate_button",action(&app,parent,app.tr_text("遥控引爆装药"),"flight_kkv_detonate",{0,30},11));
    label(&app,parent,app.tr_text("双击己方飞船或点击“返回飞船”可随时切回母船；KKV 被摧毁或持续断联失控将自动返回。\n先关闭 AI 代理，再启用“平移”：I/K 控制前后 RCS，J/L 控制侧向 RCS。A/D 转向，W 或发动机按钮启动主发动机。"),11);
}
void update_kkv_hud(MoonFlightApp& app){
    auto* p=controlled_kkv(&app);if(!p)return;const auto st=controlled_vehicle_state(&app);const auto orbit=orbital_elements(st,primary_body(st));const bool ai=kkv_ai_enabled(*p),linked=flag(*p,"linkConnected");
    caption(&app,"flight_clock",num(st.t,1)+" s");caption(&app,"flight_speed",app.unit_value(number(orbit,"speedKmS",number(orbit,"speed")),"km/s",2));caption(&app,"flight_altitude",app.unit_value(number(orbit,"altitudeKm"),"km",2));caption(&app,"flight_delta_v",app.unit_value(number(*p,"remainingDvMS"),"m/s",1));
    const double prop=std::max(0.,number(*p,"massKg")-number(*p,"dryMassKg"));caption(&app,"flight_fuel",app.unit_value(prop,"kg",1));caption(&app,"flight_rcs",app.unit_value(number(*p,"remainingDvMS"),"m/s",1));caption(&app,"flight_generation",app.tr_text("弹载电源"));caption(&app,"flight_energy",app.tr_text(linked?"通信在线":"通信离线"));caption(&app,"flight_crew",app.tr_text("无人飞行器"));caption(&app,"flight_crew_precision","");caption(&app,"flight_view_caption",app.tr_text("飞行器视角"));caption(&app,"flight_status_caption",app.tr_text(app.sim->paused?"已暂停":ai?"AI 引导交汇":"手动控制"));
    const bool warp_locked=app.sim->player_controls_locked();
    if(auto* warp_option=object<OptionButton>(&app,"flight_warp_option")){const int warp_index=std::max(0,time_warp_index(app.sim->warp));if(warp_option->get_selected()!=warp_index)warp_option->select(warp_index);}
    const double shown_throttle=ai?std::clamp(number(*p,"throttle"),0.,1.):setting(*p);caption(&app,"flight_throttle_caption",(ai?s("AI "):String())+num(shown_throttle*100,0)+"%");if(auto* slider=object<HSlider>(&app,"flight_throttle_slider")){slider->set_editable(manual_available(*p)&&!warp_locked);slider->set_modulate(warp_locked?Color(.52f,.52f,.52f,.70f):Color(1,1,1,1));slider->set_value_no_signal(shown_throttle);}if(auto* button=object<Button>(&app,"flight_engine_button")){button->set_disabled(!manual_available(*p)||warp_locked);button->set_pressed_no_signal(ai?flag(*p,"burning"):flag(*p,"manualEngineLatched"));}
    const auto preview=paused_kkv_exhaust_preview(app,*p);caption(&app,"flight_engine_caption",preview?app.tr_text("暂停 · 节流预览 ")+num(*preview*100,0)+"%":app.tr_text(ai?"KKV 由 AI 引导；关闭代理可手动操控。":!linked?"KKV 通信断联，手动推力指令已停止。":app.translation_mode?"RCS：I/K 前后 · J/L 侧向\nW 主发动机 · A/D 转向":"A/D 转向 · W 主发动机\n启用“平移”：I/K 前后 · J/L 侧向"));caption(&app,"flight_attitude_status",app.tr_text(ai?"AI 交汇引导":!linked?"通信断联 · 保持漂移":"手动 / 弹载姿态控制"));caption(&app,"flight_leak_force","");
    const auto target=memory(*p);String target_info=app.tr_text("无有效目标观测");if(target.contains("x")&&target.contains("y"))target_info=app.tr_text("目标距离 ")+app.unit_value(std::hypot(number(target,"x")-st.x,number(target,"y")-st.y),"km",2);caption(&app,"flight_target_information",target_info);caption(&app,"flight_maneuver_summary",target_info);
    for(auto field:{"flight_fuel_bar","flight_rcs_bar","flight_generation_bar","flight_energy_bar"})if(auto* bar=object<ProgressBar>(&app,field))bar->set_value(0.);
    if(auto* button=object<Button>(&app,"flight_engine_button"))button->set_tooltip_text(app.tr_text("KKV 弹载推进；手动操控需要关闭 AI 代理并保持有效通信。"));
    if(app.runtime_label){app.runtime_label->set_position({app.get_size().x-308.f,62});app.runtime_label->set_size({290,15});app.runtime_label->set_autowrap_mode(TextServer::AUTOWRAP_OFF);const auto reason=app.sim->warp_limit_reason();String suffix;if(warp_locked)suffix=s(" · 操控锁定");else if(!app.sim->physics_limited){if(reason=="crash-orbit")suffix=s(" · 坠毁轨道 · 上限 1×");else if(reason=="incoming-kkv")suffix=s(" · 来袭 KKV · 上限 10×");else if(reason=="kkv-physics"||reason=="aiKkvPhysics")suffix=s(" · KKV 物理窗口 · 上限 10×");else if(reason=="ai-attack")suffix=s(" · 敌方攻击准备 · 上限 10×");else if(reason=="ai-maneuver")suffix=s(" · AI 机动窗口 · 上限 10×");}app.runtime_label->set_text(warp_status_caption(&app)+suffix);}
    caption(&app,"flight_kkv_status",s(text(*p,"name","KKV")+" · "+text(*p,"id"))+app.tr_text(ai?"\nAI 代理：开":"\nAI 代理：关")+app.tr_text(linked?" · 通信在线":" · 通信断联")+app.tr_text("\n剩余 Δv ")+app.unit_value(number(*p,"remainingDvMS"),"m/s",1)+app.tr_text("\n质量 ")+app.unit_value(number(*p,"massKg"),"kg",1)+app.tr_text(" · 温度 ")+app.unit_value(number(*p,"temperatureK",285),"K",1));
    if(auto* b=object<Button>(&app,"flight_kkv_status_ai")){b->set_text(app.tr_text(ai?"AI 代理：开":"AI 代理：关"));b->set_disabled(!linked||warp_locked);}if(auto* b=object<Button>(&app,"flight_kkv_detonate_button"))b->set_disabled(!linked||warp_locked);
    for(auto name:{"FlightRadarPanel","FlightInfraredPanel"})if(auto* node=Object::cast_to<Control>(app.screen->find_child(name,true,false)))node->hide();
    if(auto* node=Object::cast_to<Control>(app.screen->find_child("FlightAutoPlanning",true,false)))node->hide();
    for(const char* mode:{"manual","hold","prograde","retrograde","radial-out","radial-in","target","anti-target","target-normal"})if(auto* b=object<Button>(&app,String("attitude_button_")+s(mode).replace("-","_"))){b->set_disabled(!manual_available(*p)||warp_locked);b->set_pressed_no_signal(!ai&&text(*p,"manualAttitudeMode","manual")==mode);}
    app.set_meta("controlled_vehicle_snapshot",s(Json{{"key","missile:"+text(*p,"id")},{"state",state_to_json(st)},{"ai",ai},{"linked",linked},{"throttle",setting(*p)},{"backingShip",app.sim->player_id}}.dump()));
}
}
