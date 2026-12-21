#pragma once
#include "lunar_palette.hpp"
#include "godot/app.hpp"
#include "compact_numbers.hpp"
#include <cstring>
#include "core/projectiles.hpp"
#include <godot_cpp/classes/panel.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/progress_bar.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace godot::flight_ui {
using namespace moonflight;
inline String s(const std::string& value){return String::utf8(value.c_str());}
inline std::string raw(const String& value){return value.utf8().get_data();}
inline String num(double value,int digits=1){return s(compact_number(value,digits));}
inline std::string bare(std::string id){for(auto prefix:{"ship:","missile:","projectile:"})if(id.rfind(prefix,0)==0)return id.substr(std::strlen(prefix));return id;}
inline String reason(MoonFlightApp* app,const std::string& value){
    static const std::map<std::string,std::string> names={
        {"Own hull blocks gun","本舰结构遮挡炮口 · 暂停射击"},{"Own hull blocks laser; shutter closed","本舰结构遮挡光口 · 快门已关闭"},{"Firing","正在射击"},{"Friendly hull blocks laser","友军船体遮挡激光射界"},{"Friendly hull blocks gun","友军船体遮挡弹道"},{"Friendly interceptor blocks laser","友军拦截器遮挡激光射界"},
        {"Ready","已就绪"},{"No valid tracking-radar lock","未获得有效的跟踪雷达锁定"},{"No communication antenna","未安装通信天线"},{"Communication disabled","通信已关闭"},{"Insufficient radio power","通信供电不足"},{"Radio online","无线电在线"},{"Command link connected","通信链路已连接"},{"No reachable command node: signal below threshold or planet occlusion","通信断联 · 信号不足或天体遮挡"},
        {"No infrared optical module installed","无信号 · 未安装红外光学模块"},{"No powered infrared camera and radar target","无信号 · 需要供电镜头和雷达目标"},{"Infrared lens disabled or failed","无信号 · 镜头停用或故障"},{"Infrared control or power unavailable","无信号 · 控制或供电不可用"},{"Infrared target occluded by planet","无信号 · 目标被星球遮挡"},{"Lock an enemy or incoming projectile target","无信号 · 请锁定敌方目标"},{"Target outside infrared mechanical traverse","无信号 · 目标超出镜头射界"},{"Infrared lens slewing","红外镜头正在转向"},{"Target infrared radiation below detection floor","无信号 · 目标热辐射低于阈值"},{"Infrared image acquired","红外成像在线"}
    };auto found=names.find(value);return app->tr_text(found==names.end()?value:found->second);
}
template<class T> T* object(MoonFlightApp* app,const String& key){if(!app->has_meta(key))return nullptr;auto* result=Object::cast_to<T>(app->get_meta(key).get_validated_object());return result&&app->screen&&app->screen->is_ancestor_of(result)?result:nullptr;}
inline void caption(MoonFlightApp* app,const String& key,const String& value){if(auto* l=object<Label>(app,key))if(l->get_text()!=value)l->set_text(value);}
// Read the active panel colors when constructing a page or updating a label.
// The player can change the palette without unloading the extension.
inline Color hull(){return lunar_palette::color(lunar_palette::panel_glass);}
inline Color rim(){return lunar_palette::color(lunar_palette::edge);}
inline Color silver(){return lunar_palette::color(lunar_palette::text);}
inline Color secondary(){return lunar_palette::color(lunar_palette::muted);}
inline Color ice(){return lunar_palette::color(lunar_palette::bone);}
inline Color gold(){return lunar_palette::color(lunar_palette::cream);}
inline Color budget_warning(){return lunar_palette::second_sun()?lunar_palette::color("#aa2321"):Color(1,.28,.28);}

inline Ref<StyleBoxFlat> style(Color fill, Color border=rim(), int radius=8){
    Ref<StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(fill);
    box->set_border_color(border);
    box->set_border_width_all(1);
    box->set_corner_radius_all(radius);
    box->set_content_margin_all(5);
    return box;
}
inline void button_style(Button* button, int font=11, int radius=8){
    button->add_theme_font_size_override("font_size",font);
    button->add_theme_color_override("font_color",silver());
    button->add_theme_color_override("font_hover_color",ice());
    button->add_theme_color_override("font_pressed_color",Color::html(lunar_palette::text_bright));
    button->add_theme_color_override("font_disabled_color",Color::html(lunar_palette::subdued));
    button->add_theme_stylebox_override("normal",style(Color::html(lunar_palette::surface),rim(),radius));
    button->add_theme_stylebox_override("hover",style(Color::html(lunar_palette::hover),ice(),radius));
    auto active=style(Color::html(lunar_palette::selected),gold(),radius);
    button->add_theme_stylebox_override("pressed",active);
    button->add_theme_stylebox_override("hover_pressed",active);
    button->add_theme_stylebox_override("disabled",style(Color::html(lunar_palette::disabled),Color::html(lunar_palette::edge_soft),radius));
    if(lunar_palette::second_sun()){
        button->add_theme_color_override("font_hover_pressed_color",silver());
        // A flat MenuButton would put dark ink directly on the star field.
        button->set_flat(false);
    }
    button->set_clip_text(true);
}
inline Button* action(MoonFlightApp* app,Control* parent,const String& title,const String& command,Vector2 minimum={0,31},int font=11){auto* b=app->button(parent,title,command,minimum);b->set_meta("flight_command",command);button_style(b,font);return b;}
inline Label* label(MoonFlightApp* app,Control* parent,const String& title,int font=11,const String& key=""){
    auto* l=app->label(parent,title,font);
    l->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    l->set_autowrap_mode(Object::cast_to<HBoxContainer>(parent)?TextServer::AUTOWRAP_OFF:TextServer::AUTOWRAP_WORD_SMART);
    l->add_theme_color_override("font_color",font>=14?silver():font>=11?Color::html(lunar_palette::text):secondary());
    if(!key.is_empty())app->set_meta(key,l);
    return l;
}
inline OptionButton* option(MoonFlightApp* app,Control* parent,const String& key){auto* o=app->option(parent,key);o->set_meta("flight_option",key);o->set_fit_to_longest_item(false);o->set_custom_minimum_size({0,34});o->set_h_size_flags(Control::SIZE_EXPAND_FILL);button_style(o,11,5);return o;}
Control* panel(MoonFlightApp* app,Control* parent,Vector2 position,Vector2 size,Color fill=hull(),int radius=13);
inline VBoxContainer* column(MoonFlightApp* app,Control* parent,Vector2 position,Vector2 size,int separation=7){auto* c=memnew(VBoxContainer);parent->add_child(c);app->place(c,position,size);c->add_theme_constant_override("separation",separation);return c;}
inline VBoxContainer* scrolling(MoonFlightApp* app,Control* parent,Vector2 position,Vector2 size){auto* scroll=memnew(ScrollContainer);parent->add_child(scroll);app->place(scroll,position,size);scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);auto* col=memnew(VBoxContainer);scroll->add_child(col);col->set_h_size_flags(Control::SIZE_EXPAND_FILL);col->add_theme_constant_override("separation",7);return col;}
inline HBoxContainer* row(Control* parent,int separation=6){auto* r=memnew(HBoxContainer);parent->add_child(r);r->add_theme_constant_override("separation",separation);return r;}
inline Json* part(MoonFlightApp* app,const std::string& id){if(auto* ship=app->sim->player())for(auto& p:ship->parts)if(text(p,"id")==id)return &p;return nullptr;}
inline Json* launcher(MoonFlightApp* app){return part(app,raw(app->get_meta("flight_launcher_id",String())));}
inline Json* projectile(MoonFlightApp* app){auto id=raw(app->get_meta("flight_projectile_id",String()));for(auto& p:app->sim->projectiles)if(text(p,"id")==id&&selectable_projectile(p))return &p;return nullptr;}
inline void remember_ids(MoonFlightApp* app,const String& key,const Json& ids){app->set_meta(key,s(ids.dump()));}
inline Json ids(MoonFlightApp* app,const String& key){return Json::parse(raw(app->get_meta(key,String("[]"))));}
inline bool active(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
inline bool weapon(const Json& definition){return definition.contains("weaponId")||definition.contains("laserId")||definition.contains("gunId");}
}
