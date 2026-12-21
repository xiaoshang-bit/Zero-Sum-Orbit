#include "lunar_palette.hpp"
#include "part_library.hpp"
#include "godot/app.hpp"
#include "compact_numbers.hpp"
#include "core/assembly_placement.hpp"
#include "ship_layers.hpp"
#include "core/assembly_part.hpp"
#include "core/armor_frame.hpp"
#include "core/ciws_munition.hpp"
#include "core/part_limits.hpp"
#include <godot_cpp/classes/check_box.hpp>
#include "live_inputs.hpp"
#include "assembly_performance_profile.hpp"
#include "decal_palette.hpp"
#include "assembly_assessments.hpp"
#include "armor_frame_ui.hpp"
#include "workshop_chrome.hpp"
#include <cmath>
#include <godot_cpp/classes/style_box_flat.hpp>
#include <godot_cpp/classes/panel.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/range.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace moonflight;
namespace godot {
namespace {
String s(const std::string& value){return String::utf8(value.c_str());}
String cnum(double value,int digits=2){return s(compact_number(value,digits));}
std::string raw(const String& value){return value.utf8().get_data();}
String state(MoonFlightApp* app,const char* key,String fallback=""){return app->has_meta(key)?String(app->get_meta(key)):fallback;}
struct Group {const char* id;const char* name;};
constexpr Group groups[]={{"tank","燃料"},{"engine","发动机"},{"power","电力"},{"components","组件"},{"thermal","热控"},{"weapon","武器"},{"sensor","通讯"}};
constexpr Group component_tabs[]={{"components","全部组件"},{"rcs","RCS"},{"crew","乘员舱"},{"control","无人控制"},{"structure","结构"},{"separator","分离器"}};
std::string group_for(const std::string& category){
    if(category=="engine-chemical"||category=="engine-ntr"||category=="engine-fusion")return "engine";
    for(const auto& tab:component_tabs)if(category==tab.id)return "components";
    return category;
}
String last_engine_subcategory(MoonFlightApp* app){const auto saved=state(app,"assembly_engine_subcategory","engine-chemical");return (saved=="engine-ntr"||saved=="engine-fusion")?saved:String("engine-chemical");}
std::string engine_library_group(const Catalog& catalog,const Json& definition){
    if(definition.contains("fusionVariant")||text(definition,"engineKind")=="fusion")return "engine-fusion";
    if(!text(definition,"ntrVariant").empty()||text(definition,"engineKind")=="nuclear-thermal")return "engine-ntr";
    const auto engine=catalog.engines.find(text(definition,"engineId"));
    if(engine!=catalog.engines.end()&&text(*engine,"kind")=="nuclear-thermal")return "engine-ntr";
    // Developer engines may use a generic body with a nuclear-thermal single
    // propellant recipe. A single chemical monopropellant alone is insufficient.
    const auto fuel_id=text(definition,"fuelId");const auto fuel=catalog.fuels.find(fuel_id);
    if(fuel!=catalog.fuels.end()&&fuel->contains("recipe")&&(*fuel)["recipe"].is_object()&&(*fuel)["recipe"].size()==1&&(fuel_id.rfind("ntr-",0)==0||text(*fuel,"kind")=="nuclear-thermal"))return "engine-ntr";
    return "engine-chemical";
}
Ref<StyleBoxFlat> surface(Color fill,Color border=Color(0,0,0,0),int radius=0,int width=0,int margin=6){Ref<StyleBoxFlat> result;result.instantiate();result->set_bg_color(fill);result->set_border_color(border);result->set_border_width_all(width);result->set_corner_radius_all(radius);result->set_content_margin_all(margin);return result;}
void button_style(Button* button,Color fill,Color ink,int radius=11,int border=1,Color edge=Color::html(lunar_palette::edge),Color hover=Color(-1,-1,-1)){
    auto normal = surface(fill,edge,radius,border);
    auto highlighted = surface(hover.r<0?fill.lightened(.08):hover,Color::html(lunar_palette::edge_hover),radius,border);
    auto pressed = surface(Color::html(lunar_palette::selected),Color::html(lunar_palette::bone),radius,border);
    button->add_theme_stylebox_override("normal",normal);
    button->add_theme_stylebox_override("hover",highlighted);
    button->add_theme_stylebox_override("pressed",pressed);
    button->add_theme_stylebox_override("hover_pressed",pressed);
    button->add_theme_stylebox_override("disabled",surface(Color::html(lunar_palette::disabled),Color::html(lunar_palette::edge_soft),radius,border));
    button->add_theme_stylebox_override("focus",surface(Color(0,0,0,0),Color::html(lunar_palette::bone),radius,2));
    button->add_theme_color_override("font_color",ink);
    button->add_theme_color_override("font_hover_color",Color::html(lunar_palette::text_bright));
    button->add_theme_color_override("font_pressed_color",Color::html(lunar_palette::text_bright));
    button->add_theme_color_override("font_disabled_color",Color::html(lunar_palette::subdued));
    button->add_theme_font_size_override("font_size",14);
}
// The assembly stage keeps its own dark drafting surface even when the
// surrounding panels use paper colors. Keep captions on the stage light.
void stage_caption(Label* label, const char* default_color, const char* paper_color="#e5f0f2"){
    if(lunar_palette::second_sun()){
        label->add_theme_color_override("font_outline_color",Color::html("#0b3041e0"));
        label->add_theme_constant_override("outline_size",3);
    }
    label->add_theme_color_override("font_color",Color::html(lunar_palette::second_sun()?paper_color:default_color));
}
void header_style(Button* item,bool launch=false){
    if(!lunar_palette::second_sun()){
        button_style(item,Color::html(launch?lunar_palette::selected:lunar_palette::surface),
            Color::html(launch?lunar_palette::text_bright:lunar_palette::text),12,1,
            Color::html(launch?lunar_palette::bone:lunar_palette::edge));
        return;
    }
    const Color white(1,1,1);
    button_style(item,Color::html("#ec6856"),white,14,2,white);
    item->add_theme_stylebox_override("hover",surface(Color::html("#db5040"),white,14,2));
    auto pressed=surface(Color::html("#be4134"),white,14,2);
    for(const auto* mode:{"pressed","hover_pressed"})item->add_theme_stylebox_override(mode,pressed);
    for(const auto* mode:{"font_hover_color","font_pressed_color","font_hover_pressed_color","font_focus_color"})
        item->add_theme_color_override(mode,white);
}
void style_category(Button* item,bool active){
    if(!lunar_palette::second_sun()){
        button_style(item,Color::html(active?lunar_palette::selected:lunar_palette::surface),
            Color::html(active?lunar_palette::text_bright:lunar_palette::text),11);
        return;
    }
    const Color coral=Color::html("#ec6856");
    const Color ink=Color::html("#101a1e");
    const Color edge=Color::html("#fff6e8");
    button_style(item,coral,ink,9,0);
    item->add_theme_stylebox_override("hover",surface(Color::html("#ff8c74"),edge,9,1));
    const auto selected=surface(Color::html("#ff947e"),edge,9,2);
    for(const auto* mode:{"pressed","hover_pressed"})item->add_theme_stylebox_override(mode,selected);
    for(const auto* mode:{"normal","hover","pressed","hover_pressed","disabled","focus"}){
        Ref<StyleBoxFlat> shape=item->get_theme_stylebox(mode);
        shape->set_corner_radius(CORNER_TOP_LEFT,0);
        shape->set_corner_radius(CORNER_BOTTOM_LEFT,0);
    }
}
void style_placement(CheckBox* button){
    if(!lunar_palette::second_sun())return;
    const auto idle=surface(Color::html(lunar_palette::panel),Color(),15,0,4);
    const auto hover=surface(Color::html("#fffdf5"),Color::html("#ff8c74"),15,1,4);
    for(const auto* mode:{"normal","pressed"})button->add_theme_stylebox_override(mode,idle);
    for(const auto* mode:{"hover","hover_pressed"})button->add_theme_stylebox_override(mode,hover);
    for(const auto* mode:{"font_color","font_hover_color","font_pressed_color","font_hover_pressed_color"})
        button->add_theme_color_override(mode,Color::html(lunar_palette::text));
}
Control* background(MoonFlightApp* app,Control* parent,Vector2 at,Vector2 size,Color color){auto* result=memnew(Panel);parent->add_child(result);app->place(result,at,size);result->add_theme_stylebox_override("panel",surface(color));return result;}
VBoxContainer* scroll_column(MoonFlightApp* app,Control* parent,Vector2 at,Vector2 size){auto* scroll=memnew(ScrollContainer);parent->add_child(scroll);app->place(scroll,at,size);scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);auto* column=memnew(VBoxContainer);scroll->add_child(column);column->set_h_size_flags(Control::SIZE_EXPAND_FILL);column->add_theme_constant_override("separation",9);return column;}
Label* wrapped(MoonFlightApp* app,Control* parent,String value,int font=12){auto* result=app->label(parent,value,font);result->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);result->set_h_size_flags(Control::SIZE_EXPAND_FILL);if(font>=14)result->add_theme_color_override("font_color",Color::html(lunar_palette::text));return result;}
Json current_part(MoonFlightApp* app){if(!app->editor)return Json();for(const auto& part:app->editor->blueprint["parts"])if(std::find(app->editor->selection.begin(),app->editor->selection.end(),part["id"])!=app->editor->selection.end())return part;return Json();}
template<class T>T* object_meta(MoonFlightApp* app,const char* key){if(!app->has_meta(key))return nullptr;auto value=app->get_meta(key);if(value.get_type()!=Variant::OBJECT)return nullptr;Object* object=value.get_validated_object();return object?Object::cast_to<T>(object):nullptr;}
Range* palette_scroll_bar(ScrollContainer* scroll){Object* object=scroll->call("get_v_scroll_bar");return Object::cast_to<Range>(object);}
String palette_scroll_key(const String& category){return "assembly_palette_scroll_"+category.replace("-","_");}
void remember_palette_scroll(double value,MoonFlightApp* app,ScrollContainer* scroll,String category){
    if(object_meta<ScrollContainer>(app,"assembly_palette_scroll")!=scroll||bool(scroll->get_meta("restore_pending",false)))return;
    app->set_meta(palette_scroll_key(category),int(value));
}
void restore_palette_scroll(MoonFlightApp* app){
    auto* scroll=object_meta<ScrollContainer>(app,"assembly_palette_scroll");if(!scroll||!bool(scroll->get_meta("restore_pending",false))||!scroll->get_child_count())return;
    auto* column=Object::cast_to<Control>(scroll->get_child(0));auto* bar=palette_scroll_bar(scroll);
    // Godot clamps scroll values before its containers have laid out. Wait for
    // the actual content extent so a rebuild cannot overwrite the saved offset.
    if(!column||!bar||column->get_size().y<1||bar->get_page()<1||bar->get_max()+1<column->get_combined_minimum_size().y)return;
    const auto category=String(scroll->get_meta("category"));scroll->set_v_scroll(int(app->get_meta(palette_scroll_key(category),0)));
    scroll->set_meta("restore_pending",false);app->set_meta(palette_scroll_key(category),scroll->get_v_scroll());
}
void queue_palette_scroll_restore(MoonFlightApp* app){callable_mp_static(&restore_palette_scroll).bind(app).call_deferred();}
void fit_palette_card(Button* tile,VBoxContainer* content){
    // A wrapped caption contributes its full height to the card instead of
    // growing outside a fixed 32-pixel rectangle and over the following row.
    tile->set_custom_minimum_size({60,std::max(112.f,content->get_combined_minimum_size().y+8)});
}
void assembly_split_input(const Ref<InputEvent>& event,MoonFlightApp* app,Control* divider){
    Ref<InputEventMouseButton> button=event;Ref<InputEventMouseMotion> motion=event;
    if(button.is_valid()&&button->get_button_index()==MOUSE_BUTTON_LEFT){app->set_meta("assembly_split_drag",button->is_pressed());if(button->is_pressed())app->set_meta("assembly_split_grab_y",double(button->get_position().y));divider->accept_event();return;}
    if(motion.is_null()||!bool(app->get_meta("assembly_split_drag",false)))return;
    const float body=std::max(1.f,app->get_size().y-70),height=std::clamp(divider->get_position().y-70+motion->get_position().y-float(double(app->get_meta("assembly_split_grab_y",0.))),body*.18f,body*.82f);app->set_meta("assembly_split_ratio",double(height/body));
    auto* properties=Object::cast_to<Control>(app->screen->find_child("AssemblyPropertiesPanel",true,false));auto* demand=Object::cast_to<Control>(app->screen->find_child("AssemblyDemandPanel",true,false));if(!properties||!demand)return;
    properties->set_size({properties->get_size().x,height});divider->set_position({divider->get_position().x,70+height});demand->set_position({demand->get_position().x,70+height+7});demand->set_size({demand->get_size().x,body-height-7});
    for(int i=0;i<demand->get_child_count();++i)if(auto* scroll=Object::cast_to<ScrollContainer>(demand->get_child(i)))app->place(scroll,{12,8},demand->get_size()-Vector2(24,16));divider->accept_event();
}
void placement_checked(bool checked,MoonFlightApp* app,String key){if(key=="assembly_mirror"){try{app->editor->set_mirror_mode(checked,"x");app->update_properties();}catch(const std::exception& error){app->show_message(s(error.what()));app->rebuild();}}else app->set_meta(key,checked);if(app->canvas)app->canvas->queue_redraw();}
void redraw_previews(Node* node){for(int i=0;i<node->get_child_count();++i){auto* child=node->get_child(i);if(auto* preview=Object::cast_to<MoonFlightCanvas>(child))if(preview->context=="assembly_thumbnail"||preview->context=="assembly_part_preview")preview->queue_redraw();redraw_previews(child);}}
String description(MoonFlightApp* app,const Json& part){
    const auto& d=app->catalog->definition(part);const bool rcs=text(d,"category")=="rcs";String result=app->unit_value(number(d,"width")*(rcs?1000:1),rcs?"mm":"m",1)+s(" × ")+app->unit_value(number(d,"height")*(rcs?1000:1),rcs?"mm":"m",1)+s(" · ")+app->unit_value(number(d,"dryMassKg"),"kg",2)+"\n";
    auto priced=part;const bool palette_sample=text(part,"id")=="p-preview";if(palette_sample&&d.contains("capacityKg"))priced["fuelKg"]=number(d,"capacityKg");const auto price=app->catalog->cost_estimate(Json::array({priced}));
    result+=s("价格 ")+app->money_value(number(price,"totalUSD"))+s("（游戏估算）\n");if(number(price,"fuelUSD")>0)result+=s(palette_sample?"含初始满载工质 ":"含当前工质 ")+app->money_value(number(price,"fuelUSD"))+"\n";
    struct Field{const char* key;const char* name;const char* unit;};
    const Field fields[]={{"hp","耐久","HP"},{"crewCapacity","乘员容量","人"},{"crewDemand","人员管理需求","人"},{"capacityKg","推进剂容量","kg"},{"capacityWh","电池容量","Wh"},{"peakPowerW","峰值发电","W"},{"ratedGenerationW","额定发电","W"},{"powerW","额定耗电","W"},{"idlePowerW","待机耗电","W"},{"thrustN","推力","N"},{"forceN","每喷口推力","N"},{"ispSeconds","比冲","s"},{"panelAreaM2","面板面积","m²"},{"ratedCoolingW","额定散热","W"},{"metabolicHeatW","乘员代谢热","W"},{"searchRangeKm","搜索范围","km"},{"trackingRangeKm","雷达锁定范围","km"},{"communicationRangeKm","同型链路参考距离","km"},{"detectionAngleDeg","探测角","°"},{"capacityRounds","弹药容量","发"},{"maxTemperatureK","最高工作温度","K"}};
    for(const auto& field:fields)if(d.contains(field.key)&&number(d,field.key)>0){if((d.contains("ntrVariant")||d.contains("fusionVariant"))&&std::string(field.key)=="powerW")continue;result+=s(field.name)+s(" ")+app->unit_value(number(d,field.key),field.unit,std::string(field.key)=="crewCapacity"?0:number(d,field.key)<10?2:0)+"\n";}
    if(rcs){const auto resource=text(d,"resourceId");const auto fuel=app->catalog->fuels.find(resource);result+=s("工质 ")+app->tr_text(fuel==app->catalog->fuels.end()?resource:text(*fuel,"name",resource))+"\n";result+=s("喷口 ")+String::num_int64(int(number(d,"rcsDirectionCount",1)))+s(" 向 · 局部上 / 右 / 左\n");}
    if(d.contains("sphereVariant")){
        const auto& fluid=app->catalog->liquids.at(text(part,"fuelId"));
        result+=app->tr_text(text(fluid,"name"))+" · "+app->unit_value(number(part,"fuelKg"),"kg",1)+"\n";
    }
    if(d.contains("fusionVariant"))result+=app->tr_text(text(app->catalog->fuels.at("d-he3"),"description"))+"\n";
    if(text(d,"engineKind")=="nuclear-thermal"||d.contains("fusionVariant")){
        const auto fuel=text(part,"fuelId",text(d,"fuelId"));auto found=app->catalog->fuels.find(fuel);
        result+=s("工质 ")+app->tr_text(found==app->catalog->fuels.end()?fuel:text(*found,"name",fuel))+"\n";
        if(number(d,"massFlowKgS")>0)result+=s("额定流量 ")+app->unit_value(number(d,"massFlowKgS"),"kg/s",2)+"\n";
        if(number(d,"gasTemperatureK")>0)result+=s("出口工质温度 ")+app->unit_value(number(d,"gasTemperatureK"),"K",0)+"\n";
        if(number(d,"reactorThermalW")>0)result+=s("反应堆热功率 ")+app->unit_value(number(d,"reactorThermalW"),"W",0)+s("（非发电）\n");
        if(number(d,"controlPowerW")>0)result+=s("工作控制耗电 ")+app->unit_value(number(d,"controlPowerW"),"W",0)+"\n";
        result+=s("节流范围 0–100%（0%关闭）\n");
        if(number(d,"builtInCoolingAreaM2")>0)result+=s("自带散热面积 ")+app->unit_value(number(d,"builtInCoolingAreaM2"),"m²",1)+"\n";
    }
    if(text(d,"category")=="crew"){result+=s("初始乘员 ")+cnum(number(part,"crewCount",number(d,"crewCapacity")),0)+s(" / ")+cnum(number(d,"crewCapacity"),0)+s(" 人\n");result+=s("内舱净尺寸 ")+app->unit_value(number(d,"crewInternalLengthM"),"m",2)+s(" × ")+app->unit_value(number(d,"crewInternalDiameterM"),"m",2)+"\n";result+=s("净可用空间 ")+app->unit_value(number(d,"crewUsableVolumeM3"),"m³",1)+s(" · 每人 ")+app->unit_value(number(d,"crewVolumePerPersonM3"),"m³",1)+"\n";if(!flag(d,"crewAdultAccess"))result+=s("内舱净空不足，无法容纳乘员\n");}
    for(const auto& item:std::vector<std::pair<const char*,const char*>>{{"weaponId","kkv"},{"gunId","guns"},{"laserId","lasers"}})if(d.contains(item.first))for(const auto& spec:app->catalog->weapons[item.second])if(text(spec,"id")==text(d,item.first)){
        if(number(spec,"deltaVMS")>0)result+=s("弹体 Δv ")+app->unit_value(number(spec,"deltaVMS"),"m/s",0)+"\n";
        if(number(spec,"cruiseMS")>0)result+=s("巡航速度 ")+app->unit_value(number(spec,"cruiseMS"),"m/s",0)+"\n";
        if(is_ciws_weapon_spec(spec)){const auto ammunition=ciws_ammunition(spec,part);result+=s("弹药规格 ")+s(ammunition.cartridge_id)+"\n";result+=s("弹体质量 ")+app->unit_value(ammunition.mass_kg,"kg",3)+"\n";result+=s("弹丸初速 ")+app->unit_value(ammunition.speed_ms,"m/s",0)+"\n";}
        else{if(number(spec,"massKg")>0)result+=s("弹体质量 ")+app->unit_value(number(spec,"massKg"),"kg",2)+"\n";if(number(spec,"speedMS")>0)result+=s("弹丸速度 ")+app->unit_value(number(spec,"speedMS"),"m/s",0)+"\n";}
        if(number(spec,"rateHz")>0)result+=s("射速 ")+cnum(number(spec,"rateHz"),1)+s(" 发/s\n");
        if(number(spec,"rangeKm")>0)result+=s("有效范围 ")+app->unit_value(number(spec,"rangeKm"),"km",1)+"\n";
        if(number(spec,"electricalPowerW")>0){
            const double input=number(spec,"electricalPowerW"),output=input*number(spec,"opticalEfficiency");
            result+=s("光源输入 ")+app->unit_value(input,"W",0)+s(" · 出光 ")+app->unit_value(output,"W",0)+"\n";
            result+=s("废热 ")+app->unit_value(input-output,"W",0)+s(" · 电光效率 ")+cnum(number(spec,"opticalEfficiency")*100,0)+"%\n";
            result+=s("波长 ")+app->unit_value(number(spec,"wavelengthM")*1e9,"nm",0)+s(" · 光口径 ")+app->unit_value(number(spec,"apertureM"),"m",2)+"\n";
            result+=s("旋转范围 ")+cnum(number(spec,"gimbalMinDeg"),0)+s("°～")+cnum(number(spec,"gimbalMaxDeg"),0)+s("° · 过温停光 ")+app->unit_value(number(spec,"thermalCutoffK"),"K",0)+"\n";
        }
    }
    if(part.contains("armor"))result+=s("装甲 ")+String::num_int64(part["armor"].size())+s(" 层 · ")+app->unit_value(number(d,"armorMassKg"),"kg",1)+"\n";
    auto note=text(d,"description");if(!note.empty())result+=app->tr_text(note);return result;
}
void commit_name(MoonFlightApp* app,LineEdit* input){if(app&&!app->refreshing&&input)app->assembly_name_changed(input->get_text());}
void begin_name_edit(MoonFlightApp* app){if(app&&app->editor)app->editor->begin_edit();}
void end_name_edit(MoonFlightApp* app,LineEdit* input){if(!app||!app->editor)return;commit_name(app,input);app->editor->end_edit();}

}

bool assembly_workspace_input(MoonFlightApp* app,MoonFlightCanvas* view,const Ref<InputEvent>& event){
    if(!app||!app->editor||!view)return false;if(armor_frame_canvas_input(*app,view,event))return true;Ref<InputEventMouseButton> button=event;Ref<InputEventMouseMotion> motion=event;
    auto world=[&](Vector2 point){auto origin=view->get_size()*.5+Vector2(float(app->design_pan.x),float(app->design_pan.y));return Vec2d{(point.x-origin.x)/app->design_scale,-(point.y-origin.y)/app->design_scale};};
    if(button.is_valid()){
        if(button->get_button_index()==MOUSE_BUTTON_RIGHT){if(button->is_pressed()){app->editor->end_placement_drag(true);app->set_meta("assembly_box_select",true);app->set_meta("assembly_box_start",button->get_position());app->set_meta("assembly_box_end",button->get_position());app->dragging=false;app->pan_drag=false;}else if(bool(app->get_meta("assembly_box_select",false))){auto a=world(Vector2(app->get_meta("assembly_box_start"))),b=world(button->get_position());armor_frame_clear_node_selection(*app);app->editor->box_select(a.x,a.y,b.x,b.y,button->is_shift_pressed()||button->is_ctrl_pressed());app->set_meta("assembly_box_select",false);app->remove_meta("assembly_selection_dirty");app->update_properties();}view->queue_redraw();view->accept_event();return true;}
        if(button->get_button_index()==MOUSE_BUTTON_LEFT){
            if(button->is_pressed()){
                armor_frame_clear_node_selection(*app);app->editor->end_placement_drag(true);app->assembly_press_at=button->get_position();app->assembly_move_started=false;auto at=world(button->get_position());app->set_meta("assembly_drag_press_world",Vector2(float(at.x),float(at.y)));
                auto hit=ShipLayers(app->editor->blueprint["parts"]).pick([&](const Json& p){
                    return assembly_part_contains(*app->catalog,p,at);
                });
                if(!hit.empty()){bool selected=std::find(app->editor->selection.begin(),app->editor->selection.end(),Json(hit))!=app->editor->selection.end();if(button->is_shift_pressed()||button->is_ctrl_pressed())app->editor->select(hit,true);else if(!selected)app->editor->select(hit);app->dragging=std::find(app->editor->selection.begin(),app->editor->selection.end(),Json(hit))!=app->editor->selection.end();app->pan_drag=false;if(app->dragging)app->editor->begin_placement_drag(hit);}else{if(!button->is_shift_pressed()&&!button->is_ctrl_pressed())app->editor->selection=Json::array();app->dragging=false;app->pan_drag=true;}app->set_meta("assembly_selection_dirty",true);view->grab_focus();
            }else{{AssemblyProfileStage stage(*app,"release.normalize");app->editor->end_placement_drag(false);}app->dragging=app->pan_drag=app->assembly_move_started=false;if(app->has_meta("assembly_selection_dirty"))app->remove_meta("assembly_selection_dirty");{AssemblyProfileStage stage(*app,"release.properties");app->update_properties();}{AssemblyProfileStage stage(*app,"release.previews");redraw_previews(app->screen);}}view->queue_redraw();view->accept_event();return true;
        }
        if((button->get_button_index()==MOUSE_BUTTON_WHEEL_UP||button->get_button_index()==MOUSE_BUTTON_WHEEL_DOWN)&&button->is_pressed())redraw_previews(app->screen);
    }
    if(motion.is_valid()&&bool(app->get_meta("assembly_box_select",false))){app->set_meta("assembly_box_end",motion->get_position());view->queue_redraw();view->accept_event();return true;}
    if(motion.is_valid()&&app->dragging&&app->editor->placement_dragging()){
        if(!app->assembly_move_started&&(motion->get_position()-app->assembly_press_at).length()<5.f){view->accept_event();return true;}app->assembly_move_started=true;auto at=world(motion->get_position());auto start=Vector2(app->get_meta("assembly_drag_press_world",Vector2()));app->editor->update_placement_drag(at.x-start.x,at.y-start.y,double(app->get_meta("assembly_grid_step",.25)),bool(app->get_meta("assembly_surface_snap",true)),bool(app->get_meta("assembly_grid_lock",true)));view->queue_redraw();view->accept_event();return true;
    }
    return false;
}
void draw_assembly_workspace_overlay(MoonFlightApp* app,MoonFlightCanvas* view){
    if(!app||!view||bool(app->get_meta("decal_mode",false)))return;
    draw_armor_frame_handles(*app,view);if(!bool(app->get_meta("assembly_box_select",false)))return;auto a=Vector2(app->get_meta("assembly_box_start",Vector2())),b=Vector2(app->get_meta("assembly_box_end",a));Rect2 rect({std::min(a.x,b.x),std::min(a.y,b.y)},{std::abs(a.x-b.x),std::abs(a.y-b.y)});view->draw_rect(rect,Color(.90,.88,.83,.10));view->draw_rect(rect,Color(.90,.88,.83,.9),false,1.5,true);
}

void MoonFlightApp::build_assembly(){
    AssemblyProfileStage build_stage(*this,"page.build");
    editor->invalidate_revision();remove_meta("assembly_ship_info_revision");remove_meta("assembly_warnings_revision");
    const String warning_format=s(Json::array({raw(language),text(preferences,"lengthUnit","auto"),text(preferences,"speedUnit","auto"),text(preferences,"temperatureUnit","K"),text(preferences,"currency","CNY")}).dump());if(!has_meta("assembly_warning_display_format")||String(get_meta("assembly_warning_display_format"))!=warning_format){remove_meta("assembly_warning_visible_text");remove_meta("assembly_warning_tooltip_text");set_meta("assembly_warning_display_format",warning_format);}
    const auto size=get_size();if(size.x<1||size.y<1)return;workshop::compact_theme(this,screen);
    const bool paper=lunar_palette::second_sun();
    const float header=70,body=std::max(1.f,size.y-header);float left=std::clamp(size.x*.15f,210.f,300.f),right=std::clamp(size.x*.15f,255.f,320.f);if(size.x<=1100){left=190;right=240;}const float stage=std::max(1.f,size.x-left-right),rail=size.x<=1100?65.f:84.f;
    background(this,screen,{0,0},size,Color::html(lunar_palette::background));background(this,screen,{0,0},{size.x,header},Color::html(paper?lunar_palette::surface:lunar_palette::panel));
    if(size.x>=800)workshop::moon_seal(screen,{size.x-161,17});
    const bool decals=bool(get_meta("decal_mode",false));
    const float name_width=std::clamp(size.x*.20f,180.f,300.f);
    const float button_gap=size.x<1320?7.f:14.f;
    const float header_width=(size.x-name_width)/2-18;
    const float button_width=std::clamp(std::floor((header_width-3*button_gap)/4),44.f,92.f);
    auto* header_buttons=memnew(HBoxContainer);screen->add_child(header_buttons);
    place(header_buttons,{8,12},{header_width,46});header_buttons->add_theme_constant_override("separation",int(button_gap));
    for(const auto& item:std::vector<std::pair<String,String>>{{s("菜单"),"settings"},{s("蓝图"),"blueprints"},{s("实验室"),"lab"},{s("需求表"),"assembly_budget"}}){
        auto* item_button=button(header_buttons,item.first,item.second,{button_width,45});
        if(item.second=="lab")item_button->set_name("AssemblyLaboratory");
        header_style(item_button);
        item_button->add_theme_color_override("font_focus_color",Color(1,1,1));
        item_button->set_focus_mode(Control::FOCUS_ALL);
        item_button->add_theme_font_size_override("font_size",button_width<62?12:button_width<75?15:18);
        item_button->set_clip_text(true);
    }
    auto* name=memnew(LineEdit);screen->add_child(name);set_meta("assembly_name_input",name);name->set_name("AssemblyBlueprintName");place(name,{(size.x-name_width)/2,10},{name_width,50});name->set_text(s(text(editor->blueprint,"name","自定义飞船")));name->set_max_length(40);name->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);name->set_select_all_on_focus(true);name->add_theme_font_size_override("font_size",int(std::clamp(size.x*.0175f,20.f,28.f)));name->add_theme_stylebox_override("normal",surface(Color::html(lunar_palette::field),Color::html(lunar_palette::edge),12,1,8));name->add_theme_stylebox_override("focus",surface(Color(0,0,0,0),Color::html(lunar_palette::bone),12,2,8));wire_live_text(name,callable_mp(this,&MoonFlightApp::assembly_name_changed),callable_mp_static(&begin_name_edit).bind(this),callable_mp_static(&end_name_edit).bind(this,name));
    if(paper){
        const auto title=surface(Color::html(lunar_palette::panel),Color::html("#151917"),25,2,8);
        name->add_theme_stylebox_override("normal",title);
        name->add_theme_stylebox_override("focus",surface(Color(0,0,0,0),Color::html("#ec6856"),25,2,8));
    }
    auto* launch=button(screen,s("开始"),"launch",{92,45});place(launch,{size.x-108,12},{100,45});launch->set_focus_mode(Control::FOCUS_ALL);launch->set_disabled(editor->blueprint["parts"].empty());header_style(launch,true);launch->add_theme_font_size_override("font_size",18);

    auto category=raw(state(this,"assembly_category","tank"));if(category=="engine"){category=raw(last_engine_subcategory(this));set_meta("assembly_category",s(category));}auto group=group_for(category);bool known=false;for(const auto& item:groups)if(group==item.id)known=true;if(!known){category=group="tank";set_meta("assembly_category",String("tank"));}if(group=="engine")set_meta("assembly_engine_subcategory",s(category));
    const float library_height=decals?body-std::clamp(body*.25f,136.f,154.f):body*.62f;
    const String scroll_category=decals?String("decal"):s(category);
    auto* library=background(this,screen,{0,header},{left,library_height},Color::html(lunar_palette::panel));
    auto* list=scroll_column(this,library,{8,9},{left-16,library_height-18});
    auto* palette=Object::cast_to<ScrollContainer>(list->get_parent());palette->set_name("AssemblyPaletteScroll");palette->set_follow_focus(false);set_meta("assembly_palette_scroll",palette);palette->set_meta("category",scroll_category);palette->set_meta("restore_pending",true);
    if(auto* bar=palette_scroll_bar(palette))bar->connect("value_changed",callable_mp_static(&remember_palette_scroll).bind(this,palette,scroll_category));
    palette->connect("sort_children",callable_mp_static(&queue_palette_scroll_restore).bind(this));
    auto* preview_card=background(this,screen,{0,header+library_height},{left,body-library_height},Color::html(lunar_palette::surface));
    auto* preview_column=scroll_column(this,preview_card,{12,12},{left-24,body-library_height-24});
    if(decals){
        build_decal_library(this,list,preview_column);
        group.clear();
    }else{
        std::string title=category;for(const auto& item:groups)if(group==item.id)title=item.name;if(category=="engine-chemical")title="化学燃料发动机";else if(category=="engine-ntr")title="核热发动机";else if(category=="engine-fusion")title="概念型引擎";
        Json order=Json::array();try{order=Json::parse(raw(state(this,"assembly_catalog_order","[]")));}catch(...){}for(const auto& item:catalog->parts.items())if(std::find(order.begin(),order.end(),Json(item.key()))==order.end())order.push_back(item.key());std::vector<std::string> visible;
        for(const auto& id:order){
            if(!id.is_string())continue;
            auto type=id.get<std::string>();auto found=catalog->parts.find(type);
            if(found==catalog->parts.end()||legacy_separator_id(type))continue;
            auto kind=text(*found,"category");
            if(kind=="engine")kind=engine_library_group(*catalog,*found);
            bool matches=kind==category;
            if(category=="components")matches=group_for(kind)=="components";
            if(category=="separator")matches=kind=="structure"&&found->contains("separationMode");
            if(matches)visible.push_back(type);
        }
        if(category!="components")for(const auto& tab:component_tabs)if(category==tab.id)title=tab.name;
        auto* library_title=label(list,tr_text(title)+s(" · ")+String::num_int64(visible.size()),12);library_title->set_name("AssemblyPaletteHeader");library_title->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);library_title->add_theme_color_override("font_color",Color::html(lunar_palette::text));
        if(group=="engine"){
            auto* tabs=memnew(GridContainer);list->add_child(tabs);tabs->set_name("AssemblyEngineSubcategories");tabs->set_columns(2);tabs->set_h_size_flags(Control::SIZE_EXPAND_FILL);
            for(const auto& tab:std::vector<std::pair<const char*,const char*>>{{"engine-chemical","化学燃料发动机"},{"engine-ntr","核热发动机"},{"engine-fusion","概念型引擎"}}){
                auto* filter=button(tabs,s(tab.second),"assembly_category:"+s(tab.first),{0,size.x<=1100?46.f:34.f});filter->set_name("AssemblyEngineSubcategory_"+s(tab.first));filter->set_h_size_flags(Control::SIZE_EXPAND_FILL);filter->set_focus_mode(Control::FOCUS_ALL);filter->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);filter->set_toggle_mode(true);filter->set_pressed_no_signal(category==tab.first);button_style(filter,category==tab.first?Color::html(lunar_palette::selected):Color::html(lunar_palette::surface),category==tab.first?Color::html(lunar_palette::text_bright):Color::html(lunar_palette::text),10,1);filter->add_theme_font_size_override("font_size",size.x<=1100?11:12);
            }
        }
        if(group=="components"){
            auto* tabs=memnew(GridContainer);list->add_child(tabs);tabs->set_columns(2);
            tabs->set_h_size_flags(Control::SIZE_EXPAND_FILL);
            for(const auto& tab:component_tabs){
                auto* tab_button=button(tabs,s(tab.name),"assembly_category:"+s(tab.id),{0,28});
                tab_button->set_name("AssemblyComponentSubcategory_"+s(tab.id));
                tab_button->set_h_size_flags(Control::SIZE_EXPAND_FILL);
                tab_button->set_focus_mode(Control::FOCUS_ALL);
                tab_button->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
                tab_button->set_toggle_mode(true);
                tab_button->set_pressed_no_signal(category==tab.id);
                button_style(tab_button,category==tab.id?Color::html(lunar_palette::selected):Color::html(lunar_palette::surface),category==tab.id?Color::html(lunar_palette::text_bright):Color::html(lunar_palette::text),10,1);
                tab_button->add_theme_font_size_override("font_size",11);
            }
        }
        auto* tiles=memnew(GridContainer);list->add_child(tiles);tiles->set_name("AssemblyPaletteTiles");tiles->set_columns(2);tiles->set_h_size_flags(Control::SIZE_EXPAND_FILL);tiles->add_theme_constant_override("h_separation",9);tiles->add_theme_constant_override("v_separation",9);
        for(const auto& type:visible){
            const auto& def=catalog->parts.at(type);auto* tile=button(tiles,"","assembly_noop:"+s(type),{60,112});tile->set_meta("assembly_palette_type",s(type));tile->set_focus_mode(Control::FOCUS_ALL);tile->set_h_size_flags(Control::SIZE_EXPAND_FILL);tile->set_clip_contents(true);button_style(tile,Color::html(lunar_palette::surface),Color::html(lunar_palette::text),paper?7:10,paper?2:1,Color::html(lunar_palette::edge),Color::html(lunar_palette::hover));
            tile->connect("mouse_entered",callable_mp(this,&MoonFlightApp::assembly_palette_hover).bind(s(type)));tile->connect("focus_entered",callable_mp(this,&MoonFlightApp::assembly_palette_hover).bind(s(type)));tile->connect("gui_input",callable_mp(this,&MoonFlightApp::assembly_palette_input).bind(s(type)));auto sample=make_assembly_part(*catalog,type,"p-preview");tile->set_tooltip_text(tr_text(text(def,"name",type))+"\n"+description(this,sample));
            auto* content=memnew(VBoxContainer);tile->add_child(content);content->set_name("AssemblyPaletteCardContent");content->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);content->set_offset(SIDE_LEFT,4);content->set_offset(SIDE_TOP,4);content->set_offset(SIDE_RIGHT,-4);content->set_offset(SIDE_BOTTOM,-4);content->add_theme_constant_override("separation",6);content->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
            auto* thumbnail=make_canvas(content,"assembly_thumbnail");thumbnail->set_meta("assembly_preview_type",s(type));thumbnail->set_custom_minimum_size({0,70});thumbnail->set_h_size_flags(Control::SIZE_EXPAND_FILL);thumbnail->set_v_size_flags(Control::SIZE_FILL);thumbnail->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
            auto* caption=label(content,s(text(def,"name",type)),11);caption->set_name("AssemblyPaletteCaption");caption->add_theme_color_override("font_color",Color::html(lunar_palette::text));caption->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);caption->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);caption->set_h_size_flags(Control::SIZE_EXPAND_FILL);caption->set_v_size_flags(Control::SIZE_FILL);caption->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
            if(def.contains("trussVariant")||def.contains("separationMode")){
                content->add_theme_constant_override("separation",3);
                // Keep full precision in the part data for mating faces.
                auto metres=[](double value){return String::num_real(std::round(value*100.)/100.,false);};
                const auto span=metres(number(def,"width"))+s(" × ")+metres(number(def,"height"))+" m";
                auto* dimensions=label(content,span,10);
                dimensions->set_name("AssemblyPaletteDimensions");
                dimensions->add_theme_color_override("font_color",Color::html(lunar_palette::muted));
                dimensions->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);
                dimensions->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
                dimensions->set_h_size_flags(Control::SIZE_EXPAND_FILL);
                dimensions->set_v_size_flags(Control::SIZE_FILL);
                dimensions->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
            }
            content->connect("minimum_size_changed",callable_mp_static(&fit_palette_card).bind(tile,content));fit_palette_card(tile,content);
        }
        const auto preview_type=raw(state(this,"assembly_preview_type"));const bool preview_in_category=std::find(visible.begin(),visible.end(),preview_type)!=visible.end();
        if(!visible.empty()&&(!has_meta("assembly_preview_type")||(raw(state(this,"assembly_preview_mode"))=="palette"&&!preview_in_category))){set_meta("assembly_preview_type",s(visible.front()));set_meta("assembly_preview_part_id",String());}
        wrapped(this,preview_column,s("选中组件介绍"),size.x<=1100?18:22);auto* preview_host=memnew(Control);preview_column->add_child(preview_host);preview_host->set_custom_minimum_size({0,92});auto* preview=make_canvas(preview_host,"assembly_part_preview");preview->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);set_meta("assembly_preview_canvas",preview);if(has_meta("assembly_preview_draw_stamp"))remove_meta("assembly_preview_draw_stamp");set_meta("assembly_preview_name",wrapped(this,preview_column,"",14));set_meta("assembly_preview_info",wrapped(this,preview_column,"",12));

    }
    auto* stage_host=background(this,screen,{left,header},{stage,body},Color::html(paper?"#254e62":lunar_palette::background));stage_host->set_name("AssemblyStage");canvas=make_canvas(stage_host,"assembly");canvas->set_clip_contents(true);
    auto* category_rail=memnew(VBoxContainer);stage_host->add_child(category_rail);category_rail->set_name("AssemblyCategoryRail");place(category_rail,{0,10},{rail,body-90});category_rail->add_theme_constant_override("separation",size.x<=1100?6:10);
    const float category_height=std::min(size.x<=1100?34.f:44.f,
        std::max(28.f,std::floor((body-90.f-7.f*(size.x<=1100?6.f:10.f))/8.f)));
    auto add_category=[&](String caption,String command,String node,bool active){
        auto* item=button(category_rail,caption,command,{rail,category_height});
        item->set_focus_mode(Control::FOCUS_ALL);
        item->set_h_size_flags(Control::SIZE_EXPAND_FILL);
        item->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        item->set_toggle_mode(true);
        item->set_pressed_no_signal(active);
        style_category(item,active);
        if(active)for(const String mode:{"normal","hover","pressed","hover_pressed","disabled","focus"}){
            Ref<StyleBoxFlat> style=item->get_theme_stylebox(mode)->duplicate();
            style->set_border_width(SIDE_LEFT,3);
            style->set_border_color(Color::html(paper?"#fff6e8":lunar_palette::bone));
            item->add_theme_stylebox_override(mode,style);
        }
        item->set_name(node);
        item->add_theme_font_size_override("font_size",size.x<=1100?13:17);
        return item;
    };
    for(const auto& item:groups)
        add_category(s(item.name),"assembly_category:"+s(item.id),"AssemblyCategory_"+s(item.id),group==item.id);
    auto* paint=add_category(s("涂鸦"),"assembly_decal_toggle","AssemblyDecalToggle",decals);
    paint->set_tooltip_text(s(decals?"返回零件栏":"打开涂鸦图库"));
    auto* toolbar=memnew(GridContainer);stage_host->add_child(toolbar);set_meta("assembly_toolbar",toolbar);const float toolbar_width=std::max(100.f,stage-rail-30);place(toolbar,{rail+18,9},{toolbar_width,0});const int toolbar_columns=std::max(2,std::min(10,int(toolbar_width/76)));toolbar->set_columns(toolbar_columns);toolbar->add_theme_constant_override("h_separation",7);toolbar->add_theme_constant_override("v_separation",7);
    if(decals){
        build_decal_toolbar(this,toolbar,toolbar_width);
    }else{
        for(const auto& item:std::vector<std::pair<String,String>>{{s("清空"),"assembly_clear"},{s("撤销"),"undo"},{s("删除"),"delete"},{s("复制"),"duplicate"},{s("左转90°"),"assembly_rotate_left"},{s("右转90°"),"assembly_rotate_right"},{s("上下翻转"),"assembly_flip_x"},{s("左右翻转"),"assembly_flip_y"},{s("居中"),"assembly_fit"},{s("外部视角"),"assembly_external_view"}}){auto* tool=button(toolbar,item.first,item.second,{0,33});tool->set_meta("assembly_command",item.second);button_style(tool,Color::html(paper?lunar_palette::panel:lunar_palette::surface),Color::html(lunar_palette::text),paper?16:10,paper?0:1);tool->add_theme_font_size_override("font_size",size.x<=1100?11:13);tool->set_focus_mode(Control::FOCUS_ALL);if(item.second=="undo")tool->set_disabled(!editor->summary().value("canUndo",false));else if(item.second!="assembly_clear"&&item.second!="assembly_fit"&&item.second!="assembly_external_view")tool->set_disabled(editor->selection.empty());if(item.second=="assembly_external_view"){tool->set_name("AssemblyExternalView");tool->set_toggle_mode(true);tool->set_pressed_no_signal(bool(get_meta("assembly_external_view",false)));tool->set_tooltip_text(s("切换完整外部外观；关闭后恢复编辑透视。"));}}
        const float controls_y=9+40*std::ceil(10.f/toolbar_columns);
        auto* placement=memnew(HBoxContainer);stage_host->add_child(placement);placement->set_name("AssemblyPlacementOptions");place(placement,{rail+18,controls_y},{toolbar_width,30});placement->add_theme_constant_override("separation",8);
        for(const auto& mode:std::vector<std::pair<const char*,const char*>>{{"镜像","assembly_mirror"},{"边缘吸附","assembly_surface_snap"},{"网格锁定","assembly_grid_lock"}}){
            const std::string key=mode.second;auto* control=memnew(CheckBox);placement->add_child(control);
            control->set_name(key=="assembly_mirror"?"AssemblyMirror":key=="assembly_surface_snap"?"AssemblySurfaceSnap":"AssemblyGridLock");
            control->set_text(s(mode.first));control->set_pressed_no_signal(key=="assembly_mirror"?editor->mirror_enabled():bool(get_meta(mode.second,true)));
            control->add_theme_font_size_override("font_size",size.x<=1100?10:12);
            style_placement(control);
            control->set_tooltip_text(s(key=="assembly_mirror"?"沿 X 中轴上下镜像；放置与移动会同步另一侧，质心回到中轴时合并。":key=="assembly_surface_snap"?"贴合零件的真实外表面；中轴吸附独立生效，可以同时贴面和对中。表面接触优先于网格。":"按零件质心对齐网格；中轴吸附独立生效，网格不会覆盖有效的贴面或对中位置。"));
            control->connect("toggled",callable_mp_static(&placement_checked).bind(this,s(mode.second)));
        }
        auto* step=spin(placement,s("步长 / m"),"assembly_grid_step",double(get_meta("assembly_grid_step",.25)),.01,10,.01);step->set_name("AssemblyGridStep");step->set_custom_minimum_size({size.x<=1100?65.f:84.f,28});step->get_line_edit()->set_expand_to_text_length_enabled(false);step->get_line_edit()->add_theme_font_size_override("font_size",11);
        if(paper)for(int i=0;i<placement->get_child_count();++i)
            if(auto* label=Object::cast_to<Label>(placement->get_child(i)))stage_caption(label,lunar_palette::text);
    }
    auto* hint=label(stage_host,s(decals?"左键贴图 · 按住右键旋转 · Shift + 右键缩放 · Delete 删除 · Esc 取消放置":"右键框选 · Shift 点选 · 中键平移 · Q/E 旋转 · Delete 删除 · F 居中 · Esc 取消放置"),size.x<=1100?10:11);hint->set_name("AssemblyOperationHint");place(hint,{rail+8,body-22},{stage-rail-16,22});stage_caption(hint,lunar_palette::muted);hint->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);hint->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);set_meta("assembly_status_position",Vector2(left+rail+12,size.y-46));set_meta("assembly_status_size",Vector2(std::max(1.f,stage-rail-24),22));

    bool budget_open=bool(get_meta("assembly_budget_open",true));const float property_height=budget_open?body*float(std::clamp(double(get_meta("assembly_split_ratio",.68)),.18,.82)):body;
    auto* properties=background(this,screen,{size.x-right,header},{right,property_height},Color::html(lunar_palette::panel));properties->set_name("AssemblyPropertiesPanel");properties->set_clip_contents(true);build_assembly_inspector(properties);
    if(budget_open){auto* panel=background(this,screen,{size.x-right,header+property_height+7},{right,body-property_height-7},Color::html(lunar_palette::surface));panel->set_name("AssemblyDemandPanel");panel->set_clip_contents(true);auto* col=scroll_column(this,panel,{12,8},{right-24,body-property_height-16});build_demand_charts(col,false);auto* divider=background(this,screen,{size.x-right,header+property_height},{right,7},Color::html(lunar_palette::edge));divider->set_name("AssemblyPanelDivider");divider->set_default_cursor_shape(Control::CURSOR_VSIZE);divider->set_tooltip_text(s("上下拖动：调整属性与需求表的显示空间"));divider->connect("gui_input",callable_mp_static(&assembly_split_input).bind(this,divider));}
    // Ship information sits over the canvas at the top right with no panel behind it,
    // so it no longer competes with the inspector for the right column or spills
    // text over a panel edge.
    float ship_width=std::clamp(stage*.42f,225.f,335.f);
    auto* ghost=make_canvas(screen,"assembly_drag");ghost->set_name("AssemblyDragPreview");ghost->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);ghost->set_modulate(Color(1,1,1,.82));set_meta("assembly_drag_canvas",ghost);
    const bool compact_ship=decals&&rail+18+toolbar->get_size().x>stage-ship_width-24;
    const float ship_y=compact_ship?17+40*std::ceil(10.f/toolbar->get_columns()):14;
    auto* ship=memnew(VBoxContainer);screen->add_child(ship);ship->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);ship->add_theme_constant_override("separation",3);place(ship,{left+stage-ship_width-18,header+ship_y},{ship_width,250});
    auto* ship_title=label(ship,s("飞船信息"),16);stage_caption(ship_title,lunar_palette::text,"#fffef8");ship_title->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);ship_title->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);
    auto* ship_info=wrapped(this,ship,"",12);ship_info->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);stage_caption(ship_info,lunar_palette::muted);ship_info->set_meta("compact_info",compact_ship);set_meta("assembly_ship_information",ship_info);if(has_meta("assembly_ship_info_stamp"))remove_meta("assembly_ship_info_stamp");set_meta("assembly_ship_info_usec",int64_t(0));refresh_assembly_preview();if(bool(get_meta("assembly_fit_pending",false))&&canvas&&canvas->get_size().x>=200&&canvas->get_size().y>=160){fit_assembly_view();remove_meta("assembly_fit_pending");}
}

void MoonFlightApp::assembly_name_changed(String value){if(refreshing||!editor)return;auto* input=object_meta<LineEdit>(this,"assembly_name_input");bool typing=input&&live_input_editing(input);value=value.substr(0,40);if(typing&&value.strip_edges().is_empty())return;if(!typing){value=value.strip_edges();if(value.is_empty())value=s("自定义飞船");}try{editor->rename(raw(value));if(input&&!typing&&input->get_text()!=value)input->set_text(value);}catch(const std::exception& error){show_message(s(error.what()));if(input&&!typing)input->set_text(s(text(editor->blueprint,"name")));}}
void MoonFlightApp::assembly_category_changed(String category){if(!editor)return;close_decal_mode(this);if(category=="engine")category=last_engine_subcategory(this);if(category=="engine-chemical"||category=="engine-ntr"||category=="engine-fusion")set_meta("assembly_engine_subcategory",category);set_meta("assembly_category",category);set_meta("assembly_preview_mode",String("palette"));auto selected=current_part(this);if(!selected.is_null()){selected.erase("x");selected.erase("y");set_meta("assembly_selection_preview_stamp",s(selected.dump()));}rebuild();}
void MoonFlightApp::assembly_palette_hover(String type_id){if(!catalog||!catalog->parts.contains(raw(type_id))||legacy_separator_id(raw(type_id)))return;set_meta("assembly_preview_type",type_id);set_meta("assembly_preview_part_id",String());set_meta("assembly_preview_mode",String("palette"));refresh_assembly_preview();}
void MoonFlightApp::assembly_palette_input(const Ref<InputEvent>& event,String type_id){
    // Parts are dragged out of the library: pressing a tile arms the type and the
    // part is created where the pointer is released over the canvas, not on click.
    if(!editor||!catalog||legacy_separator_id(raw(type_id)))return;Ref<InputEventMouseButton> button=event;if(button.is_null()||button->get_button_index()!=MOUSE_BUTTON_LEFT)return;
    if(button->is_pressed()){assembly_palette_type=type_id;assembly_palette_press=assembly_palette_pointer=button->get_global_position();if(canvas)canvas->queue_redraw();if(has_meta("assembly_drag_canvas"))if(auto* c=Object::cast_to<Control>(get_meta("assembly_drag_canvas").get_validated_object()))c->queue_redraw();return;}
    if(assembly_palette_type.is_empty())return;
    auto type=raw(assembly_palette_type);assembly_palette_type=String();if(canvas)canvas->queue_redraw();
    if(!canvas||raw(type_id)!=type||!catalog->parts.contains(type))return;
    auto release=button->get_global_position();auto rect=canvas->get_global_rect();
    if(!rect.has_point(release)||(release-assembly_palette_press).length()<4)return;
    try{
        auto center=canvas->get_size()*.5+Vector2(float(design_pan.x),float(design_pan.y));auto local=release-rect.position-center;
        editor->begin_edit();try{auto initial=make_assembly_part(*catalog,type,"p-placement");const auto offset=assembly_part_center(*catalog,initial);editor->add_part(type,double(local.x)/design_scale-offset.x,-double(local.y)/design_scale-offset.y,false);const auto host=type=="armor-frame"?armor_frame_drop_host(*catalog,editor->blueprint["parts"],{double(local.x)/design_scale,-double(local.y)/design_scale}):std::string();if(!host.empty())editor->frame_command("fit",{{"hostId",host}});else{bool grid=bool(get_meta("assembly_grid_lock",true)),surface=bool(get_meta("assembly_surface_snap",true));editor->snap_selected(double(get_meta("assembly_grid_step",.25)),surface,grid);}editor->end_edit();}catch(...){editor->end_edit(true);throw;}update_properties();rebuild();
    }catch(const std::exception& error){show_message(s(error.what()));}
}

void MoonFlightApp::refresh_assembly_preview(){
    if(page!="assembly"||!editor||!catalog)return;
    if(bool(get_meta("assembly_fit_pending",false))&&canvas&&canvas->get_size().x>=200&&canvas->get_size().y>=160){fit_assembly_view();remove_meta("assembly_fit_pending");}
    try{
        restore_palette_scroll(this);
        // Restore only after the new scroll container has completed its layout.
        if(has_meta("assembly_armor_scroll"))if(auto* scroll=Object::cast_to<ScrollContainer>(screen->find_child("AssemblyPropertiesScroll",true,false)))if(scroll->get_child_count()>0&&Object::cast_to<Control>(scroll->get_child(0))->get_size().y>1){scroll->set_v_scroll(int(get_meta("assembly_armor_scroll")));remove_meta("assembly_armor_scroll");}

        if(auto* preview=object_meta<MoonFlightCanvas>(this,"assembly_preview_canvas")){auto size=preview->get_size();auto old=Vector2(get_meta("assembly_preview_extent",Vector2()));if(size!=old){set_meta("assembly_preview_extent",size);preview->queue_redraw();}}
        if(auto* input=object_meta<LineEdit>(this,"assembly_name_input"))if(!input->has_focus()){String name=s(text(editor->blueprint,"name","自定义飞船"));if(input->get_text()!=name)input->set_text(name);}
        const bool decals=bool(get_meta("decal_mode",false));
        if(!decals){
            if(auto* toolbar=object_meta<GridContainer>(this,"assembly_toolbar"))for(int i=0;i<toolbar->get_child_count();++i)if(auto* tool=Object::cast_to<Button>(toolbar->get_child(i))){String command=tool->get_meta("assembly_command",String());if(command=="delete"||command=="duplicate"||command=="assembly_rotate_left"||command=="assembly_rotate_right"||command=="assembly_flip_x"||command=="assembly_flip_y")tool->set_disabled(editor->selection.empty());}
            if(auto* mirror=Object::cast_to<CheckBox>(screen->find_child("AssemblyMirror",true,false)))mirror->set_pressed_no_signal(editor->mirror_enabled());
            auto selected=current_part(this),visual=selected;if(!visual.is_null()){visual.erase("x");visual.erase("y");}String stamp=visual.is_null()?String():s(visual.dump());if(stamp!=state(this,"assembly_selection_preview_stamp")){set_meta("assembly_selection_preview_stamp",stamp);if(!selected.is_null()){set_meta("assembly_preview_part_id",s(text(selected,"id")));set_meta("assembly_preview_type",s(text(selected,"typeId")));set_meta("assembly_preview_mode",String("selection"));}}
            auto type=raw(state(this,"assembly_preview_type"));if(catalog->parts.contains(type)){Json preview_part;if(state(this,"assembly_preview_mode")=="selection"){auto id=raw(state(this,"assembly_preview_part_id"));for(const auto& part:editor->blueprint["parts"])if(text(part,"id")==id){preview_part=part;break;}}if(preview_part.is_null())preview_part=make_assembly_part(*catalog,type,"p-preview");if(auto* name=object_meta<Label>(this,"assembly_preview_name"))name->set_text(tr_text(text(catalog->definition(preview_part),"name",type)));if(auto* info=object_meta<Label>(this,"assembly_preview_info"))info->set_text(description(this,preview_part));String content=s(preview_part.dump());if(content!=state(this,"assembly_preview_draw_stamp")){set_meta("assembly_preview_draw_stamp",content);if(auto* view=object_meta<MoonFlightCanvas>(this,"assembly_preview_canvas"))view->queue_redraw();}}
        }
        auto* info=object_meta<Label>(this,"assembly_ship_information");if(!info)return;auto now=Time::get_singleton()->get_ticks_usec();auto previous=has_meta("assembly_ship_info_usec")?uint64_t(int64_t(get_meta("assembly_ship_info_usec"))):0;if(previous&&now-previous<100000)return;set_meta("assembly_ship_info_usec",int64_t(now));if(editor->placement_dragging())return;const auto revision=int64_t(editor->revision());if(has_meta("assembly_ship_info_revision")&&int64_t(get_meta("assembly_ship_info_revision"))==revision)return;set_meta("assembly_ship_info_revision",revision);refresh_assembly_armor();
        Json summary;{AssemblyProfileStage stage(*this,"summary.mass_connections");summary=editor->summary();}if(auto* toolbar=object_meta<GridContainer>(this,"assembly_toolbar"))for(int i=0;i<toolbar->get_child_count();++i)if(auto* tool=Object::cast_to<Button>(toolbar->get_child(i))){
            const String cmd=tool->get_meta("assembly_command",String());
            if(cmd=="undo")tool->set_disabled(!summary.value("canUndo",false));
            if(cmd=="redo")tool->set_disabled(!summary.value("canRedo",false));
        }
        double thrust=0,net=0,dv=0;{AssemblyProfileStage stage(*this,"summary.propulsion");assembly_assessments().prepare(*catalog);for(const auto& group:summary["components"]){const auto& drive=assembly_body_propulsion(*catalog,group);thrust+=number(drive,"thrustN");net+=number(drive,"netThrustN");dv=std::max(dv,number(drive,"deltaVMS"));}}
        String value=s("零件 ")+String::num_int64(editor->blueprint["parts"].size())+" / "+String::num_int64(MAX_BLUEPRINT_PARTS)+"\n"+s("独立船体 ")+String::num_int64(summary["components"].size())+"\n"+s("总质量 ")+unit_value(number(summary,"massKg"),"kg",1)+"\n"+s("干质量 ")+unit_value(number(summary,"dryMassKg"),"kg",1)+"\n"+s("装甲 ")+unit_value(number(summary,"armorMassKg"),"kg",1)+"\n"+s("推进剂 ")+unit_value(number(summary,"fuelKg"),"kg",1)+"\n"+s("推力 ")+unit_value(thrust,"N",1)+"\n"+s("估算 Δv ")+unit_value(dv,"m/s",0)+"\n"+s("推重比 ")+cnum(number(summary,"massKg")>0?net/(number(summary,"massKg")*G0):0,3)+"\n"+s("电量 ")+unit_value(number(summary,"energyWh"),"Wh",1)+" / "+unit_value(number(summary,"capacityWh"),"Wh",1);
        const bool compact=bool(info->get_meta("compact_info",false));
        if(compact)value=s("总质量 ")+unit_value(number(summary,"massKg"),"kg",1);
        const auto costs=catalog->cost_estimate(editor->blueprint["parts"]);
        value+="\n"+s("总造价 ")+money_value(number(costs,"totalUSD"))+s("（游戏估算）");
        if(number(costs,"decalUSD")>0)value+="\n"+s("其中涂鸦 ")+money_value(number(costs,"decalUSD"));
        if(!compact&&(number(costs,"tankMaterialUSD")>0||number(costs,"tankFrameUSD")>0))value+="\n"+s("其中罐体强化 ")+money_value(number(costs,"tankMaterialUSD"))+s(" · 框架 ")+money_value(number(costs,"tankFrameUSD"));
        if(editor->blueprint["parts"].empty())value+="\n\n"+s("请从零件库添加零件。");
        info->set_text(value);
    }catch(const std::exception& error){if(auto* info=object_meta<Label>(this,"assembly_ship_information"))info->set_text(s(error.what()));}
}
}
