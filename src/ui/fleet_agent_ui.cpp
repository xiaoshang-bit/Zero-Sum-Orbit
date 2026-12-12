#include "kkv_control.hpp"
#include "core/kkv.hpp"
#include "fleet_agent_ui.hpp"
#include "flight_hud_shared.hpp"
#include "core/systems.hpp"
#include <godot_cpp/classes/menu_button.hpp>
#include <godot_cpp/classes/popup_menu.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
using namespace moonflight;
namespace godot {
namespace {
constexpr std::array<const char*,4> ai_level_ids={{"easy","normal","hard","extreme"}};
constexpr std::array<const char*,4> ai_level_labels={{"简单","标准","困难","极限"}};
void agent_task(int64_t id,MoonFlightApp* app){
    if(!app||!app->sim||!app->sim->player())return;
    if(id>=20&&id<=23){
        const char* lv=ai_level_ids[size_t(id-20)];
        app->preferences["friendlyAiDifficulty"]=lv;
        app->sim->settings["friendlyAiDifficulty"]=lv;
        if(!app->has_meta("selftest_suppress_pref_save"))app->save_preferences();
        app->show_message(app->tr_text("友军 AI 强度已设为：")+app->tr_text(ai_level_labels[size_t(id-20)]));
        return;
    }
    if(id>=30&&id<=33){
        const char* lv=ai_level_ids[size_t(id-30)];
        app->preferences["enemyAiDifficulty"]=lv;
        app->sim->settings["enemyAiDifficulty"]=lv;
        if(!app->has_meta("selftest_suppress_pref_save"))app->save_preferences();
        app->show_message(app->tr_text("敌军 AI 强度已设为：")+app->tr_text(ai_level_labels[size_t(id-30)]));
        return;
    }
    if(controlled_kkv(app)||is_orbital_debris(*app->sim->player()))return;
    if(app->sim->player_controls_locked())return;
    if(id==1){app->navigation_action("execute");return;}
    if(id==2){app->navigation_action("agent_route");return;}
    const char* key=id==3?"aiCombatEnabled":id==4?"aiWeaponsEnabled":id==5?"aiPlanningEnabled":nullptr;
    if(key){auto* ship=app->sim->player();ship->runtime[key]=!flag(ship->runtime,key,true);app->show_message(app->tr_text(flag(ship->runtime,key)?"AI 任务已启用":"AI 任务已关闭"));app->update_flight_hud();}
}
void refresh_agent_tasks(MoonFlightApp* app,MenuButton* menu){
    if(!app||!app->sim||!app->sim->player())return;auto* ship=app->sim->player();auto* popup=menu->get_popup();
    const bool unavailable=controlled_kkv(app)||ship->crashed||is_orbital_debris(*ship)||app->sim->player_controls_locked();
    const std::string friendly_lv=text(app->sim->settings,"friendlyAiDifficulty",text(app->preferences,"friendlyAiDifficulty",text(app->preferences,"aiDifficulty","normal")));
    const std::string enemy_lv=text(app->sim->settings,"enemyAiDifficulty",text(app->preferences,"enemyAiDifficulty",text(app->preferences,"aiDifficulty","normal")));
    for(int i=0;i<popup->get_item_count();++i){
        if(popup->is_item_separator(i))continue;
        auto id=popup->get_item_id(i);
        if(id>=20&&id<=23){popup->set_item_disabled(i,false);popup->set_item_checked(i,friendly_lv==ai_level_ids[size_t(id-20)]);continue;}
        if(id>=30&&id<=33){popup->set_item_disabled(i,false);popup->set_item_checked(i,enemy_lv==ai_level_ids[size_t(id-30)]);continue;}
        popup->set_item_disabled(i,unavailable||(id==1&&app->sim->executing));
        if(id>=3&&id<=5)popup->set_item_checked(i,flag(ship->runtime,id==3?"aiCombatEnabled":id==4?"aiWeaponsEnabled":"aiPlanningEnabled",true));
    }
}
}
bool friendly_orbit_highlighted(const Simulation& sim,const std::string& key,const std::string& picked){
    const auto canonical=canonical_target_key(key);
    return canonical==canonical_target_key(sim.controlled_kkv_id.empty()?sim.player_id:"missile:"+sim.controlled_kkv_id)||(!sim.target_id.empty()&&canonical==canonical_target_key(sim.target_id))||(!picked.empty()&&canonical==canonical_target_key(picked));
}
Color friendly_orbit_ink(const Simulation& sim,const std::string& key,const std::string& picked){return Color(.29f,.80f,.48f,friendly_orbit_highlighted(sim,key,picked)?.72f:.22f);}
MapOrbitContactStyle map_orbit_contact_style(const Simulation& sim,const Json& current,const std::string& active_target,const std::string& selected_kkv,const std::string& picked){
    const auto key=text(current,"key");const bool friendly=flag(current,"friendly"),missile=text(current,"kind")=="missile";
    MapOrbitContactStyle style;style.designated=canonical_target_key(active_target)==key;
    const bool missile_highlighted=missile&&(style.designated||
        (!selected_kkv.empty()&&canonical_target_key(selected_kkv)==key)||
        (!picked.empty()&&canonical_target_key(picked)==key)||
        (!sim.controlled_kkv_id.empty()&&canonical_target_key("missile:"+sim.controlled_kkv_id)==key));
    style.highlighted=missile?missile_highlighted:friendly_orbit_highlighted(sim,key,picked);
    const float alpha=friendly?.72f:flag(current,"stale")?.12f:style.designated?.72f:missile?.24f:.20f;
    style.ink=text(current,"kind")=="debris"?Color(.6,.6,.6,alpha)
        :missile?(friendly?(missile_highlighted?Color(.36f,.98f,.58f,.90f):Color(.18f,.60f,.35f,.22f))
            :text(current,"faction")=="enemy"?(missile_highlighted?Color(1.f,.40f,.26f,.92f):Color(.76f,.24f,.16f,flag(current,"stale")?.10f:.24f))
            :(missile_highlighted?Color(.86f,.86f,.86f,.84f):Color(.56f,.56f,.56f,.18f)))
        :friendly?friendly_orbit_ink(sim,key,picked)
        :text(current,"faction")=="enemy"?Color(.95,.38,.33,alpha)
        :Color(.6,.6,.6,alpha);
    return style;
}
bool friendly_map_marker(MoonFlightApp* app,MoonFlightCanvas* view,const Json& contact,Vector2 point,Color& color){
    if(!app||!app->sim||!view)return false;
    const auto* ship=app->sim->ship(text(contact,"id"));
    if(text(contact,"kind")=="debris"||(ship&&is_orbital_debris(*ship))){color=Color(.62f,.62f,.62f);view->draw_rect(Rect2(point-Vector2(3.5,3.5),Vector2(7,7)),color);return true;}
    const auto* missile=find_kkv(*app->sim,text(contact,"id"));
    const bool friendly_missile=missile&&flag(contact,"friendly");
    if((!ship||ship->faction!="friendly")&&!friendly_missile)return false;
    const auto heading=ship?ship->state.theta:state_from_json(missile->at("state")).theta;const bool ai=ship?friendly_ai_proxy_enabled(*ship):kkv_ai_enabled(*missile);color=ai?Color(.35f,.95f,.5f):Color(1,1,1);
    PackedVector2Array arrow;for(Vec2d q:std::vector<Vec2d>{{7,0},{-5,-4},{-3,0},{-5,4}}){auto v=rotate(q,heading);arrow.push_back(point+Vector2(float(v.x),float(-v.y)));}
    arrow.push_back(arrow[0]);view->draw_polyline(arrow,color,2.0f,true);return true;
}
Button* build_fleet_agent_control(MoonFlightApp* app,Control* parent){
    auto* ship=app&&app->sim?app->sim->player():nullptr;if(!ship)return nullptr;
    auto* button=flight_ui::action(app,parent,"",controlled_kkv(app)?String("flight_kkv_ai"):flight_ui::s("flight_ai_proxy:"+ship->id),{112,29},10);
    button->set_name("FlightAIProxyControl");app->set_meta("flight_ai_proxy_control",button);
    button->set_tooltip_text(app->tr_text("由玩家主动启停本船 AI 代理。切换飞船保持每艘船原有开关；需要手动操控时关闭代理，或明确选择接管手动。"));
    auto* tasks=memnew(MenuButton);parent->add_child(tasks);tasks->set_flat(false);tasks->set_name("FlightAITasks");tasks->set_text(app->tr_text("AI 任务"));tasks->set_custom_minimum_size({84,29});flight_ui::button_style(tasks,10);tasks->set_tooltip_text(app->tr_text("任务开关在 AI 代理启用后生效；执行节点或目标路线会自动开启代理。"));
    auto* popup=tasks->get_popup();popup->add_item(app->tr_text("执行已规划节点"),1);popup->add_item(app->tr_text("自动规划至目标并执行"),2);popup->add_separator();popup->add_check_item(app->tr_text("自动战斗机动"),3);popup->add_check_item(app->tr_text("自动武器操控"),4);popup->add_check_item(app->tr_text("自主规划轨道追击"),5);
    popup->add_separator(app->tr_text("友军 AI 强度"));
    for(int i=0;i<4;++i)popup->add_radio_check_item(app->tr_text("友军 · ")+app->tr_text(ai_level_labels[size_t(i)]),20+i);
    popup->add_separator(app->tr_text("敌军 AI 强度"));
    for(int i=0;i<4;++i)popup->add_radio_check_item(app->tr_text("敌军 · ")+app->tr_text(ai_level_labels[size_t(i)]),30+i);
    popup->connect("id_pressed",callable_mp_static(&agent_task).bind(app));
    tasks->connect("about_to_popup",callable_mp_static(&refresh_agent_tasks).bind(app,tasks));
    update_fleet_agent_frame(app);return button;
}
void build_fleet_agent_frame(MoonFlightApp* app,Control* parent){
    auto* frame=memnew(Panel);parent->add_child(frame);app->place(frame,{0,0},app->get_size());
    Ref<StyleBoxFlat> edge;edge.instantiate();edge->set_bg_color(Color(0,0,0,0));edge->set_border_width_all(3);edge->set_content_margin_all(0);
    frame->add_theme_stylebox_override("panel",edge);frame->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);frame->set_name("FlightPauseFrame");app->set_meta("flight_agent_frame",frame);
    auto* badge=flight_ui::label(app,parent,"",14);
    auto plate=flight_ui::style(Color::html(lunar_palette::panel_glass),Color::html(lunar_palette::edge),2);
    plate->set_content_margin_all(4);
    badge->add_theme_stylebox_override("normal",plate);
    badge->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    badge->set_name("FlightPauseBadge");const float width=app->get_size().x;
    const float badge_width=std::min(350.f,std::max(100.f,width-504.f));
    app->place(badge,{std::max((width-badge_width)*.5f,316.f),21},{badge_width,36});badge->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);app->set_meta("flight_agent_badge",badge);
    update_fleet_agent_frame(app);
}
void update_fleet_agent_frame(MoonFlightApp* app){
    auto* ship=app&&app->sim?app->sim->player():nullptr;if(!ship)return;
    const auto* missile=controlled_kkv(app);const bool proxy=missile?kkv_ai_enabled(*missile):!is_orbital_debris(*ship)&&friendly_ai_proxy_enabled(*ship),paused=app->sim->paused,warp_locked=app->sim->player_controls_locked();
    const bool clear_screen=bool(app->get_meta("cinematic_clear_screen",false));
    const Color color=paused?Color(.91f,.22f,.20f):Color(.35f,.95f,.5f);
    if(auto* frame=flight_ui::object<Panel>(app,"flight_agent_frame")){frame->set_visible(!clear_screen&&(paused||proxy));auto box=frame->get_theme_stylebox("panel");if(auto* edge=Object::cast_to<StyleBoxFlat>(box.ptr())){edge->set_border_color(color);edge->set_border_width_all(3);}}
    if(auto* badge=flight_ui::object<Label>(app,"flight_agent_badge")){
        badge->set_visible(!clear_screen&&(paused||proxy||warp_locked));badge->add_theme_color_override("font_color",paused?Color::html(lunar_palette::cream):proxy?color:Color(.95f,.72f,.24f));
        badge->set_text(app->tr_text(paused?(proxy?"已暂停 · AI 代理已启用 · 按 P 继续":"已暂停 · 按 P 或 ▶ 继续"):proxy?"AI 代理 · 本船自动控制":"高倍加速 · 操控锁定（降回 ≤10× 恢复）"));
    }
    if(auto* button=flight_ui::object<Button>(app,"flight_ai_proxy_control")){
        const auto caption=app->tr_text(proxy?"AI 代理：开":"AI 代理：关");if(button->get_text()!=caption)button->set_text(caption);
        button->add_theme_color_override("font_color",proxy?Color(.35f,.95f,.5f):Color(1,1,1));
        button->set_disabled(warp_locked||(missile?!flag(*missile,"linkConnected"):ship->faction!="friendly"||ship->crashed));
    }
    if(auto* tasks=Object::cast_to<MenuButton>(app->screen->find_child("FlightAITasks",true,false)))tasks->set_disabled(warp_locked);
}
}
