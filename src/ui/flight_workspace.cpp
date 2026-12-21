#include "lunar_palette.hpp"
#include "core/time_warp.hpp"
#include "kkv_control.hpp"
#include "core/kkv.hpp"
#include "fleet_agent_ui.hpp"
#include "engine_status_ui.hpp"
#include "flight_hud_shared.hpp"
#include "flight_warp_caption.hpp"
#include "reactor_information.hpp"
#include "core/navigation.hpp"
#include "core/celestial_system.hpp"
#include "navigation_lunar.hpp"
#include "core/systems.hpp"
#include "core/weapon_thermal.hpp"
#include "core/panels.hpp"
#include "radar_scope.hpp"
#include <set>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/rendering_server.hpp>
#include <godot_cpp/classes/panel.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <iomanip>
#include <sstream>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <psapi.h>
#endif

using namespace moonflight;
namespace godot {
using namespace flight_ui;
namespace {
String memory_caption(){
#ifdef _WIN32
    PROCESS_MEMORY_COUNTERS_EX counters{};counters.cb=sizeof(counters);
    if(K32GetProcessMemoryInfo(GetCurrentProcess(),reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),sizeof(counters)))return num(counters.PrivateUsage/1048576.,1)+s(" MiB 私有内存");
#endif
    auto bytes=OS::get_singleton()->get_static_memory_usage();
    return bytes>0?num(bytes/1048576.,1)+s(" MiB 引擎内存"):s("内存数据不可用");
}
// Telemetry and the throttle sit directly over space, including the day
// side of a planet. They need light ink and a dark keyline in either theme.
Color overlay_ink(bool muted){
    if(lunar_palette::second_sun())
        return lunar_palette::color(muted?"#bdd9e2":"#fffdf5");
    return muted?secondary():silver();
}
void shadow_label(Label* item){
    item->add_theme_color_override("font_shadow_color",Color(.01,.01,.01,.94));
    item->add_theme_constant_override("shadow_offset_y",1);
    item->add_theme_constant_override("shadow_offset_x",0);
    item->add_theme_constant_override("shadow_outline_size",2);
}
Label* overlay_label(MoonFlightApp* app,Control* parent,const String& title,int font,const String& key=""){
    auto* item=flight_ui::label(app,parent,title,font,key);
    if(lunar_palette::second_sun()){
        item->add_theme_color_override("font_color",overlay_ink(font<11));
        shadow_label(item);
    }
    return item;
}
void top_action_style(Button* button,int font,int radius){
    button_style(button,font,radius);
    if(!lunar_palette::second_sun())return;
    const auto white=lunar_palette::color("#fffdf5");
    auto normal=style(lunar_palette::color(lunar_palette::selected),white,radius);
    normal->set_border_width_all(2);
    button->add_theme_stylebox_override("normal",normal);
    button->add_theme_stylebox_override("hover",style(lunar_palette::color("#ca4539"),white,radius));
    auto active=style(lunar_palette::color("#9e3128"),white,radius);
    button->add_theme_stylebox_override("pressed",active);
    button->add_theme_stylebox_override("hover_pressed",active);
    for(const auto* key:{"font_color","font_hover_color","font_pressed_color","font_hover_pressed_color"})
        button->add_theme_color_override(key,white);
}
void value_row(MoonFlightApp* app,Control* col,const String& title,const String& key){
    auto* r=row(col);
    auto* name=label(app,r,title,11);
    auto* value=label(app,r,"",11,key);
    name->add_theme_color_override("font_color",overlay_ink(true));
    value->add_theme_color_override("font_color",overlay_ink(false));
    shadow_label(name);
    shadow_label(value);
    value->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    value->set_clip_text(true);
    value->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);
}
void meter(MoonFlightApp* app,Control* col,const String& key,Color color){
    auto* bar=memnew(ProgressBar);
    col->add_child(bar);
    bar->set_custom_minimum_size({0,8});
    bar->set_show_percentage(false);
    bar->set_min(0);
    bar->set_max(1);
    auto background=style(lunar_palette::second_sun()?lunar_palette::color("#153845"):Color::html(lunar_palette::field),rim(),4);
    background->set_content_margin_all(0);
    auto fill=style(color,color.lightened(.20),4);
    fill->set_content_margin_all(0);
    bar->add_theme_stylebox_override("background",background);
    bar->add_theme_stylebox_override("fill",fill);
    app->set_meta(key,bar);
}
void set_meter(MoonFlightApp* app,const String& key,double value,double maximum){if(auto* bar=object<ProgressBar>(app,key))bar->set_value(maximum>0?std::clamp(value/maximum,0.,1.):0);}
String clock_text(double time){auto whole=int64_t(std::max(0.,time));std::ostringstream o;o<<std::setfill('0')<<std::setw(2)<<whole/3600<<":"<<std::setw(2)<<(whole/60)%60<<":"<<std::setw(2)<<whole%60;return s(o.str());}
void held_button(MoonFlightApp* app,Control* parent,const String& title,Key key,Vector2 minimum){auto* b=memnew(Button);parent->add_child(b);b->set_text(title);b->set_meta("flight_hold_key",int64_t(key));b->set_custom_minimum_size(minimum);button_style(b,17,9);b->set_focus_mode(Control::FOCUS_NONE);b->connect("button_down",callable_mp(app,&MoonFlightApp::action).bind("rcs_hold:"+String::num_int64(int64_t(key))));b->connect("button_up",callable_mp(app,&MoonFlightApp::action).bind("rcs_release:"+String::num_int64(int64_t(key))));}
String selected_projectile_name(const Json& p){return s(text(p,"name",text(p,"kind","KKV"))+" · "+text(p,"id")+(text(p,"status")=="disabled"?" · 失控":flag(p,"linkConnected")?" · 在线":" · 断联"));}
String warp_limit_caption(MoonFlightApp* app,const std::string& reason){
    if(reason=="crash-orbit")return app->tr_text("坠毁轨道 · 上限 1×");
    if(reason=="incoming-kkv")return app->tr_text("来袭 KKV · 上限 10×");
    if(reason=="kkv-physics"||reason=="aiKkvPhysics")return app->tr_text("KKV 物理窗口 · 上限 10×");
    if(reason=="ai-attack")return app->tr_text("敌方攻击准备 · 上限 10×");
    if(reason=="ai-maneuver")return app->tr_text("AI 机动窗口 · 上限 10×");
    if(reason=="player-control")return app->tr_text("操控中 · 上限 10×");
    return String();
}
void refresh_dynamic_choices(MoonFlightApp* app){
    // Runtime separation, destruction and launches change these lists without a
    // page rebuild. Keep selections stable and do not emit selection signals.
    auto* own=app->sim->player();if(!own)return;
    Json projectile_ids=Json::array({""}),target_ids=Json::array({""});std::vector<String> projectile_names{app->tr_text("选择已发射弹体")},target_names{app->tr_text("选择船只 / 星球 / KKV")};
    for(const auto& contact:known_contacts(*app->sim))if(text(contact,"id")!=own->id){target_ids.push_back(text(contact,"key"));target_names.push_back(s(text(contact,"name")));}
    for(const auto& id:celestial_map_bodies()){target_ids.push_back(std::string("body:")+id);target_names.push_back(app->tr_text(celestial_name(id)));}
    for(const auto& projectile:app->sim->projectiles)if(selectable_projectile(projectile)){auto id=text(projectile,"id");if(bare(text(projectile,"ownerId",text(projectile,"owner")))==own->id){projectile_ids.push_back(id);projectile_names.push_back(selected_projectile_name(projectile));}}
    auto refresh=[&](OptionButton* picker,const Json& ids,const std::vector<String>& captions,const String& stamp_key,const std::string& selected){
        if(!picker)return;Json names=Json::array();for(const auto& caption:captions)names.push_back(raw(caption));const auto signature=s(Json::array({ids,names}).dump());if(String(app->get_meta(stamp_key,String()))==signature)return;
        picker->clear();int chosen=0;for(size_t i=0;i<ids.size();++i){picker->add_item(captions[i]);if(ids[i]==selected||ids[i]=="ship:"+selected)chosen=int(i);}picker->select(chosen);app->set_meta(stamp_key,signature);
    };
    refresh(object<OptionButton>(app,"flight_projectile_picker"),projectile_ids,projectile_names,"flight_projectile_choice_stamp",raw(app->get_meta("flight_projectile_id",String())));remember_ids(app,"flight_projectile_ids",projectile_ids);
    refresh(app->target_picker,target_ids,target_names,"flight_target_choice_stamp",app->sim->target_id);app->target_ids.clear();for(const auto& id:target_ids)app->target_ids.push_back(id.get<std::string>());
    // A radar click changes the current target while the list itself is stable.
    if(app->target_picker)for(size_t i=0;i<app->target_ids.size();++i)if(app->target_ids[i]==app->sim->target_id||app->target_ids[i]=="ship:"+app->sim->target_id){if(app->target_picker->get_selected()!=int(i))app->target_picker->select(int(i));break;}
}
}

Control* flight_ui::panel(MoonFlightApp* app,Control* parent,Vector2 position,Vector2 size,Color fill,int radius){
    auto* plate=memnew(Panel);
    parent->add_child(plate);
    app->place(plate,position,size);
    auto face=style(fill,rim(),radius);
    face->set_corner_radius(CORNER_TOP_RIGHT,std::max(4,radius/2));
    face->set_corner_radius(CORNER_BOTTOM_LEFT,std::max(4,radius/2));
    face->set_shadow_color(Color(.01,.01,.01,.36));
    face->set_shadow_size(5);
    face->set_shadow_offset({0,2});
    plate->add_theme_stylebox_override("panel",face);
    if(lunar_palette::second_sun())return plate;

    // The bevel and engraved edge are drawn on the plate alone. This keeps
    // the battle viewport out of the material and the sensor imagery unfiltered.
    Ref<ShaderMaterial> finish;
    if(app->has_meta("flight_plate_finish"))finish=app->get_meta("flight_plate_finish");
    if(finish.is_null()){
        Ref<Shader> shader;
        shader.instantiate();
        shader->set_code(R"(
shader_type canvas_item;
render_mode unshaded;
varying vec2 plate_px;
void vertex() { plate_px = VERTEX; }
void fragment() {
    float bevel = 1.0 - smoothstep(0.0, 90.0, plate_px.y);
    float light = bevel * (1.0 - 0.7 * UV.x);
    COLOR.rgb += vec3(0.035, 0.034, 0.032) * light;
}
)");
        finish.instantiate();
        finish->set_shader(shader);
        app->set_meta("flight_plate_finish",finish);
    }
    plate->set_material(finish);
    return plate;
}

void MoonFlightApp::build_flight(){
    const Vector2 size=get_size();if(!sim||!sim->player())return;
    canvas=make_canvas(screen,"flight");auto* own=sim->player();set_meta("flight_projectile_choice_stamp",String());set_meta("flight_target_choice_stamp",String());
    const bool compact=size.x<=1100;const float left=compact?12.f:18.f,top=16.f;
    const float control_width=compact?246.f:282.f,nav_height=size.y<650?159.f:183.f;
    set_meta("flight_left_width",control_width);set_meta("flight_nav_height",nav_height);
    auto* top_left=memnew(HBoxContainer);screen->add_child(top_left);place(top_left,{left,top},{570,48});top_left->add_theme_constant_override("separation",10);
    for(auto item:std::vector<std::pair<String,String>>{{s("菜单"),"settings"},{map_view?s("飞船"):s("地图"),"toggle_map"},{s("存档"),"flight_save_window"}}){auto* b=flight_ui::action(this,top_left,item.first,item.second,{88,48},15);top_action_style(b,15,13);}
    auto* top_right=memnew(HBoxContainer);screen->add_child(top_right);place(top_right,{size.x-172,top},{154,44});top_right->add_theme_constant_override("separation",10);
    auto* pause=flight_ui::action(this,top_right,sim->paused?s("▶"):s("Ⅱ"),"pause",{42,42},21);top_action_style(pause,21,24);
    auto* warp=flight_ui::option(this,top_right,"warp");set_meta("flight_warp_option",warp);warp->set_custom_minimum_size({100,42});for(double value:TIME_WARP_VALUES)warp->add_item(num(value,value<1.?1:0)+s("×"));warp->select(std::max(0,time_warp_index(sim->warp)));
    runtime_label=overlay_label(this,screen,"",9);place(runtime_label,{size.x-170,62},{152,15});runtime_label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);

    auto* utilities=memnew(HBoxContainer);screen->add_child(utilities);place(utilities,{left,76},{std::max(300.f,size.x-270),31});utilities->add_theme_constant_override("separation",7);
    auto* ship_picker=flight_ui::option(this,utilities,"flight_ship");ship_picker->set_custom_minimum_size({145,29});ship_picker->set_h_size_flags(Control::SIZE_SHRINK_BEGIN);set_meta("flight_vehicle_picker",ship_picker);populate_flight_vehicles(*this,ship_picker);
    flight_ui::action(this,utilities,s("切换飞船"),"flight_cycle_ship",{110,29},10);
    build_fleet_agent_control(this,utilities);
    if(controlled_kkv(this)){auto* back=flight_ui::action(this,utilities,s("返回飞船"),"flight_kkv_return_ship",{88,29},10);back->set_name("FlightTopReturnShip");}
    if(map_view)build_celestial_map_controls(screen,{left,112},{std::max(360.f,std::min(730.f,size.x-270)),26});
    const float tabs_y=map_view?145.f:116.f,weapon_y=tabs_y+36,weapon_height=std::max(100.f,size.y-nav_height-22-weapon_y-4);
    set_meta("flight_drawer_x",left);set_meta("flight_drawer_y",weapon_y);set_meta("flight_drawer_height",weapon_height);
    auto* tabs=memnew(HBoxContainer);screen->add_child(tabs);place(tabs,{left,tabs_y},{control_width,30});tabs->add_theme_constant_override("separation",5);
    for(auto item:std::vector<std::pair<String,String>>{{s("武器"),"flight_weapons"},{s("状态"),"flight_thermal"},{s("零件"),"parts"}}){auto* b=flight_ui::action(this,tabs,item.first,item.second,{(control_width-10)/3,30},11);b->set_h_size_flags(Control::SIZE_EXPAND_FILL);b->set_toggle_mode(true);const String name=item.second=="parts"?String("parts"):item.second=="flight_weapons"?String("weapons"):String("thermal");b->set_pressed_no_signal(flight_drawer==name);set_meta("flight_"+name+"_button",b);}
    auto* left_panel=flight_ui::panel(this,screen,{left,weapon_y},{control_width,weapon_height});
    left_panel->set_name("FlightWeaponsPanel");left_panel->set_visible(flight_drawer=="weapons");if(flight_drawer=="weapons")drawer=left_panel;
    auto* left_col=scrolling(this,left_panel,{12,12},{control_width-24,weapon_height-24});
    build_flight_control_panel(left_col);

    auto* nav=flight_ui::panel(this,screen,{left,size.y-nav_height-22},{control_width,nav_height},Color::html(lunar_palette::panel_glass),16);
    nav->set_name("FlightAttitudePanel");
    const float nav_inner=nav_height-40,side_width=compact?55.f:64.f,gap=8.f,mode_width=(control_width-side_width-36)/2;
    auto* side=column(this,nav,{10,12},{side_width,nav_inner},8);
    // Hold semantics are only active for an AI pilot. A manual ship still
    // receives the existing persistent mode change from the pressed signal.
    auto pilot_hold=[&](Button* b,const String& down,const String& up){
        b->connect("button_down",callable_mp(this,&MoonFlightApp::action).bind(down));
        b->connect("button_up",callable_mp(this,&MoonFlightApp::action).bind(up));
    };
    auto* free=flight_ui::action(this,side,s("自由"),"mode:manual",{side_width,(nav_inner-8)/2},14);free->set_v_size_flags(Control::SIZE_EXPAND_FILL);free->set_toggle_mode(true);set_meta("attitude_button_manual",free);pilot_hold(free,"pilot_mode:manual","pilot_release");
    auto* translation=flight_ui::action(this,side,s("平移"),"translation",{side_width,(nav_inner-8)/2},14);translation->set_toggle_mode(true);translation->set_pressed_no_signal(translation_mode);set_meta("flight_translation_button",translation);
    auto* grid=memnew(GridContainer);nav->add_child(grid);grid->set_columns(2);grid->add_theme_constant_override("h_separation",6);grid->add_theme_constant_override("v_separation",6);place(grid,{side_width+20,12},{control_width-side_width-30,nav_inner});
    for(auto item:std::vector<std::pair<String,String>>{{s("顺向"),"prograde"},{s("目标"),"target"},{s("逆向"),"retrograde"},{s("反目标"),"anti-target"},{s("向外"),"radial-out"},{s("侧向目标"),"target-normal"},{s("向内"),"radial-in"},{s("姿态保持"),"hold"}}){auto* b=flight_ui::action(this,grid,item.first,"mode:"+item.second,{mode_width,(nav_inner-18)/4},11);b->set_toggle_mode(true);b->set_pressed_no_signal(sim->mode==raw(item.second));set_meta("attitude_button_"+item.second.replace("-","_"),b);pilot_hold(b,"pilot_mode:"+item.second,"pilot_release");if(item.second=="target-normal")b->set_tooltip_text(s("机头与目标连线成 90°"));}
    place(flight_ui::label(this,nav,"",10,"flight_attitude_status"),{10,nav_height-20},{control_width-20,16});

    const float engine_x=left+control_width+22,engine_width=compact?252.f:305.f;
    auto* engine=memnew(Control);screen->add_child(engine);place(engine,{engine_x,size.y-158},{engine_width,131});
    auto* engine_col=column(this,engine,{0,0},{engine_width,131},6);
    auto* throttle_row=row(engine_col);overlay_label(this,throttle_row,s("节流阀"),12);overlay_label(this,throttle_row,"",11,"flight_throttle_caption")->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    auto* slider=memnew(HSlider);engine_col->add_child(slider);slider->set_custom_minimum_size({0,26});slider->set_min(0);slider->set_max(1);slider->set_step(.01);slider->set_value(own&&friendly_ai_proxy_enabled(*own)?number(own->runtime,"commandThrottle"):sim->throttle);slider->connect("drag_started",callable_mp(this,&MoonFlightApp::action).bind("pilot_trim_begin"));
    slider->connect("drag_ended",callable_mp(this,&MoonFlightApp::action).bind("pilot_trim_end").unbind(1));slider->connect("value_changed",callable_mp(this,&MoonFlightApp::numeric_changed).bind("throttle"));set_meta("flight_throttle_slider",slider);
    auto* engine_row=row(engine_col,7);auto* burn=flight_ui::action(this,engine_row,s("发动机"),"engine",{145,44},15);burn->set_toggle_mode(true);pilot_hold(burn,"pilot_engine_down","pilot_engine_up");burn->set_pressed_no_signal(sim->engine_latched);burn->set_h_size_flags(Control::SIZE_EXPAND_FILL);set_meta("flight_engine_button",burn);
    held_button(this,engine_row,s("〈"),translation_mode?KEY_J:KEY_A,{43,44});held_button(this,engine_row,"S",KEY_S,{43,44});held_button(this,engine_row,s("〉"),translation_mode?KEY_L:KEY_D,{43,44});
    if(translation_mode){auto* translations=row(engine_col);held_button(this,translations,s("前 I"),KEY_I,{72,26});held_button(this,translations,s("后 K"),KEY_K,{72,26});overlay_label(this,translations,s("侧向 J / L"),10);}
    overlay_label(this,engine_col,"",10,"flight_engine_caption");

    const float radar_width=compact?242.f:288.f,ir_width=compact?190.f:245.f;const bool ir_visible=size.x-radar_width-18-ir_width-12>control_width+(compact?310.f:365.f);
    const float strip_x=engine_x+engine_width+14,available_width=size.x-strip_x-radar_width-30-(ir_visible?ir_width+12:0);
    const bool planning_beside=available_width>=340;
    const float planning_x=planning_beside?strip_x:engine_x,planning_width=planning_beside?std::min(460.f,available_width):std::clamp(size.x-radar_width-30-engine_x-(ir_visible?ir_width+12:0),320.f,460.f);
    auto* strip=flight_ui::panel(this,screen,{planning_x,size.y-(planning_beside?158.f:302.f)},{planning_width,136},hull(),12);strip->set_name("FlightAutoPlanning");set_meta("flight_planning_strip",strip);set_meta("flight_planning_base_y",double(strip->get_position().y));
    auto* planning=column(this,strip,{10,8},{planning_width-20,120},3);set_meta("flight_planning_column",planning);
    auto* target_hint=flight_ui::label(this,planning,"",10,"flight_maneuver_summary");target_hint->set_autowrap_mode(TextServer::AUTOWRAP_OFF);target_hint->set_clip_text(true);
    flight_ui::label(this,planning,"",11,"flight_node_summary");
    flight_ui::label(this,planning,"",11,"flight_dv_summary");
    auto* execute_row=row(planning,4);
    auto* start=flight_ui::action(this,execute_row,s("AI 自动执行"),"flight_node_execute",{82,26},11);
    auto* stop=flight_ui::action(this,execute_row,s("中止 AI 机动"),"flight_abort",{82,26},11);
    start->set_tooltip_text(tr_text("自动对准、等待点火并依次执行所有已规划节点"));
    stop->set_tooltip_text(tr_text("立即停止执行，保留机动节点"));
    auto* forward=flight_ui::action(this,execute_row,s("机动方向"),"flight_node_align",{66,26},11);
    auto* reverse=flight_ui::action(this,execute_row,s("反机动方向"),"flight_node_reverse",{76,26},11);
    forward->set_toggle_mode(true);reverse->set_toggle_mode(true);
    forward->set_tooltip_text(tr_text("手动接管，沿节点剩余 Δv 对准主推力方向，不点火"));
    reverse->set_tooltip_text(tr_text("手动接管，沿节点剩余 Δv 的反方向对准，不点火"));
    flight_ui::action(this,execute_row,s("删除节点"),"flight_node_delete",{62,26},10);
    auto* lower=row(planning,4);flight_ui::action(this,lower,s("自动规划路径"),"flight_route",{100,26},10);flight_ui::action(this,lower,s("地图节点"),"plan",{70,26},10);
    auto* coast=memnew(CheckBox);lower->add_child(coast);coast->set_text(tr_text("自动加速"));coast->set_meta("flight_command",String("flight_coast_warp"));set_meta("flight_coast_toggle",coast);coast->add_theme_font_size_override("font_size",10);coast->set_pressed_no_signal(flag(maneuver_plan(*own),"coastWarp",true));coast->connect("pressed",callable_mp(this,&MoonFlightApp::action).bind("flight_coast_warp"));
    build_lunar_navigation_controls(this,planning);



    const float summary_width=compact?188.f:208.f,summary_height=std::min(412.f,size.y*.34f);
    auto* summary=memnew(Control);screen->add_child(summary);place(summary,{size.x-summary_width-18,96},{summary_width,summary_height});summary->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);summary->set_name("FlightTelemetry");summary->set_visible(!bool(get_meta("cinematic_clear_screen",false))&&flag(preferences,"showTelemetry",true));
    auto* summary_col=scrolling(this,summary,{12,10},{summary_width-24,std::max(120.f,summary_height-20)});
    auto* status=row(summary_col);overlay_label(this,status,"",10,"flight_status_caption")->set_h_size_flags(Control::SIZE_EXPAND_FILL);overlay_label(this,status,"",10,"flight_view_caption");
    for(auto item:std::vector<std::pair<String,String>>{{s("时间"),"flight_clock"},{s("速度"),"flight_speed"},{s("高度"),"flight_altitude"},{s("Δv"),"flight_delta_v"},{s("总燃料"),"flight_fuel"}})value_row(this,summary_col,item.first,item.second);
    const bool sun=lunar_palette::second_sun();
    meter(this,summary_col,"flight_fuel_bar",sun?lunar_palette::color(lunar_palette::selected):ice());
    value_row(this,summary_col,"RCS","flight_rcs");
    meter(this,summary_col,"flight_rcs_bar",sun?lunar_palette::color("#90c5d7"):Color::html(lunar_palette::fill));
    value_row(this,summary_col,s("发电量"),"flight_generation");
    meter(this,summary_col,"flight_generation_bar",Color(.48,.78,.64));
    value_row(this,summary_col,s("电池余量"),"flight_energy");
    meter(this,summary_col,"flight_energy_bar",sun?lunar_palette::color("#eae5c8"):gold());
    value_row(this,summary_col,s("人员"),"flight_crew");overlay_label(this,summary_col,"",9,"flight_crew_precision");auto* leak=overlay_label(this,summary_col,"",10,"flight_leak_force");leak->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);

    build_flight_sensor_windows();

    auto* toast=overlay_label(this,screen,"",13);toast->set_name("FlightToast");toast->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);place(toast,{control_width+left+24,120},{std::max(200.f,size.x-control_width-400),60});toast->add_theme_color_override("font_color",lunar_palette::second_sun()?lunar_palette::color("#ffbb86"):gold());toast->set_text(message);toast->set_visible(!bool(get_meta("cinematic_clear_screen",false))&&!message.is_empty()&&Time::get_singleton()->get_ticks_msec()<=uint64_t(get_meta("flight_toast_until",uint64_t(0))));
    build_flight_drawer();update_flight_hud();
    build_fleet_agent_frame(this,screen);
}

void MoonFlightApp::build_flight_control_panel(Control* parent){
    if(controlled_kkv(this)){build_kkv_status(*this,parent);return;}
    auto* own=sim->player();if(!own)return;const float half=(float(get_meta("flight_left_width",282.f))-30)/2;
    auto* heading=row(parent);flight_ui::label(this,heading,s("武器 / 目标"),14)->set_h_size_flags(Control::SIZE_EXPAND_FILL);flight_ui::action(this,heading,s("收起"),"flight_close",{48,26},10);
    flight_ui::label(this,parent,s("发射器"),11);auto* launchers=flight_ui::option(this,parent,"flight_launcher");Json launcher_ids=Json::array();auto selected_id=raw(get_meta("flight_launcher_id",String()));int chosen=-1;
    for(const auto& p:own->parts){const auto& d=catalog->definition(p);if(!weapon(d)||!active(p))continue;launcher_ids.push_back(text(p,"id"));launchers->add_item(s(text(d,"name"))+s(" · ")+num(number(p,"ammo"),0)+s(" 发"));if(text(p,"id")==selected_id)chosen=int(launcher_ids.size()-1);}
    if(chosen<0&&!launcher_ids.empty())chosen=0;if(chosen>=0){launchers->select(chosen);set_meta("flight_launcher_id",s(launcher_ids[size_t(chosen)].get<std::string>()));}else{set_meta("flight_launcher_id",String());launchers->add_item(tr_text("未安装武器"));launchers->set_disabled(true);}remember_ids(this,"flight_launcher_ids",launcher_ids);
    flight_ui::label(this,parent,"",11,"flight_weapon_specs");
    if(auto* p=launcher(this)){const auto& d=catalog->definition(*p);if(d.contains("laserId")||d.contains("gunId")){flight_ui::label(this,parent,s("持续武器控制"),11);auto* modes=flight_ui::option(this,parent,"flight_launcher_mode");modes->add_item(tr_text("手动锁定 · 选择的目标"));modes->add_item(tr_text("自动防御 · 优先最近来袭"));modes->select(text(*p,d.contains("laserId")?"laserMode":"gunMode","manual")=="auto"?1:0);auto* ignore=memnew(CheckBox);parent->add_child(ignore);ignore->set_text(tr_text("无视距离开火"));ignore->set_meta("flight_command",String("flight_launcher_ignore_range"));ignore->add_theme_font_size_override("font_size",11);ignore->set_pressed_no_signal(flag(*p,"ignoreWeaponRange"));ignore->connect("pressed",callable_mp(this,&MoonFlightApp::action).bind("flight_launcher_ignore_range"));}else if(kkv_warhead_id(*p)!="kinetic"){spin(parent,s("目标触发距离 / km"),"flight_launcher_burst",number(*p,"burstDistanceKm",.15),0,500,.01);}}
    flight_ui::label(this,parent,s("目标"),11);target_picker=flight_ui::option(this,parent,"target");target_ids={""};target_picker->add_item(tr_text("选择船只 / 星球 / KKV"));
    for(const auto& contact:known_contacts(*sim))if(text(contact,"id")!=own->id){target_ids.push_back(text(contact,"key"));target_picker->add_item(s(text(contact,"name")));}
    for(auto id:{"earth","moon"}){target_ids.push_back(std::string("body:")+id);target_picker->add_item(tr_text(id==std::string("earth")?"地球":"月球"));}for(size_t i=0;i<target_ids.size();++i)if(canonical_target_key(target_ids[i])==canonical_target_key(sim->target_id))target_picker->select(int(i));
    flight_ui::label(this,parent,"",10,"flight_target_information");
    auto* actions=memnew(GridContainer);parent->add_child(actions);actions->set_columns(2);actions->add_theme_constant_override("h_separation",6);actions->add_theme_constant_override("v_separation",6);
    flight_ui::action(this,actions,s("地图选取目标"),"flight_pick_target",{half,31},10)->set_h_size_flags(Control::SIZE_EXPAND_FILL);set_meta("flight_weapon_fire_button",flight_ui::action(this,actions,s("发射"),"flight_launcher_fire",{half,31},10));set_meta("flight_hostility_button",flight_ui::action(this,actions,s("标定为敌方"),"flight_hostility",{half,31},10));flight_ui::action(this,actions,s("锁定最近来袭"),"flight_lock_incoming",{half,31},10);

    flight_ui::label(this,parent,s("已发射弹体"),11);auto* projectiles=flight_ui::option(this,parent,"flight_projectile");projectiles->add_item(s("选择已发射弹体"));Json projectile_ids=Json::array({""});auto projectile_id=raw(get_meta("flight_projectile_id",String()));for(const auto& p:sim->projectiles)if(selectable_projectile(p)&&bare(text(p,"ownerId",text(p,"owner")))==own->id){projectile_ids.push_back(text(p,"id"));projectiles->add_item(selected_projectile_name(p));if(text(p,"id")==projectile_id)projectiles->select(int(projectile_ids.size()-1));}remember_ids(this,"flight_projectile_ids",projectile_ids);set_meta("flight_projectile_picker",projectiles);
    flight_ui::label(this,parent,"",10,"flight_projectile_information");
    if(auto* p=projectile(this);p&&(text(*p,"kind")=="fragment"||text(*p,"kind")=="nuclear"))spin(parent,s("弹体触发距离 / km"),"flight_active_burst",number(*p,"burstDistanceKm"),0,500,.01);
    set_meta("flight_detonate_button",flight_ui::action(this,parent,s("遥控引爆装药"),"flight_detonate",{0,31},10));
    flight_ui::label(this,parent,"",10,"flight_weapon_status");flight_ui::label(this,parent,"",10,"flight_weapon_log");flight_ui::label(this,parent,s("KKV 可无锁定或无目标发射；无目标时保持漂移，可切换操控或指定已发现目标。有目标观测后引导交汇，接近时转红外导引。"),10);
}

void MoonFlightApp::build_flight_sensor_windows(){
    const auto size=get_size();bool compact=size.x<=1100,short_window=size.y<800;float radar_width=compact?242.f:288.f;float radar_height=short_window?std::max(180.f,size.y*.66f-170):std::min(523.f,size.y*.66f-170);float radar_x=size.x-radar_width-18,radar_y=size.y-radar_height-22;
    auto* radar=flight_ui::panel(this,screen,{radar_x,radar_y},{radar_width,radar_height},hull(),15);
    radar->set_name("FlightRadarPanel");
    auto* header=column(this,radar,{10,8},{radar_width-20,27},0);
    auto* heading=row(header);flight_ui::label(this,heading,s("雷达"),14)->set_h_size_flags(Control::SIZE_EXPAND_FILL);auto* power=flight_ui::action(this,heading,s("关闭"),"flight_sensor_power",{42,25},10);power->set_tooltip_text(s("同时关闭或开启雷达与通讯"));set_meta("flight_radar_toggle_button",power);
    // Keep the PPI and its pointer coordinates fixed while warnings, orbital
    // solutions and the roster grow or scroll in their own region below it.
    const float scope_height=std::min(short_window?125.f:radar_width-18,radar_height-102.f);
    auto* scope_host=memnew(Control);radar->add_child(scope_host);place(scope_host,{10,39},{radar_width-20,scope_height});
    auto* scope=make_canvas(scope_host,"radar_scope");scope->set_clip_contents(true);set_meta("sensor_radar_canvas",scope);set_meta("flight_radar_fixed_canvas",scope);
    const float details_top=43+scope_height;
    auto* col=scrolling(this,radar,{10,details_top},{radar_width-20,radar_height-details_top-7});
    flight_ui::label(this,col,"",10,"flight_radar_warning");flight_ui::label(this,col,"",10,"flight_radar_status");
    auto* contact_list=memnew(VBoxContainer);col->add_child(contact_list);contact_list->set_h_size_flags(Control::SIZE_EXPAND_FILL);set_meta("flight_radar_contact_list",contact_list);flight_ui::label(this,col,"",10,"flight_communications_status");flight_ui::label(this,col,s("灰：中立　红：敌方　绿：友军"),9);
    const float ir_width=compact?190.f:245.f,ir_height=short_window?std::min(315.f,size.y-370):360.f,ir_x=radar_x-ir_width-12;
    if(ir_x>float(get_meta("flight_left_width",282.f))+(compact?310.f:365.f)){auto* ir=flight_ui::panel(this,screen,{ir_x,size.y-ir_height-22},{ir_width,ir_height},hull(),15);ir->set_name("FlightInfraredPanel");auto* ir_col=column(this,ir,{10,8},{ir_width-20,ir_height-16},5);auto* irhead=row(ir_col);flight_ui::label(this,irhead,s("红外镜头"),14)->set_h_size_flags(Control::SIZE_EXPAND_FILL);flight_ui::label(this,irhead,"MONO IR",10);auto* host=memnew(Control);ir_col->add_child(host);host->set_custom_minimum_size({ir_width-20,ir_height-52});auto* irscope=make_canvas(host,"infrared_scope");irscope->set_clip_contents(true);set_meta("sensor_infrared_canvas",irscope);set_meta("flight_ir_fixed_canvas",irscope);}
}

void MoonFlightApp::update_flight_hud(){
    update_kkv_controls(*this);update_fleet_agent_frame(this);
    if(page!="flight"||!sim||!sim->player()||!screen)return;if(controlled_kkv(this)){if(auto* picker=object<OptionButton>(this,"flight_vehicle_picker"))populate_flight_vehicles(*this,picker);update_kkv_hud(*this);return;}auto* own=sim->player();const bool warp_locked=sim->player_controls_locked();const auto& stats=own->stats;auto ref=primary_body(own->state);auto elements=orbital_elements(own->state,ref);
    refresh_dynamic_choices(this);
    // The simulation may clamp a requested multiplier when an AI, KKV, or
    // crash-orbit physics window becomes active. Reflect that canonical value
    // in the selector so the request and the effective policy are not shown as
    // contradictory controls.
    if(auto* warp_option=object<OptionButton>(this,"flight_warp_option")){
        const int warp_index=std::max(0,time_warp_index(sim->warp));
        if(warp_option->get_selected()!=warp_index)warp_option->select(warp_index);
    }
    if(auto* picker=object<OptionButton>(this,"flight_vehicle_picker"))populate_flight_vehicles(*this,picker);
    // F2 clear-screen must remain authoritative.  The 10 Hz telemetry refresh
    // used to re-show this control after the clear-screen pass hid it, which
    // produced a visible on/off flicker in the top-right corner.
    const bool clear_screen=bool(get_meta("cinematic_clear_screen",false));
    if(auto* summary=Object::cast_to<Control>(screen->find_child("FlightTelemetry",true,false)))summary->set_visible(!clear_screen&&flag(preferences,"showTelemetry",true));
    if(auto* toast=Object::cast_to<Label>(screen->find_child("FlightToast",true,false)))if(clear_screen||Time::get_singleton()->get_ticks_msec()>uint64_t(get_meta("flight_toast_until",uint64_t(0))))toast->hide();
    for(auto key:{"flight_radar_fixed_canvas","flight_ir_fixed_canvas","flight_radar_overlay_canvas","flight_ir_overlay_canvas"})if(auto* scope=object<MoonFlightCanvas>(this,key))scope->queue_redraw();
    double fuel=0,capacity=0,rcs=0,rcs_capacity=0,crew=0,crew_capacity=0,generation_capacity=0,max_temperature=0,crew_available=0,workload=.5,dry_mass=0;size_t living=0;
    std::map<std::string,double> resource_amounts,resource_capacities;std::set<std::string> rcs_recipes;
    for(const auto& p:own->parts){const auto& d=catalog->definition(p);if(!active(p))continue;++living;workload+=number(d,"crewDemand");dry_mass+=number(d,"dryMassKg");max_temperature=std::max(max_temperature,number(p,"temperatureK",285));if(number(d,"capacityKg")>0){fuel+=number(p,"fuelKg");capacity+=number(d,"capacityKg");const auto liquid=text(p,"fuelId",text(d,"defaultFuelId"));resource_amounts[liquid]+=number(p,"fuelKg");resource_capacities[liquid]+=number(d,"capacityKg");}if(text(d,"category")=="crew"){crew+=number(p,"crewAlive",number(p,"crewCount",number(d,"crewCapacity")));crew_capacity+=number(d,"crewCapacity");if(!flag(p,"crewDisabled")&&!flag(p,"electronicsFailed"))crew_available+=number(p,"crewAlive",number(p,"crewCount",number(d,"crewCapacity")));}generation_capacity+=number(d,"peakPowerW",number(d,"ratedGenerationW"));if(text(d,"category")=="rcs"&&!flag(p,"electronicsFailed"))rcs_recipes.insert(text(d,"resourceId"));}
    Json rcs_inventory=Json::array();for(const auto& id:rcs_recipes){Json recipe={{id,1.}};auto spec=catalog->fuels.find(id);if(resource_capacities[id]<=1e-8&&spec!=catalog->fuels.end())recipe=spec->value("recipe",recipe);double usable=1e100,available_capacity=1e100;for(const auto& component:recipe.items()){const double share=component.value().get<double>();if(share>0){usable=std::min(usable,resource_amounts[component.key()]/share);available_capacity=std::min(available_capacity,resource_capacities[component.key()]/share);}}if(usable<1e90&&available_capacity<1e90){rcs+=usable;rcs_capacity+=available_capacity;rcs_inventory.push_back({{"resourceId",id},{"usableKg",usable},{"capacityKg",available_capacity}});}}set_meta("flight_rcs_resources",s(rcs_inventory.dump()));
    caption(this,"flight_clock",clock_text(sim->time));caption(this,"flight_speed",unit_value(number(elements,"speedKmS",number(elements,"speed")),"km/s",2));caption(this,"flight_altitude",unit_value(number(elements,"altitudeKm",number(elements,"altitude")),"km",2));
    // Remaining delta-v can normalize a copied ship. Cache it for one second,
    // rather than doing that work in each 10 Hz telemetry refresh.
    const auto now=Time::get_singleton()->get_ticks_msec();if(!has_meta("flight_delta_v_time")||now-uint64_t(get_meta("flight_delta_v_time"))>=1000||String(get_meta("flight_delta_v_ship",String()))!=s(own->id)){set_meta("flight_delta_v_cached",sim->remaining_dv(*own));set_meta("flight_delta_v_time",now);set_meta("flight_delta_v_ship",s(own->id));}
    caption(this,"flight_delta_v",unit_value(double(get_meta("flight_delta_v_cached",0.)),"m/s",0));caption(this,"flight_fuel",num(fuel/1000,2)+" / "+num(capacity/1000,2)+" t");caption(this,"flight_rcs",unit_value(rcs,"kg",2));caption(this,"flight_generation",num(number(own->runtime,"generationW"),0)+" / "+unit_value(std::max(generation_capacity,number(own->runtime,"generationW")),"W",0));caption(this,"flight_energy",num(number(stats,"energyWh"),0)+" / "+num(number(stats,"capacityWh"),0)+" Wh");caption(this,"flight_crew",num(crew,0)+" / "+num(crew_capacity,0)+" "+tr_text("人"));
    double required=crew_capacity>0?std::max(1.,std::ceil(workload+dry_mass/40000-1e-9)):0;double precision=crew_capacity>0?std::clamp(std::min(crew_available/crew_capacity,crew_available/std::max(1.,required)),0.,1.):1;caption(this,"flight_crew_precision",tr_text("操控精度")+" "+num(precision*100,0)+"% · "+tr_text("人员需求")+" "+num(required,0)+" "+tr_text("人"));
    caption(this,"flight_status_caption",own->crashed?tr_text("飞行结束"):sim->paused?tr_text("已暂停"):tr_text("近轨道"));caption(this,"flight_view_caption",map_view?tr_text("地图视角"):tr_text("飞行器视角"));set_meter(this,"flight_fuel_bar",fuel,capacity);set_meter(this,"flight_rcs_bar",rcs,rcs_capacity);set_meter(this,"flight_generation_bar",number(own->runtime,"generationW"),std::max(generation_capacity,number(own->runtime,"loadW")));set_meter(this,"flight_energy_bar",number(stats,"energyWh"),number(stats,"capacityWh"));
    if(auto* b=object<Button>(this,"flight_parts_button"))b->set_tooltip_text(tr_text("零件")+" "+String::num_int64(living)+" / "+String::num_int64(own->parts.size()));if(auto* b=object<Button>(this,"flight_thermal_button"))b->set_tooltip_text(tr_text("最高温度")+" · "+unit_value(max_temperature,"K",0));
    const double leak_force=number(own->runtime,"lastLeakThrustN");
    refresh_attitude_controls();
    const bool proxy=friendly_ai_proxy_enabled(*own);
    const bool pilot_locked=warp_locked&&!proxy_warp_interruptible();
    const bool override_active=proxy&&sim->pilot_override();
    const bool preset=proxy&&(pilot_slider_held||!flight_keys.empty()||override_active);
    const double shown_throttle=!proxy?sim->throttle:preset?pilot_throttle:std::clamp(number(own->runtime,"lastAppliedThrottle",number(own->runtime,"commandThrottle")),0.,1.);
    const String prefix=!proxy?String():override_active?s("手动 "):preset?s("预设 "):s("AI ");
    caption(this,"flight_throttle_caption",prefix+num(shown_throttle*100,0)+"%"+
        (proxy&&!preset?s("  ·  手动 ")+num(pilot_throttle*100,0)+"%":String()));
    if(auto* slider=object<HSlider>(this,"flight_throttle_slider")){
        slider->set_editable(!pilot_locked);
        slider->set_modulate(pilot_locked?Color(.52f,.52f,.52f,.70f):Color(1,1,1,1));
        slider->set_tooltip_text(pilot_locked?tr_text("高倍加速（>10×）期间操控锁定，降回 ≤10× 恢复。"):
            proxy?tr_text("滑行时设置手动油门。点火中拖动可微调推力，松开后由 AI 继续。"):String());
        if(!pilot_slider_held&&(proxy||warp_locked||!slider->has_focus()))slider->set_value_no_signal(shown_throttle);
    }
    if(auto* b=object<Button>(this,"flight_engine_button")){
        b->set_disabled(pilot_locked);
        b->set_tooltip_text(proxy?tr_text("按住临时点火，松开后由 AI 继续。"):String());
        b->set_pressed_no_signal(proxy?number(own->runtime,"lastThrustN")>0:sim->engine_latched);
    }
    caption(this,"flight_leak_force",leak_force>0?tr_text("泄漏反作用")+" "+unit_value(leak_force,"N",2)+"\n"+tr_text("力矩")+" "+unit_value(number(own->runtime,"lastLeakTorqueNm"),"N·m",2):String());if(auto* leak=object<Label>(this,"flight_leak_force"))leak->set_visible(!clear_screen&&leak_force>0);
    update_flight_engine_status(*this);
    const auto size=get_size();
    const std::map<std::string,std::string> modes={{"manual","自由漂移"},{"hold","姿态保持"},{"prograde","顺向"},{"retrograde","逆向"},{"radial-out","向外"},{"radial-in","向内"},{"target","对准目标"},{"anti-target","反目标"},{"target-normal","侧向目标"}};auto mode=modes.find(sim->pilot_attitude.empty()?sim->mode:sim->pilot_attitude);caption(this,"flight_attitude_status",tr_text(mode==modes.end()?sim->mode:mode->second)+(translation_mode?s(" · ")+tr_text("平移")+" J / L / I / K":String()));
    caption(this,"flight_zoom_caption",map_view?tr_text("地图")+" · "+unit_value(span_km,"km",0):tr_text("飞船视角")+" · "+num(ship_scale/35.*100,0)+"%");if(runtime_label){bool performance=flag(preferences,"showPerformance");const std::string limit_reason=sim->warp_limit_reason();const String reason_tag=warp_limit_caption(this,limit_reason);const bool show_reason=!reason_tag.is_empty()&&(limit_reason!="player-control"||sim->warp>=10.);runtime_label->set_position({size.x-(performance?650.f:308.f),62});runtime_label->set_size({performance?632.f:290.f,performance?33.f:15.f});runtime_label->set_autowrap_mode(TextServer::AUTOWRAP_OFF);runtime_label->add_theme_color_override("font_color",performance?Color(1,.38,.38):(warp_locked||show_reason?Color(.95f,.72f,.24f):overlay_ink(true)));String stats=warp_status_caption(this)+(warp_locked?s(" · ")+tr_text(pilot_locked?"操控锁定":"按住可接管"):(show_reason&&!sim->physics_limited?s(" · ")+reason_tag:String()));if(performance)stats=num(Engine::get_singleton()->get_frames_per_second(),0)+" FPS · "+memory_caption()+s(" · CPU ")+num(last_physics_ms,2)+s(" ms · ")+num(last_draw_ms,2)+s(" ms\nGPU ")+RenderingServer::get_singleton()->get_video_adapter_name()+" · "+String::num_int64(int(size.x))+" × "+String::num_int64(int(size.y));runtime_label->set_text(stats);}
    auto target=navigation_target_state(*sim,sim->target_id);bool ready=target.is_object()&&flag(target,"orbitReady")&&text(target,"kind")!="body";
    if(target.is_object()&&target.contains("state")){auto state=state_from_json(target["state"]);double distance=std::hypot(state.x-own->state.x,state.y-own->state.y);String relative=ready?unit_value(std::hypot(state.vx-own->state.vx,state.vy-own->state.vy)*1000,"m/s",1):tr_text("轨道计算中");caption(this,"flight_target_information",tr_text("距离")+" "+unit_value(distance,"km",2)+s(" · ")+relative);caption(this,"flight_maneuver_summary",tr_text("目标")+" "+s(text(target,"name",text(target,"id")))+s(" · ")+unit_value(distance,"km",1)+(ready?s(" · ")+tr_text("相对")+" "+relative:s(" · ")+tr_text("解算")+" "+num(number(target,"predictionWaitS"),1)+" s"));}
    else{caption(this,"flight_target_information",tr_text("点击已探测到的目标点，选择设定为目标或锁定。"));caption(this,"flight_maneuver_summary",tr_text("未设定目标 · 自动路径不可用"));}
    const auto& node_plan=maneuver_plan(*own);
    const auto chosen=text(node_plan,"selectedId");
    const Json* current_node=nullptr;
    bool has_burn=false;
    for(const auto& n:sim->nodes)if(text(n,"state")!="done"){
        if(!current_node||text(n,"id")==chosen)current_node=&n;
        has_burn|=flag(n,"committed",n.contains("vector"))&&std::hypot(number(n,"dvx"),number(n,"dvy"))>1e-7;
    }
    const bool active_maneuver=sim->executing||flag(own->runtime.value("rendezvous",Json::object()),"active");
    const bool can_align=current_node&&flag(*current_node,"committed",current_node->contains("vector"))&&
        std::hypot(number(*current_node,"dvx"),number(*current_node,"dvy"))>1e-7;
    const bool following=can_align&&sim->mode=="hold"&&text(node_plan,"alignId")==text(*current_node,"id");
    if(following)caption(this,"flight_attitude_status",tr_text(flag(node_plan,"alignReverse")?"反机动方向":"机动方向"));
    if(screen){std::function<void(Node*)> gate=[&](Node* node){if(auto* option=Object::cast_to<OptionButton>(node);option&&option->has_meta("flight_option")){const auto opt=String(option->get_meta("flight_option"));if(opt!="warp"&&opt!="flight_ship"){if(opt=="flight_launcher")option->set_disabled(warp_locked||flight_ui::ids(this,"flight_launcher_ids").empty());else option->set_disabled(warp_locked);}}if(auto* spin=Object::cast_to<SpinBox>(node))spin->set_editable(!warp_locked);if(auto* b=Object::cast_to<Button>(node)){if(b->has_meta("flight_hold_key"))b->set_disabled(pilot_locked);if(b->has_meta("flight_command")){auto c=String(b->get_meta("flight_command"));const bool managed_by_lock_only=c=="translation"||c.begins_with("rcs_")||c=="execute"||c=="plan"||c=="flight_abort"||c=="flight_launcher_ignore_range"||c.begins_with("flight_takeover:")||c=="flight_lock_incoming"||c=="flight_clear_target"||c=="flight_pick_target"||c.begins_with("flight_thermal_toggle:")||c.begins_with("flight_toggle:");if(managed_by_lock_only)b->set_disabled(c=="translation"?pilot_locked:warp_locked);if(c.begins_with("flight_lock_contact:"))b->set_disabled(warp_locked||!radar_can_lock(*sim,sim->player_id,raw(c).substr(20)));else if(c.begins_with("flight_set_contact:"))b->set_disabled(warp_locked||known_contact(*sim,raw(c).substr(19)).is_null());else if(c=="flight_route")b->set_disabled(!ready||warp_locked);else if(c=="flight_node_execute"){
            b->set_visible(!active_maneuver);
            b->set_disabled(active_maneuver||warp_locked||!has_burn);
        }else if(c=="flight_abort"){
            b->set_visible(active_maneuver);b->set_disabled(!active_maneuver);
        }else if(c=="flight_node_align"||c=="flight_node_reverse"){
            b->set_disabled(!can_align||active_maneuver||warp_locked);
            b->set_pressed_no_signal(following&&flag(node_plan,"alignReverse")==bool(c=="flight_node_reverse"));
        }else if(c=="flight_node_delete")b->set_disabled(!current_node||active_maneuver||warp_locked);}}for(int i=0;i<node->get_child_count();++i)gate(node->get_child(i));};gate(screen);}
    update_navigation_panel();

    if(auto* p=launcher(this)){
        const auto& d=catalog->definition(*p);String info=s(text(d,"name"));
        const bool missile=d.contains("weaponId"),laser=d.contains("laserId");const auto& definitions=catalog->weapons.at(missile?"kkv":laser?"lasers":"guns");
        const auto id=text(d,missile?"weaponId":laser?"laserId":"gunId");
        for(const auto& spec:definitions)if(text(spec,"id")==id){
            if(missile){const auto load=kkv_spec(*catalog,d);info+=s("\n弹体 ")+unit_value(number(load,"massKg"),"kg",0)+s(" · Δv ")+unit_value(number(load,"dvMS"),"m/s",0)+s("\n装载 ")+num(number(*p,"ammo"),0)+s(" / ")+num(number(d,"cellCount",number(*p,"cellCount",1)),0)+s(" 发");}
            else info+=s("\n最佳射距 ")+unit_value(number(spec,"rangeKm"),"km",0)+s(" · ")+unit_value(number(spec,"electricalPowerW"),"W",0);
            if(!text(spec,"description").empty())info+="\n"+s(text(spec,"description"));break;
        }
        if(missile&&flight_drawer=="weapons"){
            const auto advice=kkv_launch_advisory(*sim,own->id,text(*p,"id"),sim->target_id);
            if(!flag(advice,"available"))info+=sim->target_id.empty()?s("\n未指定目标 · 暂无交会估计"):s("\n等待观测解算目标速度 · 暂无交会估计");
            else{
                const bool reachable=flag(advice,"reachable");const double percent=100*number(advice,"hitFraction");
                const String chance=percent<1?s("<1%"):percent>99?s(">99%"):num(percent,0)+"%";
                info+=reachable?s("\nΔv 可达 · 预计撞击相对速度 "):s("\nΔv 不足 · 预计掠过相对速度 ");
                info+=unit_value(number(advice,"passSpeedMS"),"m/s",0)+s(" · ")+unit_value(number(advice,"timeS"),"s",1);
                if(!reachable)info+=s(" · 最近距离 ")+unit_value(number(advice,"missM"),"m",1);
                info+=s("\n估计命中率 ")+chance+s("（假设目标半径 5 m、保持航迹）");
            }
        }
        if(weapon_thermal_active(d)){
            info+=s(d.contains("laserId")?"\n光学组件 / 本体 ":"\n枪管 / 本体 ")+unit_value(weapon_local_temperature(*p,d),"K",1)+" / "+unit_value(weapon_body_temperature(*p,d),"K",1);
            if(flag(*p,"weaponThermalTrip"))info+=s(" · 热保护，冷却后恢复");
            else if(number(*p,"weaponThermalOutputFraction",1)<.99)info+=s(" · 温升降载 ")+num(number(*p,"weaponThermalOutputFraction",1)*100,0)+"%";
        }
        caption(this,"flight_weapon_specs",info);
        const auto readiness=weapon_readiness(*sim,own->id,text(*p,"id"),sim->target_id);
        const auto current_status=text(*p,"weaponStatus");
        const bool continuous_active=!missile&&flag(*p,laser?"laserFiring":"gunFiring");
        const auto message=continuous_active&&!current_status.empty()?current_status:text(readiness,"reason");
        if(missile&&message=="Active KKV limit reached")caption(this,"flight_weapon_status",s("在飞 KKV 已达 256 枚上限"));
        else if(missile&&message=="Insufficient launcher energy")caption(this,"flight_weapon_status",s("冷弹射供电不足 · 需要 24 J"));
        else if(missile&&message=="Ammunition depleted")caption(this,"flight_weapon_status",s("发射筒已空"));
        else caption(this,"flight_weapon_status",reason(this,message));
        if(auto* b=object<Button>(this,"flight_weapon_fire_button")){bool continuous=d.contains("laserId")||d.contains("gunId");bool firing=flag(*p,d.contains("laserId")?"laserFiring":"gunFiring");b->set_text(tr_text(continuous?(firing?"停止射击":"开始射击"):"发射"));b->set_disabled(warp_locked||!sim->controllable(*own)||!active(*p)||(!continuous&&!flag(readiness,"ready",false)));}
    }else{caption(this,"flight_weapon_specs",tr_text("当前飞船未安装发射器或持续武器。"));if(auto* b=object<Button>(this,"flight_weapon_fire_button"))b->set_disabled(true);}
    if(auto* target_ship=sim->ship(bare(sim->target_id));target_ship&&target_ship->id!=own->id){if(auto* b=object<Button>(this,"flight_hostility_button")){b->set_disabled(warp_locked);b->set_text(tr_text(target_ship->faction=="enemy"?"取消敌对":"标定为敌方"));}}else if(auto* b=object<Button>(this,"flight_hostility_button"))b->set_disabled(true);
    auto* p=projectile(this);caption(this,"flight_projectile_information",p?selected_projectile_name(*p)+s("\n状态 ")+s(text(*p,"status","guided"))+s(" · Δv ")+unit_value(number(*p,"remainingDvMS"),"m/s",0):s("选择已发射弹体查看参数；在友军飞行器下拉框切换操控。"));if(auto* b=object<Button>(this,"flight_detonate_button"))b->set_disabled(warp_locked||!p||!flag(*p,"linkConnected")||bare(text(*p,"ownerId",text(*p,"owner")))!=own->id||kkv_warhead_id(*p)=="kinetic");
    String log;for(auto it=sim->events.rbegin();it!=sim->events.rend()&&log.length()<330;++it){auto line=it->is_string()?it->get<std::string>():text(*it,"message",text(*it,"text"));if(line.rfind("Launch ",0)!=0||line.find(" from "+own->id+" ")==std::string::npos)continue;auto split=line.find(" from ");log=s("本船发射 ")+s(line.substr(7,split-7))+"\n"+log;}caption(this,"flight_weapon_log",log.left(400));
    static const Json empty_object=Json::object(),empty_contacts=Json::array();
    auto runtime_view=[&](const char* key)->const Json&{const auto it=own->runtime.find(key);return it==own->runtime.end()?empty_object:*it;};
    const auto& radar=runtime_view("radar");const auto& communication=runtime_view("commandLink");const auto& infrared=runtime_view("infrared");
    const auto& scope_frame=radar_scope_frame(this);const bool radar_online=scope_frame.online;
    const auto contact_records=radar.find("contacts");const auto& contacts=radar_online&&contact_records!=radar.end()?*contact_records:empty_contacts;
    const auto scan_position=radar_scope::scan_origin(radar,{own->state.x,own->state.y});
    size_t locked=0;Json signature=Json::array();
    for(const auto& contact:contacts){
        if(!radar_scope::measured_contact(contact,sim->time))continue;
        const auto& position=contact.at("state");const double distance=std::hypot(number(position,"x")-scan_position.x,number(position,"y")-scan_position.y);if(!std::isfinite(distance)||distance>1e12)continue;
        if(flag(contact,"locked"))++locked;
        if(signature.size()<8)signature.push_back({text(contact,"key",text(contact,"id")),text(contact,"name"),raw(radar_distance_caption(this,distance)),flag(contact,"locked")});
    }
    Json selected_contact=known_contact(*sim,sim->target_id);String forecast;
    if(selected_contact.is_object()&&!flag(selected_contact,"friendly")&&radar_scope::measured_contact(selected_contact,sim->time)){
        double interval=number(selected_contact,"predictionIntervalS",number(radar,"predictionIntervalS",120));
        forecast=s("\n")+s(text(selected_contact,"name"))+s("\n")+(flag(selected_contact,"orbitReady")?s("轨道已解算 · 下次 "):s("轨道计算中 · 还需 "))+num(number(selected_contact,"predictionWaitS"),1)+" s"+s(" · 间隔 ")+num(interval,1)+" s";
    }else if(radar_online&&!sim->target_id.empty()&&sim->target_id.rfind("body:",0)!=0&&!flag(selected_contact,"friendly"))forecast=s("\n指定目标缺少有效位置观测");
    caption(this,"flight_radar_status",(radar_online?tr_text("雷达在线 · 探测上限")+" "+radar_distance_caption(this,scope_frame.nominal_range_km):tr_text("雷达离线 · 轨道解算已关闭"))+"\n"+tr_text("有效接触")+" "+String::num_int64(scope_frame.measured_count)+" / "+tr_text("锁定")+" "+String::num_int64(locked)+forecast);
    bool warned=!radar.value("illuminationWarnings",Json::array()).empty();for(const auto& c:contacts)warned=warned||flag(c,"illuminating")||flag(c,"passiveOnly");caption(this,"flight_radar_warning",warned?tr_text(scope_frame.measured_count?"△ 收到敌方雷达照射告警":"△ 雷达照射告警 · 未测得目标位置"):!sim->target_id.empty()&&locked==0?tr_text("当前目标未取得雷达锁定"):String());
    caption(this,"flight_communications_status",tr_text("通信：")+reason(this,text(communication,"reason",flag(communication,"connected")?"链路连接":"无可用通信链路"))+(communication.contains("linkMarginDb")?s(" · ")+tr_text("余量")+" "+num(number(communication,"linkMarginDb"),1)+s(" dB"):String()));caption(this,"flight_ir_details",reason(this,text(infrared,"reason","无信号 · 未安装红外光学模块")));

    if(auto* b=object<Button>(this,"flight_radar_toggle_button"))b->set_text(tr_text(flag(own->runtime,"radarEnabled",true)||flag(own->runtime,"communicationsEnabled",true)?"关闭":"开启"));
    if(auto* list=object<VBoxContainer>(this,"flight_radar_contact_list")){
        std::map<std::string,Button*> existing;
        for(int index=0;index<list->get_child_count();++index)
            if(auto* button=Object::cast_to<Button>(list->get_child(index)))existing.emplace(raw(button->get_meta("contact_key",String())),button);
        int index=0;
        for(const auto& entry:signature){
            const auto& key=entry[0].get_ref<const std::string&>();
            auto found=existing.find(key);
            Button* button=nullptr;
            const auto title=s(entry[1].get_ref<const std::string&>())+s(" · ")+s(entry[2].get_ref<const std::string&>());
            if(found==existing.end()){
                button=flight_ui::action(this,list,title,"flight_contact:"+s(key),{0,27},9);
                button->set_meta("contact_key",s(key));button->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);button->set_clip_text(true);
            }else{
                button=found->second;existing.erase(found);
                if(button->get_text()!=title)button->set_text(title);
            }
            if(button->get_index()!=index)list->move_child(button,index);
            ++index;
        }
        for(const auto& removed:existing){list->remove_child(removed.second);removed.second->queue_free();}
    }
    if(flight_drawer=="thermal"){
        const auto loops=own->runtime.value("cppThermalLoops",Json::object());String circuit_info;
        for(const auto* key:{"low","high"}){const auto loop=loops.value(key,Json::object());if(loop.empty())continue;const double net=number(loop,"netHeatW");circuit_info+=s(key==std::string("low")?"\n低温回路 ":"\n高温回路 ")+unit_value(number(loop,"temperatureK",285),"K",1)+s(" · ")+(net>1?s("积热 +"):net< -1?s("冷却 −"):s("平衡 "))+unit_value(std::abs(net),"W",0);if(flag(loop,"saturated"))circuit_info+=s(" · 输运饱和");}
        caption(this,"flight_thermal_summary",s("平均 / 最高本体温度 ")+unit_value(number(own->runtime,"temperatureK",285),"K",1)+" / "+unit_value(max_temperature,"K",1)+circuit_info+s("\n发电 / 负载 ")+unit_value(number(own->runtime,"generationW"),"W",0)+" / "+unit_value(number(own->runtime,"loadW"),"W",0));
        auto thermal_ids=flight_ui::ids(this,"flight_thermal_ids");for(size_t i=0;i<thermal_ids.size();++i)if(auto* part=flight_ui::part(this,thermal_ids[i].get<std::string>())){
            const auto& d=catalog->definition(*part);String info=unit_value(number(*part,"temperatureK",285),"K",1)+s(" · 耐久 ")+num(number(*part,"health",number(d,"hp")),0)+" / "+num(number(d,"hp"),0);
            if(weapon_thermal_active(d))info+=s(d.contains("laserId")?"\n光学组件 / 本体 ":"\n枪管 / 本体 ")+unit_value(weapon_local_temperature(*part,d),"K",1)+" / "+unit_value(weapon_body_temperature(*part,d),"K",1)+(flag(*part,"weaponThermalTrip")?s(" · 热保护"):String());
            if(text(d,"category")=="thermal"){const auto nodes=panel_temperature_nodes(*part);info+=s("\n板根 / 末端 ")+unit_value(nodes.front(),"K",1)+" / "+unit_value(nodes.back(),"K",1);}
            if(part->contains("lastCircuitHeatW")){const double transferred=number(*part,"lastCircuitHeatW");info+=s("\n回路交换 ")+(transferred>=0?String("+"):String())+unit_value(transferred,"W",0);}
            if(part->contains("thermalRadiationW"))info+=s(" · 辐射 ")+unit_value(number(*part,"thermalRadiationW"),"W",0);if(part->contains("lastGeneratorPowerW"))info+=s(" · 发电 ")+unit_value(number(*part,"lastGeneratorPowerW"),"W",0);
            if(text(d,"generatorKind")=="fission")info+="\n"+reactor_information(*part,d);
            if(number(d,"panelAreaM2")>0)info+=s("\n有效面积 ")+num(number(d,"panelAreaM2")*number(d,"deployment",1),2)+s(" m² · ")+s(text(d,"thermalCircuit","external")=="high"?"高温回路":text(d,"thermalCircuit")=="low"?"低温回路":"独立面板");
            if(flag(*part,"thermalRunaway"))info+=s(" · 电池热失控");else if(flag(*part,"electronicsFailed"))info+=s(" · 设备故障");else if(flag(*part,"destroyed"))info+=s(" · 已损毁");caption(this,"flight_thermal_part_"+String::num_int64(i),info);
        }
    }
    update_navigation_panel();
    update_kkv_hud(*this);
}
}
