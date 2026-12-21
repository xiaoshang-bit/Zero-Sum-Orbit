#include "lunar_palette.hpp"
#include "lunar_ui.hpp"
#include "godot/app.hpp"
#include "lunar_slots.hpp"
#include "key_bindings.hpp"
#include "core/systems.hpp"
#include <godot_cpp/classes/accept_dialog.hpp>
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/margin_container.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/panel_container.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/theme.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/classes/time.hpp>
#include <array>
#include <tuple>

using namespace moonflight;
namespace godot {
namespace {
String s(const std::string& value) { return String::utf8(value.c_str()); }
std::string bytes(const String& value) { return value.utf8().get_data(); }
const char* draft_key = "settings_draft_json";

Json defaults() {
    return {{"showOrbit",true},{"showKkvOrbits",true},{"showApsides",true},{"showSoi",true},
        {"simplePlumes",false},{"enhancedFusionPlumes",false},{"showShadows",true},{"showParticles",true},
        {"showTelemetry",true},{"showPerformance",false},{"showPartBoxes",false},
        {"infiniteFuel",false},{"infiniteElectricity",false},{"indestructible",false},
        {"neverOverheat",false},{"uiStyle","tranquility"},{"graphicsPreset","high"},{"celestialEffects","high"},
        {"materialDetail","high"},{"patternScale",.5},
        {"materialReflection","normal"},{"renderScale",1.0},{"textureQuality","auto"},
        {"webgpuNormals",false},{"language","zh-CN"},{"currency","CNY"},
        {"lengthUnit","auto"},{"speedUnit","auto"},{"temperatureUnit","K"},
        {"aiDifficulty","normal"},{"maxFPS",120},{"armorSounds",true},{"armorSoundVolume",.75},
        {"musicEnabled",true},{"musicVolume",.5},{"keyBindings",default_key_bindings_json()}};
}
Json read_draft(MoonFlightApp* app) {
    auto result=defaults();result.merge_patch(app->preferences);
    if(!result.contains("keyBindings")||!result["keyBindings"].is_object()){
        result["keyBindings"]=default_key_bindings_json();
    }else{
        auto merged=default_key_bindings_json();
        merged.merge_patch(result["keyBindings"]);
        result["keyBindings"]=std::move(merged);
    }
    for(const char* key:{"friendlyAiDifficulty","enemyAiDifficulty"})
        if(!result.contains(key))result[key]=text(result,"aiDifficulty","normal");
    if(app->has_meta(draft_key)) {
        String serialized=app->get_meta(draft_key);
        auto parsed=Json::parse(bytes(serialized),nullptr,false);
        if(parsed.is_object()){
            Json kb=result["keyBindings"];
            result.merge_patch(parsed);
            if(parsed.contains("keyBindings")&&parsed["keyBindings"].is_object()){
                kb.merge_patch(parsed["keyBindings"]);
                result["keyBindings"]=std::move(kb);
            }
        }
    }
    if(text(result,"uiStyle")!="second_sun")result["uiStyle"]="tranquility";
    result["enhancedFusionPlumes"]=flag(result,"enhancedFusionPlumes",false);
    return result;
}
void write_draft(MoonFlightApp* app,const Json& draft) { app->set_meta(draft_key,s(draft.dump())); }
Ref<StyleBoxFlat> box(const char* fill,const char* border,int radius=6,int width=1,int padding=12) {
    Ref<StyleBoxFlat> value;value.instantiate();value->set_bg_color(Color::html(fill));
    value->set_border_color(Color::html(border));value->set_border_width_all(width);
    value->set_corner_radius_all(radius);value->set_content_margin_all(padding);return value;
}
void style_button(Button* button,bool primary=false) {
    button->set_focus_mode(Control::FOCUS_ALL);
    button->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    button->add_theme_font_size_override("font_size",14);
    button->add_theme_color_override("font_color",Color::html(lunar_palette::text));
    button->add_theme_stylebox_override("normal",box(primary?lunar_palette::edge_soft:lunar_palette::surface,primary?lunar_palette::cream:lunar_palette::edge,7,1,6));
    button->add_theme_stylebox_override("hover",box(lunar_palette::selected,lunar_palette::edge_hover,7,1,6));
    button->add_theme_stylebox_override("pressed",box(lunar_palette::surface,lunar_palette::muted,7,1,6));
    button->add_theme_stylebox_override("focus",box("#00000000",lunar_palette::cream,7,2,6));
    button->add_theme_stylebox_override("disabled",box(lunar_palette::panel,lunar_palette::edge_soft,7,1,6));
    button->add_theme_color_override("font_disabled_color",Color::html(lunar_palette::subdued));
    if(primary && lunar_palette::second_sun()){
        button->add_theme_stylebox_override("normal",box(lunar_palette::selected,"#ffffff",12,2,6));
        button->add_theme_stylebox_override("hover",box("#d54d3d","#ffffff",12,2,6));
        button->add_theme_stylebox_override("pressed",box("#ae382e","#ffffff",12,2,6));
        for(auto state:{"font_color","font_hover_color","font_pressed_color","font_focus_color"})
            button->add_theme_color_override(state,Color(1,1,1));
    }
}
Label* paragraph(MoonFlightApp* app,Control* parent,const std::string& value,int font=14,const char* color=lunar_palette::muted) {
    auto* item=app->label(parent,s(value),font);
    item->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    item->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    item->add_theme_color_override("font_color",Color::html(color));
    item->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);return item;
}
void gap(Control* parent,int pixels) {
    auto* spacer=memnew(Control);spacer->set_custom_minimum_size({0,float(pixels)});parent->add_child(spacer);
}
Label* heading(MoonFlightApp* app,Control* parent,const std::string& value) {
    auto* item=paragraph(app,parent,value,20,lunar_palette::text);item->set_custom_minimum_size({0,28});return item;
}
VBoxContainer* card(Control* parent,bool graphics=false) {
    auto* surface=memnew(PanelContainer);parent->add_child(surface);
    surface->set_h_size_flags(Control::SIZE_EXPAND_FILL);if(graphics)surface->set_custom_minimum_size({0,423});
    surface->set_v_size_flags(Control::SIZE_FILL);
    surface->add_theme_stylebox_override("panel",box(lunar_palette::second_sun()?lunar_palette::panel:"#1b1b1af8",lunar_palette::edge,10,1,graphics?16:24));
    auto* content=memnew(VBoxContainer);surface->add_child(content);content->add_theme_constant_override("separation",12);
    content->set_h_size_flags(Control::SIZE_EXPAND_FILL);return content;
}
Button* command(MoonFlightApp* app,Control* parent,const std::string& label,const char* action,Vector2 minimum={0,40}) {
    auto* item=app->button(parent,s(label),action,minimum);style_button(item);item->set_name(String(action));return item;
}
HBoxContainer* actions(Control* parent) {
    auto* row=memnew(HBoxContainer);parent->add_child(row);row->add_theme_constant_override("separation",8);return row;
}
struct Choice { const char* value;const char* title; };
using Choices=std::vector<Choice>;
const std::map<std::string,Choices>& choice_fields() {
    static const std::map<std::string,Choices> fields={
        {"armorSoundVolume",{{"0","静音"},{"0.25","25%"},{"0.5","50%"},{"0.75","75% · 推荐"},{"1","100%"}}},
        {"musicVolume",{{"0","静音"},{"0.25","25%"},{"0.5","50%"},{"0.75","75%"},{"1","100%"}}},
        {"friendlyAiDifficulty",{{"easy","简单"},{"normal","标准"},{"hard","困难"},{"extreme","极限"}}},
        {"enemyAiDifficulty",{{"easy","简单"},{"normal","标准"},{"hard","困难"},{"extreme","极限"}}},
        {"currency",{{"CNY","CNY · 人民币"},{"USD","USD · 美元"},{"EUR","EUR · 欧元"},{"RUB","RUB · 卢布"}}},
        {"lengthUnit",{{"auto","自动"},{"m","m"},{"cm","cm"},{"mm","mm"},{"km","km"}}},
        {"speedUnit",{{"auto","自动"},{"m/s","m/s"},{"km/s","km/s"},{"km/h","km/h"}}},
        {"temperatureUnit",{{"K","K"},{"°C","°C"},{"°F","°F"}}},
        {"language",{{"zh-CN","简体中文"},{"en","English"},{"ru","Русский"}}},
        {"uiStyle",{{"tranquility","静海协议（TRANQUILITY PROTOCOL）"},{"second_sun","第二太阳（SECOND SUN）"}}},
        {"graphicsPreset",{{"low","流畅 · 低画质"},{"medium","均衡 · 中画质"},{"high","精细 · 高画质（推荐）"},{"ultra","极高 · 全效果"},{"custom","自定义"}}},
        {"celestialEffects",{{"off","关闭 · 静态星球"},{"standard","标准 · 适度动态"},{"high","精细 · 完整云层与日冕动效"}}},
        {"materialDetail",{{"low","节省 · 远景与低配置"},{"standard","标准 · 平衡细节与性能"},{"high","精细 · 推荐"},{"ultra","极细 · 放大观察表面"}}},
        {"patternScale",{{"0.125","很疏 · 大图案"},{"0.25","疏 · 容易辨认"},{"0.5","标准"},{"1","密 · 小图案"},{"2","很密 · 细纹理"}}},
        {"materialReflection",{{"soft","柔和 · 表面更粗糙"},{"normal","按零件材质"},{"strong","明显 · 表面更光滑"}}},
        {"renderScale",{{"0.75","流畅 · 降低渲染精度"},{"1","屏幕原生 · 推荐"},{"1.25","更清晰 · 增加渲染精度"}}},
        {"textureQuality",{{"auto","自动 · 随地图缩放调整"},{"low","节省 · 低配置"},{"high","精细 · 近景材质"},{"5x","超清 · 增强程序细节"}}},
        {"maxFPS",{{"60","60 FPS"},{"100","100 FPS"},{"120","120 FPS"},{"144","144 FPS"},{"165","165 FPS"},{"240","240 FPS"}}}
    };return fields;
}
// Each option previews its own colors, independent of the currently applied theme.
Ref<ImageTexture> style_swatch(bool sun) {
    const auto palette=lunar_palette::scheme(sun);
    const char* colors[]={sun?palette.edge:palette.field,palette.selected,
                          sun?palette.surface:palette.subdued,sun?palette.panel:palette.text};
    auto image=Image::create_empty(44,14,false,Image::FORMAT_RGBA8);
    for(int i=0;i<4;++i)image->fill_rect(Rect2i(i*11,0,11,14),Color::html(colors[i]));
    return ImageTexture::create_from_image(image);
}
OptionButton* select(MoonFlightApp* app,Control* parent,const Json& draft,const std::string& title,const std::string& key,float available) {
    auto* row=memnew(HBoxContainer);parent->add_child(row);row->add_theme_constant_override("separation",16);
    row->set_custom_minimum_size({0,40});
    bool narrow=available<(key=="uiStyle"?540:390);
    if(narrow) { parent->remove_child(row);memdelete(row);row=nullptr;paragraph(app,parent,title,14,lunar_palette::text); }
    else { auto* caption=paragraph(app,row,title,14,lunar_palette::text);caption->set_h_size_flags(Control::SIZE_FILL);caption->set_custom_minimum_size({150,40});caption->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER); }
    auto* item=app->option(row?static_cast<Control*>(row):parent,"settings/"+s(key));
    item->set_name("Setting_"+s(key));style_button(item);item->set_custom_minimum_size({std::max(100.f,std::min(484.f,available-(narrow?0.f:166.f))),40});
    item->add_theme_stylebox_override("normal",box(lunar_palette::field,lunar_palette::edge,6,1,8));
    const auto& values=choice_fields().at(key);
    for(size_t i=0;i<values.size();++i) {
        if(key=="uiStyle")
            item->add_icon_item(style_swatch(std::string(values[i].value)=="second_sun"),s(values[i].title));
        else item->add_item(app->tr_text(values[i].title));
        bool selected=(key=="patternScale"||key=="renderScale"||key=="maxFPS"||key=="armorSoundVolume"||key=="musicVolume")
            ? std::abs(number(draft,key)-std::stod(values[i].value))<1e-6
            : text(draft,key)==values[i].value;
        if(selected)item->select(int(i));
    }
    return item;
}
Ref<ImageTexture> check_icon(bool selected,bool disabled){
    auto image=Image::create_empty(22,22,false,Image::FORMAT_RGBA8);image->fill(Color(0,0,0,0));
    const bool sun=lunar_palette::second_sun();
    const Color fill=sun?Color::html(selected?(disabled?lunar_palette::subdued:lunar_palette::edge):lunar_palette::field):
        (selected?(disabled?Color(.36,.36,.34):Color(.61,.59,.54)):Color(.08,.08,.075));
    const Color border=sun?Color::html(disabled?lunar_palette::subdued:lunar_palette::edge):
        (disabled?Color(.60,.59,.56):Color(.90,.88,.83));
    image->fill_rect(Rect2i(2,2,18,18),border);
    image->fill_rect(Rect2i(4,4,14,14),fill);
    if(selected)for(int y=5;y<=16;++y)for(int x=5;x<=17;++x)if((x<=10&&std::abs(y-(x+3))<=1)||(x>=9&&std::abs(y-(23-x))<=1))image->set_pixel(x,y,disabled?Color(.78,.77,.74):Color(.99,.98,.95));
    return ImageTexture::create_from_image(image);
}
CheckBox* check(MoonFlightApp* app,Control* parent,const Json& draft,const std::string& title,const std::string& key) {
    auto* item=memnew(CheckBox);parent->add_child(item);Ref<StyleBoxFlat> empty;empty.instantiate();empty->set_bg_color(Color(0,0,0,0));empty->set_content_margin_all(0);for(auto state:{"normal","hover","pressed","hover_pressed","disabled"})item->add_theme_stylebox_override(state,empty);item->set_text(app->tr_text(title));item->set_name("Setting_"+s(key));
    item->set_custom_minimum_size({0,34});item->add_theme_font_size_override("font_size",14);
    item->add_theme_constant_override("h_separation",10);for(bool selected:{false,true})for(bool disabled:{false,true})item->add_theme_icon_override(String(selected?"checked":"unchecked")+(disabled?"_disabled":""),check_icon(selected,disabled));
    auto focus=box("#00000000",lunar_palette::cream,4);item->add_theme_stylebox_override("focus",focus);
    item->add_theme_color_override("font_disabled_color",lunar_palette::second_sun()?Color::html(lunar_palette::muted):Color(.65,.64,.61));
    item->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    item->add_theme_color_override("font_color",Color::html(lunar_palette::text));item->set_focus_mode(Control::FOCUS_ALL);
    item->set_pressed_no_signal(flag(draft,key));
    item->connect("toggled",callable_mp(app,&MoonFlightApp::settings_toggle).bind(s(key)));return item;
}
void directory_field(MoonFlightApp* app,Control* parent,bool blueprint) {
    paragraph(app,parent,"游戏本体保存目录",14,lunar_palette::text);auto* field=memnew(LineEdit);parent->add_child(field);field->set_name(blueprint?"Setting_blueprintAddress":"Setting_savegameAddress");
    field->set_custom_minimum_size({0,40});field->set_text(lunar_directory(blueprint));
    field->set_editable(false);field->add_theme_font_size_override("font_size",14);
    field->add_theme_stylebox_override("normal",box(lunar_palette::field,lunar_palette::edge,6,1,8));
    field->add_theme_color_override("font_color",Color::html(lunar_palette::text_bright));
}
void write_json(const String& path,const Json& value) {
    auto file=FileAccess::open(path,FileAccess::WRITE);if(file.is_null())throw std::runtime_error("无法保存文件："+bytes(path));file->store_string(s(value.dump(2)));
}
void feedback(MoonFlightApp* app,const std::string& message) {
    const String localized=message.empty()?String():app->tr_text(message);
    app->set_meta("settings_feedback",localized);app->show_message(localized);
    if(app->has_meta("settings_feedback_label")) {
        Variant value=app->get_meta("settings_feedback_label");
        if(auto* label=Object::cast_to<Label>(value.get_validated_object()))label->set_text(localized);
    }
}
void report_description_changed(MoonFlightApp* app,TextEdit* input){app->set_meta("report_description",input->get_text().substr(0,4000));}
void report_dialog_action(String action,MoonFlightApp* app){if(action=="export")app->action("settings_export_diagnostics");}
}

void MoonFlightApp::build_settings() {
    const auto values=read_draft(this);write_draft(this,values);
    const auto size=get_size();const bool compact=size.y<720;
    const float header_h=compact?60.f:72.f,tabs_h=compact?60.f:80.f,footer_h=65;
    const float pad=std::clamp(size.x*.03f,20.f,74.f);
    auto* background=panel(screen,{0,0},size);background->add_theme_stylebox_override("panel",box(lunar_palette::background,lunar_palette::background,0,0,0));background->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    auto* head=panel(screen,{0,0},{size.x,header_h});head->add_theme_stylebox_override("panel",box(lunar_palette::panel,lunar_palette::edge_soft,0,0,0));
    auto* title=label(head,s("设置"),compact?24:28);place(title,{pad,0},{110,header_h});title->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    auto* code=label(head,"SYSTEM   /   CONFIGURATION",11);place(code,{pad+118,0},{size.x-pad-300,header_h});code->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);code->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
    const float back_h=compact?40.f:48.f,back_y=compact?10.f:12.f;
    auto* back=command(this,head,"返回","settings_back",{110,back_h});place(back,{size.x-135,back_y},{110,back_h});
    if(lunar_palette::second_sun())style_button(back,true);
    back->add_theme_font_size_override("font_size",compact?15:17);
    std::string active=bytes(String(get_meta("settings_tab",String("basic"))));
    const std::array<std::pair<const char*,const char*>,6> tabs={{{"basic","基础设置"},{"game","游戏"},{"language","语言"},{"graphics","画面与画质"},{"controls","键盘操作"},{"sound","声音"}}};
    for(size_t i=0;i<tabs.size();++i) {
        auto* tab=command(this,screen,tabs[i].second,("settings_tab:"+std::string(tabs[i].first)).c_str());
        tab->set_name("SettingsTab_"+String(tabs[i].first));place(tab,{size.x*float(i)/tabs.size(),header_h},{size.x/tabs.size(),tabs_h});
        tab->add_theme_font_size_override("font_size",int(std::clamp(size.x*.013f,15.f,20.f)));
        auto normal=box(active==tabs[i].first?lunar_palette::surface:lunar_palette::panel,lunar_palette::edge,0,0,0);
        if(active==tabs[i].first)normal->set_bg_color(Color::html(lunar_palette::selected));
        tab->add_theme_stylebox_override("normal",normal);tab->set_toggle_mode(true);tab->set_pressed_no_signal(active==tabs[i].first);
        tab->add_theme_stylebox_override("pressed",normal);
        Ref<StyleBoxFlat> hover=normal->duplicate();hover->set_bg_color(Color::html(active==tabs[i].first?lunar_palette::selected:lunar_palette::hover));
        tab->add_theme_stylebox_override("hover",hover);tab->add_theme_stylebox_override("hover_pressed",hover);
        tab->add_theme_stylebox_override("focus",box("#00000000",lunar_palette::cream,0,2,0));
        tab->add_theme_stylebox_override("disabled",box(lunar_palette::panel,lunar_palette::edge_soft,0,1,0));
    }
    auto* scroll=memnew(ScrollContainer);screen->add_child(scroll);scroll->set_name("SettingsContent");
    place(scroll,{0,header_h+tabs_h},{size.x,std::max(80.f,size.y-header_h-tabs_h-footer_h)});
    scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    auto* margin=memnew(MarginContainer);scroll->add_child(margin);margin->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    for(auto side:{"margin_left","margin_right"})margin->add_theme_constant_override(side,int(pad));
    margin->add_theme_constant_override("margin_top",24);margin->add_theme_constant_override("margin_bottom",26);
    auto* content=memnew(VBoxContainer);margin->add_child(content);content->set_h_size_flags(Control::SIZE_EXPAND_FILL);content->add_theme_constant_override("separation",6);
    const float width=size.x-2*pad;
    if(active=="graphics") {
        auto* top=actions(content);auto* caption=heading(this,top,"画面与画质设置");caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);
        command(this,top,"切换全屏","settings_fullscreen",{84,30});command(this,top,"恢复画面默认","settings_reset_graphics",{110,30});
        select(this,content,values,"UI 风格","uiStyle",width);
        select(this,content,values,"画质预设","graphicsPreset",width);
        auto* grid=memnew(GridContainer);content->add_child(grid);grid->set_columns(width>720?2:1);grid->add_theme_constant_override("h_separation",16);grid->add_theme_constant_override("v_separation",16);
        const float card_width=(width-(grid->get_columns()==2?16:0))/grid->get_columns()-32;
        auto* material=card(grid,true);heading(this,material,"飞船程序材质");
        paragraph(this,material,"颜色、凹凸、糙度高光由程序生成，随真实太阳方向与行星遮挡变化。",12);
        select(this,material,values,"程序材质细节","materialDetail",card_width);
        select(this,material,values,"程序图案密度","patternScale",card_width);
        select(this,material,values,"表面糙度高光","materialReflection",card_width);
        auto* gpu=check(this,material,values,"开发者程序材质 · GPU 逐像素渲染","webgpuNormals");
        gpu->set_disabled(true);gpu->set_pressed_no_signal(true);gpu->set_tooltip_text(tr_text("开发者材质按当前画面像素计算，放大时重新求值。"));
        paragraph(this,material,"开发者程序材质随缩放实时计算；图片转程序材质保留有限的原图细节。",12);
        paragraph(this,material,"细节决定程序图案与凹凸的计算精度；密度决定图案大小。糙度高光只调整外观。",12);
        auto* effects=card(grid,true);heading(this,effects,"画面清晰度与效果");
        select(this,effects,values,"画面清晰度","renderScale",card_width);
        select(this,effects,values,"星体表面细节","textureQuality",card_width);
        select(this,effects,values,"星球大气与动态效果","celestialEffects",card_width);
        check(this,effects,values,"太阳光照、零件阴影与高光","showShadows");
        check(this,effects,values,"简化尾焰效果 · 保留主发动机和 RCS 喷流","simplePlumes");
        check(this,effects,values,"聚变喷流增强显示","enhancedFusionPlumes");
        paragraph(this,effects,"关闭时接近肉眼所见。开启科学增强后，微弱的喷流更清晰。两种模式的推力和燃耗相同。",12);
        check(this,effects,values,"尾焰粒子、碎屑与灼烧效果","showParticles");
        check(this,effects,values,"交互时显示碰撞轮廓与质心","showPartBoxes");
        paragraph(this,effects,"流畅模式降低画面采样；建造界面保持清晰显示，视角缩放不改变实际零件尺寸。",12);
    } else if(active=="controls") {
        auto* top=actions(content);auto* caption=heading(this,top,"键盘操作设置");caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);
        command(this,top,"恢复默认按键","settings_reset_controls",{120,30});
        paragraph(this,content,"点击右侧按键按钮后按下新键即可重新绑定（按 Esc 取消），点击下方「应用设置」保存生效。",12);
        const std::string listening=bytes(String(get_meta("settings_rebind_action",String())));
        auto* grid=memnew(GridContainer);content->add_child(grid);grid->set_columns(width>760?2:1);grid->add_theme_constant_override("h_separation",16);grid->add_theme_constant_override("v_separation",16);
        auto* propulsion=card(grid);heading(this,propulsion,"飞船推进与姿态");
        auto* system_card=card(grid);heading(this,system_card,"视角、地图与系统");
        for(const auto& spec:default_key_bindings()) {
            auto* host=std::string(spec.group)=="propulsion"?propulsion:system_card;
            auto* row=memnew(HBoxContainer);host->add_child(row);row->add_theme_constant_override("separation",12);row->set_custom_minimum_size({0,36});
            auto* name=paragraph(this,row,spec.label,14,lunar_palette::text);name->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
            const bool active_listen=listening==spec.id;
            const Key current=bound_key(values,spec.id);
            const String cap=active_listen?tr_text("请按下新按键（Esc 取消）"):(current==KEY_NONE?tr_text("未绑定"):key_display_name(current));
            auto* btn=button(row,cap,"settings_rebind:"+s(spec.id),{156,34});
            btn->set_name("SettingKey_"+s(spec.id));
            style_button(btn,active_listen);
            btn->set_text(cap);
        }
        paragraph(this,content,"鼠标与固定交互：滚轮缩放视角、拖拽平移地图/飞船视角、地图点击轨道创建机动节点、拖动拉杆调整 Δv、Esc 收起节点或返回。",12);
    } else if(active=="language") {
        heading(this,content,"界面语言");
        select(this,content,values,"币种","currency",width);select(this,content,values,"长度单位","lengthUnit",width);
        select(this,content,values,"速度单位","speedUnit",width);select(this,content,values,"温度单位","temperatureUnit",width);
        paragraph(this,content,"固定游戏换算：1 USD = 7 CNY = 0.9 EUR = 90 RUB。物理、蓝图和存档保留原始单位。",12);
        select(this,content,values,"语言","language",width);
        paragraph(this,content,"中文、英文、俄文界面。应用设置后生效。",12);
    } else if(active=="sound") {
        heading(this,content,"音效");
        check(this,content,values,"启用界面与战斗音效","armorSounds");
        select(this,content,values,"音效音量","armorSoundVolume",width);
        heading(this,content,"音乐");
        check(this,content,values,"启用背景音乐","musicEnabled");
        select(this,content,values,"音乐音量","musicVolume",width);
        paragraph(this,content,"当前版本暂无背景音乐。",12);
    } else if(active=="game") {
        heading(this,content,"AI 难度");
        select(this,content,values,"友军 AI 强度","friendlyAiDifficulty",width);
        select(this,content,values,"敌军 AI 强度","enemyAiDifficulty",width);
        heading(this,content,"飞行选项");
        check(this,content,values,"地图显示轨道线","showOrbit");check(this,content,values,"地图显示星球引力范围（灰色实线）","showSoi");check(this,content,values,"KKV 轨道可视化 · 仅显示前方轨道","showKkvOrbits");
        check(this,content,values,"地图显示 AP / PE 标记","showApsides");check(this,content,values,"显示右上角遥测","showTelemetry");
        check(this,content,values,"显示帧数、内存、CPU、GPU与分辨率","showPerformance");
        paragraph(this,content,"右上角红色小字。CPU 显示物理与绘制准备耗时，内存为游戏进程私有内存；GPU 显示显卡名称。",12);
        select(this,content,values,"飞行帧率上限","maxFPS",width);
        heading(this,content,"作弊选项");
        check(this,content,values,"无限燃料（仍需匹配油箱）","infiniteFuel");check(this,content,values,"无限电量","infiniteElectricity");
        check(this,content,values,"零件不损坏","indestructible");check(this,content,values,"永不过热","neverOverheat");
        paragraph(this,content,"应用于友军飞船；坠入地球大气仍会烧毁，任何作弊都不能免除。",12);
        paragraph(this,content,"轨道与近远点只出现在地图。飞船视角专注姿态与喷气。手动点火、RCS 操作会限制实际时间倍率。",12);
    } else {
        auto* grid=memnew(GridContainer);content->add_child(grid);grid->set_columns(width>720?2:1);
        grid->add_theme_constant_override("h_separation",22);grid->add_theme_constant_override("v_separation",22);
        auto* session=card(grid);heading(this,session,"当前游戏");paragraph(this,session,"打开设置会暂停当前飞行，返回后保留原有状态。");
        command(this,session,"返回主菜单","settings_home");
        command(this,session,"重新开始","settings_restart")->set_disabled(!started);
        command(this,session,"制作蓝图","settings_edit_blueprint");
        auto* blueprint=card(grid);heading(this,blueprint,"蓝图档案");
        directory_field(this,blueprint,true);
        paragraph(this,blueprint,"为当前蓝图命名，选择一个蓝图槽位保存。",12);
        command(this,blueprint,"保存当前蓝图","save_blueprint");
        auto* saves=card(grid);heading(this,saves,"飞行存档");
        directory_field(this,saves,false);
        paragraph(this,saves,"为当前飞行命名，选择一个存档槽位保存。覆盖已有槽位时需再次确认。",12);
        command(this,saves,"保存当前进度","save_save")->set_disabled(!started);
        auto* tools=card(grid);heading(this,tools,"运行与帮助");
        command(this,tools,"运行状态 / 报错","settings_runtime");command(this,tools,"操作与物理","settings_help");
    }
    auto* foot=panel(screen,{0,size.y-footer_h},{size.x,footer_h});foot->add_theme_stylebox_override("panel",box(lunar_palette::panel,lunar_palette::edge,0,1,0));
    auto* apply=command(this,foot,"应用设置","settings_apply",{130,42});place(apply,{size.x-152,12},{130,42});style_button(apply,true);
    auto* notice=label(foot,String(get_meta("settings_feedback",String())),13);place(notice,{26,12},{std::max(20.f,size.x-200),42});notice->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);notice->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);set_meta("settings_feedback_label",notice);
    set_meta("settings_status_position",Vector2(26,size.y-footer_h+12));set_meta("settings_status_size",Vector2(std::max(20.f,size.x-200),42));
}

bool MoonFlightApp::settings_option(int64_t index,String field) {
    if(!field.begins_with("settings/"))return false;
    const auto key=bytes(field.substr(9));auto it=choice_fields().find(key);
    if(it==choice_fields().end()||index<0||index>=int64_t(it->second.size()))return true;
    auto values=read_draft(this);auto choice=it->second[size_t(index)].value;
    if(key=="graphicsPreset") {
        values["graphicsPreset"]=choice;
        if(std::string(choice)=="low"){
            values["materialDetail"]="low";values["patternScale"]=0.5;values["materialReflection"]="soft";
            values["renderScale"]=0.75;values["textureQuality"]="low";values["celestialEffects"]="off";
            values["showShadows"]=false;values["simplePlumes"]=true;values["showParticles"]=false;
        }else if(std::string(choice)=="medium"){
            values["materialDetail"]="standard";values["patternScale"]=0.5;values["materialReflection"]="normal";
            values["renderScale"]=1.0;values["textureQuality"]="auto";values["celestialEffects"]="standard";
            values["showShadows"]=true;values["simplePlumes"]=false;values["showParticles"]=true;
        }else if(std::string(choice)=="high"){
            values["materialDetail"]="high";values["patternScale"]=0.5;values["materialReflection"]="normal";
            values["renderScale"]=1.0;values["textureQuality"]="high";values["celestialEffects"]="high";
            values["showShadows"]=true;values["simplePlumes"]=false;values["showParticles"]=true;
        }else if(std::string(choice)=="ultra"){
            values["materialDetail"]="ultra";values["patternScale"]=0.5;values["materialReflection"]="strong";
            values["renderScale"]=1.25;values["textureQuality"]="5x";values["celestialEffects"]="high";
            values["showShadows"]=true;values["simplePlumes"]=false;values["showParticles"]=true;
        }
        write_draft(this,values);feedback(this,"已切换画质预设，点击应用设置生效。");rebuild();return true;
    }
    if(key=="maxFPS")values[key]=std::stoi(choice);
    else if(key=="armorSoundVolume"||key=="musicVolume")values[key]=std::stod(choice);
    else if(key=="patternScale"||key=="renderScale")values[key]=std::stod(choice);
    else values[key]=choice;
    if(key=="materialDetail"||key=="patternScale"||key=="materialReflection"||key=="renderScale"||key=="textureQuality"||key=="celestialEffects")values["graphicsPreset"]="custom";
    write_draft(this,values);feedback(this,"");
    return true;
}
void MoonFlightApp::settings_toggle(bool enabled,String key) {
    static const std::set<std::string> allowed={"showOrbit","showKkvOrbits","showApsides","showSoi","simplePlumes","enhancedFusionPlumes","showShadows","showParticles","showTelemetry","showPerformance","showPartBoxes","infiniteFuel","infiniteElectricity","indestructible","neverOverheat","musicEnabled","armorSounds"};
    const auto k=bytes(key);
    if(!allowed.count(k))return;auto values=read_draft(this);values[k]=enabled;
    if(k=="simplePlumes"||k=="showShadows"||k=="showParticles")values["graphicsPreset"]="custom";
    write_draft(this,values);feedback(this,"");
}
bool MoonFlightApp::settings_path_selected(String path) {
    if(file_action=="save_diagnostics"){
        write_diagnostics();auto source=FileAccess::open("user://diagnostics.json",FileAccess::READ);if(source.is_null())throw std::runtime_error("诊断报告暂不可读");auto report=Json::parse(bytes(source->get_as_text()));report["userDescription"]=bytes(String(get_meta("report_description",String())).substr(0,4000));write_json(path,report);file_action=String();set_meta("report_export_path",path);show_message(s("报错报告已导出：")+path);
        if(screen)if(auto* status=Object::cast_to<Label>(screen->find_child("ReportExportStatus",true,false)))status->set_text(s("已导出：")+path);return true;
    }
    return false;
}
bool MoonFlightApp::settings_action(String value) {
    if(value=="settings_apply_render")return false;
    auto name=bytes(value);if(name.rfind("settings_",0)!=0)return false;
    auto values=read_draft(this);
    if(name.rfind("settings_tab:",0)==0) {
        auto tab=name.substr(13);if(tab=="basic"||tab=="game"||tab=="language"||tab=="graphics"||tab=="controls"||tab=="sound") {remove_meta("settings_rebind_action");set_meta("settings_tab",s(tab));rebuild();}return true;
    }
    if(name.rfind("settings_rebind:",0)==0) {
        const auto action_id=name.substr(16);
        set_meta("settings_rebind_action",s(action_id));
        feedback(this,"请按下要绑定的新按键，按 Esc 取消。");
        rebuild();return true;
    }
    if(name=="settings_reset_controls") {
        values["keyBindings"]=default_key_bindings_json();
        remove_meta("settings_rebind_action");
        write_draft(this,values);feedback(this,"键盘操作已恢复默认，点击应用生效。");rebuild();return true;
    }
    if(name=="settings_apply") {
        remove_meta("settings_rebind_action");
        const auto detail=text(values,"materialDetail","high");values["shipTextureMin"]=detail=="low"?32:detail=="ultra"?128:64;
        values["shipTextureMax"]=detail=="low"?128:detail=="standard"?256:detail=="ultra"?1024:512;
        values["shipTextureScale"]=number(values,"patternScale",.5);auto reflection=text(values,"materialReflection","normal");
        values["materialRoughnessScale"]=reflection=="soft"?1.4:reflection=="strong"?.55:1.;values["settingsVersion"]=2;values["showEffects"]=true;values["webgpuNormals"]=false;
        const bool surfaces_changed=detail!=text(preferences,"materialDetail","high")||
            number(values,"patternScale",.5)!=number(preferences,"patternScale",.5)||
            reflection!=text(preferences,"materialReflection","normal")||
            text(values,"textureQuality","auto")!=text(preferences,"textureQuality","auto")||
            text(values,"celestialEffects","high")!=text(preferences,"celestialEffects","high");
        for(const char* key:{"friendlyAiDifficulty","enemyAiDifficulty"})
            if(!catalog->weapons.at("difficulties").contains(text(values,key)))values[key]="normal";
        values["aiDifficulty"]=text(values,"enemyAiDifficulty","normal");
        preferences=values;language=s(text(values,"language","zh-CN"));
        apply_ui_style(this,text(preferences,"uiStyle","tranquility")=="second_sun");
        set_ai_difficulty(*sim,"friendly",text(values,"friendlyAiDifficulty","normal"));
        set_ai_difficulty(*sim,"enemy",text(values,"enemyAiDifficulty","normal"));
        sim->difficulty=text(values,"enemyAiDifficulty","normal");
        for(const auto* key:{"infiniteFuel","infiniteElectricity","indestructible","neverOverheat"})sim->settings[key]=flag(values,key);
        save_preferences();write_draft(this,preferences);
        if(surfaces_changed)apply_render_preferences();else apply_frame_policy();
        feedback(this,"设置已应用。");rebuild();return true;
    }
    if(name=="settings_reset_graphics") {
        const auto original=defaults();for(const auto* key:{"uiStyle","graphicsPreset","celestialEffects","materialDetail","patternScale","materialReflection","renderScale","textureQuality","simplePlumes","enhancedFusionPlumes","showShadows","showParticles","webgpuNormals","showPartBoxes"})values[key]=original.at(key);
        write_draft(this,values);feedback(this,"画面与材质选项已恢复默认，点击应用生效。");rebuild();return true;
    }
    if(name=="settings_back") {remove_meta("settings_rebind_action");remove_meta(draft_key);remove_meta("settings_feedback");String origin=get_meta("settings_origin",String("menu"));navigate(origin=="settings"?String("menu"):origin);return true;}
    if(name=="settings_home") {remove_meta("settings_rebind_action");remove_meta(draft_key);remove_meta("settings_feedback");navigate("menu");return true;}
    if(name=="settings_fullscreen") {
        auto* display=DisplayServer::get_singleton();auto mode=display->window_get_mode();
        display->window_set_mode(mode==DisplayServer::WINDOW_MODE_FULLSCREEN||mode==DisplayServer::WINDOW_MODE_EXCLUSIVE_FULLSCREEN?DisplayServer::WINDOW_MODE_WINDOWED:DisplayServer::WINDOW_MODE_FULLSCREEN);return true;
    }
    if(name=="settings_restart") {
        if(started){sim->restart(false);sim->systems_step=update_systems;started=true;paused_before_menu=false;map_view=false;camera={};remove_meta(draft_key);navigate("flight");}return true;
    }
    if(name=="settings_edit_blueprint") {remove_meta(draft_key);refitting=false;navigate("assembly");return true;}
    if(name=="settings_help") {set_meta("help_origin",String("settings"));navigate("help");return true;}
    if(name=="settings_export_diagnostics"){
        file_action="save_diagnostics";file_dialog->clear_filters();file_dialog->add_filter("*.json","JSON");file_dialog->set_file_mode(FileDialog::FILE_MODE_SAVE_FILE);file_dialog->set_current_file("moonflight-report-"+String::num_uint64(Time::get_singleton()->get_unix_time_from_system())+".json");file_dialog->popup_centered_ratio(.75f);return true;
    }
    if(name=="settings_runtime") {
        if(auto* existing=Object::cast_to<AcceptDialog>(screen->find_child("RuntimeReportDialog",true,false))){existing->popup_centered();return true;}
        write_diagnostics();auto* dialog=memnew(AcceptDialog);screen->add_child(dialog);dialog->set_title(s("运行状态 / 报错"));dialog->set_ok_button_text(s("关闭"));
        dialog->set_name("RuntimeReportDialog");dialog->set_exclusive(false);auto* export_button=dialog->add_button(s("导出报错报告"),true,"export");export_button->set_name("ReportExport");dialog->connect("custom_action",callable_mp_static(&report_dialog_action).bind(this));
        dialog->connect("confirmed",Callable(dialog,"queue_free"));dialog->connect("close_requested",Callable(dialog,"queue_free"));
        auto file=FileAccess::open("user://diagnostics.json",FileAccess::READ);String report=file.is_valid()?file->get_as_text():s("诊断报告暂不可读。");
        auto* body=memnew(VBoxContainer);dialog->add_child(body);body->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);body->set_offset(SIDE_LEFT,16);body->set_offset(SIDE_TOP,12);body->set_offset(SIDE_RIGHT,-16);body->set_offset(SIDE_BOTTOM,-60);body->add_theme_constant_override("separation",8);
        paragraph(this,body,"请描述触发步骤、预期结果和实际表现；导出报告后可将 JSON 文件交给开发者。",13);auto* description=memnew(TextEdit);body->add_child(description);description->set_name("ReportDescription");description->set_custom_minimum_size({0,90});description->set_placeholder(s("问题描述（最多 4000 字）"));description->set_text(get_meta("report_description",String()));description->connect("text_changed",callable_mp_static(&report_description_changed).bind(this,description));
        auto* display=memnew(TextEdit);body->add_child(display);display->set_name("ReportDiagnostics");display->set_editable(false);display->set_v_size_flags(Control::SIZE_EXPAND_FILL);display->set_custom_minimum_size({std::min(650.f,get_size().x-80),std::min(190.f,get_size().y-300)});display->set_text(s(runtime_probe&&runtime_probe->enabled()?"自动探针已启用。诊断报告：\n":"自动探针未启用。诊断报告：\n")+ProjectSettings::get_singleton()->globalize_path("user://diagnostics.json")+"\n\n"+report);display->add_theme_font_size_override("font_size",12);
        auto* status=paragraph(this,body,"",12);status->set_name("ReportExportStatus");
        dialog->popup_centered({std::min(900,int(get_size().x)-40),std::min(650,int(get_size().y)-40)});return true;
    }
    return false;
}
}
