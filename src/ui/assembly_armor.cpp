#include "lunar_palette.hpp"
#include "godot/app.hpp"
#include "compact_numbers.hpp"
#include "armor_material_picker.hpp"
#include "core/systems.hpp"
#include "core/tank_materials.hpp"
#include "core/armor_frame.hpp"
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/grid_container.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <sstream>
#include <iomanip>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& s){return String::utf8(s.c_str());}
std::string raw(const String& s){return s.utf8().get_data();}
String decimal(double n,int digits=2){return u(compact_number(n,digits));}
Json primary(MoonFlightApp* a){for(const auto& p:a->editor->blueprint["parts"])if(std::find(a->editor->selection.begin(),a->editor->selection.end(),p["id"])!=a->editor->selection.end())return p;return Json();}
bool member(const Json& p,const Json& chosen){return text(p,"id")==text(chosen,"id")||(!text(chosen,"tankGroupId").empty()&&text(p,"tankGroupId")==text(chosen,"tankGroupId"));}
bool editable(MoonFlightApp* a,const Json& p){if(p.is_null()||a->editor->selection.empty())return false;for(const auto& q:a->editor->blueprint["parts"])if(std::find(a->editor->selection.begin(),a->editor->selection.end(),q["id"])!=a->editor->selection.end()&&!member(q,p))return false;return true;}
int layer_index(MoonFlightApp* a,const Json& p){auto layers=p.value("armor",Json::array());return layers.empty()?0:std::clamp(int(a->get_meta("assembly_armor_layer",0)),0,int(layers.size())-1);}
Label* note(MoonFlightApp* a,Control* parent,String text,String name=String()) {auto* l=a->label(parent,text,12);if(!name.is_empty())l->set_name(name);l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);return l;}
template<class T>T* find(MoonFlightApp* a,const String& name){return a->screen?Object::cast_to<T>(a->screen->find_child(name,true,false)):nullptr;}
String details(MoonFlightApp* a,const Json& m){auto estimate=[&](const char* field){return text(m,field)=="游戏估算"?u("（估算）"):String();};
    String s=u("密度 ")+decimal(number(m,"densityKgM3")/1000,3)+u(" g/cm³")+estimate("densitySource");
    s+=u(" · 抗拉 ")+decimal(number(m,"tensileMPa"),0)+u(" MPa")+estimate("tensileSource");
    s+=number(m,"yieldMPa")>0?u(" · 屈服 ")+decimal(number(m,"yieldMPa"),0)+u(" MPa")+estimate("yieldSource"):u(" · 无已校准屈服");
    s+=String("\n")+u(text(m,"thermal"))+u("\n材料单价 ")+a->money_value(number(m,"priceUSDkg"))+u(" / kg（游戏估算）");if(m.contains("audit")){auto audit=m["audit"];s+=u("\n审核编号 ")+decimal(number(audit,"number"),0)+u(" · ")+u(text(audit,"state"));}s+=String("\n")+u(text(m,"status")=="reference"?"指定产品参考参数，防护仍为近似。":"部分选值待校准，不能作为实测防护数据。")+u(text(m,"note"));return s;}
String sources(MoonFlightApp* a){String s=u("材料数据、公式与适用范围\n\n层顺序：本体 → 外侧。最多 8 层；板厚 0.1–50 mm；内侧间隙 0–500 mm；单侧外扩合计不超过 1000 mm。\n\n碰撞试算使用共享 C++ 装甲模型，仅计算副本，不修改蓝图。NASA SN3-91-42 (1991) 公式 18–20 仅在完整双层铝板和球形铝粒的限定范围内启用：粒径 0.4–19 mm，速度 0.5–15 km/s，入射角 0–60°，间距/粒径 ≥15，外板厚/粒径 0.15–0.5，板宽/粒径 ≥20。其他组合采用未校准的分层能量近似；热信息不等于隔热能力。\n价格采用游戏固定估算，资料内原估价不作为当前报价。\n");for(const auto& pair:a->catalog->materials.items()){const auto& m=pair.value();if(flag(m,"legacy"))continue;s+=String("\n")+u(pair.key()+" · "+text(m,"name"))+String("\n")+details(a,m)+String("\n");if(m.contains("audit")){auto audit=m["audit"];s+=u(text(audit,"source"))+String("\n");for(const auto& url:audit.value("urls",Json::array()))if(url.is_string())s+=u(url.get<std::string>())+String("\n");}else s+=u("资料索引：")+u(text(m,"source"))+String("\n");}return s;}
void remember_scroll(MoonFlightApp* a){if(auto* scroll=find<ScrollContainer>(a,"AssemblyPropertiesScroll"))a->set_meta("assembly_armor_scroll",scroll->get_v_scroll());}
}

void MoonFlightApp::build_assembly_armor(Control* parent,const Json& p){
    if(!is_armor_frame(p))return;auto d=catalog->definition(p);auto category=text(d,"category");
    if(String(get_meta("assembly_armor_part",String()))!=u(text(p,"id"))){set_meta("assembly_armor_part",u(text(p,"id")));set_meta("assembly_armor_layer",0);remove_meta("assembly_armor_scroll");remove_meta("assembly_armor_result");}
    if(has_meta("assembly_armor_result_stamp")&&String(get_meta("assembly_armor_result_stamp"))!=u(p.dump())){remove_meta("assembly_armor_result");remove_meta("assembly_armor_result_stamp");}
    auto layers=p.value("armor",Json::array());int active=layer_index(this,p);set_meta("assembly_armor_layer",active);bool can_select=editable(this,p),frame_ready=is_armor_frame(p),can_edit=can_select&&frame_ready;int count=0;for(const auto& q:editor->blueprint["parts"])if(member(q,p))++count;
    auto* section=memnew(VBoxContainer);parent->add_child(section);section->set_name("AssemblyArmorSection");section->add_theme_constant_override("separation",7);
    label(section,u("框架外装甲"),17);
    String allowed=!can_select?u("修改装甲需单选框架。"):u("沿框架轮廓由内向外包覆；端点直径设为 0 可收口为锥尖。受损外层会裸露下一层或内部零件。");note(this,section,allowed,"AssemblyArmorNote");
    auto* host=memnew(Control);section->add_child(host);host->set_custom_minimum_size({0,136});auto* profile=make_canvas(host,"assembly_armor_profile");profile->set_name("AssemblyArmorProfile");profile->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    note(this,section,"","AssemblyArmorTotals");
    auto action_button=[&](Control* holder,String caption,String command,String name,bool disabled=false){auto* b=button(holder,caption,command,{0,32});b->set_name(name);b->set_h_size_flags(Control::SIZE_EXPAND_FILL);b->add_theme_font_size_override("font_size",12);b->set_disabled(disabled);return b;};
    auto* actions=memnew(GridContainer);section->add_child(actions);actions->set_columns(2);action_button(actions,u("增加装甲层"),"assembly_armor_add","AssemblyArmorAdd",!can_edit||layers.size()>=8);action_button(actions,u("铝双层示例（覆盖）"),"assembly_armor_preset","AssemblyArmorPreset",!can_edit);
    if(layers.empty())note(this,section,u("尚未安装装甲。增加层或套用示例后，可选择材料、板厚与间隙。"),"AssemblyArmorEmpty");
    for(size_t i=0;i<layers.size();++i){auto l=layers[i];auto id=text(l,"materialId");auto caption=String::num_int64(i+1)+u(" · ")+u(text(catalog->materials.at(id),"name",id))+u(" · ")+decimal(number(l,"thicknessMm"),1)+u(" mm / 空 ")+decimal(number(l,"gapMm"),0)+" mm";auto* b=action_button(section,caption,"assembly_armor_select:"+String::num_int64(i),"AssemblyArmorLayer_"+String::num_int64(i));b->set_toggle_mode(true);b->set_pressed_no_signal(int(i)==active);b->set_tooltip_text(caption);b->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);}
    if(!layers.empty()){
        const auto& layer=layers[active];String index=String::num_int64(active);label(section,u("材料与状态"),12);auto* material=armor_material_button(this,section,"assembly",active,text(layer,"materialId"),text(p,"id"),"AssemblyArmorMaterial");material->set_disabled(!can_edit);Json ids=Json::array();for(const auto& entry:catalog->materials.items())if(!flag(entry.value(),"legacy")||entry.key()==text(layer,"materialId"))ids.push_back(entry.key());set_meta("assembly_armor_materials",u(ids.dump()));
        auto dimension=[&](String caption,String key,double low,double high,double step,String name){auto* input=spin(section,caption,"assembly_armor:"+index+":"+key,number(layer,raw(key)),low,high,step);input->set_name(name);input->set_editable(can_edit);input->get_line_edit()->set_expand_to_text_length_enabled(false);auto* slider=memnew(HSlider);section->add_child(slider);slider->set_name(name+"Slider");slider->set_custom_minimum_size({0,20});slider->set_min(input->get_min());slider->set_max(input->get_max());slider->set_step(input->get_step());slider->set_value(input->get_value());slider->share(input);slider->set_editable(can_edit);};
        dimension(u("板厚 / mm"),"thicknessMm",.1,50,.1,"AssemblyArmorThickness");dimension(u("与内侧间隙 / mm"),"gapMm",0,500,1,"AssemblyArmorGap");
        auto* row=memnew(GridContainer);section->add_child(row);row->set_columns(2);action_button(row,u("向内移"),"assembly_armor_in","AssemblyArmorIn",!can_edit||active==0);action_button(row,u("向外移"),"assembly_armor_out","AssemblyArmorOut",!can_edit||active==int(layers.size())-1);action_button(row,u("复制层"),"assembly_armor_copy","AssemblyArmorCopy",!can_edit||layers.size()>=8);action_button(row,u("删除层"),"assembly_armor_remove","AssemblyArmorRemove",!can_edit);note(this,section,"","AssemblyArmorMaterialInfo");
    }
    auto* trial=action_button(section,u("撞击试算 · 不损伤蓝图"),"assembly_armor_trial_toggle","AssemblyArmorTrialToggle",!can_select);trial->set_toggle_mode(true);trial->set_pressed_no_signal(bool(get_meta("assembly_armor_trial_open",false)));
    if(bool(get_meta("assembly_armor_trial_open",false))){note(this,section,u("球形来袭粒材料"));auto* projectile=option(section,"assembly_trial_material");projectile->set_name("AssemblyArmorProjectileMaterial");projectile->set_fit_to_longest_item(false);Json ids=Json::array();auto chosen=raw(String(get_meta("assembly_trial_material",String("M-14"))));for(const auto& entry:catalog->materials.items())if(!flag(entry.value(),"legacy")){projectile->add_item(u(entry.key()+" · "+text(entry.value(),"name")));ids.push_back(entry.key());if(entry.key()==chosen)projectile->select(int(ids.size())-1);}set_meta("assembly_trial_materials",u(ids.dump()));
        for(const auto& key:{std::string("diameterMm"),std::string("speedKmS"),std::string("angleDeg")}){String caption=key=="diameterMm"?u("粒径 / mm"):key=="speedKmS"?u("速度 / km/s"):u("入射角 / °");double initial=key=="diameterMm"?5:key=="speedKmS"?7:0;auto* input=spin(section,caption,"assembly_trial:"+u(key),double(get_meta("assembly_trial_"+u(key),initial)),key=="diameterMm"?.1:0,key=="diameterMm"?200:key=="speedKmS"?30:89,key=="angleDeg"?1:.1);input->set_name("AssemblyArmorTrial_"+u(key));input->get_line_edit()->set_expand_to_text_length_enabled(false);}action_button(section,u("计算防护"),"assembly_armor_test","AssemblyArmorTest",!can_select);note(this,section,"","AssemblyArmorTrialResult");}
    auto* source=action_button(section,u("材料数据、公式与适用范围"),"assembly_armor_sources","AssemblyArmorSources");source->set_toggle_mode(true);source->set_pressed_no_signal(bool(get_meta("assembly_armor_sources_open",false)));if(bool(get_meta("assembly_armor_sources_open",false))){auto* text=memnew(TextEdit);section->add_child(text);text->set_name("AssemblyArmorSourceText");text->set_custom_minimum_size({0,280});text->set_editable(false);text->set_line_wrapping_mode(TextEdit::LINE_WRAPPING_BOUNDARY);text->set_text(sources(this));text->add_theme_font_size_override("font_size",12);}
    note(this,section,u("剖面为毫米层放大示意，真实厚度参与质量、惯量与碰撞；同轴组件共用侧面装甲。热参数仅作介绍。"));refresh_assembly_armor();
}

void MoonFlightApp::refresh_assembly_armor(){if(page!="assembly"||!catalog||!editor)return;auto p=primary(this);if(p.is_null())return;if(!find<MoonFlightCanvas>(this,"AssemblyArmorProfile"))return;if(has_meta("assembly_armor_result_stamp")&&String(get_meta("assembly_armor_result_stamp"))!=u(p.dump())){remove_meta("assembly_armor_result");remove_meta("assembly_armor_result_stamp");}auto layers=p.value("armor",Json::array());double total=0,price=0,extent=0;int count=0;for(const auto& l:layers)extent+=number(l,"gapMm")+number(l,"thicknessMm");for(const auto& q:editor->blueprint["parts"])if(member(q,p)){++count;total+=number(catalog->definition(q),"armorMassKg");auto sample=q;sample["armor"]=Json::array();double previous=0;for(const auto& l:q.value("armor",Json::array())){sample["armor"].push_back(l);double mass=number(catalog->definition(sample),"armorMassKg");price+=(mass-previous)*number(catalog->materials.at(text(l,"materialId")),"priceUSDkg");previous=mass;}}
    double plate_gap=0.;for(const auto& layer:layers)plate_gap+=number(layer,"gapMm");
    const String spacing=plate_gap>0?u("（板材 ")+decimal(extent-plate_gap,1)+u(" mm + 间隙 ")+decimal(plate_gap,1)+u(" mm）"):String();
    if(auto* summary=find<Label>(this,"AssemblyArmorTotals"))summary->set_text((count>1?u("组合总装甲 "):u("装甲 "))+decimal(total)+u(" kg · 材料费 ")+money_value(price)+u(" · 单侧外扩 ")+decimal(extent,1)+u(" mm")+spacing+u(" · ")+String::num_int64(layers.size())+u("/8 层"));
    for(size_t i=0;i<layers.size();++i)if(auto* b=find<Button>(this,"AssemblyArmorLayer_"+String::num_int64(i))){auto l=layers[i];String text=String::num_int64(i+1)+u(" · ")+u(moonflight::text(catalog->materials.at(moonflight::text(l,"materialId")),"name"))+u(" · ")+decimal(number(l,"thicknessMm"),1)+u(" mm / 空 ")+decimal(number(l,"gapMm"),0)+" mm";b->set_text(text);b->set_tooltip_text(text);}
    int i=layer_index(this,p);if(!layers.empty())if(auto* material=find<Button>(this,"AssemblyArmorMaterial")){auto id=text(layers[i],"materialId");material->set_text(u(id+" · "+text(catalog->materials.at(id),"name"))+u("  ▦"));}if(!layers.empty())if(auto* label=find<Label>(this,"AssemblyArmorMaterialInfo"))label->set_text(details(this,catalog->materials.at(text(layers[i],"materialId"))));if(auto* profile=find<MoonFlightCanvas>(this,"AssemblyArmorProfile"))profile->queue_redraw();
    if(auto* label=find<Label>(this,"AssemblyArmorTrialResult")){String result=get_meta("assembly_armor_result",String());label->set_text(result.is_empty()?u("试算不修改装甲、耐久或温度。修改装甲后需重新计算。"):result);}if(canvas)canvas->queue_redraw();
}

void MoonFlightApp::draw_assembly_armor(MoonFlightCanvas* view){if(!catalog||!editor)return;auto p=primary(this);if(p.is_null())return;auto size=view->get_size();view->draw_rect(Rect2({},size),Color::html(lunar_palette::panel));view->draw_string(ui_font,{10,15},u("剖面示意 · 内 → 外 / 来袭物 ←"),HORIZONTAL_ALIGNMENT_LEFT,size.x-16,10,Color::html(lunar_palette::muted));view->draw_rect(Rect2({12,25},{32,88}),Color::html("#257d9d"));view->draw_string(ui_font,{14,129},u("本体"),HORIZONTAL_ALIGNMENT_LEFT,-1,10,Color::html(lunar_palette::text));auto layers=p.value("armor",Json::array());double total=0;for(const auto& l:layers)total+=std::max(5.,number(l,"thicknessMm")*.35)+std::min(22.,number(l,"gapMm")*.06);double fit=std::min(1.,std::max(1.,double(size.x)-60)/std::max(1.,total)),x=44;for(size_t i=0;i<layers.size();++i){auto l=layers[i];x+=std::min(22.,number(l,"gapMm")*.06)*fit;double width=std::max(5.,number(l,"thicknessMm")*.35)*fit;Rect2 rectangle({float(x),27},{float(width),84});view->draw_rect(rectangle,Color::html(u(text(catalog->materials.at(text(l,"materialId")),"color","#ccdbe3"))));view->draw_rect(rectangle,int(i)==layer_index(this,p)?Color::html(lunar_palette::bone):Color(.43,.53,.59),false,1);view->draw_string(ui_font,{float(x),128},String::num_int64(i+1),HORIZONTAL_ALIGNMENT_LEFT,-1,10,Color::html(lunar_palette::text));x+=width;}}

bool MoonFlightApp::assembly_armor_action(String command){auto c=raw(command);if(c.rfind("assembly_armor_",0)!=0)return false;auto p=primary(this);if(p.is_null())return true;remember_scroll(this);int i=layer_index(this,p);auto layers=p.value("armor",Json::array());
    if(c=="assembly_armor_sources")set_meta("assembly_armor_sources_open",!bool(get_meta("assembly_armor_sources_open",false)));
    else if(c.rfind("assembly_armor_select:",0)==0)set_meta("assembly_armor_layer",std::stoi(c.substr(22)));
    else if(c=="assembly_armor_trial_toggle")set_meta("assembly_armor_trial_open",!bool(get_meta("assembly_armor_trial_open",false)));
    else {if(!editable(this,p))throw std::invalid_argument("请单选零件或选择同一装甲组合。");
        if(c=="assembly_armor_test"){double diameter=double(get_meta("assembly_trial_diameterMm",5.))/1000,speed=double(get_meta("assembly_trial_speedKmS",7.))*1000,angle=double(get_meta("assembly_trial_angleDeg",0.));auto id=raw(String(get_meta("assembly_trial_material",String("M-14"))));if(!std::isfinite(diameter)||diameter<.0001||diameter>.2||!std::isfinite(speed)||speed<0||speed>30000||!std::isfinite(angle)||angle<0||angle>89)throw std::invalid_argument("试算参数超出范围。");double mass=number(catalog->materials.at(id),"densityKgM3")*PI*std::pow(diameter,3)/6,normal=speed*std::cos(angle*PI/180),energy=.5*mass*normal*normal;const auto stamp=p.dump();auto report=impact_damage_at(*catalog,p,energy,PI*std::pow(diameter/2,2),{{"kind","impact"},{"armorOnly",true},{"spherical",true},{"face",flag(catalog->definition(p),"armorSideOnly")?"top":"front"},{"diameterM",diameter},{"speedMS",speed},{"angleDeg",angle},{"projectileMaterialId",id}});auto whipple=report["whipple"];String result=u(flag(whipple,"valid")?"限定双层铝板经验阈值 + 游戏损伤模型":"分层等效能量近似（未校准）");result+=u("\n球体质量 ")+decimal(mass*1000,3)+u(" g · 法向动能 ")+decimal(energy/1000,3)+u(" kJ\n");if(flag(whipple,"valid"))result+=u("临界粒径 ")+decimal(number(whipple,"diameterM")*1000)+u(" mm · ")+u(flag(whipple,"stopped")?"经验阈值内":"超出经验阈值")+String("\n");else result+=u("当前组合不满足限定双层铝板经验式条件。\n");result+=u("游戏估算吸收 ")+decimal(number(report,"absorbedJ")/1000,3)+u(" kJ / 残能 ")+decimal(number(report,"residualJ")/1000,3)+u(" kJ。\n试算不损伤蓝图。");set_meta("assembly_armor_result",result);set_meta("assembly_armor_result_stamp",u(stamp));refresh_assembly_armor();return true;}
        if(c=="assembly_armor_add"){editor->armor_command("add",{{"materialId","M-14"},{"thicknessMm",2},{"gapMm",0}});set_meta("assembly_armor_layer",int(layers.size()));}
        else if(c=="assembly_armor_preset"){editor->armor_command("replace",{{"layers",Json::array({{{"id","a1"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}},{{"id","a2"},{"materialId","M-14"},{"thicknessMm",1},{"gapMm",100}}})}});set_meta("assembly_armor_layer",1);}
        else if(c=="assembly_armor_copy"){editor->armor_command("duplicate",{{"index",i}});set_meta("assembly_armor_layer",i+1);}
        else if(c=="assembly_armor_remove"){editor->armor_command("remove",{{"index",i}});set_meta("assembly_armor_layer",std::max(0,i-1));}
        else if(c=="assembly_armor_in"||c=="assembly_armor_out"){int direction=c=="assembly_armor_in"?-1:1;editor->armor_command("move",{{"index",i},{"direction",direction}});set_meta("assembly_armor_layer",i+direction);}
        remove_meta("assembly_armor_result");
    }rebuild();return true;
}
}
