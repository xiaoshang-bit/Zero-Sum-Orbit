#include "lunar_palette.hpp"
#include "home_sky.hpp"
#include <godot_cpp/classes/font_variation.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <random>
#include <iterator>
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
    auto frame=surface(Color::html(lunar_palette::panel_glass),Color::html(lunar_palette::edge),14);
    frame->set_shadow_size(9);frame->set_shadow_color(Color(0,0,0,.30));
    p->add_theme_stylebox_override("panel",frame);
    return p;
}
Label* text(MoonFlightApp* app,Control* parent,const String& caption,Vector2 pos,Vector2 size,int font=14){auto* l=app->label(parent,caption,font);app->place(l,pos,size);l->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);return l;}

}

void MoonFlightApp::build_menu(){
    const bool home=page=="menu",create=page=="create";
    const String preview=page=="start"?String(get_meta("start_mode_preview",String())):String();
    const bool campaign=preview=="campaign",story=preview=="story",career=preview=="career";
    const String route=preview.is_empty()?page:preview;
    auto* previous=Object::cast_to<Control>(screen->get_node_or_null("HomeActions"));
    // Choose once per launch. A test gallery may explicitly request a body
    // without rerolling the sky or changing normal navigation semantics.
    const String requested=get_meta("home_preview_body",String());
    const int count=int(std::size(home_sky::bodies));
    if(!has_meta("home_kind")){
        std::random_device entropy;
        const int kind=std::uniform_int_distribution<int>(0,count-1)(entropy);
        set_meta("home_kind",kind);
        set_meta("home_body",String(home_sky::bodies[kind]));
        set_meta("home_sky_seed",std::uniform_real_distribution<float>(0.f,180.f)(entropy));
    }
    if(!requested.is_empty() && requested!=String(get_meta("home_body"))){
        for(int i=0;i<count;++i)if(requested==home_sky::bodies[i]){
            set_meta("home_kind",i);
            set_meta("home_body",requested);
            if(previous)canvas->queue_redraw();
            break;
        }
    }
    set_meta("home_active",page);
    const auto size=get_size();
    const float scale=std::min(size.x/1280.f,size.y/720.f);
    const float origin_y=(size.y-720.f*scale)*.42f;
    const float menu_center=size.x*(188.f/1280.f);
    if(!previous){
        canvas=make_canvas(screen,"menu");
        canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        canvas->set_focus_mode(Control::FOCUS_NONE);
        const char* heading=APP_NAME;
        const auto white=Color(1,1,1);
        auto* title=label(screen,u(heading),std::max(1,int(std::round(55*scale))));
        title->set_name("HomeTitle");
        title->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        title->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
        Ref<FontVariation> title_face;title_face.instantiate();
        Ref<FontVariation> initial=menu_title_font;
        const bool use_serif=initial.is_valid()&&language!="ru";
        title_face->set_base_font(use_serif?initial->get_base_font():ui_font);
        title_face->set_variation_embolden(.75);
        // FontVariation uses the font backend's matrix convention. Keep the baseline horizontal.
        title_face->set_variation_transform(Transform2D(1.f,use_serif?.39f:.22f,0.f,1.f,0.f,0.f));
        const bool chinese=title->get_text()==u(heading);
        title_face->set_spacing(TextServer::SPACING_GLYPH,int((chinese?93:2)*scale));
        if(!chinese)title->add_theme_font_size_override("font_size",fit_menu_text(title_face,title->get_text(),int(64*scale),440*scale));
        title->add_theme_font_override("font",title_face);
        title->add_theme_color_override("font_color",white);
        const auto title_box=title->get_combined_minimum_size();
        const float title_h=std::max(80*scale,title_box.y);
        place(title,{menu_center-68*scale,origin_y+128*scale-title_h*.5f},{title_box.x+2,title_h});
        title->set_scale({std::min(1.f,404*scale/std::max(1.f,title_box.x)),1.f});
    }
    auto* actions=memnew(Control);
    actions->set_name("HomeActions");
    actions->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    actions->set_meta("route",route);
    Ref<Resource> dropdown=ResourceLoader::get_singleton()->load("res://scenes/menu_dropdown.gd");
    if(dropdown.is_valid())actions->set_script(dropdown);
    if(previous)previous->set_name("LeavingActions");
    screen->add_child(actions);
    actions->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);

    Ref<FontVariation> button_face;button_face.instantiate();
    button_face->set_base_font(ui_font);
    button_face->set_variation_embolden(.9);
    // Keep a generous hit area while painting only the text at rest.
    auto clear=surface(Color(0,0,0,0),Color(0,0,0,0),0,0);
    clear->set_content_margin_all(0);
    // The white liquid mask is drawn under the actual buttons. It never
    // captures input, so native focus, actions and hotkeys keep working.
    Ref<Resource> ink=ResourceLoader::get_singleton()->load("res://scenes/home_hover.gd");
    if(ink.is_valid()){
        auto* layer=memnew(Control);
        layer->set_name("HomeHover");
        layer->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        layer->hide();
        layer->set_script(ink);
        actions->add_child(layer);
    }
    int row=0;
    float gap=0;
    auto add=[&](const char* caption,const char* command,const char* name,const char* hint="",bool enabled=true){
        const float cy=origin_y+(230+55.5f*row+gap)*scale;
        ++row;
        Vector2 bounds(std::round(164*scale),std::round(50*scale));
        auto* b=button(actions,u(caption),command,bounds);
        b->set_name(name);
        b->set_meta("sky_menu_action",true);
        b->set_disabled(!enabled);
        b->set_focus_mode(enabled?Control::FOCUS_ALL:Control::FOCUS_NONE);
        if(enabled)b->set_default_cursor_shape(Control::CURSOR_POINTING_HAND);
        for(const char* state:{"normal","hover","pressed","hover_pressed","disabled"})
            b->add_theme_stylebox_override(state,clear);
        b->add_theme_stylebox_override("focus",clear);
        b->add_theme_font_override("font",button_face);
        b->add_theme_font_size_override("font_size",fit_menu_text(button_face,b->get_text(),int(std::round(24*scale)),bounds.x-10*scale));
        b->add_theme_color_override("font_color",Color::html("#ff6846"));
        b->add_theme_color_override("font_hover_color",Color::html("#f56652"));
        b->add_theme_color_override("font_pressed_color",Color::html("#c3402c"));
        b->add_theme_color_override("font_focus_color",Color::html("#f56652"));
        b->add_theme_color_override("font_disabled_color",Color::html("#9fb5c9"));
        b->set_text_alignment(HORIZONTAL_ALIGNMENT_CENTER);
        place(b,{std::round(menu_center-bounds.x*.5f),std::round(cy-bounds.y*.5f)},bounds);
        if(*hint){
            auto* note=label(actions,u(hint),std::max(12,int(std::round(15*scale))));
            note->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
            note->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
            note->add_theme_color_override("font_color",Color::html("#dbeaff"));
            place(note,{menu_center+132*scale,cy-bounds.y*.5f},{300*scale,bounds.y});
        }
        return b;
    };
    if(home){
        add("开始游戏","start","Menu_start");
        add("设置","settings","Menu_settings");
        add("退出游戏","quit","Menu_quit");
        add("开发者工具","designer","Menu_designer");
    }else{
        if(create){
            add("制作蓝图","new_blueprint","Choice_new_blueprint");
            add("加载存档","savegames","Choice_savegames",save_paths.empty()?"暂无存档":"",!save_paths.empty());
            add("导入存档文件","import_save_file","Menu_import_save_file");
        }else if(campaign){
            add("自定义战役","campaign_custom","Choice_campaign_custom");
            add("剧情战役","campaign_story","Choice_campaign_story","筹备中");
        }else if(story||career){
            auto* detail=text(this,actions,u("此模式尚未开放。可返回模式选择，进入创造模式开始飞行。"),
                {menu_center-60*scale,origin_y+210*scale},{420*scale,82*scale},std::max(13,int(17*scale)));
            detail->add_theme_color_override("font_color",Color::html("#dbeaff"));
            gap=78;
        }else{
            add("战役模式","mode_campaign","Choice_mode_campaign");
            add("创造模式","mode_create","Choice_mode_create");
            add("生涯模式","mode_career","Choice_mode_career","尚未开放");
            gap=22;
            if(started&&sim->player()&&!sim->player()->crashed)
                add("继续飞行","resume","Menu_resume");
            add("报错反馈","diagnostics","Menu_diagnostics");
        }
        if(create||campaign)gap=22;
        add("返回",create?"start":preview.is_empty()?"menu":"mode_back","Menu_back");
    }

    if(previous){
        if(String(previous->get_meta("route"))!=route && actions->has_method("animate_from"))
            actions->call("animate_from",previous);
        screen->remove_child(previous);
        previous->queue_free();
        return;
    }

    const int footer_size=std::max(10,int(std::round(14*scale)));
    const float footer_h=std::max(22.f,28*scale);
    float right=size.x-std::round(size.x*.056f);
    auto footer=[&](const char* name,const String& caption){
        auto* l=label(screen,caption,footer_size);
        l->set_name(name);
        l->add_theme_color_override("font_color",Color::html("#102534"));
        l->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
        l->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        float width=std::ceil(l->get_combined_minimum_size().x+1.f);
        right-=width;
        place(l,{right,size.y-footer_h},{width,footer_h});
        return l;
    };
    auto* credit=footer("HomeAuthor",u("作者：小尚"));
    credit->set_tooltip_text(tr_text("作者：小尚　搭建：GPT6.1"));
    credit->set_mouse_filter(Control::MOUSE_FILTER_PASS);
    right-=std::round(39*scale);
    auto* version=footer("ApplicationVersion",u(APP_VERSION));
    version->set_tooltip_text(tr_text("当前运行构建：")+u(APP_VERSION));
    version->set_mouse_filter(Control::MOUSE_FILTER_PASS);
    footer("HomeVersionPrefix",u("版本："));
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
    if(page=="create")refresh_save_files();
    build_menu();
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
