#include "lunar_palette.hpp"
#include "kkv_control.hpp"
#include "core/kkv.hpp"
#include "flight_hud_shared.hpp"
#include "view_camera.hpp"
#include "core/navigation.hpp"
#include "core/celestial_system.hpp"
#include "godot/app.hpp"
#include "core/panels.hpp"
#include "core/fusion_damage.hpp"
#include "core/separation_group.hpp"
#include "reactor_information.hpp"
#include "core/systems.hpp"
#include "radar_scope.hpp"
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <sstream>
#include <iomanip>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& s){return String::utf8(s.c_str());}
std::string raw(const String& s){return s.utf8().get_data();}
String n(double v,int digits=2){return u(compact_number(v,digits));}
Json* flight_part(MoonFlightApp* a){if(auto* ship=a->sim->player())for(auto& p:ship->parts)if(text(p,"id")==a->flight_part_id)return &p;return nullptr;}
}

void MoonFlightApp::close_contact_menu(){if(auto* menu=flight_ui::object<Control>(this,"flight_contact_menu"))menu->hide();set_meta("flight_contact_key",String());set_meta("flight_contact_fixed_anchor",false);if(canvas)canvas->queue_redraw();if(auto* scope=flight_ui::object<MoonFlightCanvas>(this,"sensor_radar_canvas"))scope->queue_redraw();}
void MoonFlightApp::update_contact_menu(){
    auto* menu=flight_ui::object<Control>(this,"flight_contact_menu");if(!menu||!menu->is_visible()||page!="flight"||!sim||!sim->player())return;
    auto contact=known_contact(*sim,raw(String(get_meta("flight_contact_key",String()))));if(contact.is_null()){close_contact_menu();return;}
    auto* anchor=flight_ui::object<MoonFlightCanvas>(this,"flight_contact_anchor");if(!anchor){close_contact_menu();return;}
    // List entries can refer to a genuine observation outside the focused PPI.
    // Keep that menu at its UI anchor, so the operator can select or lock it.
    if(bool(get_meta("flight_contact_fixed_anchor",false))){
        const auto& frame=radar_scope_frame(this);bool measured=false;const auto radar=sim->player()->runtime.value("radar",Json::object());
        for(const auto& c:radar.value("contacts",Json::array()))if(radar_scope::canonical(text(c,"key",text(c,"id")))==radar_scope::canonical(raw(String(get_meta("flight_contact_key",String()))))&&radar_scope::measured_contact(c,sim->time)){measured=true;break;}
        if(!frame.online||!measured)close_contact_menu();return;
    }
    // A newly rebuilt or resized canvas is laid out after this callback. Its
    // zero-sized placeholder is not evidence that the measured plot was lost.
    const auto anchor_size=anchor->get_size();if(anchor_size.x<=1||anchor_size.y<=1)return;
    auto state=contact["state"];Vector2 point;
    if(anchor->context=="radar_scope"){
        const auto& frame=radar_scope_frame(this);const radar_scope::Contact* plotted=nullptr;const auto key=radar_scope::canonical(raw(String(get_meta("flight_contact_key",String()))));
        for(const auto& entry:frame.visible)if(entry.key==key){plotted=&entry;break;}if(!frame.online||!plotted){close_contact_menu();return;}
        const auto size=anchor->get_size();const auto bounds=radar_scope::layout({size.x,size.y});const auto q=radar_scope::project(plotted->offset_km,frame.range_km);point={float(bounds.center.x+q.x*bounds.radius),float(bounds.center.y+q.y*bounds.radius)};
    }else if(map_view){auto base=map_reference()+camera;auto size=anchor->get_size();double scale=std::min(size.x,size.y)/std::max(1e-9,span_km);point=size*.5+Vector2(float((number(state,"x")-base.x)*scale),float(-(number(state,"y")-base.y)*scale));}
    else{close_contact_menu();return;}
    if(!Rect2({},anchor->get_size()).has_point(point)){close_contact_menu();return;}
    point=anchor->get_global_position()+point-get_global_position();auto size=menu->get_size();Vector2 at=point+Vector2(12,10);if(at.x+size.x>get_size().x-8)at.x=point.x-size.x-12;if(at.y+size.y>get_size().y-8)at.y=point.y-size.y-10;menu->set_position({std::clamp(at.x,8.f,get_size().x-size.x-8),std::clamp(at.y,8.f,get_size().y-size.y-8)});
}
void MoonFlightApp::show_contact_menu(String key,Vector2 position,MoonFlightCanvas* source){
    auto contact=known_contact(*sim,raw(key));if(contact.is_null()||!screen)return;
    if(auto* previous=flight_ui::object<Control>(this,"flight_contact_menu")){previous->get_parent()->remove_child(previous);previous->queue_free();}
    const bool fixed_anchor=!source&&!map_view;if(!source)source=map_view?canvas:flight_ui::object<MoonFlightCanvas>(this,"sensor_radar_canvas");
    auto* friendly=sim->ship(text(contact,"id"));if(friendly&&(friendly->faction!="friendly"||is_orbital_debris(*friendly)))friendly=nullptr;
    const auto* controlled=controlled_kkv(this);bool selected=canonical_target_key(controlled?text(*controlled,"targetId"):sim->target_id)==raw(key);const float height=selected?114.f:84.f;
    auto* panel=flight_ui::panel(this,screen,{position.x-get_global_position().x,position.y-get_global_position().y},{164,height},Color::html(lunar_palette::surface),9);panel->set_name("FlightContactMenu");set_meta("flight_contact_menu",panel);set_meta("flight_contact_key",key);set_meta("flight_contact_anchor",source);set_meta("flight_contact_fixed_anchor",fixed_anchor);
    auto* col=flight_ui::column(this,panel,{6,4},{152,height-8},3);auto* title=flight_ui::label(this,col,u(text(contact,"name")),10);title->set_autowrap_mode(TextServer::AUTOWRAP_OFF);title->set_clip_text(true);
    Control* targeting=friendly?static_cast<Control*>(flight_ui::row(col,4)):col;const Vector2 action_size=friendly?Vector2(74,26):Vector2(152,26);
    flight_ui::action(this,targeting,tr_text("设定为目标"),"flight_set_contact:"+key,action_size,10);
    bool is_locked=text(sim->player()->runtime,"radarLockKey")==raw(key);auto* lock=flight_ui::action(this,targeting,tr_text(is_locked?"解除锁定":"锁定"),is_locked?String("flight_unlock"):String("flight_lock_contact:")+key,action_size,10);lock->set_disabled(!is_locked&&!radar_can_lock(*sim,sim->player_id,raw(key)));lock->set_tooltip_text(tr_text("需要跟踪雷达覆盖目标，且目标未被星球遮挡"));
    if(selected)flight_ui::action(this,col,tr_text("取消目标"),"flight_clear_target",{152,26},10);
    if(friendly){auto* pilots=flight_ui::row(col,4);const bool another=friendly->id!=sim->player_id;auto* ai=flight_ui::action(this,pilots,tr_text(friendly_ai_proxy_enabled(*friendly)?"停止代理":"启用代理"),u("flight_ai_proxy:"+friendly->id),{another?74.f:152.f,26},10);ai->set_tooltip_text(tr_text("由玩家独立启停此船代理；切换飞船不会改变开关"));if(another)flight_ui::action(this,pilots,tr_text("接管手动"),u("flight_takeover:"+friendly->id),{74,26},10)->set_tooltip_text(tr_text("明确关闭此船代理并接管手动；其他船的开关不变"));}
    update_contact_menu();if(canvas)canvas->queue_redraw();if(source)source->queue_redraw();
}

void MoonFlightApp::advance_flight_zoom(double seconds){
    if(!flight_zoom_motion.active())return;
    if(page!="flight"||map_view||pan_drag||!sim||zoom_observer!=(sim->controlled_kkv_id.empty()?sim->player_id:sim->controlled_kkv_id)){
        flight_zoom_motion.cancel();return;
    }
    const double previous=ship_scale;
    if(!flight_zoom_motion.advance(seconds,ship_scale,camera))return;
    ++zoom_animation_frames;
    zoom_min_ppm=std::min(zoom_min_ppm>0?zoom_min_ppm:previous,ship_scale);
    zoom_max_ppm=std::max({zoom_max_ppm,previous,ship_scale});
    zoom_largest_frame_ratio=std::max({zoom_largest_frame_ratio,ship_scale/previous,previous/ship_scale});
    if(canvas)canvas->queue_redraw();
    // Save entry points also synchronize the current visible pose when an
    // animation is still running. Intermediate samples need no JSON rebuild.
    if(!flight_zoom_motion.active())sync_scene();
}

void MoonFlightApp::sync_scene(bool restore){
    if(!sim)return;
    auto state=sim->scene_state();
    if(restore){
        flight_zoom_motion.cancel();
        map_view=text(state,"presentation","ship")=="map";map_focus=text(state,"view","ship");translation_mode=flag(state,"translationMode");
        const auto absolute=state.value("camera",Json::object());span_km=std::clamp(number(absolute,"span",23000),celestial_map_min_span(),celestial_map_limit());ship_scale=clamp_view_scale(number(state,"shipZoom",1)*FLIGHT_SCALE_BASE);
        if(map_view)camera=Vec2d{number(absolute,"x"),number(absolute,"y")}-map_reference();
        else{const auto pan=state.value("shipPan",Json::object());camera={std::clamp(number(pan,"x"),-VIEW_PAN_MAX,VIEW_PAN_MAX),std::clamp(number(pan,"y"),-VIEW_PAN_MAX,VIEW_PAN_MAX)};}
    }else{
        state["presentation"]=map_view?"map":"ship";state["translationMode"]=translation_mode;state["view"]=map_view?map_focus:"ship";state["shipZoom"]=clamp_view_scale(ship_scale)/FLIGHT_SCALE_BASE;
        if(map_view){const auto center=map_reference()+camera;state["camera"]={{"x",center.x},{"y",center.y},{"span",span_km}};}
        else state["shipPan"]={{"x",std::clamp(camera.x,-VIEW_PAN_MAX,VIEW_PAN_MAX)},{"y",std::clamp(camera.y,-VIEW_PAN_MAX,VIEW_PAN_MAX)}};
        sim->set_scene_state(state);
    }
}
void MoonFlightApp::enter_player_map(){if(map_view)return;flight_zoom_motion.cancel();sync_scene();map_view=true;map_focus="ship";camera={};sync_scene();}
std::string MoonFlightApp::map_frame_body() const {
    if(map_focus.rfind("body:",0)==0&&celestial_known(map_focus.substr(5)))return map_focus.substr(5);
    if(celestial_known(map_focus))return map_focus;
    if(map_focus=="solar")return celestial_root_id();
    if(sim&&sim->player()){const auto& frame=sim->player()->frame;if(celestial_known(frame))return frame;}
    return celestial_root_id();
}
Vec2d MoonFlightApp::map_reference() const {
    if(!sim)return {};if(map_focus=="ship"){auto state=controlled_vehicle_state(const_cast<MoonFlightApp*>(this));return {state.x,state.y};}
    const auto id=map_frame_body();
    // Explicit body views follow the ephemeris at the current simulation
    // time, including after time warp and restore. camera is a local offset.
    if(map_focus.rfind("body:",0)==0){
        const auto now=body(id,sim->time);
        return {now.x,now.y};
    }
    if(!map_reference_locked||map_reference_last_map_view!=map_view||map_reference_body_id!=id){
        const auto b=body(id,sim->time);map_reference_origin={b.x,b.y};map_reference_body_id=id;map_reference_locked=true;map_reference_last_map_view=map_view;
    }
    return map_reference_origin;
}

void MoonFlightApp::refresh_attitude_controls(){
    if(page!="flight"||!sim||!screen)return;
    // Read the simulation's current mode, including keyboard and autopilot
    // changes. Button toggle history is not the authoritative flight state.
    for(const char* mode:{"manual","hold","prograde","retrograde","radial-out","radial-in","target","anti-target","target-normal"}){
        const StringName key=String("attitude_button_")+u(mode).replace("-","_");
        if(!has_meta(key))continue;
        auto* control=Object::cast_to<Button>(get_meta(key).get_validated_object());
        if(!control||!screen->is_ancestor_of(control))continue;
        const auto* missile=controlled_kkv(this);const bool selected=(missile?text(*missile,"manualAttitudeMode","manual"):sim->pilot_attitude.empty()?sim->mode:sim->pilot_attitude)==mode;
        bool target_mode=std::string(mode)=="target"||std::string(mode)=="anti-target"||std::string(mode)=="target-normal";control->set_disabled((sim->player_controls_locked()&&!proxy_warp_interruptible())||(missile?(kkv_ai_enabled(*missile)||!flag(*missile,"linkConnected")):target_mode&&navigation_target_state(*sim,sim->target_id).is_null()));
        if(control->is_pressed()!=selected)control->set_pressed_no_signal(selected);
    }
}

void MoonFlightApp::build_flight_drawer(){
    using namespace flight_ui;
    if(flight_drawer.is_empty()||flight_drawer=="weapons"||flight_drawer=="navigation")return;
    const bool side=flight_drawer=="parts"||flight_drawer=="thermal";
    const Vector2 size=get_size();const float width=side?float(get_meta("flight_left_width",282.f)):std::min(440.f,std::max(310.f,size.x*.26f));const float left=side?float(get_meta("flight_drawer_x",18.f)):float(get_meta("flight_left_width",282.f))+38;
    const float height=side?float(get_meta("flight_drawer_height",std::max(100.f,size.y-365))):std::max(230.f,size.y-365),top=side?float(get_meta("flight_drawer_y",152.f)):145.f;
    drawer=flight_ui::panel(this,screen,{left,top},{width,height});drawer->set_name(flight_drawer=="parts"?"FlightPartsPanel":flight_drawer=="thermal"?"FlightThermalPanel":"FlightDrawer");
    auto* heading=memnew(HBoxContainer);drawer->add_child(heading);place(heading,{12,8},{width-24,38});
    String title=flight_drawer=="parts"?u("零件状态"):flight_drawer=="thermal"?u("状态 / 面板"):flight_drawer=="navigation"?u("轨道机动规划"):flight_drawer=="sensors"?u("红外 / 雷达观测"):flight_drawer=="save"?u("飞行存档"):u("详细数据");
    auto* caption=flight_ui::label(this,heading,title,17);caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);auto* close=flight_ui::action(this,heading,u(side?"收起":"关闭"),"flight_close",side?Vector2(48,26):Vector2(62,31),side?10:11);close->set_name(side?"FlightSideDrawerCollapse":"FlightDrawerClose");if(side)close->set_v_size_flags(Control::SIZE_SHRINK_CENTER);
    auto* col=scrolling(this,drawer,{12,53},{width-24,height-65});if(controlled_kkv(this)&&flight_drawer!="save"){build_kkv_status(*this,col);return;}auto* ship=sim->player();if(!ship)return;
    if(flight_drawer=="parts"){
        flight_ui::label(this,col,tr_text("选择零件查看状态，或调整该部件的设置。"),11);
        auto* select=flight_ui::option(this,col,"flight_part");flight_part_ids={""};select->add_item(u("选择零件"));int chosen=0;
        for(const auto& p:ship->parts){
            const auto& d=catalog->definition(p);
            const auto id=text(p,"id");
            flight_part_ids.push_back(id);
            select->add_item(tr_text(text(d,"name"))+u(" · ")+u(id)+(flag(p,"destroyed")?u(" [已毁]"):String()));
            if(id==flight_part_id)chosen=int(flight_part_ids.size()-1);
        }
        select->select(chosen);
        if(auto* p=flight_part(this)){
            const auto& d=catalog->definition(*p);
            if(d.contains("separationMode")){
                if(!flag(*p,"separationSpent"))flight_ui::label(this,col,tr_text("请在左侧「状态」栏操作分离器。"),11);
            }else{
                flight_ui::action(this,col,flag(*p,"enabled",true)?u("停用部件"):u("启用部件"),"flight_toggle:enabled",{100,29},11);
                if(number(d,"peakPowerW")>0)flight_ui::action(this,col,flag(*p,"solarDeployed",true)?u("收起太阳能板"):u("展开太阳能板"),"flight_toggle:solarDeployed",{100,29},11);
                if(text(d,"category")=="thermal")flight_ui::action(this,col,flag(*p,"radiatorDeployed",true)?u("收起散热器"):u("展开散热器"),"flight_toggle:radiatorDeployed",{100,29},11);
                if(number(d,"searchRangeKm")>0||number(d,"trackingRangeKm")>0){spin(col,u("雷达探测角 / °"),"flight_radarDetectionAngleDeg",number(*p,"radarDetectionAngleDeg",number(d,"detectionAngleDeg",360)),1,360,1);spin(col,u("雷达朝向 / °"),"flight_radarHeadingDeg",number(*p,"radarHeadingDeg",number(d,"detectionHeadingDeg")),-180,180,1);}
            }
        }
        auto* collision=flight_ui::action(this,col,u("显示碰撞轮廓 / 质心"),"flight_collision_boxes");collision->set_toggle_mode(true);collision->set_pressed_no_signal(flag(preferences,"showPartBoxes"));
        flight_ui::action(this,col,u("在当前轨道改装蓝图"),"refit");
    }else if(flight_drawer=="thermal"){
        // Only the Status drawer owns the live release controls. A rebuilt
        // drawer always starts with no selection, even after a previous split.
        OptionButton* releases=nullptr;
        for(const auto& part:ship->parts){
            const auto& d=catalog->definition(part);
            if(!d.contains("separationMode")||!active(part)||flag(part,"separationSpent"))continue;
            if(!releases){
                flight_ui::label(this,col,tr_text("分离器"),15);
                releases=flight_ui::option(this,col,"flight_separator");
                releases->set_name("FlightSeparators");
                releases->set_meta("release_owner",u(ship->id));
                releases->add_item(tr_text("选择分离器"));
            }
            const auto id=u(text(part,"id"));
            const auto title=tr_text(text(d,"name"))+u(" · ")+id;
            releases->add_item(title);
            const auto i=releases->get_item_count()-1;
            releases->set_item_metadata(i,id);
            releases->set_item_tooltip(i,title+u("  (")+n(number(part,"x"),2)+", "+n(number(part,"y"),2)+" m)");
        }
        if(releases){
            auto* release=flight_ui::action(this,col,tr_text("执行分离"),"flight_split");
            release->set_name("FlightRelease");
            release->set_disabled(true);
        }
        flight_ui::label(this,col,"",12,"flight_thermal_summary");build_demand_charts(col,true);flight_ui::label(this,col,u("零件温度与耐热"),15);flight_ui::label(this,col,u("回路与板面温度会随积热变化；武器另列枪管或光学头温度。温度与保护阈值为游戏模型。"),10);
        Json ids=Json::array();int index=0;for(const auto& p:ship->parts){const auto& d=catalog->definition(p);if(!active(p)&&!(is_fission_reactor(d)&&reactor_inventory_energy(p)>1e-8&&!flag(p,"reactorThermalTransferred")))continue;auto id=text(p,"id");ids.push_back(id);flight_ui::label(this,col,u(text(d,"name")+" · "+id),12);flight_ui::label(this,col,"",11,"flight_thermal_part_"+String::num_int64(index++));
            auto* row=flight_ui::row(col);if(text(d,"category")=="thermal")flight_ui::action(this,row,flag(p,"radiatorDeployed",true)?u("收起散热板"):u("展开散热板"),"flight_thermal_toggle:"+u(id)+":radiatorDeployed",{140,29},10);
            if(number(d,"peakPowerW")>0)flight_ui::action(this,row,flag(p,"solarDeployed",true)?u("收起太阳能板"):u("展开太阳能板"),"flight_thermal_toggle:"+u(id)+":solarDeployed",{140,29},10);
            if(text(d,"generatorKind")=="fission"){auto* level=spin(col,u("反应堆输出 / %"),"flight_generator:"+u(id),number(p,"generatorLevel",1)*100,0,100,1);level->set_editable(active(p)&&!flag(p,"reactorScrammed"));}
        }remember_ids(this,"flight_thermal_ids",ids);
        flight_ui::label(this,col,u("模型与材料参数"),15);flight_ui::label(this,col,u("P = εσA(T⁴ − 3⁴)，σ = 5.670374419×10⁻⁸ W/(m²·K⁴)。日照吸热为 α×1361×投影面积；阴影中为 0。相连船体按独立高温、低温回路交换热量；输运量与温差、泵功率和管路热导有关。余热留在真实零件中，散热板沿根部向末端导热，能力不足时继续积热。散热泵断电时不传递回路热量，板面仍可自行辐射。枪管与光学头有独立局部热容、有限导热及温度保护；停火后余热逐渐传入本体与回路。低温激光器在可见红热前降载、停机，冷却后恢复。普通设备持续过热会失效、损坏；电池可能热失控，反应堆会降功率或停堆。本体平均温度不等同舱内空气或燃料温度。"),11);
    }else if(flight_drawer=="navigation")build_navigation_panel(col);
    else if(flight_drawer=="sensors"){
        for(auto context:{"radar_scope","infrared_scope"}){auto* host=memnew(Control);col->add_child(host);host->set_custom_minimum_size({width-40,300});auto* scope=make_canvas(host,context);scope->set_clip_contents(true);set_meta(context==std::string("radar_scope")?"flight_radar_overlay_canvas":"flight_ir_overlay_canvas",scope);}
    }else if(flight_drawer=="save"){
        flight_ui::label(this,col,u("保存当前轨道、飞船、武器与机动状态。"),12);flight_ui::action(this,col,u("保存到槽位"),"save_save");flight_ui::action(this,col,u("载入飞行存档"),"load_save");flight_ui::action(this,col,u("快速保存 F5"),"quicksave");flight_ui::action(this,col,u("读取快速存档 F9"),"quickload");
    }
    if(flight_drawer!="save"&&flight_drawer!="thermal"&&flight_drawer!="sensors"){flight_detail=flight_ui::label(this,col,"",12);update_flight_detail();}
}

void MoonFlightApp::update_flight_detail(){
    if(!flight_detail||!sim->player())return;auto* ship=sim->player();String out;
    if(flight_drawer=="navigation"){
        update_navigation_panel();
        out="";
    }else if(flight_drawer=="telemetry"){
        auto reference=primary_body(ship->state);auto orbit=orbital_elements(ship->state,reference);auto center=body(reference,sim->time);auto moon=body("moon",sim->time);auto drive=sim->drive(*ship);
        out=u("径向速度　")+unit_value(number(orbit,"vr")*1000,"m/s",2);
        out+=u("\n近地点高度　")+unit_value(number(orbit,"rp")-center.r,"km",2);
        out+=u("\n远地点高度　")+unit_value(number(orbit,"ra")-center.r,"km",2);
        out+=u("\n偏心率　")+n(number(orbit,"e"),6);
        out+=u("\n月球距离　")+unit_value(std::hypot(ship->state.x-moon.x,ship->state.y-moon.y),"km",2);
        out+=u("\n航向角　")+n(ship->state.theta*180/PI,2)+u("°");
        out+=u("\n角速度　")+n(ship->state.omega*180/PI,3)+u("°/s");
        out+=u("\n总质量 / 干质量　")+unit_value(number(ship->stats,"massKg"),"kg",1)+" / "+unit_value(number(ship->stats,"dryMassKg"),"kg",1);
        out+=u("\n真空比冲　")+n(number(drive,"ispSeconds"),1)+" s";
        out+=u("\n当前推力　")+unit_value(number(ship->runtime,"lastNetThrustN"),"N",1);
        if(number(ship->runtime,"lastLeakThrustN")>0){out+=u("\n泄漏反作用　")+unit_value(number(ship->runtime,"lastLeakThrustN"),"N",3);out+=u("\n泄漏力矩　")+unit_value(number(ship->runtime,"lastLeakTorqueNm"),"N·m",3);}
        out+=u("\n推进剂消耗　")+n(number(ship->runtime,"lastMassFlowKgS"),4)+" kg/s";
        out+=u("\n发电 / 负载　")+unit_value(number(ship->runtime,"generationW"),"W",0)+" / "+unit_value(number(ship->runtime,"loadW"),"W",0);
        for(const auto& part:ship->parts)if(flight_ui::active(part)){const auto& d=catalog->definition(part);if(text(d,"category")=="engine")out+=u("\n发动机　")+u(text(d,"name"))+u(" · ")+u(text(part,"fuelId",text(d,"fuelId")));}
    }else if(auto* p=flight_part(this)){
        const auto& d=catalog->definition(*p);out=u(text(d,"name"))+u("\n状态：")+(flag(*p,"destroyed")?u("已毁"):flag(*p,"electronicsFailed")?u("电子设备故障"):flag(*p,"enabled",true)?u("启用"):u("停用"));
        out+=u("　生命 ")+n(number(*p,"health",number(d,"hp")),0)+" / "+n(number(d,"hp"),0)+u("\n温度：")+unit_value(number(*p,"temperatureK",285),"K",1);
        if(text(d,"generatorKind")=="fission")out+="\n"+reactor_information(*p,d);
        if(text(d,"category")=="crew")out+=u("\n乘员 ")+n(number(*p,"crewAlive",number(*p,"crewCount",number(d,"crewCapacity"))),0)+" / "+n(number(d,"crewCapacity"),0)+u(" 人");
        if(p->contains("fuelKg"))out+=u("\n推进剂 ")+n(number(*p,"fuelKg"),2)+" / "+n(number(d,"capacityKg"),2)+" kg";
        if(p->contains("cppTrussDamage"))out+=u("\n杆件断口 ")+n(double(p->at("cppTrussDamage").size()),0)+u(" 处");
        if(p->contains("cppSectionDamage")){
            double lost=0.,flow=0.,peak=0.;
            String areas,breaches;
            int holes=0;double largest=0.;
            std::map<std::pair<std::string,int>,int> punctures;
            bool multiple=false;
            for(const auto& zone:p->at("cppSectionDamage")){
                const auto key=text(zone,"section");
                const auto label=u(key=="vessel"?"内置储罐":key=="tank"?"球罐外壳":key=="feed"?"供液段":
                    key=="nozzle"?"喷管":key=="core"?"核心":key=="coil"?"磁环":key=="mount"?"安装座":"支架");
                if(!areas.contains(label)){if(!areas.is_empty())areas+=u("、");areas+=label;}
                lost+=number(zone,"lostKg");flow+=number(zone,"leakKgS");
                peak=std::max(peak,number(zone,"damage"));
                if(flag(zone,"penetrated")){
                    ++holes;
                    const auto type=text(zone,"openingKind","pierce");
                    if(type=="pierce"&&++punctures[{key,int(number(zone,"index"))}]>=2)multiple=true;
                    const auto style=u(type=="open"?"开放性":type=="melt"?"融穿性":"穿透性");
                    if(!breaches.contains(style)){if(!breaches.is_empty())breaches+=u("、");breaches+=style;}
                    largest=std::max(largest,2.*number(zone,"openingRadiusM",number(zone,"radiusM")));
                }
            }
            out+=u("\n受损部位 ")+areas+u("\n最重局部损伤 ")+n(peak*100.,1)+"%";
            if(holes){
                out+=u("\n")+breaches+(multiple?u(" · 多孔洞型"):String());
                out+=u(" · ")+n(holes,0)+u(" 处");
                out+=u("\n最大开口等效直径 ")+n(largest,3)+u(" m");
            }
            if(d.contains("fusionVariant"))out+=u("\n可用推力 ")+n(propulsion_section_factor(*p)*100.,1)+"%";
            if(flow>0.||lost>0.)out+=u("\n内置罐泄漏 ")+n(flow,3)+u(" kg/s  累计 ")+n(lost,3)+" kg";
        }
        if(p->contains("cppTankFluid")){const auto& fluid=(*p)["cppTankFluid"];out+=u("\n燃料温度 ")+n(number(fluid,"fluidTemperatureK"),2)+" K"+u(" · 罐压 ")+u(compact_unit_value(number(fluid,"pressurePa"),"Pa",2));double flow=0;for(const auto& jet:fluid.value("lastJets",Json::array()))flow+=number(jet,"liquidKgS")+number(jet,"vaporKgS");if(flow>0)out+=u("\n泄漏 ")+n(flow,3)+" kg/s";}
        if(p->contains("chargeWh"))out+=u("\n电量 ")+n(number(*p,"chargeWh"),1)+" / "+n(number(d,"capacityWh"),1)+" Wh";
        if(p->contains("ammo"))out+=u("\n弹药 ")+n(number(*p,"ammo"),0);if(p->contains("weaponStatus"))out+=u("\n射击状态：")+u(text(*p,"weaponStatus"));
        if(flight_drawer=="weapons"){auto ready=weapon_readiness(*sim,ship->id,text(*p,"id"),text(*p,d.contains("laserId")?"laserTargetKey":d.contains("gunId")?"gunTargetKey":"targetKey",sim->target_id));out+=u("\n就绪检查：")+u(text(ready,"reason"));}
        for(const char* field:{"laserAimAngle","gunAimAngle","infraredAimAngle"})if(p->contains(field))out+="\n"+u(field)+" "+n(number(*p,field)*180/PI,1)+u("°");
        if(p->contains("armor"))for(auto& layer:(*p)["armor"])out+=u("\n装甲 ")+u(text(layer,"materialId"))+" "+unit_value(number(layer,"thicknessMm"),"mm",2)+u(" / 间隙 ")+unit_value(number(layer,"gapMm"),"mm",2);
    }
    if(flight_drawer=="parts"){
        const auto link=ship->runtime.value("commandLink",Json::object()),radar=ship->runtime.value("radar",Json::object());out+=u("\n\n通信：")+u(text(link,"reason"))+u("\n供电：发电 ")+n(number(ship->runtime,"generationW"),0)+u(" W / 负载 ")+n(number(ship->runtime,"loadW"),0)+u(" W\n雷达：")+(flag(radar,"online")?u("在线"):u("离线"));
        for(auto& contact:radar.value("contacts",Json::array()))out+="\n"+u(text(contact,"name"))+"  "+unit_value(number(contact,"distanceKm"),"km",2)+(flag(contact,"locked")?u(" [锁定]"):String());
        if(ship->runtime.contains("infrared"))out+=u("\n红外：")+u(text(ship->runtime["infrared"],"reason"));
    }
    flight_detail->set_text(out);
}

void MoonFlightApp::select_flight_part(String id){
    std::string selected=raw(id);if(!selected.empty()&&!flight_ui::part(this,selected))selected.clear();
    flight_part_id=selected;
    if(!selected.empty())flight_drawer="parts";else if(flight_drawer=="parts")flight_drawer="";
    if(canvas)canvas->queue_redraw();call_deferred("rebuild");
}

bool MoonFlightApp::flight_action(String command){
    auto c=raw(command);if(c=="parts")c="flight_parts";else if(c=="weapons")c="flight_weapons";if(c.rfind("flight_",0)!=0)return false;
    if(c=="flight_clear_screen"){toggle_clear_screen();return true;}
    if(c=="flight_cycle_ship")return kkv_control_action(*this,command);
    if(c=="flight_close"){flight_drawer="";flight_part_id.clear();rebuild();return true;}
    if(c=="flight_save_window"||c=="flight_thermal"||c=="flight_parts"||c=="flight_weapons"||c=="flight_sensor_window"){
        auto name=c=="flight_save_window"?String("save"):c=="flight_thermal"?String("thermal"):c=="flight_parts"?String("parts"):c=="flight_sensor_window"?String("sensors"):String("weapons");flight_drawer=flight_drawer==name?String():name;
        if(flight_drawer!="parts")flight_part_id.clear();rebuild();return true;
    }
    if(c=="flight_zoom_in"||c=="flight_zoom_out"||c=="flight_zoom_reset"){
        if(c=="flight_zoom_reset"){camera={};if(map_view)span_km=map_focus=="moon"?6000:map_focus=="system"?900000:map_focus=="solar"?1e10:map_focus=="ship"?300:23000;else ship_scale=35;}
        else if(map_view)span_km=std::clamp(span_km*(c=="flight_zoom_in"?1/1.25:1.25),celestial_map_min_span(),celestial_map_limit());else ship_scale=clamp_view_scale(ship_scale*(c=="flight_zoom_in"?1.25:1/1.25));
        sync_scene();if(canvas)canvas->queue_redraw();update_flight_hud();return true;
    }

    if(c=="flight_sensor_power"){
        auto* own=sim->player();if(!own)return true;const bool enabled=!(flag(own->runtime,"radarEnabled",true)||flag(own->runtime,"communicationsEnabled",true));
        set_sensor_power(*sim,own->id,enabled);
        if(!enabled){close_contact_menu();set_meta("flight_radar_contact_stamp",String());}
        sync_scene();rebuild();return true;
    }
    if(c=="flight_pick_target"){enter_player_map();sim->refresh_prediction();rebuild();return true;}
    if(c.rfind("flight_contact:",0)==0){show_contact_menu(u(c.substr(15)),{get_size().x-235,get_size().y-300});return true;}
    if(c.rfind("flight_set_contact:",0)==0){auto key=c.substr(19);if(known_contact(*sim,key).is_null())return true;navigation_manual_takeover(*sim,"设定目标 · 自动执行停止");sim->target_id=key;rebuild();return true;}
    if(c=="flight_clear_target"){navigation_manual_takeover(*sim,"取消目标");sim->target_id="";if(sim->mode=="target"||sim->mode=="anti-target"||sim->mode=="target-normal")sim->mode="hold";rebuild();return true;}
    if(c.rfind("flight_lock_contact:",0)==0){radar_lock_target(*sim,sim->player_id,c.substr(20));show_message(u("雷达锁定已更新"));rebuild();return true;}
    if(c=="flight_unlock"){radar_lock_target(*sim,sim->player_id,"");rebuild();return true;}
    if(c=="flight_collision_boxes"){preferences["showPartBoxes"]=!flag(preferences,"showPartBoxes");if(canvas)canvas->queue_redraw();rebuild();return true;}
    if(c.rfind("flight_ai_proxy:",0)==0){auto* selected=sim->ship(c.substr(16));if(selected&&selected->faction=="friendly"){const bool enabled=!friendly_ai_proxy_enabled(*selected);if(selected->id==sim->player_id)release_proxy_input();set_friendly_ai_proxy(*sim,selected->id,enabled);if(selected->id==sim->player_id){flight_keys.clear();update_flight_keys();}close_contact_menu();rebuild();}return true;}
    if(c.rfind("flight_takeover:",0)==0){auto* selected=sim->ship(c.substr(16));if(selected&&selected->faction=="friendly"&&!selected->crashed){select_flight_vehicle(*this,selected->id);set_friendly_ai_proxy(*sim,selected->id,false);navigation_manual_takeover(*sim,"玩家明确接管手动");sim->mode="manual";selected->runtime["mode"]="manual";selected->runtime.erase("desiredAngle");sim->engine_latched=sim->fire_latched=false;sim->input_turn=sim->input_axial=sim->input_lateral=0;flight_part_id.clear();flight_keys.clear();update_flight_keys();camera={};sim->controlled_kkv_id.clear();close_contact_menu();rebuild();}return true;}
    auto* ship=sim->player();if(!ship)return true;
    if(c=="flight_abort"){
        release_proxy_input();
        maneuver_stop(*sim,"手动中止 · 保留节点");cancel_rendezvous(*sim,ship->id);
        update_flight_coast_warp();sync_scene();rebuild();return true;
    }
    if(c=="flight_coast_warp"){auto& plan=maneuver_plan(*ship);plan["coastWarp"]=!flag(plan,"coastWarp",true);update_flight_coast_warp();return true;}
    if(!sim->controllable(*ship)){show_message(u("当前飞船没有可用控制链路。"));return true;}
    auto* p=flight_part(this);
    if(c=="flight_hostility"){auto id=flight_ui::bare(sim->target_id);if(auto* other=sim->ship(id))if(!mark_enemy(*sim,sim->target_id,other->faction!="enemy"))show_message(u("已激活军舰 AI 的目标必须先停止 AI 才能取消敌对。"));}
    else if(c=="flight_enemy_ai"){if(auto* other=sim->ship(flight_ui::bare(sim->target_id)))set_enemy_ai(*sim,sim->target_id,!other->ai);}
    else if(c=="flight_lock_incoming"){
        const auto radar=ship->runtime.value("radar",Json::object());double distance=std::numeric_limits<double>::infinity();std::string incoming;
        for(const auto& contact:radar.value("contacts",Json::array()))if(flag(contact,"incoming")&&number(contact,"distanceKm",std::numeric_limits<double>::infinity())<distance){distance=number(contact,"distanceKm",std::numeric_limits<double>::infinity());incoming=text(contact,"key",text(contact,"id"));}
        if(!incoming.empty()){
            if(sim->target_id!=incoming)navigation_manual_takeover(*sim,"锁定来袭弹体 · 自动执行停止");sim->target_id=incoming;radar_lock_target(*sim,ship->id,incoming);
            for(const auto& part:ship->parts)if(flight_ui::active(part)&&is_vls_definition(catalog->definition(part))&&number(part,"ammo")>0&&!flag(part,"electronicsFailed")){set_meta("flight_launcher_id",u(text(part,"id")));break;}
        }else show_message(u("当前雷达没有发现来袭弹体。"));
    }
    else if(c=="flight_node_execute"){navigation_action("execute");return true;}
    else if(c=="flight_node_align"||c=="flight_node_reverse"){
        navigation_action(c=="flight_node_reverse"?"manual_reverse":"manual");return true;
    }
    else if(c=="flight_node_delete"){navigation_action("delete");rebuild();return true;}
    else if(c=="flight_route"){navigation_action("route");return true;}
    else if(c=="flight_detonate"){if(auto* projectile=flight_ui::projectile(this)){if(flight_ui::bare(text(*projectile,"ownerId",text(*projectile,"owner")))!=ship->id)throw std::invalid_argument("只能遥控引爆本船发射的弹体");auto kind=kkv_warhead_id(*projectile);if(kind=="kinetic")throw std::invalid_argument("仅碎片和核弹载荷支持遥控引爆");detonate_projectile(*sim,text(*projectile,"id"));}}
    else if(c=="flight_launcher_fire"||c=="flight_launcher_ignore_range"){
        if(auto* launcher=flight_ui::launcher(this)){const auto& d=catalog->definition(*launcher);if(c=="flight_launcher_ignore_range")(*launcher)["ignoreWeaponRange"]=!flag(*launcher,"ignoreWeaponRange");
            else if(d.contains("laserId")||d.contains("gunId")){auto key=d.contains("laserId")?"laserFiring":"gunFiring";launcher->erase(d.contains("laserId")?"laserTargetKey":"gunTargetKey");(*launcher)[key]=!flag(*launcher,key);}
            else{const auto before=sim->projectiles.size();fire_ship_weapon(*sim,ship->id,"kkv",sim->target_id,text(*launcher,"id"));if(sim->projectiles.size()>before)set_meta("flight_projectile_id",u(text(sim->projectiles.back(),"id")));}
        }
    }
    else if(c.rfind("flight_thermal_toggle:",0)==0){auto at=c.find(':',22);if(at!=std::string::npos){auto id=c.substr(22,at-22),key=c.substr(at+1);if((key=="radiatorDeployed"||key=="solarDeployed"))if(auto* part=flight_ui::part(this,id)){bool deployed=!flag(*part,key,true);if(!set_panel_group_deployed(ship->parts,id,deployed))(*part)[key]=deployed;}}}
    else if(c.rfind("flight_toggle:",0)==0&&p){auto key=c.substr(14);bool next=!flag(*p,key,key=="enabled"||key=="solarDeployed"||key=="radiatorDeployed");if((key!="solarDeployed"&&key!="radiatorDeployed")||!set_panel_group_deployed(ship->parts,text(*p,"id"),next))(*p)[key]=next;}
    else if(c.rfind("flight_runtime:",0)==0){auto key=c.substr(15);ship->runtime[key]=!flag(ship->runtime,key,true);}
    else if(c=="flight_split"){
        if(page!="flight"||flight_drawer!="thermal"||!drawer||!drawer->is_visible_in_tree())return true;
        auto* list=Object::cast_to<OptionButton>(drawer->find_child("FlightSeparators",true,false));
        if(!list||list->get_selected()<=0||String(list->get_meta("release_owner"))!=u(ship->id))return true;
        const auto id=raw(String(list->get_item_metadata(list->get_selected())));
        const auto* selected=flight_ui::part(this,id);
        if(!selected||!flight_ui::active(*selected)||flag(*selected,"separationSpent"))return true;
        const auto mode=text(catalog->definition(*selected),"separationMode");
        if(mode!="radial"&&mode!="axial")return true;
        // split_ship may reallocate the fleet and invalidate the current selection.
        sim->split_ship(ship->id,id);
        flight_part_id.clear();
        show_message(tr_text(mode=="radial"?"侧边分离完成":"轴向分离完成"));
    }
    else if(c=="flight_fire"&&p){const auto& d=catalog->definition(*p);auto kind=d.contains("laserId")?"laser":d.contains("gunId")?"gun":"kkv";if(d.contains("laserId")||d.contains("gunId")){auto key=d.contains("laserId")?"laserFiring":"gunFiring";(*p)[key]=!flag(*p,key);}else fire_ship_weapon(*sim,ship->id,kind,text(*p,"targetKey",sim->target_id),text(*p,"id"));}
    else if(c=="flight_plan"){auto plan=plan_transfer(*sim,sim->target_id,transfer_seconds);show_message(u(text(plan,"status","机动已计算")));}
    else if(c=="flight_execute")execute_plan(*sim);
    if(auto* current=sim->player()){sim->refresh_ship_stats(*current);current->runtime["radar"]=sensor_state(*sim,current->id);}sync_scene();rebuild();return true;
}
bool MoonFlightApp::flight_numeric(double value,String field){
    auto f=raw(field);if(f.rfind("flight_",0)!=0)return false;
    if(f=="flight_transfer_seconds")transfer_seconds=value;
    else if(f=="flight_launcher_burst"){if(auto* p=flight_ui::launcher(this);p&&sim->controllable(*sim->player()))(*p)["burstDistanceKm"]=std::clamp(value,0.,500.);}
    else if(f=="flight_active_burst"){if(auto* p=flight_ui::projectile(this);p&&flag(*p,"linkConnected")&&flight_ui::bare(text(*p,"ownerId",text(*p,"owner")))==sim->player_id&&sim->controllable(*sim->player()))(*p)["burstDistanceKm"]=std::clamp(value,0.,500.);}
    else if(f.rfind("flight_generator:",0)==0){if(auto* p=flight_ui::part(this,f.substr(17));p&&sim->controllable(*sim->player())){(*p)["generatorLevel"]=std::clamp(value/100.,0.,1.);sim->refresh_ship_stats(*sim->player());}}
    else if(f.rfind("flight_node:",0)==0){auto offset=f.find(':',12);size_t i=std::stoul(f.substr(12,offset-12));if(i<sim->nodes.size()&&!sim->executing){auto key=f.substr(offset+1);auto& node=sim->nodes[i];if(key=="time")node["time"]=value;else{node[key]=value/1000;node["vector"][key=="dvx"?"x":"y"]=value;node.erase("burnS");}}}
    else if(auto* p=flight_part(this)){if(sim->controllable(*sim->player()))(*p)[f.substr(7)]=value;}
    return true;
}
bool MoonFlightApp::flight_option(int64_t index,String field){
    if(field=="target"&&page=="flight"){
        if(auto* missile=controlled_kkv(this)){if(flag(*missile,"linkConnected")&&index>=0&&index<int64_t(target_ids.size()))set_kkv_target(*sim,text(*missile,"id"),target_ids[size_t(index)]);return true;}
        if(index>=0&&index<int64_t(target_ids.size())){
            const auto& target=target_ids[size_t(index)];if(!target.empty()&&target.rfind("body:",0)!=0&&known_contact(*sim,target).is_null())return true;if(target!=sim->target_id)navigation_manual_takeover(*sim,"目标已变更 · 自动执行停止");sim->target_id=target;
            if(target.rfind("missile:",0)==0)for(const auto& projectile:sim->projectiles)if(text(projectile,"id")==target.substr(8)&&flight_ui::bare(text(projectile,"ownerId",text(projectile,"owner")))==sim->player_id){set_meta("flight_projectile_id",u(text(projectile,"id")));break;}
            call_deferred("rebuild");
        }return true;
    }
    if(!field.begins_with("flight_"))return false;
    if(field=="flight_launcher"||field=="flight_projectile"||field=="flight_ship"){
        auto key=field=="flight_launcher"?String("flight_launcher_ids"):field=="flight_projectile"?String("flight_projectile_ids"):String("flight_ship_ids");auto ids=flight_ui::ids(this,key);if(index>=0&&index<int64_t(ids.size())){
            auto id=ids[size_t(index)].get<std::string>();if(field=="flight_ship"){select_flight_vehicle(*this,id);}
            else{set_meta(field=="flight_launcher"?String("flight_launcher_id"):String("flight_projectile_id"),u(id));if(field=="flight_projectile"&&!id.empty()){navigation_manual_takeover(*sim,"选取弹体目标");sim->target_id="missile:"+id;}}call_deferred("rebuild");}return true;
    }
    if(field=="flight_launcher_mode"){if(auto* p=flight_ui::launcher(this);p&&sim->controllable(*sim->player()))(*p)[catalog->definition(*p).contains("laserId")?"laserMode":"gunMode"]=index==1?"auto":"manual";return true;}
    if(field=="flight_separator"){
        if(flight_drawer!="thermal"||!drawer)return true;
        auto* list=Object::cast_to<OptionButton>(drawer->find_child("FlightSeparators",true,false));
        auto* button=Object::cast_to<Button>(drawer->find_child("FlightRelease",true,false));
        if(!list||!button||index<0||index>=list->get_item_count())return true;
        list->select(int(index));
        // Resolve one selection on demand. No component search in the per-frame HUD.
        const auto* owner=sim->player();
        const auto count=index>0&&owner&&String(list->get_meta("release_owner"))==u(owner->id)
            ?separation_group_size(*catalog,*owner,raw(String(list->get_item_metadata(index)))):0;
        button->set_disabled(!count);
        button->set_text(count>1?tr_text("执行联动分离")+u(" ×"+std::to_string(count)):
                         index>0&&!count?tr_text("无法分离"):tr_text("执行分离"));
        button->set_tooltip_text(count>1?tr_text("同一分离面上连接这两段船体的分离器将一起释放。"):
            index>0&&!count?tr_text("请检查两端是否连接船体，以及是否有其他结构跨过分离面。"):String());
        return true;
    }
    if(field=="flight_part"&&index>=0&&index<int64_t(flight_part_ids.size()))select_flight_part(u(flight_part_ids[size_t(index)]));
    else if(auto* p=flight_part(this)){
        const auto& d=catalog->definition(*p);bool laser=d.contains("laserId"),gun=d.contains("gunId");
        if(field=="flight_weapon_mode")(*p)[laser?"laserMode":"gunMode"]=index==1?"auto":"manual";
        else if(field=="flight_weapon_target"&&index>=0&&index<int64_t(flight_target_keys.size())){auto key=flight_target_keys[size_t(index)];if(key.empty())p->erase(laser?"laserTargetKey":gun?"gunTargetKey":"targetKey");else (*p)[laser?"laserTargetKey":gun?"gunTargetKey":"targetKey"]=key;call_deferred("rebuild");}
        else if(field=="flight_aim_part"){auto ids=Json::parse(raw(get_meta("flight_aim_ids",String("[]"))));if(index>=0&&index<int64_t(ids.size()))(*p)[laser?"laserAimPartId":"gunAimPartId"]=ids[size_t(index)];}
    }return true;
}
}
