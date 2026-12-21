#include "godot/app.hpp"
#include "live_inputs.hpp"
#include "decal_palette.hpp"
#include "compact_numbers.hpp"
#include "assembly_performance_profile.hpp"
#include "core/tank_materials.hpp"
#include "core/fusion_geometry.hpp"
#include "core/part_limits.hpp"
#include "core/armor_frame.hpp"
#include "core/ciws_geometry.hpp"
#include "core/kkv.hpp"
#include "core/vls_storage.hpp"
#include "armor_frame_ui.hpp"
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& s){return String::utf8(s.c_str());}
std::string raw(const String& s){return s.utf8().get_data();}
Json selected(MoonFlightApp* a){for(auto& p:a->editor->blueprint["parts"])if(std::find(a->editor->selection.begin(),a->editor->selection.end(),p["id"])!=a->editor->selection.end())return p;return Json();}
void refresh_inspector_panel(MoonFlightApp* app){
    app->set_meta("assembly_inspector_refresh_queued",false);
    if(app->page!="assembly"||!app->screen||!app->editor||app->editor->placement_dragging()||app->refreshing)return;
    auto* panel=Object::cast_to<Control>(app->screen->find_child("AssemblyPropertiesPanel",true,false));if(!panel)return;
    AssemblyProfileStage stage(*app,"selection.inspector");
    // Changing the selected part replaces only its controls. Rebuilding the
    // whole workspace also invalidated topology, budgets and every thumbnail.
    app->refreshing=true;finish_live_inputs(panel);app->selection_label=nullptr;app->property_x=app->property_y=app->property_angle=app->property_width=app->property_height=nullptr;
    while(panel->get_child_count()){auto* child=panel->get_child(0);panel->remove_child(child);child->queue_free();}
    try{app->build_assembly_inspector(panel);}catch(const std::exception& error){app->refreshing=false;app->show_message(u("属性加载失败：")+u(error.what()));return;}app->refreshing=false;app->update_properties();
}
}
void MoonFlightApp::build_assembly_inspector(Control* parent){
    auto* scroll=memnew(ScrollContainer);parent->add_child(scroll);scroll->set_name("AssemblyPropertiesScroll");place(scroll,{12,12},parent->get_size()-Vector2(24,24));scroll->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);scroll->set_offset(SIDE_LEFT,12);scroll->set_offset(SIDE_TOP,12);scroll->set_offset(SIDE_RIGHT,-12);scroll->set_offset(SIDE_BOTTOM,-12);scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);auto* col=memnew(VBoxContainer);scroll->add_child(col);col->set_h_size_flags(Control::SIZE_EXPAND_FILL);col->add_theme_constant_override("separation",7);
    if(bool(get_meta("decal_mode",false))){
        build_decal_inspector(this,col);
        return;
    }
    label(col,u("属性"),24);selection_label=label(col,"",12);selection_label->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    auto p=selected(this);set_meta("assembly_selection",p.is_null()?String():u(text(p,"id")));if(p.is_null())return;const auto& d=catalog->definition(p);
    auto* transform=memnew(HBoxContainer);col->add_child(transform);transform->add_theme_constant_override("separation",5);auto compact=[&](String caption,String field,double value,double low,double high,double step){auto* cell=memnew(VBoxContainer);transform->add_child(cell);cell->set_h_size_flags(Control::SIZE_EXPAND_FILL);auto* input=spin(cell,caption,field,value,low,high,step);input->set_custom_minimum_size({0,30});input->get_line_edit()->add_theme_constant_override("minimum_character_width",3);input->get_line_edit()->add_theme_font_size_override("font_size",12);input->get_line_edit()->set_expand_to_text_length_enabled(false);return input;};
    property_x=compact("X / m","part_x",number(p,"x"),-MAX_BLUEPRINT_COORDINATE_M,MAX_BLUEPRINT_COORDINATE_M,.25);property_y=compact("Y / m","part_y",number(p,"y"),-MAX_BLUEPRINT_COORDINATE_M,MAX_BLUEPRINT_COORDINATE_M,.25);property_angle=compact(u("旋转 / °"),"part_angle",number(p,"angle")*180/PI,-3600,3600,90);
    bool resizable=flag(d,"resizable",text(d,"category")=="tank"||number(d,"capacityWh")>0||number(d,"peakPowerW")>0);
    if(resizable){property_width=spin(col,u("宽度 / m"),"part_width",std::round(number(d,"designWidth",number(d,"width"))*10)/10,.05,100,.1);property_height=spin(col,u("高度 / m"),"part_height",std::round(number(d,"designHeight",number(d,"height"))*10)/10,.05,100,.1);}
    auto choose=[&](const std::string& key,String caption,const Json& values){label(col,caption,12);auto* o=option(col,"assembly_choice:"+u(key));o->set_name("AssemblyChoice_"+u(key));Json keys=Json::array();int i=0;for(auto& value:values){std::string id=value.is_string()?value.get<std::string>():text(value,"id");keys.push_back(id);o->add_item(u(value.is_string()?id:text(value,"name",id)));if(id==text(p,key,text(d,key)))o->select(i);++i;}set_meta("assembly_values_"+u(key),u(keys.dump()));};
    auto category=text(d,"category");
    if(category=="rcs"){
        label(col,u("喷口配置"),12);auto* mode=option(col,"assembly_rcs_direction_count");mode->set_name("AssemblyRcsDirectionCount");for(const char* name:{"单向","双向","三向"})mode->add_item(u(name));mode->select(std::clamp(int(number(p,"rcsDirectionCount",number(d,"rcsDirectionCount",1)))-1,0,2));
        auto* note=label(col,u("单向：上；双向：上、右；三向：上、右、左。主体朝向保持不变，实际喷口方向随零件旋转及镜像变化。"),11);note->set_name("AssemblyRcsDirectionNote");note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    }
    if(category=="tank"){
        Json liquids=Json::array();for(auto& item:catalog->liquids.items()){if(!can_store_liquid(d,item.key()))continue;auto v=item.value();v["name"]=raw(tr_text(text(v,"name",item.key())));v["id"]=item.key();liquids.push_back(v);}choose("fuelId",u("装载介质"),liquids);
        if(d.contains("sphereVariant")){
            auto* hint=label(col,tr_text(text(catalog->fuels.at("d-he3"),"description")),12);
            hint->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        }else{
        choose("tankMaterial",u("油箱材质"),tank_material_options());
        String protection=number(d,"tankProtectionMm")>0?u("本体防弹加成：")+u(text(catalog->materials.at(text(d,"tankProtectionMaterialId")),"name"))+u(" · 5 mm · 零间隙\n材料费 ")+money_value(number(d,"tankMaterialCostUSD"))+u("；不占外装甲层，也不增加装甲质量或外形。"):u("此材质仅改变罐体外观，无额外防弹加成。");auto* material_note=label(col,protection,11);material_note->set_name("AssemblyTankMaterialNote");material_note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        }
        spin(col,u("推进剂 / kg"),"assembly_value:fuelKg",number(p,"fuelKg"),0,number(d,"capacityKg"),.1);button(col,u("装满推进剂"),"assembly_fill:fuelKg");
    }
    if(number(d,"capacityWh")>0){spin(col,u("初始电量 / Wh"),"assembly_value:chargeWh",number(p,"chargeWh"),0,number(d,"capacityWh"),1);button(col,u("充满电池"),"assembly_fill:chargeWh");}
    if(category=="crew"){
        choose("tankMaterial",u("舱体材质（与燃料舱共用）"),tank_material_options());
        String protection=number(d,"tankProtectionMm")>0?u("本体防弹加成：")+u(text(catalog->materials.at(text(d,"tankProtectionMaterialId")),"name"))+u(" · 5 mm · 零间隙\n材料费 ")+money_value(number(d,"tankMaterialCostUSD"))+u("；不创建真实装甲层，不增加装甲质量或外形。"):u("此材质改变舱体外观，无额外防弹加成。框架与外装甲另行设置。");auto* material_note=label(col,protection,11);material_note->set_name("AssemblyCrewMaterialNote");material_note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        auto* occupants=spin(col,u("乘员数 / 容量 ")+u(compact_number(number(d,"crewCapacity"),0))+u(" 人"),"assembly_value:crewCount",number(p,"crewCount",number(d,"crewCapacity")),0,number(d,"crewCapacity"),1);occupants->set_name("AssemblyCrewCount");occupants->set_use_rounded_values(true);
        String space_note=u("内舱净尺寸 ")+u(compact_number(number(d,"crewInternalLengthM"),2))+u(" × ")+u(compact_number(number(d,"crewInternalDiameterM"),2))+u(" m\n净可用空间 ")+u(compact_number(number(d,"crewUsableVolumeM3"),2))+u(" m³；每人 ")+u(compact_number(number(d,"crewVolumePerPersonM3"),1))+u(" m³。已扣除设备和通道空间。\n");
        if(!flag(d,"crewAdultAccess"))space_note+=u("当前内舱长度或直径不足，无法容纳完整乘员位置。\n");
        space_note+=u("容量按实际净空间向下取整。扩大舱体不会自动增加乘员；人员管理需求仍允许小数。");auto* capacity=label(col,space_note,11);capacity->set_name("AssemblyCrewCapacityNote");capacity->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    }
    if(text(d,"generatorKind")=="fission"){
        auto* info=label(col,u("额定电功率 ")+u(compact_number(number(d,"ratedGenerationW")/1000,0))+u(" kWe；裂变热经热机与发电机转换。需外接高温散热回路；停堆后仍需移除运行历史产生的衰变热。"),11);info->set_name("AssemblyReactorNote");info->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    }
    if(category=="thermal"||number(d,"peakPowerW")>0){
        spin(col,u("面板片数"),"assembly_value:panelCount",number(p,"panelCount",1),1,32,1);
        if(category=="thermal"){
            choose("radiatorMaterialId",u("散热板材质"),catalog->surface["radiatorMaterials"]);
            choose("thermalCircuit",u("热回路"),Json::array({"low","high"}));
        }else{
            choose("solarMaterialId",u("太阳能板材质"),catalog->surface["solarMaterials"]);
        }
        choose("panelFrameMaterialId",u("边缘框架材质"),catalog->surface["panelFrameMaterials"]);
        auto* note=label(col,u("框架沿整块板的外围包边，中央板面保持露出。"),11);note->set_name("AssemblyPanelFrameNote");note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        button(col,u("切换初始展开状态"),category=="thermal"?"assembly_toggle:radiatorDeployed":"assembly_toggle:solarDeployed");
    }
    if(is_vls_definition(d)){
        const bool internal=text(d,"vlsVariant")=="large-side";auto* cells=spin(col,internal?u("舱内弹位数 / 堆叠"):u("垂发单元数 / 并排"),"assembly_value:cellCount",number(p,"cellCount",1),1,vls_storage_capacity(d,p),1);cells->set_name("AssemblyVlsModuleCount");cells->set_use_rounded_values(true);
        Json sizes=Json::array();for(const auto& spec:catalog->weapons.at("kkv"))if(vls_allows_size(d,text(spec,"id")))sizes.push_back({{"id",text(spec,"id")},{"name",text(spec,"name")}});
        choose("kkvSizeId",u("装载 KKV 规格"),sizes);
        choose("kkvWarheadId",u("KKV 装药类型"),Json::array({{{"id","kinetic"},{"name","基础动能块"}},{{"id","he"},{"name","高爆装药"}},{{"id","fragment"},{"name","破片装药"}},{{"id","nuclear"},{"name","核弹装药"}}}));
        auto* note=label(col,text(d,"vlsVariant")=="large-side"?u("同一舱体内横向堆叠；当前规格最多 ")+String::num_int64(vls_storage_capacity(d,p))+u(" 枚。从上层依次侧向弹出，离舱后点火；增加弹位不会复制外壳。"):u("KKV 竖直装载，舱盖打开后向上弹出；离舱后点火。"),11);note->set_name("AssemblyVlsLoadoutNote");note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    }
    if(is_ciws_definition(d)){
        auto* rounds=spin(col,u("装弹数量 / 发"),"assembly_value:ciwsAmmoCapacity",number(p,"ciwsAmmoCapacity",number(d,"capacityRounds")),1,number(d,"maxCapacityRounds"),1);rounds->set_name("AssemblyCiwsCapacity");rounds->set_use_rounded_values(true);
        Json ammunition=Json::array();for(const auto& spec:catalog->weapons.at("guns"))if(text(spec,"id")==text(d,"gunId"))for(const auto& profile:spec.value("ammunition",Json::array()))ammunition.push_back({{"id",text(profile,"id")},{"name",text(profile,"name",text(profile,"id")=="he"?"高爆燃烧曳光弹":"穿甲曳光弹")}});
        choose("gunAmmoType",u("弹药类型"),ammunition);
    }else if(d.contains("weaponId")||d.contains("gunId")){auto* ammo=spin(col,u("弹药数量"),"assembly_value:ammo",number(p,"ammo"),0,number(d,"capacityRounds"),1);ammo->set_use_rounded_values(true);if(is_vls_definition(d))ammo->set_name("AssemblyVlsAmmo");}
    if(d.contains("laserId")||d.contains("gunId"))choose(d.contains("laserId")?"laserMode":"gunMode",u("射击控制"),Json::array({"manual","auto"}));
    if(number(d,"searchRangeKm")>0||number(d,"trackingRangeKm")>0){spin(col,u("探测角 / °"),"assembly_value:radarDetectionAngleDeg",number(p,"radarDetectionAngleDeg",number(d,"detectionAngleDeg",360)),1,360,1);spin(col,u("雷达朝向 / °"),"assembly_value:radarHeadingDeg",number(p,"radarHeadingDeg",0),-180,180,1);}
    if(number(d,"plateDepthM")>0){Json mats=Json::array();for(auto& item:catalog->materials.items()){auto m=item.value();m["id"]=item.key();mats.push_back(m);}choose("plateMaterialId",u("结构板材料"),mats);}
    if(d.contains("trussVariant")||d.contains("separationMode")){
        const String dimensions=unit_value(number(d,"width"),"m",1)+u(" × ")+unit_value(number(d,"height"),"m",1);
        auto* size=label(col,tr_text("固定尺寸")+u("  ")+dimensions,13);
        size->set_name(d.contains("separationMode")?"AssemblySeparatorDimensions":"AssemblyTrussDimensions");
        size->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        auto* hint=label(col,tr_text(text(d,"description")),12);
        hint->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    }else button(col,flag(p,"enabled",true)?u("初始状态：启用"):u("初始状态：停用"),"assembly_toggle:enabled");
    build_armor_frame_controls(*this,col,p);
    if(is_armor_frame(p))build_assembly_armor(col,p);
    button(col,u("复制所选参数"),"part_json");button(col,u("应用剪贴板参数"),"assembly_paste_properties");
    auto summary=editor->summary();label(col,u("部件 ")+String::num_int64(summary["partCount"].get<int>())+u("　独立结构 ")+String::num_int64(summary["components"].size()),13);
}
void MoonFlightApp::refresh_assembly_inspector(){if(page!="assembly")return;
    if(bool(get_meta("decal_mode",false))){refresh_decal_widgets(this);return;}
    auto p=selected(this);String current=p.is_null()?String():u(text(p,"id"));String shown=get_meta("assembly_selection",String());if(current!=shown&&!bool(get_meta("assembly_inspector_refresh_queued",false))){set_meta("assembly_inspector_refresh_queued",true);callable_mp_static(&refresh_inspector_panel).bind(this).call_deferred();}}
bool MoonFlightApp::assembly_action(String command){auto c=raw(command);if(c.rfind("assembly_",0)!=0||c=="assembly_fit")return false;
    if(decal_palette_action(this,command))return true;
    if(c=="assembly_external_view"){set_meta("assembly_external_view",!bool(get_meta("assembly_external_view",false)));rebuild();return true;}
    if(c=="assembly_free_placement"||c=="assembly_grid_toggle"||c=="assembly_surface_toggle"){if(c=="assembly_free_placement"){set_meta("assembly_grid_lock",false);set_meta("assembly_surface_snap",false);}else{auto key=c=="assembly_grid_toggle"?"assembly_grid_lock":"assembly_surface_snap";set_meta(key,!bool(get_meta(key,true)));}rebuild();return true;}
    if(c=="assembly_budget"||c=="assembly_properties"||c=="assembly_budget_close"){set_meta("assembly_budget_open",c=="assembly_budget"?!bool(get_meta("assembly_budget_open",true)):false);rebuild();return true;}
    if(c.rfind("assembly_group_",0)==0){editor->armor_group_command(c.substr(15));rebuild();return true;}
    if(armor_frame_action(*this,command))return true;
    if(assembly_armor_action(command))return true;
    if(c.rfind("assembly_noop:",0)==0)return true;
    if(c.rfind("assembly_category:",0)==0){assembly_category_changed(u(c.substr(18)));return true;}
    if(c=="assembly_clear"||c=="assembly_rotate_left"||c=="assembly_rotate_right"||c=="assembly_flip_x"||c=="assembly_flip_y"){
        if(c=="assembly_clear"){editor->select_all();editor->delete_selected();}else if(c=="assembly_rotate_left")editor->rotate_selected(PI/2);else if(c=="assembly_rotate_right")editor->rotate_selected(-PI/2);else editor->flip_selected(c=="assembly_flip_x"?"x":"y");rebuild();return true;
    }
    auto p=selected(this);if(p.is_null())return true;
    if(c.rfind("assembly_fill:",0)==0){auto key=c.substr(14);editor->set_property(key,number(catalog->definition(p),key=="fuelKg"?"capacityKg":"capacityWh"));}
    else if(c.rfind("assembly_toggle:",0)==0){auto key=c.substr(16);editor->set_property(key,!flag(p,key,key=="crewFrame"?!p.value("armor",Json::array()).empty():true));}
    else if(c.rfind("assembly_layer:",0)==0){auto split=c.find(':',15);auto op=c.substr(15,split-15);int i=std::stoi(c.substr(split+1));if(op=="remove")editor->armor_command("remove",{{"index",i}});else editor->armor_command("move",{{"index",i},{"direction",op=="up"?-1:1}});}
    else if(c=="assembly_paste_properties"){auto data=Json::parse(raw(DisplayServer::get_singleton()->clipboard_get()));if(data.is_array()){if(data.empty())return true;data=data[0];}for(const char* k:{"id","typeId","mirrorPairId","mirrorAxis"})data.erase(k);editor->set_properties(data);}
    rebuild();return true;
}
bool MoonFlightApp::assembly_numeric(double value,String field){auto f=raw(field);if(f.rfind("assembly_",0)!=0)return false;
    if(armor_frame_numeric(*this,value,field))return true;
    if(f=="assembly_grid_step"){set_meta("assembly_grid_step",std::clamp(value,.01,10.));if(canvas)canvas->queue_redraw();return true;}
    if(f.rfind("assembly_trial:",0)==0){set_meta("assembly_trial_"+field.substr(15),value);remove_meta("assembly_armor_result");refresh_assembly_armor();return true;}
    if(f.rfind("assembly_value:",0)==0){auto key=f.substr(15);auto p=selected(this);if(key=="crewCount")value=std::floor(std::clamp(value,0.,number(catalog->definition(p),"crewCapacity")));if(key=="ciwsAmmoCapacity"){value=std::floor(std::clamp(value,1.,number(catalog->definition(p),"maxCapacityRounds")));editor->set_properties(Json{{"ciwsAmmoCapacity",value},{"ammo",value}});if(live_input_editing(live_input_source()))set_meta("assembly_rebuild_after_edit",true);else call_deferred("rebuild");}else if(key=="cellCount"||key=="ammo"){Json values{{key,value},{"ammoSlots",nullptr}};if(key=="cellCount")values["ammo"]=std::min(number(p,"ammo"),value);editor->set_properties(values);if(live_input_editing(live_input_source()))set_meta("assembly_rebuild_after_edit",true);else call_deferred("rebuild");}else editor->set_property(key,value);}
    else if(f.rfind("assembly_armor:",0)==0){auto split=f.find(':',15);int i=std::stoi(f.substr(15,split-15));editor->armor_command("set",{{"index",i},{"values",{{f.substr(split+1),value}}}});remove_meta("assembly_armor_result");refresh_assembly_armor();}
    return true;
}
bool MoonFlightApp::assembly_option(int64_t index,String field){auto f=raw(field);if(f.rfind("assembly_",0)!=0)return false;
    if(armor_frame_option(*this,index,field))return true;
    if(f=="assembly_rcs_direction_count"){if(index>=0&&index<3){editor->set_property("rcsDirectionCount",int(index)+1);call_deferred("rebuild");}return true;}
    if(f=="assembly_trial_material"){auto ids=Json::parse(raw(get_meta("assembly_trial_materials",String("[]"))));if(index>=0&&index<int64_t(ids.size()))set_meta("assembly_trial_material",u(ids[size_t(index)].get<std::string>()));remove_meta("assembly_armor_result");refresh_assembly_armor();return true;}
    if(f.rfind("assembly_choice:",0)==0){auto key=f.substr(16);auto ids=Json::parse(raw(get_meta("assembly_values_"+u(key),String("[]"))));if(index>=0&&index<int64_t(ids.size())){Json values{{key,ids[size_t(index)]}};if(key=="fuelId"){auto changed=selected(this);changed["fuelId"]=ids[size_t(index)];values["fuelKg"]=number(catalog->definition(changed),"capacityKg");}if(key=="kkvSizeId"){auto changed=selected(this);changed[key]=ids[size_t(index)];const auto& base=catalog->parts.at(text(changed,"typeId"));const int capacity=vls_storage_capacity(base,changed),count=std::min(int(number(changed,"cellCount",1)),capacity);values["cellCount"]=count;values["ammo"]=std::min(number(changed,"ammo"),double(count));values["ammoSlots"]=nullptr;}editor->set_properties(values);call_deferred("rebuild");}}
    else if(f.rfind("assembly_armor_material:",0)==0){int i=std::stoi(f.substr(24));auto ids=Json::parse(raw(get_meta("assembly_armor_materials",String("[]"))));if(index>=0&&index<int64_t(ids.size())){editor->armor_command("set",{{"index",i},{"values",{{"materialId",ids[size_t(index)]}}}});remove_meta("assembly_armor_result");refresh_assembly_armor();}}
    return true;
}
}
