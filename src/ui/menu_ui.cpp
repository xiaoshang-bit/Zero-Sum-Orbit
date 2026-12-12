#include "atomic_print.hpp"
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
Ref<StyleBoxFlat> menu_surface(Color fill,Color border,int radius,int width=1){Ref<StyleBoxFlat> s;s.instantiate();s->set_bg_color(fill);s->set_border_color(border);s->set_border_width_all(width);s->set_corner_radius_all(std::min(radius,2));s->set_content_margin_all(6);s->set_content_margin(SIDE_LEFT,16);s->set_content_margin(SIDE_RIGHT,16);return s;}
void style_button(Button* b,Color fill,Color border,int radius=8){
    b->add_theme_stylebox_override("normal",menu_surface(fill,border,radius));
    b->add_theme_stylebox_override("hover",menu_surface(fill.lightened(.09),Color::html(lunar_palette::edge_hover),radius));
    b->add_theme_stylebox_override("pressed",menu_surface(fill.darkened(.12),Color::html(lunar_palette::cream),radius));
    b->add_theme_stylebox_override("focus",menu_surface(Color(0,0,0,0),Color::html(lunar_palette::cream),radius,2));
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
    sky->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    sky->set_focus_mode(Control::FOCUS_NONE);
    auto* p=app->panel(app->screen,pos,size);
    auto frame=menu_surface(Color::html(lunar_palette::panel_glass),Color::html(lunar_palette::edge),14);
    frame->set_shadow_size(9);frame->set_shadow_color(Color(0,0,0,.30));
    p->add_theme_stylebox_override("panel",frame);
    atomic_print::mark(p);
    return p;
}
Label* text(MoonFlightApp* app,Control* parent,const String& caption,Vector2 pos,Vector2 size,int font=14){
    auto* l=app->label(parent,caption,font);
    if(font>=20&&app->menu_title_font.is_valid())l->add_theme_font_override("font",app->menu_title_font);
    // Set wrapping before size so the unwrapped sentence cannot enlarge its card.
    l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    l->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    app->place(l,pos,size);
    return l;
}
void mission_emblem(Button* b,String command){
    using namespace lunar_palette;
    const Vector2 p(b->get_size().x-35,31);
    const Color line=color(cream);
    if(command=="mode_create"||command=="new_blueprint"){
        atomic_print::insignia(b,p,17,line,color(paper));
    }else if(command=="mode_career"||command=="savegames"){
        const Color accent=b->is_disabled()?color(subdued):line;
        b->draw_arc(p,12,0,6.28319f,48,accent,2,true);
        b->draw_line(p-Vector2(17,-6),p+Vector2(17,-6),accent,2,true);
        b->draw_circle(p+Vector2(13,-13),2.2f,accent,true,-1,true);
    }else{
        b->draw_line(p+Vector2(-8,14),p+Vector2(-8,-14),line,2,true);
        PackedVector2Array pennant;
        for(auto offset:{Vector2(-8,-14),Vector2(13,-7),Vector2(-8,0)})pennant.push_back(p+offset);
        b->draw_colored_polygon(pennant,line);
        b->draw_arc(p+Vector2(0,26),16,-2.46f,-.68f,20,line,2,true);
    }
}

Button* choice(MoonFlightApp* app,Control* parent,const String& title,const String& detail,const String& command,Vector2 pos,Vector2 size,bool primary=false){
    auto* b=app->button(parent,"",command,size);b->set_name("Choice_"+command);app->place(b,pos,size);
    style_button(b,Color::html(primary?lunar_palette::selected:lunar_palette::surface),Color::html(primary?lunar_palette::edge_hover:lunar_palette::edge));
    b->connect("draw",callable_mp_static(&mission_emblem).bind(b,command));
    auto* heading=text(app,b,title,{20,14},{size.x-85,34},22);
    heading->add_theme_font_size_override("font_size",fit_menu_text(heading->get_theme_font("font"),heading->get_text(),22,size.x-85));
    heading->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    auto* description=text(app,b,detail,{20,53},{size.x-40,size.y-58},app->language=="zh-CN"?14:13);
    // Balance translated two-line descriptions within the narrow mode columns.
    const auto copy=description->get_text();
    const auto face=description->get_theme_font("font");
    const int px=description->get_theme_font_size("font_size");
    auto measure=[&](String str){return face->get_string_size(str,HORIZONTAL_ALIGNMENT_LEFT,-1,px).x;};
    if(measure(copy)>size.x-40){
        float shortest=measure(copy);
        int split=-1;
        for(int i=1;i<copy.length()-1;++i){
            if(copy[i]!=' ')continue;
            const float widest=std::max(measure(copy.substr(0,i)),measure(copy.substr(i+1)));
            if(widest<shortest){shortest=widest;split=i;}
        }
        if(split>=0)description->set_text(copy.substr(0,split)+"\n"+copy.substr(split+1));
    }
    description->set_clip_text(true);
    description->set_size({size.x-40,size.y-58});
    description->set_max_lines_visible(size.y<150?2:3);
    description->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
    b->set_tooltip_text(copy);
    description->add_theme_color_override("font_color",Color::html(lunar_palette::muted));
    return b;
}
}

namespace {
// Engraved command symbols use the button's actual height and never consume input.
void command_symbol(Button* b, String command, bool primary){
    const auto size=b->get_size();
    const float h=size.y, r=std::clamp(h*.175f,7.f,17.f),weight=std::max(1.6f,r*.18f);
    const auto ink=Color::html(primary?lunar_palette::text_bright:lunar_palette::cobalt);
    const Vector2 p(h*.52f,h*.5f);
    auto stroke=[&](float x,float y,float ex,float ey){
        b->draw_line(p+Vector2(x,y)*r,p+Vector2(ex,ey)*r,ink,weight,true);
    };
    if(command=="start"||command=="resume"){
        PackedVector2Array points;
        for(auto v:{Vector2(-.56,-.84),Vector2(.86,0),Vector2(-.56,.84)})points.push_back(p+v*r);
        b->draw_colored_polygon(points,ink);
        if(command=="resume")stroke(-.95,-.82,-.95,.82);
    }else if(command=="designer"){
        b->draw_arc(p,r*.88f,.2f,2.94f,28,ink,weight,true);
        b->draw_circle(p-Vector2(0,.65f*r),r*.25f,ink,false,weight,true);
        stroke(-.12f,-.4f,-.82f,1);stroke(.12f,-.4f,.82f,1);
    }else if(command=="settings"){
        for(int i=-1;i<=1;i++){
            const float x=i==0?.36f:-.36f, y=i*.68f;
            stroke(-1,y,x-.21f,y);stroke(x+.21f,y,1,y);
            b->draw_circle(p+Vector2(x,y)*r,r*.2f,ink,false,weight,true);
        }
    }else if(command=="diagnostics"){
        stroke(-.9,-.82,.9,-.82);stroke(-.9,-.86,-.9,.62);
        stroke(.9,-.86,.9,.62);stroke(.98,.56,-.14,.56);
        stroke(-.08,.52,-.6,1);stroke(-.58,.99,-.58,.56);stroke(-.58,.56,-.98,.56);
        stroke(0,-.56,0,0);b->draw_circle(p+Vector2(0,.26f*r),weight*.58f,ink,true,-1,true);
    }else{
        b->draw_arc(p+Vector2(0,r*.08f),r*.86f,-.94f,4.08f,40,ink,weight,true);
        stroke(0,-1,0,.06f);
    }
    const Vector2 arrow(size.x-h*.48f,h*.5f);
    if(primary)b->draw_line(arrow-Vector2(1.1f*r,0),arrow+Vector2(.5f*r,0),ink,weight,true);
    for(float k:{-1.f,1.f})
        b->draw_line(arrow+Vector2(-.12f,k*.54f)*r,arrow+Vector2(.45f,0)*r,ink,weight,true);
}
}

void MoonFlightApp::build_menu(){
    using namespace lunar_palette;
    canvas=make_canvas(screen,"menu");
    canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);canvas->set_focus_mode(Control::FOCUS_NONE);
    const auto size=get_size();
    const bool can_resume=started&&sim->player()&&!sim->player()->crashed;
    const float paper_w=atomic_print::paper_width(size),footer=atomic_print::footer_height(size);
    const float h=size.y-footer, left=std::round(paper_w*.115f),width=paper_w-left*2;
    auto print=[&](String copy,float x,float y,float w,float height,int px,const char* tone,bool bold=false){
        auto* l=label(screen,copy,px);
        Ref<Font> font=bold&&menu_title_font.is_valid()?menu_title_font:l->get_theme_font("font");
        l->add_theme_font_override("font",font);
        l->add_theme_font_size_override("font_size",fit_menu_text(font,l->get_text(),px,w));
        l->add_theme_color_override("font_color",Color::html(tone));
        l->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
        l->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        place(l,{x,std::round(y-height*.5f)},{w,height});
        return l;
    };
    const float mark=std::round(std::min(h*.032f,paper_w*.055f));
    print("Z S O    /    2 0 3 0",left+mark*2.65f,h*.097f,width*.55f,h*.06f,
          std::clamp(int(h*.018f),11,22),ink,true);
    auto* title=print(u(APP_NAME),left-2,h*.233f,width+4,h*.174f,int(std::min(h*.126f,width*.25f)),ink,true);
    title->set_name("OrbitTitle");
    const char* sub=language=="zh-CN"?"Z E R O - S U M   O R B I T":"O R B I T A L   C O M M A N D";
    print(sub,left+2,h*.34f,width,h*.06f,int(std::max(13.f,h*.026f)),vermilion,true);

    const int rows=can_resume?6:5;
    const float y=std::round(h*.424f),height=std::floor(h*.39f/rows),gap=std::round(h*.018f);
    auto* dock=memnew(Control);screen->add_child(dock);
    place(dock,{left,y},{width,rows*height+gap});
    dock->set_name("MenuFlightDeck");dock->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    Button* first=nullptr;int index=0;
    auto add=[&](String caption,String command){
        const bool primary=index==0;
        const Vector2 bounds(width,height);
        auto* b=button(dock,caption,command,bounds);b->set_name("Menu_"+command);
        place(b,{0,index*height+(primary?0:gap)},bounds);
        b->set_focus_mode(Control::FOCUS_ALL);
        b->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
        b->set_clip_text(true);
        auto face=[&](const char* fill){
            auto box=menu_surface(Color::html(fill),Color::html("#9d9b89"),0,0);
            box->set_content_margin_all(0);
            box->set_content_margin(SIDE_LEFT,std::round(height*1.04f));
            box->set_content_margin(SIDE_RIGHT,std::round(height*.86f));
            if(!primary)box->set_border_width(SIDE_BOTTOM,1);
            return box;
        };
        b->add_theme_stylebox_override("normal",face(primary?vermilion:paper));
        b->add_theme_stylebox_override("hover",face(primary?"#d04223":"#e6d6b2"));
        b->add_theme_stylebox_override("pressed",face(primary?"#a62e19":"#d4c49e"));
        auto focus=menu_surface(Color(0,0,0,0),Color::html(primary?"#8e2a1c":cobalt),0,2);
        focus->set_draw_center(false);b->add_theme_stylebox_override("focus",focus);
        for(auto key:{"font_color","font_hover_color","font_pressed_color","font_focus_color"})
            b->add_theme_color_override(key,Color::html(primary?text_bright:ink));
        if(menu_title_font.is_valid())b->add_theme_font_override("font",menu_title_font);
        b->add_theme_font_size_override("font_size",fit_menu_text(b->get_theme_font("font"),b->get_text(),
            std::clamp(int(height*.365f),14,32),width-height*1.93f));
        b->connect("draw",callable_mp_static(&command_symbol).bind(b,command,primary));
        if(primary)first=b;
        ++index;
    };
    if(can_resume)add(u("继续飞行"),"resume");
    add(u("开始游戏"),"start");add(u("开发者工具"),"designer");add(u("设置"),"settings");add(u("报错反馈"),"diagnostics");add(u("退出游戏"),"quit");
    print(u("作者：小尚　搭建：GPT6.1"),left,h*.934f,width,h*.06f,std::clamp(int(h*.018f),12,20),"#46493f");
    const float version_width=std::min(540.f,size.x*.45f);
    auto* version=print(u(APP_VERSION),size.x-version_width-22,h+footer*.5f,version_width,footer,
                        std::clamp(int(footer*.38f),11,16),bone);
    version->set_name("ApplicationVersion");version->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);
    version->set_mouse_filter(Control::MOUSE_FILTER_PASS);
    version->set_tooltip_text(tr_text("当前运行构建：")+u(APP_VERSION));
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
            detail->add_theme_stylebox_override("panel",menu_surface(Color::html(lunar_palette::surface),Color::html(lunar_palette::edge),9));
            text(this,detail,campaign?"01   /   CAMPAIGN":"03   /   CAREER",{22,20},{width-2*pad-44,24},14)->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
            text(this,detail,u("此模式尚未开放。可返回模式选择，进入创造模式开始飞行。"),{22,60},{width-2*pad-44,64},17);
            if(back->is_inside_tree())back->grab_focus();return;
        }
        text(this,content,u("选择游戏模式"),{pad,53},{width-180,49},30);
        const float gap=12,tile=(width-pad*2-gap*2)/3;
        const float y=132,h=155;
        auto* campaign=choice(this,content,u("战役模式"),u("自定义编队交战 · 剧情战役筹备中"),"mode_campaign",{pad,y},{tile,h});
        auto* creative=choice(this,content,u("创造模式"),u("组装飞船、规划航行或继续存档。"),"mode_create",{pad+tile+gap,y},{tile,h},true);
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
        load->add_theme_stylebox_override("disabled",menu_surface(Color::html(lunar_palette::disabled),Color::html(lunar_palette::edge_soft),8));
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
    frame->add_theme_stylebox_override("panel",menu_surface(Color::html(lunar_palette::field),Color::html(lunar_palette::edge),9));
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
