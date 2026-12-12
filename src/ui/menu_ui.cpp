#include "lunar_palette.hpp"
#include "core/blueprint_design.hpp"
#include "core/view_zoom.hpp"
#include "godot/app.hpp"
#include "lunar_ui.hpp"
#include "lunar_slot_screen.hpp"
#include "lunar_slots.hpp"
#include "core/collision.hpp"
#include "core/version.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <utility>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& s){return String::utf8(s.c_str());}
std::string raw(const String& s){return s.utf8().get_data();}
Ref<StyleBoxFlat> surface(Color fill,Color border,int radius,int width=1){Ref<StyleBoxFlat> s;s.instantiate();s->set_bg_color(fill);s->set_border_color(border);s->set_border_width_all(width);s->set_corner_radius_all(radius);s->set_content_margin_all(6);s->set_content_margin(SIDE_LEFT,16);s->set_content_margin(SIDE_RIGHT,16);return s;}
void style_button(Button* b,Color fill,Color border,int radius=8){
    b->add_theme_stylebox_override("normal",surface(fill,border,radius));
    b->add_theme_stylebox_override("hover",surface(fill.lightened(.09),Color::html(lunar_palette::edge_hover),radius));
    b->add_theme_stylebox_override("pressed",surface(fill.darkened(.12),Color::html(lunar_palette::cream),radius));
    b->add_theme_stylebox_override("focus",surface(Color(0,0,0,0),Color::html(lunar_palette::cream),radius,2));
    b->set_focus_mode(Control::FOCUS_ALL);
}
int fit_menu_text(const Ref<Font>& font,const String& text,int size,float available){
    const float width=font->get_string_size(text,HORIZONTAL_ALIGNMENT_LEFT,-1,size).x;
    if(width<=available)return size;
    size=std::max(1,int(size*available/width));
    while(size>1&&font->get_string_size(text,HORIZONTAL_ALIGNMENT_LEFT,-1,size).x>available)--size;
    return size;
}
Control* card(MoonFlightApp* app,Vector2 pos,Vector2 size){
    auto* sky=app->make_canvas(app->screen,"menu");
    sky->set_self_modulate(Color(.50,.50,.50));
    sky->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    sky->set_focus_mode(Control::FOCUS_NONE);
    auto* p=app->panel(app->screen,pos,size);
    auto frame=surface(Color::html("#1b1b1aee"),Color::html(lunar_palette::edge),14);
    frame->set_shadow_size(9);frame->set_shadow_color(Color(0,0,0,.30));
    p->add_theme_stylebox_override("panel",frame);
    return p;
}
Label* text(MoonFlightApp* app,Control* parent,const String& caption,Vector2 pos,Vector2 size,int font=14){auto* l=app->label(parent,caption,font);app->place(l,pos,size);l->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);return l;}
Button* choice(MoonFlightApp* app,Control* parent,const String& title,const String& detail,const String& command,Vector2 pos,Vector2 size,bool primary=false){
    auto* b=app->button(parent,"",command,size);b->set_name("Choice_"+command);app->place(b,pos,size);
    style_button(b,Color::html(primary?lunar_palette::selected:lunar_palette::surface),Color::html(primary?lunar_palette::edge_hover:lunar_palette::edge));
    text(app,b,title,{20,14},{size.x-40,32},22);
    auto* description=text(app,b,detail,{20,55},{size.x-40,size.y-60},14);
    description->add_theme_color_override("font_color",Color::html(lunar_palette::muted));
    return b;
}
}

void MoonFlightApp::build_menu(){
    canvas=make_canvas(screen,"menu");canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);canvas->set_focus_mode(Control::FOCUS_NONE);
    const auto size=get_size();
    const bool compact=size.y<=650,can_resume=started&&sim->player()&&!sim->player()->crashed;
    const float left=std::clamp(size.x*.06f,28.f,132.f),top=compact?20.f:std::clamp(size.y*.09f,42.f,110.f);
    const float title_size=compact?60.f:std::clamp(size.y*.09f,66.f,116.f);
    auto* heading=text(this,screen,"ZERO-SUM ORBIT   /   FLIGHT SYSTEMS",{left+3,top},{360,19},12);
    heading->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
    auto* title=label(screen,u(APP_NAME),int(title_size));
    // Keep the title in the clear space to the left of the Earth illustration.
    const float available=std::max(1.f,size.x*.53f-left);
    Ref<Font> title_font=menu_title_font.is_valid()?menu_title_font:title->get_theme_font("font");
    if(ui_font.is_valid()&&title_font->get_string_size(title->get_text(),HORIZONTAL_ALIGNMENT_LEFT,-1,int(title_size)).x>available)
        title_font=ui_font;
    title->add_theme_font_override("font",title_font);
    title->add_theme_font_size_override("font_size",fit_menu_text(title_font,title->get_text(),int(title_size),available));
    place(title,{left,top+17},{available,title_size*1.38f});
    title->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    title->add_theme_color_override("font_color",Color::html(lunar_palette::text));title->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    const float credits_y=top+18+title_size*1.38f;
    auto* credits=text(this,screen,u("作者：小尚　搭建：GPT6.1"),{left+3,credits_y},{size.x-2*left,24},compact?12:14);
    credits->add_theme_color_override("font_color",Color::html(lunar_palette::muted));

    const int rows=can_resume?6:5;
    const float y=credits_y+(compact?37.f:52.f),pad=compact?8.f:12.f,gap=compact?4.f:6.f;
    const float width=std::clamp(size.x*.245f,265.f,400.f);
    const float height=std::min(compact?43.f:56.f,(size.y-y-38.f-2*pad-(rows-1)*gap)/rows);
    auto* dock=panel(screen,{left,y},{width,2*pad+rows*height+(rows-1)*gap});
    dock->set_name("MenuFlightDeck");dock->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    dock->add_theme_stylebox_override("panel",surface(Color::html("#20201fd9"),Color::html("#8c89829c"),12));
    apply_lunar_glass(dock);
    Button* first=nullptr;int index=0;
    auto add=[&](String caption,String command){
        const bool primary=index==0;
        const Vector2 bounds(width-2*pad,height);
        auto* b=button(dock,caption,command,bounds);b->set_name("Menu_"+command);
        place(b,{pad,pad+index*(height+gap)},bounds);
        style_button(b,Color::html(primary?"#44433ff0":"#262625bf"),Color::html(primary?lunar_palette::edge_hover:"#77746d75"),6);
        b->add_theme_font_size_override("font_size",fit_menu_text(b->get_theme_font("font"),b->get_text(),compact?16:19,bounds.x-66));
        b->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
        auto* serial=text(this,b,String::num_int64(++index).pad_zeros(2),{bounds.x-49,0},{32,height},12);
        serial->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);serial->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
        serial->add_theme_color_override("font_color",Color::html(primary?lunar_palette::cream:lunar_palette::subdued));
        if(primary)first=b;
    };
    if(can_resume)add(u("继续飞行"),"resume");
    add(u("开始游戏"),"start");add(u("开发者工具"),"designer");add(u("设置"),"settings");add(u("报错反馈"),"diagnostics");add(u("退出游戏"),"quit");
    auto* version=label(screen,u(APP_VERSION),14);version->set_name("ApplicationVersion");
    float version_width=std::min(550.f,size.x-48);place(version,{size.x-version_width-24,size.y-44},{version_width,24});
    version->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);version->set_tooltip_text(tr_text("当前运行构建：")+u(APP_VERSION));
    version->add_theme_color_override("font_color",Color::html(lunar_palette::text));
    version->add_theme_color_override("font_shadow_color",Color(0,0,0,.9));version->add_theme_constant_override("shadow_offset_y",1);
    if(first&&first->is_inside_tree())first->grab_focus();
}

void MoonFlightApp::refresh_save_files(){
    save_paths.clear();
    for(int i=0;i<8;++i){
        const String path=lunar_slot_path(false,i);
        if(FileAccess::file_exists(path))save_paths.push_back(raw(path));
    }
    const auto quick=lunar_quick_path();
    if(FileAccess::file_exists(quick))save_paths.push_back(raw(quick));
    std::stable_sort(save_paths.begin(),save_paths.end(),[](const auto& a,const auto& b){
        return FileAccess::get_modified_time(u(a))>FileAccess::get_modified_time(u(b));
    });
}

void MoonFlightApp::build_start(){
    if(page=="start"){
        const auto size=get_size();
        const float width=std::min(930.f,size.x-56),height=340,pad=30;
        auto* content=card(this,(size-Vector2(width,height))*.5f,{width,height});
        const String preview=get_meta("start_mode_preview",String());
        auto* overline=text(this,content,"MISSION SELECT   /   01",{pad,24},{width-180,18},12);
        overline->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
        auto* back=button(content,u("返回"),preview.is_empty()?"menu":"mode_back",{84,38});
        place(back,{width-pad-84,30},{84,38});back->set_focus_mode(Control::FOCUS_ALL);
        if(!preview.is_empty()){
            bool campaign=preview=="campaign"||preview=="story";
            text(this,content,campaign?u("战役模式"):u("生涯模式"),{pad,53},{width-180,52},31);
            if(preview=="campaign"){
                const float tile=(width-2*pad-14)/2;
                choice(this,content,u("自定义战役"),u("选择战场、双方编队与 AI 强度。"),"campaign_custom",{pad,135},{tile,144},true);
                choice(this,content,u("战役"),u("剧情战役 · 筹备中"),"campaign_story",{pad+tile+14,135},{tile,144});
                return;
            }
            auto* detail=panel(content,{pad,135},{width-2*pad,144});
            detail->add_theme_stylebox_override("panel",surface(Color::html(lunar_palette::surface),Color::html(lunar_palette::edge),9));
            text(this,detail,campaign?"01   /   CAMPAIGN":"03   /   CAREER",{22,20},{width-2*pad-44,24},14)->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
            text(this,detail,u("此模式尚未开放。可返回模式选择，进入创造模式开始飞行。"),{22,60},{width-2*pad-44,64},17);
            if(back->is_inside_tree())back->grab_focus();return;
        }
        text(this,content,u("选择游戏模式"),{pad,53},{width-180,49},30);
        const float gap=12,tile=(width-pad*2-gap*2)/3;
        const float y=132,h=155;
        auto* campaign=choice(this,content,u("战役模式"),u("自定义编队交战 · 剧情战役筹备中"),"mode_campaign",{pad,y},{tile,h});
        auto* creative=choice(this,content,u("创造模式"),u("自由组装飞船，规划航行或继续已有进度。"),"mode_create",{pad+tile+gap,y},{tile,h},true);
        auto* career=choice(this,content,u("生涯模式"),u("飞行生涯 · 尚未开放"),"mode_career",{pad+2*(tile+gap),y},{tile,h});
        for(auto item:{std::make_pair(campaign,"01  /  CAMPAIGN"),std::make_pair(creative,"02  /  SANDBOX"),std::make_pair(career,"03  /  CAREER")})
            text(this,item.first,item.second,{20,h-36},{tile-40,22},11)->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
        if(creative->is_inside_tree())creative->grab_focus();return;
    }
    refresh_save_files();auto size=get_size();float width=std::min(760.f,size.x-40),height=363,pad=28;auto* content=card(this,{(size.x-width)/2,(size.y-height)/2},{width,height});
    // Keep the two heading lines separate and reserve space for the return button.
    float heading_width=width-pad*2-90-20;
    text(this,content,"CREATIVE FLIGHT   /   02",{pad,26},{heading_width,18},11)->add_theme_color_override("font_color",Color::html(lunar_palette::cream));text(this,content,u("创造模式"),{pad,52},{heading_width,40},28);auto* back=button(content,u("返回"),"start",{90,40});place(back,{width-pad-90,39},{90,40});back->set_focus_mode(Control::FOCUS_ALL);
    text(this,content,u("制作飞船开始新航行，或从本地槽位继续飞行。"),{pad,110},{width-pad*2,28},15);
    float gap=14,tile=(width-pad*2-gap)/2;
    auto* make=choice(this,content,u("制作蓝图"),u("进入飞船编辑器，组装完成后开始飞行。"),"new_blueprint",{pad,160},{tile,112},true);
    auto* load=choice(this,content,u("加载存档"),u("恢复所选槽位中的飞船与地月世界。"),"savegames",{pad+tile+gap,160},{tile,112});
    load->set_disabled(save_paths.empty());
    if(load->is_disabled()){
        load->add_theme_stylebox_override("disabled",surface(Color::html(lunar_palette::disabled),Color::html(lunar_palette::edge_soft),8));
        for(int i=0;i<load->get_child_count();++i)if(auto* caption=Object::cast_to<Label>(load->get_child(i)))caption->add_theme_color_override("font_color",Color::html(lunar_palette::subdued));
    }
    text(this,content,save_paths.empty()?u("尚无已保存的航行。飞行时可在设置中保存到命名槽位。"):tr_text("已找到 {n} 个飞行存档。").replace("{n}",String::num_int64(save_paths.size())),{pad,307},{width-2*pad-156,38},14);
    auto* import=button(content,u("导入存档文件"),"import_save_file",{140,38});place(import,{width-pad-140,298},{140,38});import->set_focus_mode(Control::FOCUS_ALL);
    if(make->is_inside_tree())make->grab_focus();
}

void MoonFlightApp::build_savegames(){
    build_lunar_slot_screen(*this,false);
}

void MoonFlightApp::build_blueprints(){
    const auto size=get_size();
    const float width=std::min(1110.f,size.x-40),height=std::min(710.f,size.y-60),pad=24;
    auto* content=card(this,(size-Vector2(width,height))*.5f,{width,height});
    auto action_button=[&](String caption,String command,Vector2 pos,Vector2 bounds){
        auto* b=button(content,caption,command,bounds);place(b,pos,bounds);b->set_focus_mode(Control::FOCUS_ALL);return b;
    };
    text(this,content,"VEHICLE ARCHIVE   /   DESIGN LIBRARY",{pad,15},{width-180,19},11)->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
    text(this,content,u("舰船蓝图库"),{pad,34},{width-180,42},27);
    action_button(u("返回"),"assembly",{width-pad-84,25},{84,38});
    const float column=std::floor(width*.36f),preview_x=pad+column+20;
    const String source=get_meta("blueprint_source",String("preset"));
    const bool slots=source=="slots",preset=source=="preset";
    const float tab_width=(column-8)/2;
    int index=0;
    for(const auto& item:{std::make_pair("preset","预设舰船"),std::make_pair("slots","蓝图槽位"),std::make_pair("draft","当前设计"),std::make_pair("imported","导入预览")}){
        auto* tab=action_button(u(item.second),"gallery_source:"+String(item.first),
            {pad+(index%2)*(tab_width+8),86.f+(index/2)*41},{tab_width,35});
        tab->set_name("GallerySource_"+String(item.first));
        if(source==item.first)style_button(tab,Color::html(lunar_palette::selected),Color::html(lunar_palette::cream));
        if(String(item.first)=="imported")tab->set_disabled(!has_meta("imported_blueprint_preview"));
        ++index;
    }
    Json design;String notice;
    try{
        if(preset||slots){
            preset_picker=option(content,"blueprint_preset");place(preset_picker,{pad,176},{column,38});preset_names.clear();
            preset_picker->set_fit_to_longest_item(false);
            const int count=slots?8:int(catalog->presets.size());
            const int selected=std::clamp(int(get_meta(slots?"blueprint_slot_index":"blueprint_preset_index",0)),0,std::max(0,count-1));
            for(int i=0;i<count;++i){
                String name;
                if(slots){
                    const String path=lunar_slot_path(true,i),prefix=path.get_file()+"   /   ";
                    if(!FileAccess::file_exists(path)){
                        name=prefix+tr_text("空槽位");if(i==selected)notice=u("此槽位尚未保存蓝图。");
                    }else try{
                        auto item=read_lunar_document(path);
                        name=path.get_file();
                        if(i==selected)design=std::move(item);
                    }catch(const std::exception&){name=prefix+tr_text("无法读取");if(i==selected)notice=u("此槽位文件损坏，无法预览或载入。");}
                }else{
                    const auto& item=catalog->presets[size_t(i)];name=tr_text(moonflight::text(item,"name"));
                    if(i==selected)design=item;
                }
                preset_names.push_back(raw(name));preset_picker->add_item(name);
            }
            if(count)preset_picker->select(selected);
        }else if(source=="draft")design=editor->blueprint;
        else if(source=="imported")design=Json::parse(raw(String(get_meta("imported_blueprint_preview",String()))));
        if(!design.is_null()&&(slots||source=="imported"))design=catalog->normalize_blueprint(design);
    }catch(const std::exception&){design=Json();notice=u("蓝图格式或零件数据无效，无法载入。");}
    const bool valid=!design.is_null();
    set_meta("gallery_blueprint_json",valid?u(design.dump()):String());
    const float info_y=(slots||preset)?228.f:182.f;
    if(valid){
        const auto& parts=design.at("parts");const auto stats=catalog->mass_properties(parts);
        auto name=u(moonflight::text(design,"name","未命名舰船"));
        auto* title=text(this,content,name,{pad,info_y},{column,35},21);
        title->set_autowrap_mode(TextServer::AUTOWRAP_OFF);title->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);title->set_tooltip_text(name);
        text(this,content,tr_text("零件：{n}\n质量：{mass}").replace("{n}",String::num_int64(parts.size())).replace("{mass}",unit_value(number(stats,"massKg"),"kg",1)),{pad,info_y+43},{column,60},15);
    }else text(this,content,notice,{pad,info_y},{column,64},15);
    auto* apply=action_button(u("载入到编辑器"),"apply_blueprint_preset",{pad,height-125},{column,43});apply->set_disabled(!valid);
    const Vector2 frame_size(width-preview_x-pad,height-170);
    auto* frame=panel(content,{preview_x,86},frame_size);
    frame->add_theme_stylebox_override("panel",surface(Color::html(lunar_palette::field),Color::html(lunar_palette::edge),9));
    text(this,frame,"FIG. 01    /    VEHICLE PLAN",{15,10},{frame_size.x-30,19},11)->add_theme_color_override("font_color",Color::html(lunar_palette::muted));
    auto* viewport=memnew(Control);frame->add_child(viewport);place(viewport,{8,38},{frame_size.x-16,frame_size.y-48});
    viewport->set_clip_contents(true);viewport->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    canvas=make_canvas(viewport,"blueprint_preview");canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);canvas->set_focus_mode(Control::FOCUS_NONE);
    if(valid)canvas->blueprint_preview_parts=std::move(design["parts"]);
    if(!valid){
        auto* blank=text(this,viewport,u("暂无舰船预览"),{0,0},viewport->get_size(),17);
        blank->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);blank->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    }else if(canvas->is_inside_tree()){
        canvas->set_pivot_offset(viewport->get_size()*.5f);canvas->set_scale({.96f,.96f});canvas->set_modulate(Color(1,1,1,.3));
        Variant tween=canvas->call("create_tween");
        if(auto* motion=tween.get_validated_object()){
            motion->call("set_parallel",true);
            motion->call("tween_property",canvas,NodePath("scale"),Vector2(1,1),.22);
            motion->call("tween_property",canvas,NodePath("modulate"),Color(1,1,1),.18);
        }else{canvas->set_scale({1,1});canvas->set_modulate(Color(1,1,1));}
    }
    action_button(u("保存所选蓝图"),"save_blueprint",{pad,height-60},{153,38})->set_disabled(!valid);
    action_button(u("导入蓝图文件"),"load_blueprint",{pad+164,height-60},{153,38});
    auto* export_btn=action_button(u("导出所选蓝图"),"export_blueprint",{pad+328,height-60},{153,38});export_btn->set_disabled(!valid);
}

bool MoonFlightApp::menu_action(String command){
    if(command.begins_with("gallery_source:")){
        const auto source=command.substr(15);
        if(source=="preset"||source=="slots"||source=="draft"||(source=="imported"&&has_meta("imported_blueprint_preview"))){set_meta("blueprint_source",source);rebuild();}
        return true;
    }
    if(command=="mode_campaign"||command=="mode_career"){set_meta("start_mode_preview",command.substr(5));rebuild();return true;}
    if(command=="campaign_story"){set_meta("start_mode_preview",String("story"));rebuild();return true;}
    if(command=="mode_back"){if(String(get_meta("start_mode_preview",String()))=="story")set_meta("start_mode_preview",String("campaign"));else remove_meta("start_mode_preview");rebuild();return true;}
    if(command=="mode_create"||command=="create"){navigate("create");return true;}
    if(command=="start"){if(has_meta("start_mode_preview"))remove_meta("start_mode_preview");navigate("start");return true;}
    if(command=="diagnostics")return settings_action("settings_runtime");
    if(command=="new_blueprint"){sim->settings.erase("customCampaign");editor->set_blueprint(moonflight::pristine_design_blueprint(*catalog,editor->blueprint));refitting=false;navigate("assembly");return true;}
    if(command=="savegames"){navigate("savegames");return true;}
    if(command=="blueprints"){navigate("blueprints");return true;}
    if(command=="back"){return_to_previous_page();return true;}
    if(command=="refresh_save_directory"){refresh_save_files();rebuild();show_message(u("存档目录已刷新"));return true;}
    if(command=="import_save_file"){show_file("import_save",false);return true;}
    if(command.begins_with("select_save:")){int index=command.substr(12).to_int();if(index>=0&&size_t(index)<save_paths.size()){set_meta("selected_save_path",u(save_paths[size_t(index)]));rebuild();}return true;}
    if(command=="load_selected_save"){String path=get_meta("selected_save_path",String());if(path.is_empty())throw std::invalid_argument("请先选择有效存档");file_action="load_save";path_selected(path);return true;}
    if(command=="apply_blueprint_preset"){
        String selected=get_meta("gallery_blueprint_json",String());
        if(!selected.is_empty()){editor->set_blueprint(moonflight::pristine_design_blueprint(*catalog,Json::parse(raw(selected))));navigate("assembly");fit_assembly_view();}
        return true;
    }
    if(command=="assembly_fit"){fit_assembly_view();return true;}
    return false;
}

void MoonFlightApp::return_to_previous_page(){
    if(page=="custom_campaign"){action("campaign_back");return;}
    if(page=="assembly"){if(has_meta("assembly_name_input"))if(auto* name=Object::cast_to<LineEdit>(get_meta("assembly_name_input").get_validated_object()))assembly_name_changed(name->get_text());navigate(refitting?"flight":"create");return;}
    if(page=="blueprints"){navigate("assembly");return;}
    if(page=="slots"||page=="savegames"){lunar_slot_action(*this,"lunar_back");return;}
    if(page=="create"){navigate("start");return;}
    if(page=="start"&&has_meta("start_mode_preview")){menu_action("mode_back");return;}
    if(page=="settings"){settings_action("settings_back");return;}
    if(page=="help"&&String(get_meta("help_origin",String()))=="settings"){navigate("settings");return;}
    if(page=="lab"){navigate("assembly");return;}
    if(page=="flight"){navigate("settings");return;}
    if(page=="menu"&&started&&sim->player()&&!sim->player()->crashed){navigate("flight");return;}
    navigate("menu");
}

void MoonFlightApp::fit_assembly_view(){
    if(page=="assembly"&&canvas&&(canvas->get_size().x<200||canvas->get_size().y<160)){set_meta("assembly_fit_pending",true);return;}
    if(!canvas||page!="assembly")return;double left=1e100,right=-1e100,bottom=1e100,top=-1e100;for(const auto& part:editor->blueprint["parts"])for(const auto& ring:part_extent_hull(*catalog,part))for(auto p:ring){left=std::min(left,p.x);right=std::max(right,p.x);bottom=std::min(bottom,p.y);top=std::max(top,p.y);}
    if(right>=left&&top>=bottom){auto size=canvas->get_size();const double rail=get_size().x<=1100?65:84,usable_left=rail+18,usable_right=std::max(usable_left+40.,double(size.x)-24);const int columns=std::max(2,std::min(11,int((size.x-rail-30)/76))),rows=(10+columns-1)/columns;const double usable_top=std::max(90.,double(9+rows*40+38)),usable_bottom=std::max(usable_top+40.,double(size.y)-76),cx=(usable_left+usable_right)/2,cy=(usable_top+usable_bottom)/2;design_scale=clamp_view_scale(std::min((usable_right-usable_left)/std::max(.001,right-left),(usable_bottom-usable_top)/std::max(.001,top-bottom)));design_pan={cx-size.x*.5-(left+right)*.5*design_scale,cy-size.y*.5+(bottom+top)*.5*design_scale};}else{design_scale=28;design_pan={};}canvas->queue_redraw();
}
}
