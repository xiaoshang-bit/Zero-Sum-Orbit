#include "decal_palette.hpp"
#include "decal_assets.hpp"
#include "decal_tools.hpp"
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include "core/decal_catalog.hpp"
#include "live_inputs.hpp"
#include "lunar_palette.hpp"
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/texture_rect.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <algorithm>
#include <cmath>

namespace godot {
namespace {
namespace colors=lunar_palette;
String u(const char* value){return String::utf8(value);}
std::string raw(const String& value){return value.utf8().get_data();}
bool mode(MoonFlightApp* app,const char* key){return bool(app->get_meta(key,false));}
bool has_mark(MoonFlightApp* app){
    return int(app->get_meta("decal_selected_index",-1))>=0 &&
           !String(app->get_meta("decal_selected_part",String())).is_empty();
}
template<class T> T* field(MoonFlightApp* app,const String& id){
    if(!app->has_meta(id))return nullptr;
    return Object::cast_to<T>(app->get_meta(id).get_validated_object());
}
Ref<StyleBoxFlat> swatch(const char* bg,const char* edge,int border=1){
    Ref<StyleBoxFlat> box;box.instantiate();
    box->set_corner_radius_all(9);
    box->set_bg_color(Color::html(bg));
    box->set_border_color(Color::html(edge));
    box->set_border_width_all(border);
    box->set_content_margin_all(4);
    return box;
}
void decorate(Button* b,int size,bool tool=false){
    b->add_theme_stylebox_override("normal",swatch(colors::surface,colors::edge));
    b->add_theme_stylebox_override("hover",swatch(colors::hover,colors::edge_hover));
    auto selected=swatch(colors::selected,colors::bone,2);
    b->add_theme_stylebox_override("pressed",selected);
    b->add_theme_stylebox_override("hover_pressed",selected);
    b->add_theme_stylebox_override("focus",swatch("#00000000",colors::cream));
    b->add_theme_stylebox_override("disabled",swatch(colors::disabled,colors::edge_soft));
    if(colors::second_sun()){
        if(tool){
            auto normal=swatch(colors::panel,colors::edge,0);
            normal->set_corner_radius_all(16);
            b->add_theme_stylebox_override("normal",normal);
            for(const auto* mode:{"hover","pressed","disabled","focus"}){
                Ref<StyleBoxFlat> style=b->get_theme_stylebox(mode);
                style->set_corner_radius_all(16);
            }
        }else{
            b->add_theme_stylebox_override("normal",swatch(colors::surface,colors::edge,2));
        }
    }
    b->add_theme_font_size_override("font_size",size);
    b->set_focus_mode(Control::FOCUS_ALL);
    b->set_h_size_flags(Control::SIZE_EXPAND_FILL);
}
Label* caption(MoonFlightApp* app,Control* parent,const String& value,int size,const char* tint=colors::text){
    auto* label=app->label(parent,value,size);
    label->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    label->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    label->add_theme_color_override("font_color",Color::html(tint));
    return label;
}
Label* live_label(MoonFlightApp* app,VBoxContainer* col,const char* key,int size,const char* tint){
    auto* l=caption(app,col,"",size,tint);
    l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    l->set_name(key);
    app->set_meta(key,l);
    return l;
}
void set_label(MoonFlightApp* app,const char* key,const String& text){
    if(auto* l=field<Label>(app,key))if(l->get_text()!=text)l->set_text(text);
}

// Use a log scale on the width slider so a small marking and a large hull
// graphic can share the same control. The numeric entry always uses metres.
struct Parameter {const char* key;const char* node;const char* title;double low,high,step,initial;};
constexpr Parameter params[]={
    {"decal_width","AssemblyDecalWidth","宽度 / m",.05,100.,.01,1.},
    {"decal_angle","AssemblyDecalAngle","角度 / °",-180.,180.,.1,0.},
    {"decal_opacity","AssemblyDecalOpacity","不透明度 / %",1.,100.,1.,1.}
};
void begin_value(MoonFlightApp* app,Control* source){
    if(!app||!app->editor||app->refreshing||!has_mark(app)||app->editor->editing())return;
    app->editor->begin_edit();
    source->set_meta("decal_edit_owner",true);
}
void end_value(MoonFlightApp* app,Control* source){
    if(!bool(source->get_meta("decal_edit_owner",false)))return;
    source->remove_meta("decal_edit_owner");
    if(app&&app->editor&&app->editor->editing())app->editor->end_edit();
    if(app&&!app->refreshing&&app->page=="assembly"){
        app->remove_meta("assembly_ship_info_revision");
        app->set_meta("assembly_ship_info_usec",int64_t(0));
        app->refresh_assembly_preview();
    }
}
void end_drag(bool,MoonFlightApp* app,Control* slider){end_value(app,slider);}
void adjust(double value,MoonFlightApp* app,int index,bool slider){
    if(!app||app->refreshing||!app->editor||!mode(app,"decal_mode")||!std::isfinite(value))return;
    const auto& p=params[index];
    if(index==0&&slider)value=std::round(std::exp(value)*100.)/100.;
    value=std::clamp(value,p.low,p.high);
    if(index==2)value/=100.;
    if(std::abs(value-double(app->get_meta(p.key,p.initial)))<1e-8)return;
    app->set_meta(p.key,value);
    if(has_mark(app))update_selected_decal(app);
    refresh_decal_widgets(app);
    if(app->canvas)app->canvas->queue_redraw();
}
// Godot keeps routing motion to the pressed tile until LMB is released.
// Carry its selection into the workspace without committing on button-up.
void tile_motion(const Ref<InputEvent>& event,MoonFlightApp* app){
    Ref<InputEventMouseMotion> motion=event;
    if(!app||!app->canvas||!mode(app,"decal_mode")||motion.is_null()||
        String(app->get_meta("decal_id",String())).is_empty()||
        !motion->get_button_mask().has_flag(MOUSE_BUTTON_MASK_LEFT))return;
    const auto box=app->canvas->get_global_rect();
    const auto at=motion->get_global_position();
    if(!box.has_point(at)){clear_decal_pointer(app);return;}
    app->set_meta("decal_pointer",at-box.position);
    app->canvas->queue_redraw();
}
void parameter(MoonFlightApp* app,VBoxContainer* col,int index){
    const auto& p=params[index];
    auto* row=memnew(HBoxContainer);col->add_child(row);
    auto* title=caption(app,row,u(p.title),12);
    title->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
    auto* input=memnew(SpinBox);row->add_child(input);
    input->set_name(p.node);
    input->set_min(p.low);input->set_max(p.high);input->set_step(p.step);
    input->set_custom_minimum_size({94,28});
    auto* edit=input->get_line_edit();
    edit->set_expand_to_text_length_enabled(false);
    edit->add_theme_constant_override("minimum_character_width",4);
    edit->add_theme_font_size_override("font_size",13);
    app->set_meta(p.node,input);
    wire_live_spin(input,callable_mp_static(&adjust).bind(app,index,false),
        callable_mp_static(&begin_value).bind(app,input),callable_mp_static(&end_value).bind(app,input));
    auto* bar=memnew(HSlider);col->add_child(bar);
    const String name=String(p.node)+"Slider";
    bar->set_name(name);app->set_meta(name,bar);
    bar->set_min(index==0?std::log(p.low):p.low);
    bar->set_max(index==0?std::log(p.high):p.high);
    bar->set_step(index==0?0.:p.step);
    bar->set_custom_minimum_size({60,18});
    bar->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    bar->connect("value_changed",callable_mp_static(&adjust).bind(app,index,true));
    bar->connect("drag_started",callable_mp_static(&begin_value).bind(app,bar));
    bar->connect("drag_ended",callable_mp_static(&end_drag).bind(app,bar));
    bar->connect("tree_exiting",callable_mp_static(&end_value).bind(app,bar));
}
}

void build_decal_library(MoonFlightApp* app,VBoxContainer* list,VBoxContainer* summary){
    const auto& ids=decal_ids();
    auto* title=caption(app,list,u("涂鸦图库 · ")+String::num_int64(ids.size()),13);
    title->set_name("AssemblyPaletteHeader");
    auto* tiles=memnew(GridContainer);list->add_child(tiles);
    tiles->set_name("AssemblyDecalTiles");app->set_meta("AssemblyDecalTiles",tiles);
    tiles->set_columns(2);tiles->set_h_size_flags(Control::SIZE_EXPAND_FILL);
    tiles->add_theme_constant_override("h_separation",7);
    tiles->add_theme_constant_override("v_separation",7);
    const bool compact=app->get_size().x<=1100;
    for(const auto& id:ids){
        const int split=moonflight::decal_info(id)->wrap_after;
        auto tex=decal_texture(app,id);
        auto key=u(id.c_str());
        auto* tile=app->button(tiles,"","assembly_decal_pick:"+key,{55,(compact?84.f:104.f)+(split?16.f:0.f)});
        decorate(tile,12);tile->set_name("AssemblyDecalTile_"+key);
        tile->set_action_mode(BaseButton::ACTION_MODE_BUTTON_PRESS);
        tile->connect("gui_input",callable_mp_static(&tile_motion).bind(app));
        tile->set_toggle_mode(true);tile->set_meta("decal_asset_id",key);
        tile->set_disabled(tex.is_null());
        tile->set_tooltip_text(decal_name(id)+u(" · ")+decal_style(id)+"\n"+
            app->money_value(moonflight::decal_cost(id,1.,1.))+u(" / m²"));
        auto* preview=memnew(TextureRect);tile->add_child(preview);
        preview->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
        preview->set_stretch_mode(TextureRect::STRETCH_KEEP_ASPECT_CENTERED);
        preview->set_texture_filter(CanvasItem::TEXTURE_FILTER_LINEAR_WITH_MIPMAPS);
        preview->set_texture(tex);
        preview->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
        preview->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
        preview->set_offset(SIDE_LEFT,9);preview->set_offset(SIDE_TOP,8);
        preview->set_offset(SIDE_RIGHT,-9);preview->set_offset(SIDE_BOTTOM,split?-43:-27);
        const String label=decal_name(id);
        const String text=split?label.substr(0,split).strip_edges()+"\n"+label.substr(split).strip_edges():label;
        auto* name=caption(app,tile,text,compact?10:12);
        name->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
        name->set_vertical_alignment(VERTICAL_ALIGNMENT_CENTER);
        name->set_anchors_and_offsets_preset(Control::PRESET_BOTTOM_WIDE);
        name->set_offset(SIDE_TOP,split?-41:-25);name->set_offset(SIDE_BOTTOM,-4);
    }
    summary->add_theme_constant_override("separation",5);
    live_label(app,summary,"AssemblyDecalName",compact?14:16,colors::text_bright);
    live_label(app,summary,"AssemblyDecalRate",12,colors::muted);
    live_label(app,summary,"AssemblyDecalCost",13,colors::bone);
    auto* back=app->button(summary,u("返回零件"),"assembly_decal_toggle",{0,29});
    decorate(back,13);back->set_name("AssemblyDecalBack");
}

void build_decal_inspector(MoonFlightApp* app,VBoxContainer* col){
    const bool compact=app->get_size().y<750;
    col->add_theme_constant_override("separation",compact?3:6);
    caption(app,col,u("涂鸦属性"),compact?18:22);
    caption(app,col,mode(app,"assembly_external_view")?u("外部视角 · 仅装甲"):u("内部视角 · 油箱和乘员舱"),13,colors::bone);
    live_label(app,col,"AssemblyDecalStatus",13,colors::text_bright);
    auto* settings=memnew(VBoxContainer);
    col->add_child(settings);
    settings->add_theme_constant_override("separation",compact?3:6);
    app->set_meta("AssemblyDecalSettings",settings);
    col=settings;
    for(int i=0;i<3;++i)parameter(app,col,i);
    live_label(app,col,"AssemblyDecalSize",12,colors::muted);
    live_label(app,col,"AssemblyDecalUnitPrice",12,colors::muted);
    live_label(app,col,"AssemblyDecalPrice",14,colors::text_bright);
    auto* note=caption(app,col,u("左键贴图，越界部分仅预览。按住右键拖动旋转，按下 Shift 切换为缩放，松开 Shift 继续旋转。按完整图案面积计价。"),12,colors::muted);
    note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    refresh_decal_widgets(app);
}

void build_decal_toolbar(MoonFlightApp* app,GridContainer* tools,float width){
    struct Action{ const char* caption; const char* command; const char* name; };
    constexpr Action items[]={
        {"放置","assembly_decal_place","AssemblyDecalPlace"},
        {"选择 / 移动","assembly_decal_select","AssemblyDecalSelect"},
        {"擦除","assembly_decal_erase","AssemblyDecalErase"},
        {"撤销","undo","AssemblyDecalUndo"},
        {"重做","redo","AssemblyDecalRedo"},
        {"删除","delete","AssemblyDecalDelete"},
        {"左转90°","assembly_rotate_left","AssemblyDecalLeft"},
        {"右转90°","assembly_rotate_right","AssemblyDecalRight"},
        {"居中","assembly_fit","AssemblyDecalFit"},
        {"外部视角","assembly_external_view","AssemblyExternalView"}
    };
    bool compact=app->get_size().x<=1100;
    const int columns=width>=760.f?10:width>=355.f?5:3;
    tools->set_columns(columns);
    tools->set_size({std::min(width,columns*80.f),0});
    for(const auto& item:items){
        const String cmd=item.command;
        auto* b=app->button(tools,u(item.caption),cmd,{0,33});
        decorate(b,compact?11:13,true);b->set_name(item.name);
        b->set_meta("assembly_command",cmd);
        app->set_meta(item.name,b);
        if(cmd.begins_with("assembly_decal_")||cmd=="assembly_external_view")
            b->set_toggle_mode(true);
        if(cmd=="assembly_external_view")b->set_pressed_no_signal(mode(app,"assembly_external_view"));
    }
}

void refresh_decal_widgets(MoonFlightApp* app){
    if(!app||!app->editor||!mode(app,"decal_mode"))return;
    const auto id=String(app->get_meta("decal_id",String()));
    const auto key=raw(id);
    const bool ready=moonflight::decal_info(key)!=nullptr;
    const bool selected=has_mark(app),erase=mode(app,"decal_erase"),select=mode(app,"decal_select");
    for(int i=0;i<3;++i){
        const auto& p=params[i];
        const double value=double(app->get_meta(p.key,p.initial))*(i==2?100.:1.);
        if(auto* input=field<SpinBox>(app,p.node);input&&!live_input_editing(input))
            input->set_value_no_signal(value);
        if(auto* slider=field<HSlider>(app,String(p.node)+"Slider"))
            slider->set_value_no_signal(i==0?std::log(std::max(p.low,value)):value);
    }
    if(auto* tile=field<GridContainer>(app,"AssemblyDecalTiles")){
        for(int i=0;i<tile->get_child_count();++i)
            if(auto* button=Object::cast_to<Button>(tile->get_child(i)))
                button->set_pressed_no_signal(String(button->get_meta("decal_asset_id",String()))==id);
    }
    if(auto* controls=field<VBoxContainer>(app,"AssemblyDecalSettings"))controls->set_visible(ready);
    for(const char* name:{"AssemblyDecalPlace","AssemblyDecalLeft","AssemblyDecalRight"})
        if(auto* b=field<Button>(app,name))b->set_disabled(!ready);
    if(auto* b=field<Button>(app,"AssemblyDecalPlace"))b->set_pressed_no_signal(ready&&!select&&!erase);
    if(auto* b=field<Button>(app,"AssemblyDecalSelect"))b->set_pressed_no_signal(select);
    if(auto* b=field<Button>(app,"AssemblyDecalErase"))b->set_pressed_no_signal(erase);
    if(auto* b=field<Button>(app,"AssemblyDecalDelete"))b->set_disabled(!selected);
    if(!ready){
        set_label(app,"AssemblyDecalName",u("未选择图案"));
        set_label(app,"AssemblyDecalStatus",u(erase?"点击已贴的图案进行擦除":select?"点击已贴的图案进行编辑":"请先从左侧图库选择图案"));
        for(const char* name:{"AssemblyDecalRate","AssemblyDecalCost","AssemblyDecalSize","AssemblyDecalUnitPrice","AssemblyDecalPrice"})
            set_label(app,name,String());
        return;
    }
    const String style=decal_style(key);
    const double width=double(app->get_meta("decal_width",1.));
    const auto* entry=moonflight::decal_info(key);
    const double height=entry?width*entry->ratio():0.;
    const auto rate=app->money_value(moonflight::decal_cost(key,1.,1.))+u(" / m²");
    const auto cost=app->money_value(decal_price(app,key,width));
    const auto status=erase?"擦除":selected?"已选中":select?"选择 / 移动":"放置";
    const String surface=selected?String(app->get_meta("decal_surface_name",String())):String();
    set_label(app,"AssemblyDecalStatus",(surface.is_empty()?u(status):surface)+u(" · ")+decal_name(key));
    set_label(app,"AssemblyDecalName",decal_name(key)+u(" · ")+style);
    set_label(app,"AssemblyDecalRate",u("单价  ")+rate);
    set_label(app,"AssemblyDecalCost",u("当前  ")+cost);
    set_label(app,"AssemblyDecalSize",String::num(width,2)+u(" × ")+String::num(height,2)+" m");
    set_label(app,"AssemblyDecalUnitPrice",style+u(" · ")+rate);
    set_label(app,"AssemblyDecalPrice",u("当前价格  ")+cost);
}

void clear_decal_tool(MoonFlightApp* app){
    reset_decal_selection(app);
    app->set_meta("decal_id",String());
    app->set_meta("decal_select",false);
    app->set_meta("decal_erase",false);
}

void close_decal_mode(MoonFlightApp* app){
    if(!mode(app,"decal_mode"))return;
    clear_decal_tool(app);
    app->set_meta("decal_mode",false);
}

void reset_decal_transform(MoonFlightApp* app){
    // A new stamp starts at the inspector defaults, even for the same design.
    // Opacity is independent of its size and rotation.
    for(const auto& p:{params[0],params[1]})app->set_meta(p.key,p.initial);
}

bool decal_palette_action(MoonFlightApp* app,const String& command){
    if(!command.begins_with("assembly_decal_"))return false;
    if(app->page!="assembly"||!app->editor)return true;
    if(command=="assembly_decal_toggle"){
        clear_decal_tool(app);
        app->set_meta("decal_mode",!mode(app,"decal_mode"));
        app->rebuild();
        return true;
    }
    if(!mode(app,"decal_mode"))return true;
    const String prefix="assembly_decal_pick:";
    const bool pick=command.begins_with(prefix);
    const auto id=pick?command.substr(prefix.length()):String(app->get_meta("decal_id",String()));
    if((pick||command=="assembly_decal_place")&&!moonflight::decal_info(raw(id)))return true;
    // Detach from the previous mark before changing the brush parameters.
    reset_decal_selection(app);
    if(pick)app->set_meta("decal_id",id);
    if(pick||command=="assembly_decal_place")reset_decal_transform(app);
    app->set_meta("decal_select",command=="assembly_decal_select");
    app->set_meta("decal_erase",command=="assembly_decal_erase");
    app->update_properties();
    return true;
}
}
