#include "lunar_palette.hpp"
#include "lunar_slot_screen.hpp"
#include "godot/app.hpp"
#include "lunar_slots.hpp"
#include "lunar_ui.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

namespace godot {
namespace {
using moonflight::Json;
using moonflight::text;
constexpr int slot_count=8;
constexpr int quick_slot=slot_count;

String u(const std::string& v){return String::utf8(v.c_str());}
String path_for(bool blueprint,int index){
    return index==quick_slot?lunar_quick_path():lunar_slot_path(blueprint,index);
}
String slot_label(MoonFlightApp& app,int index){
    return index==quick_slot?app.tr_text("快速存档"):app.tr_text("槽位 {n}").replace("{n}",String::num_int64(index+1).pad_zeros(2));
}

struct SlotInfo {
    bool exists=false,readable=false;
    String name,detail;
};
SlotInfo inspect(MoonFlightApp& app,bool blueprint,int index){
    SlotInfo result;
    const auto path=path_for(blueprint,index);
    if(!FileAccess::file_exists(path))return result;
    result.exists=true;
    try{
        const Json data=read_lunar_document(path);
        result.name=u(text(data,"slotName",text(data,"name","未命名")));
        if(blueprint){
            result.detail=app.tr_text("{n} 件").replace("{n}",String::num_int64(data.at("parts").size()));
        }else{
            const auto& world=data.at("world");
            result.detail=u(text(world,"name",text(data,"name")))+u(" · ")+app.tr_text("{n} 件").replace("{n}",String::num_int64(world.at("parts").size()));
        }
        const auto date=u(text(data,"savedAt"));
        if(!date.is_empty())result.detail+=u(" · ")+date.substr(0,16).replace("T"," ");
        result.readable=true;
    }catch(const std::exception&){
        result.name=app.tr_text("无法读取");
        result.detail=app.tr_text("此文件仍占用槽位");
    }
    return result;
}
Json blueprint_to_save(MoonFlightApp& app,const String& origin){
    if(origin!="blueprints")return app.editor->blueprint;
    const String selected=app.get_meta("gallery_blueprint_json",String());
    if(selected.is_empty())throw std::invalid_argument("请先选择可预览的蓝图");
    return Json::parse(std::string(selected.utf8().get_data()));
}
Button* action(MoonFlightApp& app,Control* parent,String title,String cmd,String name,Vector2 size){
    auto* button=app.button(parent,title,cmd,size);
    button->set_name(name);button->set_focus_mode(Control::FOCUS_ALL);
    return button;
}
void name_changed(String value,MoonFlightApp* app){app->set_meta("lunar_slot_name",value);}
void leave(MoonFlightApp& app){
    const bool from_save=app.page=="slots";
    String origin=app.get_meta("lunar_slot_origin",String("create"));
    if(app.has_meta("lunar_import_save_json"))app.remove_meta("lunar_import_save_json");
    app.set_meta("lunar_slot_replace",-1);
    app.set_meta("lunar_slot_selection",-1);
    if(from_save&&origin=="savegames"){
        app.set_meta("lunar_slot_origin",app.get_meta("lunar_load_origin",String("create")));
        app.set_meta("lunar_slot_blueprint",false);
    }
    app.navigate(origin);
}
}

void build_lunar_slot_screen(MoonFlightApp& app,bool saving){
    const bool blueprint=saving&&bool(app.get_meta("lunar_slot_blueprint",false));
    const auto screen_size=app.get_size();
    const float w=std::min(870.f,screen_size.x-40),h=std::min(735.f,screen_size.y-50);
    auto* sky=app.make_canvas(app.screen,"menu");
    sky->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    sky->set_self_modulate(Color(.50,.50,.50));
    auto* pane=app.panel(app.screen,(screen_size-Vector2(w,h))*.5f,{w,h});apply_lunar_glass(pane);
    const int count=saving?slot_count:slot_count+1;
    int selected=int(app.get_meta("lunar_slot_selection",-1));
    std::vector<SlotInfo> slots;
    for(int i=0;i<count;++i)slots.push_back(inspect(app,blueprint,i));
    if(!saving){
        app.refresh_save_files();
        if(selected<0&&!app.save_paths.empty()){
            const auto preferred=String(app.get_meta("selected_save_path",String()));
            const auto candidate=!preferred.is_empty()&&std::find(app.save_paths.begin(),app.save_paths.end(),std::string(preferred.utf8().get_data()))!=app.save_paths.end()?preferred:u(app.save_paths.front());
            for(int i=0;i<count;++i)if(path_for(false,i)==candidate){selected=i;break;}
        }
    }
    if(selected>=count)selected=-1;
    app.set_meta("lunar_slot_selection",selected);
    if(!saving)app.set_meta("selected_save_path",selected<0?String():path_for(false,selected));

    auto* code=app.label(pane,blueprint?"ZERO-SUM ORBIT   /   BLUEPRINTS":"ZERO-SUM ORBIT   /   FLIGHT RECORDS",11);
    app.place(code,{24,13},{w-160,20});code->add_theme_color_override("font_color",Color::html(lunar_palette::cream));
    const bool importing=saving&&app.has_meta("lunar_import_save_json");
    const auto title=blueprint?u("保存飞船蓝图"):importing?u("导入飞行存档"):saving?u("保存飞行"):u("载入飞行存档");
    app.place(app.label(pane,title,25),{24,36},{w-160,38});
    app.place(action(app,pane,u("返回"),"lunar_back","LunarSlotBack",{80,36}),{w-104,23},{80,36});

    float top=84;
    if(saving){
        const bool confirming=selected>=0&&int(app.get_meta("lunar_slot_replace",-1))==selected;
        app.place(app.label(pane,blueprint?u("蓝图名称"):u("存档名称"),14),{24,top},{86,36});
        auto* input=memnew(LineEdit);pane->add_child(input);input->set_name("LunarSlotName");
        app.place(input,{112,top},{w-136,36});input->set_max_length(40);
        input->set_text(app.get_meta("lunar_slot_name",String()));input->set_placeholder(app.tr_text("请输入名称"));
        input->set_editable(!confirming);input->connect("text_changed",callable_mp_static(&name_changed).bind(&app));top+=48;
    }
    auto* scroll=memnew(ScrollContainer);pane->add_child(scroll);app.place(scroll,{24,top},{w-48,h-top-115});
    scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    auto* list=memnew(GridContainer);scroll->add_child(list);
    list->set_columns(w<570?1:2);list->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    list->add_theme_constant_override("h_separation",10);list->add_theme_constant_override("v_separation",8);
    for(int i=0;i<count;++i){
        const auto& item=slots[i];
        const auto caption=path_for(blueprint,i).get_file()+(item.exists?String():u("  /  ")+app.tr_text("空槽位"));
        auto* row=action(app,list,caption,"lunar_slot_select:"+String::num_int64(i),
            i==quick_slot?String("LunarSlotQuick"):"LunarSlot"+String::num_int64(i),{0,48});
        row->set_h_size_flags(Control::SIZE_EXPAND_FILL);row->set_text_alignment(HORIZONTAL_ALIGNMENT_LEFT);
        row->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);
        row->set_tooltip_text(path_for(blueprint,i)+String("\n")+item.name+String("\n")+item.detail);row->set_toggle_mode(true);
        row->set_pressed_no_signal(i==selected);row->set_disabled(!saving&&!item.readable);
    }
    const bool chosen=selected>=0&&selected<count;
    const bool confirming=saving&&chosen&&int(app.get_meta("lunar_slot_replace",-1))==selected;
    String summary=saving?u("选择一个槽位。"):u("选择要恢复的飞行，或从文件导入存档。");
    if(chosen){
        const auto& item=slots[selected];
        summary=path_for(blueprint,selected).get_file()+u("  ·  ")+(item.exists?item.name:app.tr_text("空槽位"));
        if(confirming)summary+=u("  ·  ")+app.tr_text("再次确认将替换此档案。");
        else if(!item.detail.is_empty())summary+=u("  ·  ")+item.detail;
    }
    auto* description=app.label(pane,summary,13);app.place(description,{24,h-106},{w-48,40});
    description->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    description->add_theme_color_override("font_color",Color::html(confirming?lunar_palette::cream:lunar_palette::muted));
    const float commit_width=std::min(248.f,(w-56)*.53f);
    auto* confirm=action(app,pane,confirming?u("确认覆盖"):saving?u("保存到选中槽位"):u("载入并继续飞行"),
        confirming?"lunar_slot_replace":"lunar_slot_commit","LunarSlotCommit",{commit_width,38});
    app.place(confirm,{w-24-commit_width,h-56},{commit_width,38});confirm->set_disabled(!chosen||(!saving&&!slots[selected].readable));
    if(!saving){
        auto* import=action(app,pane,u("从文件导入"),"import_save_file","LunarSlotImport",{150,38});
        app.place(import,{24,h-56},{150,38});
    }
}

bool lunar_slot_action(MoonFlightApp& app,String cmd){
    const bool importing=cmd=="store_imported_save";
    const bool open_save=importing||cmd=="save_blueprint"||cmd=="save_save";
    if(open_save||cmd=="savegames"||cmd=="load_save"){
        if(importing&&!app.has_meta("lunar_import_save_json"))return true;
        if(open_save&&!importing&&app.page=="slots")return true;
        if(!open_save&&app.page=="savegames")return true;
        const bool blueprint=cmd=="save_blueprint";
        const auto origin=app.page;
        if(cmd=="save_save"&&(!app.started||!app.sim||!app.sim->player()))throw std::runtime_error("当前没有可保存的飞行");
        if(!importing&&app.has_meta("lunar_import_save_json"))app.remove_meta("lunar_import_save_json");
        app.set_meta("lunar_slot_origin",origin);
        if(!open_save)app.set_meta("lunar_load_origin",origin);
        app.set_meta("lunar_slot_blueprint",blueprint);
        app.set_meta("lunar_slot_selection",-1);app.set_meta("lunar_slot_replace",-1);
        if(open_save){
            String initial;
            if(importing){
                auto pending=Json::parse(std::string(String(app.get_meta("lunar_import_save_json")).utf8().get_data()));
                initial=u(text(pending,"slotName",text(pending,"name","导入飞行")));
            }else if(blueprint)initial=u(text(blueprint_to_save(app,origin),"name","飞船蓝图"));
            else initial=u(app.sim->player()->name);
            app.set_meta("lunar_slot_name",initial.substr(0,40));
        }
        app.navigate(open_save?"slots":"savegames");return true;
    }
    if(app.page!="slots"&&app.page!="savegames")return false;
    if(cmd=="lunar_back"){leave(app);return true;}
    const bool saving=app.page=="slots";
    const bool blueprint=saving&&bool(app.get_meta("lunar_slot_blueprint",false));
    const int count=saving?slot_count:slot_count+1;
    if(cmd.begins_with("lunar_slot_select:")){
        const auto value=cmd.substr(String("lunar_slot_select:").length());
        if(!value.is_valid_int())return true;
        const auto index=value.to_int();if(index<0||index>=count)return true;
        app.set_meta("lunar_slot_selection",index);app.set_meta("lunar_slot_replace",-1);
        app.rebuild();return true;
    }
    if(cmd!="lunar_slot_commit"&&cmd!="lunar_slot_replace")return false;
    const int selected=int(app.get_meta("lunar_slot_selection",-1));
    if(selected<0||selected>=count)throw std::invalid_argument("请先选择槽位");
    const auto path=path_for(blueprint,selected);
    if(!saving){
        if(cmd=="lunar_slot_commit"&&FileAccess::file_exists(path)){app.file_action="load_save";app.path_selected(path);}
        return true;
    }
    auto* input=Object::cast_to<LineEdit>(app.screen->find_child("LunarSlotName",true,false));
    const String name=(input?input->get_text():String(app.get_meta("lunar_slot_name",String()))).strip_edges();
    if(name.is_empty())throw std::invalid_argument("请输入名称后再保存");
    if(FileAccess::file_exists(path)){
        if(cmd!="lunar_slot_replace"||int(app.get_meta("lunar_slot_replace",-1))!=selected){
            app.set_meta("lunar_slot_name",name);app.set_meta("lunar_slot_replace",selected);app.rebuild();return true;
        }
    }
    Json payload;
    if(app.has_meta("lunar_import_save_json")){
        const String source=app.get_meta("lunar_import_save_json");
        payload=Json::parse(std::string(source.utf8().get_data()));
    }else if(blueprint)payload=blueprint_to_save(app,app.get_meta("lunar_slot_origin",String()));
    else{
        if(!app.sim||!app.sim->player())throw std::runtime_error("当前没有可保存的飞行");
        app.sync_scene();
        payload=app.sim->save();
        payload["scene"]["paused"]=app.paused_before_menu;
    }
    write_lunar_slot(blueprint,selected,name,payload);
    if(!blueprint)app.set_meta("selected_save_path",path);
    leave(app);app.show_message(app.tr_text("已保存到 {slot}").replace("{slot}",slot_label(app,selected))+u("  ·  ")+name);return true;
}
}
