#include "lunar_palette.hpp"
#include "godot/app.hpp"
#include "workshop_chrome.hpp"
#include "compact_numbers.hpp"
#include "reactor_information.hpp"
#include "armor_material_picker.hpp"
#include "armor_audio.hpp"
#include "ship_layers.hpp"
#include "core/systems.hpp"
#include "core/armor_frame.hpp"
#include "core/collision.hpp"
#include "core/ciws_munition.hpp"
#include "core/projectiles.hpp"
#include "flight_optical_frame.hpp"
#include "core/kkv.hpp"
#include "kkv_visuals.hpp"
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <algorithm>
#include <sstream>
#include <iomanip>
#include <tuple>
#include <chrono>
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/h_slider.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/os.hpp>

using namespace moonflight;
namespace godot {
namespace {
String ls(const std::string& s){return String::utf8(s.c_str());}
std::string narrow(const String& s){return s.utf8().get_data();}
int active(MoonFlightApp* app,String key,int fallback=0){return app->has_meta(key)?int(app->get_meta(key)):fallback;}
String selected_source(MoonFlightApp* app){return app->has_meta("lab_source")?String(app->get_meta("lab_source")):String("plate");}
String fmt(double n,int digits=2){return ls(compact_number(n,digits));}
String lab_stack_summary(const Json& layers,double extent){
    double gap=0.;for(const auto& layer:layers)gap+=number(layer,"gapMm");
    String result=ls(" · 单侧外扩 ")+fmt(extent,1)+ls(" mm");
    if(gap>0)result+=ls("（板材 ")+fmt(extent-gap,1)+ls(" mm + 间隙 ")+fmt(gap,1)+ls(" mm）");
    return result+ls(" · ")+fmt(layers.size(),0)+" / 8";
}
bool lab_gun_kind(MoonFlightApp* app,const std::string& kind){for(const auto& spec:app->catalog->weapons["guns"])if(text(spec,"id")==kind)return true;return false;}
bool lab_kkv_kind(const std::string& kind){return kind=="small"||kind=="basic"||kind=="large";}
const std::vector<std::pair<std::string,std::string>>& lab_kkv_warheads(){static const std::vector<std::pair<std::string,std::string>> values={{"kinetic","基础动能块"},{"he","高爆装药"},{"fragment","破片装药"},{"nuclear","核弹装药"}};return values;}
Button* lab_button(MoonFlightApp* app,Control* parent,String caption,String command){auto* b=memnew(Button);parent->add_child(b);b->set_text(app->tr_text(narrow(caption)));b->set_custom_minimum_size({0,32});b->set_focus_mode(Control::FOCUS_ALL);b->set_name("LabAction_"+command);b->add_theme_font_size_override("font_size",11);b->set_h_size_flags(Control::SIZE_EXPAND_FILL);b->connect("pressed",callable_mp(app,&MoonFlightApp::laboratory_action).bind(command));return b;}
OptionButton* lab_choice(MoonFlightApp* app,Control* parent,String field){auto* o=memnew(OptionButton);parent->add_child(o);o->set_name("LabChoice_"+field);o->set_fit_to_longest_item(false);o->set_custom_minimum_size({0,32});o->add_theme_font_size_override("font_size",11);o->connect("item_selected",callable_mp(app,&MoonFlightApp::laboratory_option).bind(field));return o;}
SpinBox* lab_number(MoonFlightApp* app,Control* parent,String caption,String field,double value,double minimum,double maximum,double step){auto* row=memnew(VBoxContainer);parent->add_child(row);row->set_h_size_flags(Control::SIZE_EXPAND_FILL);auto* spin=app->spin(row,caption,"laboratory/"+field,value,minimum,maximum,step);spin->set_name("LabNumber_"+field.replace("/","_"));spin->set_custom_minimum_size({0,30});spin->get_line_edit()->set_expand_to_text_length_enabled(false);spin->get_line_edit()->add_theme_constant_override("minimum_character_width",3);return spin;}
VBoxContainer* lab_column(MoonFlightApp* app,Control* root,Vector2 position,Vector2 size){auto* p=app->panel(root,position,size);p->set_clip_contents(true);auto* scroll=memnew(ScrollContainer);p->add_child(scroll);String name=position.x==0?String("LabControlsScroll"):size.x<=350?String("LabPropertiesScroll"):String("LabOutputScroll");scroll->set_name(name);app->place(scroll,{8,8},size-Vector2(16,16));scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);auto* list=memnew(VBoxContainer);scroll->add_child(list);list->set_h_size_flags(Control::SIZE_EXPAND_FILL);list->add_theme_constant_override("separation",7);scroll->call_deferred("set_v_scroll",int(app->get_meta("lab_scroll_"+name,0)));return list;}
void hint(MoonFlightApp* app,Control* parent,const std::string& message){auto* l=app->label(parent,ls(message),11);l->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);}
Json plate(MoonFlightApp* app){auto host=app->catalog->default_part("tank-small","p-lab-core");host["fuelKg"]=0.;auto frame=app->catalog->default_part("armor-frame","p-lab");fit_armor_frame(*app->catalog,frame,host);frame["armor"]=Json::array({{{"id","a-lab"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}}});return app->catalog->normalize_blueprint({{"format","orbital-flight-blueprint"},{"version",5},{"name","Independent frame armor laboratory"},{"rootId","p-lab"},{"parts",Json::array({frame,host})}});}
Json* target_part(MoonFlightApp* app){auto id=text(app->lab_parameters,"targetPartId");for(auto& p:app->lab_parameters["blueprint"]["parts"])if(text(p,"id")==id)return &p;auto& parts=app->lab_parameters["blueprint"]["parts"];return parts.empty()?nullptr:&parts[0];}
std::vector<std::string> menu_materials(MoonFlightApp* app){std::vector<std::string> ids;for(const auto& it:app->catalog->materials.items())if(!flag(it.value(),"legacy"))ids.push_back(it.key());return ids;}
Control* material_choice(MoonFlightApp* app,Control* parent,String field,const std::string& chosen){if(field=="armor_material"){auto ids=menu_materials(app);if(std::find(ids.begin(),ids.end(),chosen)==ids.end())ids.push_back(chosen);app->set_meta("lab_material_choices_"+field,ls(Json(ids).dump()));auto* p=target_part(app);return armor_material_button(app,parent,"laboratory",active(app,"lab_armor_layer"),chosen,p?text(*p,"id"):"","LabChoice_armor_material");}auto* select=lab_choice(app,parent,field);auto ids=menu_materials(app);if(app->catalog->materials.contains(chosen)&&std::find(ids.begin(),ids.end(),chosen)==ids.end())ids.push_back(chosen);int i=0;for(const auto& id:ids){select->add_item(ls(id+" · "+text(app->catalog->materials[id],"name",id)));if(id==chosen)select->select(i);++i;}app->set_meta("lab_material_choices_"+field,ls(Json(ids).dump()));return select;}
std::string chosen_material(MoonFlightApp* app,const std::string& field,size_t index){String key="lab_material_choices_"+ls(field);if(app->has_meta(key)){auto ids=Json::parse(narrow(String(app->get_meta(key))));if(index<ids.size())return ids[index].get<std::string>();}return menu_materials(app).at(index);}
String material_details(MoonFlightApp* app,const Json& m){
    auto provenance=[&](const char* field){return text(m,field)=="游戏估算"?ls("（估算）"):String();};
    String out=ls("密度 ")+fmt(number(m,"densityKgM3")/1000,3)+ls(" g/cm³")+provenance("densitySource");
    out+=ls(" · 抗拉 ")+fmt(number(m,"tensileMPa"),0)+ls(" MPa")+provenance("tensileSource");
    out+=number(m,"yieldMPa")>0?ls(" · 屈服 ")+fmt(number(m,"yieldMPa"),0)+ls(" MPa")+provenance("yieldSource"):ls(" · 无已校准屈服");
    out+="\n"+ls(text(m,"thermal"))+ls("\n材料单价 ")+app->money_value(number(m,"priceUSDkg"))+ls(" / kg（游戏估算）");
    if(m.contains("audit"))out+=ls("\n审核编号 ")+fmt(number(m["audit"],"number"),0)+" · "+ls(text(m["audit"],"state"));
    out+="\n"+ls(text(m,"note"));
    return out;
}
String material_sources(MoonFlightApp* app){String out=ls("材料数据、公式与适用范围\n\n层顺序：本体 → 外侧。最多 8 层，板厚 0.1–50 mm，内侧间隙 0–500 mm，单侧外扩合计不超过 1000 mm。\n质量与惯量：独立框架按梁与环分布，装甲按轴向轮廓的环层材料体积×密度计入质量、质心和转动惯量。间隙没有材料；接头细节未建模。\nNASA SN3-91-42 (1991) 式 18–20：仅在完好双层铝板、球形铝粒 0.4–19 mm、速度 0.5–15 km/s、角度 0–60°、间距/粒径 ≥15、外板厚/粒径 0.15–0.5、板宽/粒径 ≥20 时启用。\n其他组合使用分层等效能量近似：参考应力×局部面积×板厚×游戏失效应变系数。局部损伤会削弱再次命中的相同位置；未经校准的间隙不添加虚构倍率。\n未求解应变率本构、冲击波、裂纹和脱层；热参数用于介绍，不能直接代表隔热能力。价格使用游戏固定估算。\n");for(const auto& pair:app->catalog->materials.items())if(!flag(pair.value(),"legacy")){out+="\n"+ls(pair.key()+" · "+text(pair.value(),"name"))+"\n"+material_details(app,pair.value())+"\n";auto audit=pair.value().value("audit",Json::object());out+=ls(text(audit,"source",text(pair.value(),"source")))+"\n";for(const auto& url:audit.value("urls",Json::array()))if(url.is_string())out+=ls(url.get<std::string>())+"\n";}return out;}
void remember_lab_scroll(MoonFlightApp* app){if(app->screen)for(auto name:{"LabControlsScroll","LabPropertiesScroll","LabOutputScroll"})if(auto* scroll=Object::cast_to<ScrollContainer>(app->screen->find_child(name,true,false)))app->set_meta(String("lab_scroll_")+name,scroll->get_v_scroll());}
void lab_error(MoonFlightApp* app,const std::string& error){app->show_message(ls(error));if(app->lab_output)app->lab_output->set_text(ls("试验参数 / 计算错误：")+ls(error));}
const Json* lab_light_spec(const MoonFlightApp& app){
    const auto id=text(app.lab_parameters,"laserId","small");
    for(const auto& item:app.catalog->weapons.at("lasers"))
        if(text(item,"id")==id)return &item;
    return nullptr;
}

// Re-evaluate on every committed distance edit. Rebuilding the whole lab here
// would discard the focus and scroll position of the distance control.
void refresh_light_hint(MoonFlightApp& app,Label* label){
    const auto* spec=lab_light_spec(app);
    if(!spec||!label)return;
    const double distance=number(app.lab_parameters,"distanceKm",1.);
    if(distance>number(*spec,"rangeKm")){
        label->set_text(ls("超出照射范围 · 预计到达 0 W"));
        label->add_theme_color_override("font_color",Color::html(lunar_palette::second_sun()?"#9b311b":"#ffb578"));
    }else{
        label->set_text(ls("在照射范围内 · 实际到达功率见试验结果"));
        label->add_theme_color_override("font_color",Color::html(lunar_palette::text));
    }
}
void refresh_lab(MoonFlightApp* app,bool design_changed=true){if(design_changed&&app->screen){auto* p=target_part(app);if(auto* c=Object::cast_to<Control>(app->screen->find_child("LabArmorProfile",true,false))){const String stamp=ls(p?text(*p,"id")+"|"+p->value("armor",Json::array()).dump():"none")+":"+String::num_int64(active(app,"lab_armor_layer"));if(String(c->get_meta("lab_profile_stamp",String()))!=stamp){c->set_meta("lab_profile_stamp",stamp);c->queue_redraw();}}if(p){double mass=0,price=0,extent=0;auto layers=p->value("armor",Json::array());for(const auto& l:layers)extent+=number(l,"gapMm")+number(l,"thicknessMm");for(const auto& q:app->lab_parameters["blueprint"]["parts"])if(text(q,"id")==text(*p,"id")||(!text(*p,"tankGroupId").empty()&&text(q,"tankGroupId")==text(*p,"tankGroupId"))){mass+=number(app->catalog->definition(q),"armorMassKg");auto sample=q;sample["armor"]=Json::array();double previous=0;for(const auto& l:q.value("armor",Json::array())){sample["armor"].push_back(l);double now=number(app->catalog->definition(sample),"armorMassKg");price+=(now-previous)*number(app->catalog->materials.at(text(l,"materialId")),"priceUSDkg");previous=now;}}if(auto* total=Object::cast_to<Label>(app->screen->find_child("LabArmorTotals",true,false)))total->set_text(ls("装甲 ")+fmt(mass,2)+ls(" kg · 材料费 ")+app->money_value(price)+lab_stack_summary(layers,extent));for(size_t i=0;i<layers.size();++i)if(auto* button=Object::cast_to<Button>(app->screen->find_child("LabArmorLayer_"+String::num_int64(i),true,false))){auto l=layers[i];button->set_text(fmt(i+1,0)+" · "+ls(text(app->catalog->materials.at(text(l,"materialId")),"name"))+" · "+fmt(number(l,"thicknessMm"),1)+ls(" mm / 空 ")+fmt(number(l,"gapMm"),0)+" mm");}}}if(app->canvas)app->canvas->queue_redraw();if(app->has_meta("lab_result_canvas")){Object* object=app->get_meta("lab_result_canvas");auto* view=Object::cast_to<MoonFlightCanvas>(object);if(view)view->queue_redraw();}}
void sync_lab_armor(MoonFlightApp* app){auto* p=target_part(app);if(!p)return;if(!is_armor_frame(*p))throw std::invalid_argument("装甲只能修改在独立装甲框架上，请选择框架或先添加框架。");app->lab_parameters["blueprint"]=app->catalog->normalize_blueprint(app->lab_parameters["blueprint"]);}
// Clip in double precision before asking Godot to tessellate dashes. A
// through-going ray may extend hundreds of kilometres beyond the viewport.
void draw_lab_ray(MoonFlightCanvas* view,Vector2 origin,Vector2 size,double scale,
                  Vec2d from,Vec2d delta,bool through){
    Vec2d start{origin.x+from.x*1000.*scale,origin.y-(from.y-1.e9)*1000.*scale};
    Vec2d span{delta.x*1000.*scale,-delta.y*1000.*scale};
    double first=0.,last=1.;
    auto clip=[&](double x,double dx,double limit){
        if(std::abs(dx)<1.e-10)return x>=0.&&x<=limit;
        double a=-x/dx,b=(limit-x)/dx;
        first=std::max(first,std::min(a,b));last=std::min(last,std::max(a,b));
        return first<last;
    };
    if(!clip(start.x,span.x,size.x)||!clip(start.y,span.y,size.y))return;
    const auto a=start+span*first,b=start+span*last;
    if((b-a).length()<.5)return;
    view->draw_dashed_line({float(a.x),float(a.y)},{float(b.x),float(b.y)},
                           Color(.71,.65,.96,through?.49:.65),through?1.f:1.5f,6,true);
}

// A continuous diagnostic outline would paint across small open rims. Clip
// only that line at the same metric radius used for the metal and its shadow.
using LabApertures=std::vector<std::pair<Vector2,double>>;
void draw_lab_outline(MoonFlightCanvas* view,const PackedVector2Array& points,
                      const LabApertures& holes,Color color,float width){
    if(holes.empty()){view->draw_polyline(points,color,width,true);return;}
    PackedVector2Array segments;
    std::vector<std::pair<double,double>> gaps;
    for(int64_t i=1;i<points.size();++i){
        const Vector2 a=points[i-1],edge=points[i]-a;
        const double length=edge.length();
        if(length<1.e-6)continue;
        const Vector2 direction=edge/float(length);
        gaps.clear();
        for(const auto& [center,radius]:holes){
            const auto q=center-a;
            const double x=q.dot(direction),d=q.cross(direction);
            if(std::abs(d)>=radius)continue;
            const double half=std::sqrt(radius*radius-d*d);
            if(x+half>0.&&x-half<length)gaps.emplace_back(x-half,x+half);
        }
        std::sort(gaps.begin(),gaps.end());
        double start=0.;
        auto emit=[&](double end){
            if(end<=start)return;
            segments.push_back(a+direction*float(start));
            segments.push_back(a+direction*float(end));
        };
        for(auto [lo,hi]:gaps){emit(lo);start=std::max(start,hi);}
        emit(length);
    }
    if(!segments.is_empty())view->draw_multiline(segments,color,width,true);
}

String laser_status_text(const Json& state,bool active){
    if(!active)return ls(flag(state,"throughPath")?"照射完成 · 已贯穿靶体":"照射完成 · 继续观察");
    String result=ls(text(state,"status"));
    if(result.is_empty()&&flag(state,"throughPath"))result=ls("已贯穿 · 光束穿出靶体");
    return result;
}
const Json& lab_array(const Json& owner,const char* key){
    static const Json empty=Json::array();
    auto it=owner.find(key);
    return it!=owner.end()&&it->is_array()?*it:empty;
}
const Json& lab_object(const Json& owner,const char* key){
    static const Json empty=Json::object();
    auto it=owner.find(key);
    return it!=owner.end()&&it->is_object()?*it:empty;
}
String report_text(const Json& report,bool running=false){
    const bool active=flag(report,"sourceActive",true);
    String out=report.contains("laser")?laser_status_text(report["laser"],active):ls(text(report,"status","试验记录"));
    out+=ls("\n试验时间 ")+fmt(number(report,"time"),3)+ls(" s · ")+(flag(report,"observationUnlimited")?ls("观察时间不限"):ls("物理回放"))+"\n";
    const auto& p=lab_object(report,"parameters");bool laser=report.contains("laser");
    out+=ls("入射面 ")+ls(text(p,"face","front"))+ls(" · 角度 ")+fmt(number(p,"angleDeg"),2)+ls("° · 横向偏移 ")+fmt(number(p,"offsetM"),3)+ls(" m\n");
    if(laser){
        const auto& l=report["laser"];
        const double power=active&&!flag(l,"throughPath")?number(l,"onTargetPowerW"):0.;
        if(number(l,"passedWalls")>0)out+=ls(active?"当前光路穿过 ":"末次光路穿过 ")+fmt(number(l,"passedWalls"),0)+ls(" 层罐壁\n");
        out+=ls("距离 ")+fmt(number(l,"distanceKm"),3)+ls(" km · 光源运行 ")+fmt(number(l,"exposureS",number(report,"time")),3)+ls(" s\n当前到达光功率 ")+fmt(power/1000,3)+ls(" kW · 目标累计吸收 ")+fmt(number(l,"absorbedJ")/1000,3)+ls(" kJ\n试验台耗电 ")+fmt(number(l,"sourceEnergyWh"),5)+ls(" Wh · 电输入 ")+fmt(number(l,"sourceEnergyJ",number(report,"sourceEnergyJ"))/1000,3)+ls(" kJ\n发出光能 ")+fmt(number(l,"opticalEnergyJ")/1000,3)+ls(" kJ · 转换废热 ")+fmt(number(l,"wasteHeatJ")/1000,3)+ls(" kJ\n最高平均温度 ")+fmt(number(l,"temperatureK",285),1)+ls(" K · 最高光斑 ")+fmt(number(l,"surfaceTemperatureK",285),1)+ls(" K\n");
    }
    else{out+=ls("弹型 ")+ls(text(p,"kind","sphere"))+ls(" · 材料 ")+ls(text(p,"materialId","M-14"))+ls("\n质量 ")+fmt(number(p,"massKg",1),3)+ls(" kg · 发射速度 ")+fmt(number(p,"speedMS",1000),2)+ls(" m/s · 恢复系数 ")+fmt(number(p,"restitution",.1),3)+ls("\n输入动能 ")+fmt(number(report,"sourceEnergyJ")/1000,3)+ls(" kJ\n");if(report.contains("ballistics")){const auto& b=report["ballistics"];out+=ls("已发射 ")+fmt(number(b,"fired"),0)+ls(" / ")+fmt(number(b,"scheduled"),0)+ls(" 发 · 剩余弹药 ")+fmt(number(b,"ammoLeft"),0)+" / "+fmt(number(p,"ammoRounds",number(b,"capacityRounds",1)),0)+ls(" 发\n")+((text(p,"kind").rfind("ciws-",0)==0||text(p,"kind")=="railgun"||p.contains("gunId"))?ls("射击距离 ")+fmt(number(p,"shotDistanceKm",.03),3)+ls(" km · 射速 ")+fmt(number(b,"rateHz"),2)+ls(" 发/s\n"):String())+ls("活动弹丸 ")+fmt(number(b,"active"),0)+ls(" · 接触 ")+fmt(number(b,"contacts"),0)+ls(" 次 · 发射动量 ")+fmt(number(b,"sourceImpulseNs"),3)+ls(" N·s\n");}}
    out+=ls("目标总动量 ")+fmt(number(report,"targetMomentumNs"),4)+ls(" N·s · 独立船体 ")+fmt(lab_array(report,"bodies").size(),0)+ls(" · 实体碎片 ")+fmt(lab_array(report,"debris").size(),0)+"\n";
    for(const auto& body:lab_array(report,"bodies")){const auto& st=lab_object(body,"state");out+=ls("船体 ")+ls(text(body,"id"))+ls(" · 速度 ")+fmt(std::hypot(number(st,"vx"),number(st,"vy"))*1000,4)+ls(" m/s · 自转 ")+fmt(number(st,"omega"),6)+ls(" rad/s · 质量 ")+fmt(number(lab_object(body,"mass"),"massKg"),3)+ls(" kg\n");}
    out+=ls("\n零件损伤 / 装甲 / 资源\n");
    for(const auto& part:lab_array(report,"parts")){
        out+=ls(text(part,"id"))+ls(" · ")+ls(text(part,"typeId"))+ls(" · ")+fmt(number(part,"health"),2)+ls(" HP · 平均温度 ")+fmt(number(part,"temperatureK",285),1)+ls(" K");
        if(part.contains("laserSurfaceTemperatureK"))out+=ls(" · 光斑 ")+fmt(number(part,"laserSurfaceTemperatureK"),1)+ls(" K");out+="\n";
        if(laser&&part.contains("cppImpactSites")){
            int holes=0;
            double diameter_mm=0.;
            for(const auto& site:part.at("cppImpactSites"))if(flag(site,"tankMelt")&&flag(site,"penetrated")){
                ++holes;
                diameter_mm=std::max(diameter_mm,2000.*number(site,"radiusM"));
            }
            if(holes)out+=ls("  罐壁熔穿 ")+fmt(holes,0)+ls(" 处 · 最大孔径 ")+fmt(diameter_mm,2)+ls(" mm\n");
        }
        if(part.contains("cppTrussContact")){
            const auto& hit=part.at("cppTrussContact");
            const auto kind=text(hit,"kind");
            out+=ls("  杆件 #")+fmt(number(hit,"beam")+1.,0)+ls(" · M-06 等效截面 ")+fmt(number(hit,"sectionM2")*1.e6,1)+ls(" mm²");
            out+=ls(kind=="laser"?" · 吸收热量 ":kind=="collision"?" · 碰撞耗能 ":" · 撞击耗能 ")+fmt(number(hit,"absorbedJ")*.001,3)+ls(" kJ");
            out+=ls(kind=="laser"?" · 估算熔断需 ":" · 估算断裂需 ")+fmt(number(hit,"workJ")*.001,3)+ls(" kJ");
            out+=flag(hit,"severed")?ls(" · 已断裂\n"):ls(" · 局部损伤 ")+fmt(std::min(100.,100.*number(hit,"ratio")),1)+ls("%\n");
        }
        if(part.contains("reactorStatus"))out+=ls("  反应堆：")+reactor_state_caption(part)+ls(" · 衰变热 ")+fmt(reactor_decay_heat(part)/1000,3)+ls(" kW\n");
        String failures;if(flag(part,"cppArmorWreck"))failures+=ls("零件失效 · 残骸固定在装甲框架内　");else if(flag(part,"destroyed"))failures+=ls("击碎 / 分离　");else if(flag(part,"breached"))failures+=ls("船壳击穿　");if(flag(part,"electronicsFailed"))failures+=ls("电子设备失效　");if(flag(part,"thermalRunaway"))failures+=ls("电池热失控　");if(flag(part,"crewDisabled"))failures+=ls("乘员失能　");if(number(part,"leakKgS")>0)failures+=ls("燃料泄漏 ")+fmt(number(part,"leakKgS"),3)+ls(" kg/s　");if(number(part,"cppVaporKgS")>0)failures+=ls("闪蒸 ")+fmt(number(part,"cppVaporKgS"),3)+ls(" kg/s　");if(number(part,"pressureLeakKPaS")>0)failures+=ls("失压 ")+fmt(number(part,"pressureLeakKPaS"),3)+ls(" kPa/s　");out+=failures.is_empty()?ls("状态：完整\n"):ls("状态：")+failures+"\n";
        if(part.contains("fuelKg"))out+=ls("  推进剂 ")+fmt(number(part,"fuelKg"),4)+ls(" kg");if(part.contains("chargeWh"))out+=ls("  电量 ")+fmt(number(part,"chargeWh"),4)+ls(" Wh");if(part.contains("pressureKPa"))out+=ls("  压力 ")+fmt(number(part,"pressureKPa"),2)+ls(" kPa");if(part.contains("crewAlive"))out+=ls("  生还 ")+fmt(number(part,"crewAlive"),0)+ls(" 人");out+="\n";
        const auto& layers=lab_array(part,"armor");if(layers.empty())out+=ls("  无表面装甲\n");
        for(size_t i=0;i<layers.size();++i){const auto& layer=layers[i];double sum=0;int count=0;bool side_only=is_armor_frame(part)||text(part,"typeId").rfind("tank-",0)==0||text(part,"typeId").rfind("crew-cabin",0)==0||!text(part,"tankGroupId").empty();for(auto face:{"front","back","top","bottom"}){if(side_only&&(std::string(face)=="front"||std::string(face)=="back"))continue;sum+=layer.contains("integrity")?number(layer["integrity"],face,1):1;++count;}out+=ls("  层 ")+fmt(i+1,0)+" "+ls(text(layer,"materialId"))+" · "+fmt(number(layer,"thicknessMm"),2)+ls(" mm / 间隙 ")+fmt(number(layer,"gapMm"),2)+ls(" mm · 面完整度 ")+fmt(sum/count*100,1)+ls("% · 局部损伤 ")+fmt(layer.value("damageSites",Json::array()).size(),0)+ls(" 处\n");}
    }
    // TextEdit lays out the entire string when set_text runs. Bound the live
    // tail during a burst; pause and JSON export retain the whole event log.
    const auto& events=lab_array(report,"events");
    const size_t first=running&&events.size()>12?events.size()-12:0;
    out+=first?ls("\n最近 12 条接触记录 · 暂停可查看全部保留记录\n"):ls("\n逐次接触 / 武器记录\n");
    for(size_t i=first;i<events.size();++i){const auto& e=events[i];out+=fmt(number(e,"time"),4)+ls(" s · ")+ls(text(e,"partId",text(e,"bodyId")))+" · ";if(e.contains("energyJ")){out+=ls("入射 ")+fmt(number(e,"angleDeg"),2)+ls("° · 相对速度 ")+fmt(number(e,"speedMS"),2)+ls(" m/s\n  动能 ")+fmt(number(e,"energyJ")/1000,3)+ls(" kJ · 吸收 ")+fmt(number(e,"absorbedJ")/1000,3)+ls(" kJ · 残能 ")+fmt(number(e,"residualJ")/1000,3)+ls(" kJ\n  ")+(flag(e,"penetrated")?ls("穿孔 / 后续贯穿"):ls("未穿透 / 偏转"))+ls(" · 出射 ")+fmt(number(e,"outgoingSpeedMS"),3)+ls(" m/s · 船体 ")+fmt(number(e,"bodyVelocityMS"),4)+ls(" m/s · 自转 ")+fmt(number(e,"bodyOmega"),6)+ls(" rad/s\n  ")+ls(text(e,"consequence"))+ls(" · ")+ls(text(e,"model"))+"\n";
            for(const auto& layer:lab_array(e,"changes"))out+=ls("    ")+ls(text(layer,"id"))+" / "+ls(text(layer,"materialId"))+ls(" · 吸收 ")+fmt(number(layer,"absorbedJ")/1000,4)+ls(" kJ · 完整度 ")+fmt(number(layer,"before")*100,1)+ls(" → ")+fmt(number(layer,"after")*100,1)+"%\n";
            if(e.contains("tankProtection")&&flag(e["tankProtection"],"enabled")){const auto& material=e["tankProtection"];out+=ls("    油箱材质 ")+ls(text(material,"materialId"))+ls(" · 等效 ")+fmt(number(material,"equivalentThicknessMm"),1)+ls(" mm · 吸收 ")+fmt(number(material,"absorbedJ")/1000,4)+ls(" kJ · 局部完整度 ")+fmt(number(material,"before")*100,1)+ls(" → ")+fmt(number(material,"after")*100,1)+"%\n";}
            if(e.contains("whipple")&&flag(e["whipple"],"valid"))out+=ls("    双层铝 BLE 临界直径 ")+fmt(number(e["whipple"],"diameterM")*1000,4)+ls(" mm · ")+ls(text(e["whipple"],"regime"))+"\n";
        }else {out+=ls(text(e,"type"))+" · "+ls(text(e,"consequence",text(e,"message",text(e,"text"))));if(number(e,"fragments")>0)out+=ls(" · ")+fmt(number(e,"fragments"),0)+ls(" 片");out+="\n";}}
    if(number(report,"discardedEventCount")>0)out+=ls("历史记录已保留最新 512 项；更早接触 ")+fmt(number(report,"discardedEventCount"),0)+ls(" 项。\n");
    return out;
}
std::vector<std::pair<std::string,std::string>> lab_projectiles(MoonFlightApp* a){std::vector<std::pair<std::string,std::string>> list={{"sphere","球体"},{"block","任意长方体"},{"polygon","任意多边形"}};for(auto group:{"guns","kkv"})for(const auto& w:a->catalog->weapons[group])list.emplace_back(text(w,"id"),text(w,"name"));return list;}
void choose_weapon(MoonFlightApp* app,const Json& spec){auto& p=app->lab_parameters;const auto id=text(spec,"id");p["kind"]=id;p["massKg"]=number(spec,"massKg",1);bool gun=spec.contains("speedMS");if(gun)p["gunId"]=id;else p.erase("gunId");p["speedMS"]=gun?number(spec,"speedMS"):1500.;p["widthM"]=gun?number(spec,"radiusM",.05)*2:number(spec,"width",1);p["heightM"]=gun?number(spec,"radiusM",.05)*2:number(spec,"height",.5);p["ammoRounds"]=number(spec,"capacityRounds",1);
 if(!gun&&lab_kkv_kind(id)){p["kkvSizeId"]=id;const auto head=text(p,"kkvWarheadId","kinetic");bool valid=false;for(auto& w:lab_kkv_warheads())valid=valid||w.first==head;p["kkvWarheadId"]=valid?head:"kinetic";const auto selected=kkv_spec(*app->catalog,p);p["burstDistanceM"]=number(selected,"burstDistanceKm")*1000;}else{p.erase("kkvSizeId");p.erase("kkvWarheadId");p["burstDistanceM"]=0.;}
}
}

void MoonFlightApp::cancel_laboratory(){if(lab_cancel)lab_cancel->store(true);if(lab_job.valid())try{lab_job.get();}catch(...){}lab_cancel.reset();lab_session.reset();reset_armor_audio_context(this);}
void MoonFlightApp::invalidate_laboratory(){cancel_laboratory();lab_running=false;lab_elapsed=0;lab_parameters.erase("lastReport");if(lab_output)lab_output->set_text(ls("参数已更新，重新运行试验。"));refresh_lab(this);}
void MoonFlightApp::update_laboratory(double dt){
    double report_clock=double(get_meta("lab_report_clock",0.))+std::max(0.,dt);set_meta("lab_report_clock",report_clock);
    if(lab_job.valid()&&lab_job.wait_for(std::chrono::seconds(0))==std::future_status::ready){
        try{
            auto next=lab_job.get();
            auto& display=lab_parameters["lastReport"];
            if(lab_session)lab_session->recycle_live_report(display);
            display=std::move(next);
            lab_elapsed=number(display,"time");
            if(lab_output&&(report_clock>=.2||!lab_running)){
                lab_output->set_text(report_text(display,lab_running));
                set_meta("lab_report_clock",0.);
            }
            refresh_lab(this,false);
        }catch(const std::exception& e){lab_running=false;lab_error(this,e.what());}
    }
    // Busy worker frames used to lose their time entirely. Carry at most
    // 50 ms across a salvo, never across pause/reset, and keep all physics
    // substeps on the worker. Never queue a second job for the same session.
    const bool salvo=lab_session&&lab_running&&lab_parameters.contains("lastReport")&&
        number(lab_object(lab_parameters.at("lastReport"),"ballistics"),"scheduled")>1;
    if(salvo&&lab_job.valid()&&dt>0){
        set_meta("lab_pending_time",std::min(.05,double(get_meta("lab_pending_time",0.))+dt));
    }
    if(lab_session&&lab_running&&!lab_job.valid()&&dt>0){
        auto session=lab_session;
        auto cancel=lab_cancel;
        const double pending=salvo?double(get_meta("lab_pending_time",0.)):0.;
        if(pending>0)set_meta("lab_pending_time",0.);
        const double slice=std::min(.1,dt+pending)*session->presentation_rate();
        const double budget=salvo?.014:.004;
        lab_job=std::async(std::launch::async,[session,cancel,slice,budget]{
            session->advance(slice,budget,cancel.get());
            return session->live_report();
        });
    }
    else if(!lab_session&&lab_running&&lab_parameters.contains("lastReport")){double duration=number(lab_parameters["lastReport"],"time");lab_elapsed=std::min(duration,lab_elapsed+std::min(dt,.1)*std::max(1.,duration/8));if(lab_elapsed>=duration)lab_running=false;if(canvas)canvas->queue_redraw();}
    if(screen){if(auto* b=Object::cast_to<Button>(screen->find_child("LabAction_pause",true,false))){b->set_disabled(!lab_session&&!lab_parameters.contains("lastReport"));b->set_text(ls(lab_running?"暂停试验":"继续试验"));}if(auto* b=Object::cast_to<Button>(screen->find_child("LabAction_run",true,false)))b->set_disabled(false);}
}

void MoonFlightApp::build_laboratory_workspace(){
    if(!catalog)return;if(!lab_parameters.contains("blueprint")){lab_parameters["blueprint"]=plate(this);lab_parameters["targetPartId"]=text(lab_parameters["blueprint"],"rootId");lab_parameters["face"]="top";set_meta("lab_source",String("plate"));}if(!has_meta("lab_weapon_family"))set_meta("lab_weapon_family",String(text(lab_parameters,"mode")=="laser"?"laser":"impact"));if(!has_meta("lab_view_scale"))set_meta("lab_view_scale",55.);if(!has_meta("lab_view_pan"))set_meta("lab_view_pan",Vector2());
    workshop::compact_theme(this,screen);
    auto size=get_size();float left=std::clamp(size.x*.16f,210.f,275.f),right=std::clamp(size.x*.19f,250.f,330.f),top=74,bottom=0;
    auto* english=label(screen,ls("ARMOR LAB · LOCAL VACUUM"),11);workshop::moon_seal(screen,{15,19});english->add_theme_color_override("font_color",Color::html(lunar_palette::bone));place(english,{64,10},{300,18});auto* title=label(screen,ls("装甲实验室"),22);place(title,{64,31},{300,32});
    auto* bar=memnew(HBoxContainer);screen->add_child(bar);place(bar,{size.x-204,20},{190,34});lab_button(this,bar,ls("导出试验报告"),"export_report");lab_button(this,bar,ls("返回"),"back");
    auto* controls=lab_column(this,screen,{0,top},{left,size.y-top});label(controls,ls("试验蓝图"),14);
    auto* source_row=memnew(HBoxContainer);controls->add_child(source_row);lab_button(this,source_row,ls("试验板"),"source_plate");lab_button(this,source_row,ls("当前飞船"),"source_blueprint");lab_button(this,controls,ls("导入蓝图"),"import_blueprint");
    auto& bp=lab_parameters["blueprint"];hint(this,controls,text(bp,"name")+" · "+std::to_string(bp["parts"].size())+" 零件");label(controls,ls("武器试验"),14);label(controls,ls("试验类型"),11);auto* family=lab_choice(this,controls,"family");family->add_item(ls("KKV / 粒子炮 / 物体撞击"));family->add_item(ls("激光照射"));auto kind_id=text(lab_parameters,"kind","block");String current=text(lab_parameters,"mode","impact")=="laser"?String("laser"):lab_gun_kind(this,kind_id)?String("gun"):lab_kkv_kind(kind_id)?String("kkv"):String("impact");family->select(current=="laser"?1:0);
    if(current!="laser"){label(controls,ls("弹型 / 形状"),11);auto* kind=lab_choice(this,controls,"projectile");int i=0;for(const auto& entry:lab_projectiles(this)){kind->add_item(ls(entry.second));if(kind_id==entry.first)kind->select(i);++i;}label(controls,ls("来袭物材料"),11);material_choice(this,controls,"projectile_material",text(lab_parameters,"materialId","M-14"));}
    else{auto* kinds=lab_choice(this,controls,"laser");for(size_t i=0;i<catalog->weapons["lasers"].size();++i){const auto& spec=catalog->weapons["lasers"][i];kinds->add_item(ls(text(spec,"name")));if(text(lab_parameters,"laserId","small")==text(spec,"id"))kinds->select(int(i));}
        const auto* spec=lab_light_spec(*this);
        if(spec){
            const auto input=number(*spec,"electricalPowerW");
            hint(this,controls,"电功率 "+narrow(unit_value(input,"W",1))+" · 出光 "+
                 narrow(unit_value(input*number(*spec,"opticalEfficiency"),"W",1))+" · 范围 "+
                 narrow(unit_value(number(*spec,"rangeKm"),"km",1)));
        }
    }
    if(current=="kkv"){label(controls,ls("KKV 装药类型"),11);auto* warhead=lab_choice(this,controls,"kkvWarheadId");int wi=0;for(const auto& w:lab_kkv_warheads()){warhead->add_item(ls(w.second));if(text(lab_parameters,"kkvWarheadId","kinetic")==w.first)warhead->select(wi);++wi;}hint(this,controls,"规格决定弹体尺寸与基准质量；四类装药独立选择。试验以设定速度直接撞击，不启用交汇制导。");}
    if(current!="laser"){
        auto* mass_speed=memnew(HBoxContainer);controls->add_child(mass_speed);lab_number(this,mass_speed,ls("质量 / kg"),"massKg",number(lab_parameters,"massKg",1),.001,1e6,.01);lab_number(this,mass_speed,ls("速度 / m/s"),"speedMS",number(lab_parameters,"speedMS",3000),.1,30000,1);if(text(lab_parameters,"kind")!="polygon"){auto* size_row=memnew(HBoxContainer);controls->add_child(size_row);lab_number(this,size_row,text(lab_parameters,"kind")=="sphere"?ls("直径 / m"):current=="kkv"?ls("弹长 / m"):ls("宽度 / m"),"widthM",number(lab_parameters,"widthM",.1),.001,50,.001);if(text(lab_parameters,"kind")!="sphere")lab_number(this,size_row,current=="kkv"?ls("直径 / m"):ls("高度 / m"),"heightM",number(lab_parameters,"heightM",.1),.001,50,.001);}lab_number(this,controls,ls("恢复系数"),"restitution",number(lab_parameters,"restitution",.1),0,1,.01);
    }
    auto* aim_row=memnew(HBoxContainer);controls->add_child(aim_row);lab_number(this,aim_row,ls("入射角 / °"),"angleDeg",number(lab_parameters,"angleDeg"),-89,89,1);lab_number(this,aim_row,ls("横向偏移 / m"),"offsetM",number(lab_parameters,"offsetM"),-250,250,.01);lab_number(this,controls,ls("目标初温 / K"),"initialTemperatureK",number(lab_parameters,"initialTemperatureK",285),3,20000,1);auto* face=lab_choice(this,controls,"face");std::vector<std::string> faces={"front","back","top","bottom"};for(size_t i=0;i<faces.size();++i){face->add_item(i==0?ls("右侧 / front"):i==1?ls("左侧 / back"):i==2?ls("上侧 / top"):ls("下侧 / bottom"));if(text(lab_parameters,"face","front")==faces[i])face->select(int(i));}
    if(current=="laser"){lab_number(this,controls,ls("照射距离 / km"),"distanceKm",number(lab_parameters,"distanceKm",1),.01,1000,.01);
        auto* estimate=label(controls,ls(" "),12);
        estimate->set_name("LabLightEstimate");
        estimate->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
        refresh_light_hint(*this,estimate);
        lab_number(this,controls,ls("照射时长 / s"),"durationS",number(lab_parameters,"durationS",1),.1,1e12,.1);auto* continuous=memnew(CheckBox);controls->add_child(continuous);continuous->set_name("LabContinuousLaser");continuous->set_text(ls("持续照射（不限照射时长）"));continuous->set_pressed_no_signal(flag(lab_parameters,"continuousLaser",true));continuous->connect("toggled",callable_mp(this,&MoonFlightApp::laboratory_option).bind("continuous_laser"));}
    if(current=="gun"){auto* mode=lab_choice(this,controls,"fireMode");mode->add_item(ls("单发"));mode->add_item(ls("连续射击"));mode->select(text(lab_parameters,"fireMode","continuous")=="continuous"?1:0);lab_number(this,controls,ls("射击距离 / km"),"shotDistanceKm",number(lab_parameters,"shotDistanceKm",.03),.001,200,.001);lab_number(this,controls,ls("连射时长 / s"),"fireDurationS",number(lab_parameters,"fireDurationS",2),.04,1e12,.1);double max_ammo=1200;for(const auto& spec:catalog->weapons["guns"])if(text(spec,"id")==text(lab_parameters,"kind"))max_ammo=number(spec,"capacityRounds");lab_number(this,controls,ls("可用弹药 / 发"),"ammoRounds",number(lab_parameters,"ammoRounds",max_ammo),1,max_ammo,1);}
    if(current=="kkv"&&text(lab_parameters,"kkvWarheadId","kinetic")!="kinetic")lab_number(this,controls,ls("近炸距离 / m"),"burstDistanceM",number(lab_parameters,"burstDistanceM"),0,500000,1);
    if(text(lab_parameters,"kind")=="polygon"){label(controls,ls("多边形顶点 / m"),15);hint(this,controls,"顶点相对弹体质心。按轮廓顺序输入；3–64点，可凹，不能自交。");auto vertices=lab_parameters.value("polygon",Json::array());for(size_t i=0;i<vertices.size();++i){lab_number(this,controls,ls("点 ")+String::num_int64(i+1)+" X","vertex/"+String::num_int64(i)+"/x",number(vertices[i],"x"),-50,50,.001);lab_number(this,controls,ls("点 ")+String::num_int64(i+1)+" Y","vertex/"+String::num_int64(i)+"/y",number(vertices[i],"y"),-50,50,.001);}lab_button(this,controls,ls("增加顶点"),"vertex_add");lab_button(this,controls,ls("删除末尾顶点"),"vertex_remove");}
    hint(this,controls,"实验时间不限；发射或照射结束后仍继续模拟碰撞、泄漏和冷却。修改参数后重新运行，使用独立资源副本。");auto* run_row=memnew(HBoxContainer);controls->add_child(run_row);lab_button(this,run_row,ls(current=="laser"?"开始激光照射":current=="gun"?(text(lab_parameters,"fireMode")=="continuous"?"开始连续射击":"发射单发"):"运行撞击"),"run");lab_button(this,run_row,ls("继续试验"),"pause");lab_button(this,controls,ls("复原蓝图"),"reset");
    for(const auto& item:std::vector<std::pair<const char*,const char*>>{{"boxes","碰撞框"},{"shadows","零件阴影"},{"particles","碰撞与碎片效果"},{"cutaway","装甲与球罐剖视"}}){auto* check=memnew(CheckBox);controls->add_child(check);check->set_text(ls(item.second));check->set_name(String("LabToggle_")+item.first);check->set_pressed_no_signal(bool(get_meta(String("lab_")+item.first,std::string(item.first)=="shadows"||std::string(item.first)=="particles")));check->connect("toggled",callable_mp(this,&MoonFlightApp::laboratory_option).bind(String("toggle/")+item.first));}
    auto* target=lab_column(this,screen,{size.x-right,top},{right,size.y-top});label(target,ls("装甲 / 零件"),16);auto* targets=lab_choice(this,target,"target");for(size_t i=0;i<bp["parts"].size();++i){const auto& part=bp["parts"][i];targets->add_item(ls(text(part,"id")+" · "+text(catalog->definition(part),"name")));if(text(part,"id")==text(lab_parameters,"targetPartId"))targets->select(int(i));}
auto* part=target_part(this);
    if(part){
        label(target,ls(text(*part,"id")),14);auto d=catalog->definition(*part),base=catalog->parts.at(text(*part,"typeId"));auto category=text(d,"category");
        hint(this,target,text(d,"name")+" · "+narrow(fmt(number(d,"dryMassKg"),2))+" kg");
        if(category=="tank"||category=="crew"){hint(this,target,"本体材质："+text(d,"tankMaterialName")+"；外框架与装甲由独立零件提供。");if(number(d,"tankProtectionMm")>0)hint(this,target,"本体防弹强度：等效 "+text(d,"tankProtectionMaterialId")+" / 5 mm / 零间隙；不创建真实装甲层。");}
        if(flag(d,"resizable",category=="tank"||category=="crew"||number(d,"capacityWh")>0||number(d,"panelAreaM2")>0)){
            label(target,ls("目标尺寸"),14);bool free=flag(base,"freeSize")||text(*part,"tankModel")=="capsule"||number(base,"plateDepthM")>0;bool fixed=flag(base,"fixedLength");
            double min_w=fixed?number(base,"width"):free?.05:number(base,"width")*.25,max_w=fixed?number(base,"width"):free?100:number(base,"width")*4;
            double min_h=number(base,"plateDepthM")>0?.005:free?.05:number(base,"height")*.25,max_h=number(base,"plateDepthM")>0?10:free?100:number(base,"height")*4;
            auto* w=lab_number(this,target,fixed?ls("固定长度 / m"):ls("宽 / 长 / m"),"target_width",number(d,"designWidth",number(d,"width")),min_w,max_w,.01);w->set_editable(!fixed);
            auto* h=lab_number(this,target,fixed?ls("模拟直径 / m"):ls("高 / 直径 / m"),"target_height",number(d,"designHeight",number(d,"height")),min_h,max_h,.01);h->set_editable(true);
        }
        bool allowed=is_armor_frame(*part);
        if(allowed){
            label(target,ls("框架外装甲"),14);hint(this,target,"装甲沿独立框架轮廓逐层包裹；轴向开口不凭空封闭。层顺序：框架 → 外侧。");
            auto* profile_host=memnew(Control);target->add_child(profile_host);profile_host->set_custom_minimum_size({0,136});auto* profile=make_canvas(profile_host,"laboratory_armor");profile->set_name("LabArmorProfile");profile->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
            auto armor=part->value("armor",Json::array());int layer=armor.empty()?0:std::clamp(active(this,"lab_armor_layer"),0,int(armor.size())-1);set_meta("lab_armor_layer",layer);int group_count=0;double armor_mass=0,extent=0,price=0;
            for(const auto& l:armor)extent+=number(l,"gapMm")+number(l,"thicknessMm");
            for(const auto& q:bp["parts"])if(text(q,"id")==text(*part,"id")||(!text(*part,"tankGroupId").empty()&&text(q,"tankGroupId")==text(*part,"tankGroupId"))){++group_count;armor_mass+=number(catalog->definition(q),"armorMassKg");auto sample=q;sample["armor"]=Json::array();double previous=0;for(const auto& l:q.value("armor",Json::array())){sample["armor"].push_back(l);double now=number(catalog->definition(sample),"armorMassKg");price+=(now-previous)*number(catalog->materials.at(text(l,"materialId")),"priceUSDkg");previous=now;}}
            hint(this,target,"独立框架装甲 "+narrow(fmt(armor_mass,2))+" kg");auto* cost=label(target,ls("装甲 ")+fmt(armor_mass,2)+ls(" kg · 材料费 ")+money_value(price)+lab_stack_summary(armor,extent),11);cost->set_name("LabArmorTotals");cost->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
            auto* actions=memnew(HBoxContainer);target->add_child(actions);lab_button(this,actions,ls("增加装甲层"),"armor_add")->set_disabled(armor.size()>=8);lab_button(this,actions,ls("铝双层示例"),"armor_double");
            for(size_t i=0;i<armor.size();++i){auto caption=fmt(i+1,0)+ls(" · ")+ls(text(catalog->materials.at(text(armor[i],"materialId")),"name"))+ls(" · ")+fmt(number(armor[i],"thicknessMm"),1)+ls(" mm / 空 ")+fmt(number(armor[i],"gapMm"),0)+" mm";auto* b=lab_button(this,target,caption,"layer:"+fmt(i,0));b->set_name("LabArmorLayer_"+String::num_int64(i));b->set_toggle_mode(true);b->set_pressed_no_signal(int(i)==layer);b->set_tooltip_text(caption);b->set_text_overrun_behavior(TextServer::OVERRUN_TRIM_ELLIPSIS);}
            if(!armor.empty()){
                auto selected=armor[layer];const auto& material=catalog->materials.at(text(selected,"materialId"));material_choice(this,target,"armor_material",text(selected,"materialId"));
                auto dimension=[&](String caption,String field,String name,double value,double low,double high,double step){auto* numeric=lab_number(this,target,caption,field,value,low,high,step);auto* slider=memnew(HSlider);target->add_child(slider);slider->set_name(name);slider->set_min(low);slider->set_max(high);slider->set_step(step);slider->set_value(value);slider->share(numeric);return numeric;};
                dimension(ls("板厚 / mm"),"armor/thicknessMm","LabThicknessSlider",number(selected,"thicknessMm"),.1,50,.1);dimension(ls("与内侧间隙 / mm"),"armor/gapMm","LabGapSlider",number(selected,"gapMm"),0,500,1);
                auto* order=memnew(HBoxContainer);target->add_child(order);lab_button(this,order,ls("向内移"),"armor_in")->set_disabled(layer==0);lab_button(this,order,ls("向外移"),"armor_out")->set_disabled(layer+1==int(armor.size()));auto* copies=memnew(HBoxContainer);target->add_child(copies);lab_button(this,copies,ls("复制层"),"armor_copy")->set_disabled(armor.size()>=8);lab_button(this,copies,ls("删除层"),"armor_remove");
                auto* details=label(target,material_details(this,material),11);details->set_name("LabArmorMaterialInfo");details->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);auto audit=material.value("audit",Json::object());int link=0;for(const auto& url:audit.value("urls",Json::array()))if(url.is_string()&&url.get<std::string>().rfind("https://",0)==0){auto* b=lab_button(this,target,ls("参考资料 ")+fmt(++link,0),"source_url:"+ls(url.get<std::string>()));b->set_tooltip_text(ls(text(audit,"source")));}
            }
            auto* trial=lab_button(this,target,ls("撞击试算 · 不损伤蓝图"),"trial_toggle");trial->set_toggle_mode(true);trial->set_pressed_no_signal(bool(get_meta("lab_trial_open",false)));
            if(bool(get_meta("lab_trial_open",false))){material_choice(this,target,"trial_material",narrow(String(get_meta("lab_trial_material",String("M-14")))));for(const auto& field:{std::string("diameterMm"),std::string("speedKmS"),std::string("angleDeg")}){double value=double(get_meta("lab_trial_"+ls(field),field=="diameterMm"?5.:field=="speedKmS"?7.:0.));lab_number(this,target,field=="diameterMm"?ls("粒径 / mm"):field=="speedKmS"?ls("速度 / km/s"):ls("入射角 / °"),"trial/"+ls(field),value,field=="diameterMm"?.1:0,field=="diameterMm"?200:field=="speedKmS"?30:89,field=="angleDeg"?1:.1);}lab_button(this,target,ls("计算防护"),"calculate_protection");if(has_meta("lab_trial_stamp")&&String(get_meta("lab_trial_stamp"))!=ls(part->dump()))remove_meta("lab_trial_result");auto* result=label(target,String(get_meta("lab_trial_result",ls("试算使用副本，不改变温度、耐久或装甲。"))),11);result->set_name("LabArmorTrialResult");result->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);}
            auto* sources=lab_button(this,target,ls("材料数据、公式与适用范围"),"material_sources");sources->set_toggle_mode(true);sources->set_pressed_no_signal(bool(get_meta("lab_material_sources_open",false)));if(bool(get_meta("lab_material_sources_open",false))){auto* text=memnew(TextEdit);target->add_child(text);text->set_name("LabMaterialSourceText");text->set_custom_minimum_size({0,320});text->set_editable(false);text->set_line_wrapping_mode(TextEdit::LINE_WRAPPING_BOUNDARY);text->set_text(material_sources(this));text->add_theme_font_size_override("font_size",11);}
            hint(this,target,"装甲沿框架轴向轮廓包裹；最多 8 层、单侧外扩 ≤1 m。修改只作用于实验室副本。");
        }else{hint(this,target,"可直接测试本体。外装甲需选择单独的装甲框架，油箱与乘员舱不再内置框架。");if(armor_frame_host_eligible(*catalog,*part))lab_button(this,target,ls("在实验副本中添加独立框架"),"create_frame");}
    }
    float center_x=left,center_width=std::max(180.f,size.x-left-right),center_height=size.y-top,scene_height=center_height*.77f;
    auto* scene=memnew(Control);screen->add_child(scene);place(scene,{center_x,top},{center_width,scene_height});canvas=make_canvas(scene,"laboratory_scene");canvas->set_clip_contents(true);canvas->set_name("LabScene");
    auto* view_row=memnew(HBoxContainer);scene->add_child(view_row);place(view_row,{std::max(8.f,center_width-235),8},{225,32});lab_button(this,view_row,ls("−"),"zoom_out");lab_button(this,view_row,"+","zoom_in");lab_button(this,view_row,ls("自动取景"),"reset_view");
    auto* output=lab_column(this,screen,{center_x,top+scene_height},{center_width,center_height-scene_height});label(output,ls("试验结果"),15);lab_output=memnew(TextEdit);output->add_child(lab_output);lab_output->set_name("LabReportText");lab_output->set_custom_minimum_size({0,std::max(60.f,center_height-scene_height-55)});lab_output->set_editable(false);lab_output->add_theme_font_size_override("font_size",11);lab_output->set_text(lab_parameters.contains("lastReport")?report_text(lab_parameters["lastReport"],lab_running):ls("尚未运行试验。"));update_laboratory(0);

}

void MoonFlightApp::laboratory_action(String command){if(!catalog)return;try{remember_lab_scroll(this);auto cmd=narrow(command);
    if(cmd.rfind("source_url:",0)==0){auto url=command.substr(11);if(url.begins_with("https://"))OS::get_singleton()->shell_open(url);return;}
    if(cmd=="trial_toggle"||cmd=="material_sources"){String field=cmd=="trial_toggle"?String("lab_trial_open"):String("lab_material_sources_open");set_meta(field,!bool(get_meta(field,false)));call_deferred("rebuild");return;}
    if(cmd=="calculate_protection"){auto* part=target_part(this);if(!part)throw std::runtime_error("请选择目标零件");auto sample=*part;double diameter=double(get_meta("lab_trial_diameterMm",5.))/1000,speed=double(get_meta("lab_trial_speedKmS",7.))*1000,angle=double(get_meta("lab_trial_angleDeg",0.));auto id=narrow(String(get_meta("lab_trial_material",String("M-14"))));if(diameter<=0||diameter>.2||speed<0||speed>30000||angle<0||angle>89||!catalog->materials.contains(id))throw std::invalid_argument("试算参数超出范围。");double mass=number(catalog->materials.at(id),"densityKgM3")*PI*std::pow(diameter,3)/6,normal=speed*std::cos(angle*PI/180),energy=.5*mass*normal*normal;auto result=impact_damage_at(*catalog,sample,energy,PI*std::pow(diameter*1.5,2),{{"armorOnly",true},{"spherical",true},{"kind","impact"},{"face",flag(catalog->definition(sample),"armorSideOnly")?"top":"front"},{"massKg",mass},{"diameterM",diameter},{"speedMS",speed},{"angleDeg",angle},{"projectileMaterialId",id}});auto w=result["whipple"];String output=ls(text(result,"model"))+ls("\n球体质量 ")+fmt(mass*1000,3)+ls(" g · 法向动能 ")+fmt(energy/1000,3)+ls(" kJ\n");if(flag(w,"valid"))output+=ls("临界粒径 ")+fmt(number(w,"diameterM")*1000,4)+ls(" mm · ")+ls(text(w,"regime"))+"\n";else output+=ls(text(w,"reason"))+"\n";output+=ls("游戏估算吸收 ")+fmt(number(result,"absorbedJ")/1000,4)+ls(" kJ / 残能 ")+fmt(number(result,"residualJ")/1000,4)+ls(" kJ。\n试算不损伤蓝图或当前实验。");set_meta("lab_trial_result",output);set_meta("lab_trial_stamp",ls(part->dump()));if(screen)if(auto* text=Object::cast_to<Label>(screen->find_child("LabArmorTrialResult",true,false)))text->set_text(output);return;}

    if(cmd=="back"){navigate("assembly");return;}if(cmd=="import_blueprint"){show_file("load_lab_blueprint",false);return;}if(cmd=="export_report"){if(!lab_parameters.contains("lastReport"))throw std::runtime_error("请先运行试验");show_file("save_lab_report",true);return;}
    if(cmd.rfind("layer:",0)==0){set_meta("lab_armor_layer",std::stoi(cmd.substr(6)));call_deferred("rebuild");return;}
    if(cmd=="run"){cancel_laboratory();set_meta("lab_pending_time",0.);lab_parameters.erase("lastReport");lab_elapsed=0;lab_running=false;auto parameters=lab_parameters;parameters["recordTimeline"]=false;parameters.erase("wallBudgetS");auto isolated=std::make_shared<Catalog>();isolated->parts=catalog->parts;isolated->materials=catalog->materials;isolated->fuels=catalog->fuels;isolated->engines=catalog->engines;isolated->liquids=catalog->liquids;isolated->presets=catalog->presets;isolated->locales=catalog->locales;isolated->weapons=catalog->weapons;isolated->surface=catalog->surface;lab_session=std::make_shared<LaboratorySession>(isolated,parameters);lab_cancel=std::make_shared<std::atomic<bool>>(false);lab_parameters["lastReport"]=lab_session->live_report();prime_laboratory_audio(this);lab_running=true;if(lab_output)lab_output->set_text(ls("局部真空试验运行中；实验时间不设上限，可随时暂停。"));update_laboratory(.016);return;}
    if(cmd=="pause"){if(lab_session){if(lab_running&&lab_job.valid()){lab_job.wait();update_laboratory(0);}lab_running=!lab_running;set_meta("lab_pending_time",0.);if(lab_output&&lab_parameters.contains("lastReport"))lab_output->set_text(report_text(lab_parameters["lastReport"],lab_running));update_laboratory(0);}else if(lab_parameters.contains("lastReport")){if(lab_elapsed>=number(lab_parameters["lastReport"],"time"))lab_elapsed=0;lab_running=!lab_running;update_laboratory(0);}return;}
    if(cmd=="zoom_in"||cmd=="zoom_out"){set_meta("lab_auto_frame",false);set_meta("lab_view_scale",std::clamp(double(get_meta("lab_view_scale",30.))*(cmd=="zoom_in"?1.4:1/1.4),.5,1500.));refresh_lab(this);return;}
    if(cmd=="create_frame"){auto* selected=target_part(this);if(!selected||!armor_frame_host_eligible(*catalog,*selected))throw std::invalid_argument("请选择可贴合框架的圆柱部件。");std::string host=text(*selected,"id");double x=number(*selected,"x"),y=number(*selected,"y");BlueprintEditor copy(catalog.get());copy.set_blueprint(lab_parameters["blueprint"]);copy.add_part("armor-frame",x,y);copy.frame_command("fit",{{"hostId",host}});auto id=copy.selection.front();invalidate_laboratory();lab_parameters["blueprint"]=std::move(copy.blueprint);lab_parameters["targetPartId"]=id;lab_parameters["face"]="top";set_meta("lab_armor_layer",0);call_deferred("rebuild");return;}
    if(cmd=="source_plate"||cmd=="source_blueprint"){invalidate_laboratory();auto bp=cmd=="source_plate"?plate(this):catalog->normalize_blueprint(editor->blueprint);lab_parameters["blueprint"]=bp;lab_parameters["sourceBlueprint"]=bp;lab_parameters["targetPartId"]=text(bp,"rootId");if(cmd=="source_plate")lab_parameters["face"]="top";set_meta("lab_source",cmd=="source_plate"?String("plate"):String("blueprint"));set_meta("lab_auto_frame",true);set_meta("lab_view_pan",Vector2());call_deferred("rebuild");return;}
    if(cmd=="reset"){invalidate_laboratory();if(selected_source(this)=="plate")lab_parameters["blueprint"]=plate(this);else if(selected_source(this)=="blueprint")lab_parameters["blueprint"]=catalog->normalize_blueprint(editor->blueprint);else if(selected_source(this)=="flight"&&sim->player())lab_parameters["blueprint"]=catalog->normalize_blueprint(sim->player()->blueprint);else if(lab_parameters.contains("sourceBlueprint"))lab_parameters["blueprint"]=lab_parameters["sourceBlueprint"];lab_parameters["targetPartId"]=text(lab_parameters["blueprint"],"rootId");}
    else if(cmd=="reset_view"){set_meta("lab_auto_frame",true);set_meta("lab_view_scale",55.);set_meta("lab_view_pan",Vector2());refresh_lab(this);return;}
    else if(cmd=="vertex_add"){auto& points=lab_parameters["polygon"];if(points.size()>=64)throw std::runtime_error("最多64个顶点");if(points.size()<2)points.push_back({{"x",.05},{"y",0}});else{auto a=points.back(),b=points[0];points.push_back({{"x",(number(a,"x")+number(b,"x"))/2},{"y",(number(a,"y")+number(b,"y"))/2}});}}
    else if(cmd=="vertex_remove"){if(lab_parameters["polygon"].size()<=3)throw std::runtime_error("至少保留3个顶点");lab_parameters["polygon"].erase(lab_parameters["polygon"].end()-1);}
    else if(cmd.rfind("armor_",0)==0){auto* part=target_part(this);if(!part||!is_armor_frame(*part))throw std::runtime_error("请先选择独立装甲框架。");invalidate_laboratory();auto before=lab_parameters["blueprint"];try{if(!part->contains("armor"))(*part)["armor"]=Json::array();auto& layers=(*part)["armor"];int i=layers.empty()?0:std::clamp(active(this,"lab_armor_layer"),0,int(layers.size())-1);if(cmd=="armor_add"||cmd=="armor_copy"){if(layers.size()>=8)throw std::runtime_error("最多8层装甲");if(cmd=="armor_copy"&&!layers.empty()){auto copy=layers[i];copy["id"]="a-lab-copy-"+std::to_string(++rebuild_count);layers.insert(layers.begin()+i+1,copy);}else layers.push_back({{"id","a-lab-"+std::to_string(layers.size()+1)+"-"+std::to_string(uint64_t(run_elapsed*1000))},{"materialId","M-14"},{"thicknessMm",1},{"gapMm",0}});set_meta("lab_armor_layer",cmd=="armor_copy"?i+1:int(layers.size())-1);}else if(cmd=="armor_double"){layers=Json::array({{{"id","a-lab-inner"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}},{{"id","a-lab-outer"},{"materialId","M-14"},{"thicknessMm",1},{"gapMm",100}}});set_meta("lab_armor_layer",0);}else if(!layers.empty()){if(cmd=="armor_remove")layers.erase(layers.begin()+i);else if(cmd=="armor_in"&&i>0){std::swap(layers[i],layers[i-1]);set_meta("lab_armor_layer",i-1);}else if(cmd=="armor_out"&&i+1<int(layers.size())){std::swap(layers[i],layers[i+1]);set_meta("lab_armor_layer",i+1);}}sync_lab_armor(this);}catch(...){lab_parameters["blueprint"]=before;throw;}}
    call_deferred("rebuild");
}catch(const std::exception& e){lab_error(this,e.what());}}

void MoonFlightApp::laboratory_numeric(double value,String field){if(refreshing||!catalog||!std::isfinite(value))return;try{auto f=narrow(field);if(f.rfind("trial/",0)==0){set_meta("lab_trial_"+field.substr(6),value);remove_meta("lab_trial_result");if(screen)if(auto* result=Object::cast_to<Label>(screen->find_child("LabArmorTrialResult",true,false)))result->set_text(ls("参数已更新，请重新计算防护。"));return;}invalidate_laboratory();remove_meta("lab_trial_result");if(f.rfind("armor/",0)==0){auto before=lab_parameters["blueprint"];try{auto* part=target_part(this);if(part&&!part->value("armor",Json::array()).empty()){auto& armor=(*part)["armor"];int i=std::clamp(active(this,"lab_armor_layer"),0,int(armor.size())-1);armor[i][f.substr(6)]=value;sync_lab_armor(this);}}catch(...){lab_parameters["blueprint"]=before;throw;}}
    else if(f=="target_width"||f=="target_height"){auto* part=target_part(this);if(part){auto d=catalog->definition(*part);BlueprintEditor e(catalog.get());e.set_blueprint(lab_parameters["blueprint"]);e.select(text(*part,"id"));double w=f=="target_width"?value:number(d,"designWidth",number(d,"width")),h=f=="target_height"?value:number(d,"designHeight",number(d,"height"));if(flag(d,"fixedLength"))w=number(catalog->parts.at(text(*part,"typeId")),"width");e.resize_selected(w,h);if(screen){if(auto* spin=Object::cast_to<SpinBox>(screen->find_child("LabNumber_target_height",true,false)))spin->set_value_no_signal(h);if(auto* spin=Object::cast_to<SpinBox>(screen->find_child("LabNumber_target_width",true,false)))spin->set_value_no_signal(w);}lab_parameters["blueprint"]=e.blueprint;}}
    else if(f.rfind("vertex/",0)==0){auto slash=f.find('/',7);size_t i=std::stoull(f.substr(7,slash-7));lab_parameters["polygon"].at(i)[f.substr(slash+1)]=value;}
    else{lab_parameters[f]=value;
        if(f=="distanceKm"&&screen)
            refresh_light_hint(*this,Object::cast_to<Label>(screen->find_child("LabLightEstimate",true,false)));
        if(f=="widthM"&&text(lab_parameters,"kind")=="sphere")lab_parameters["heightM"]=value;}refresh_lab(this);
}catch(const std::exception& e){lab_error(this,e.what());}}

void MoonFlightApp::laboratory_option(int64_t index,String field){if(refreshing||!catalog||index<0)return;try{remember_lab_scroll(this);auto f=narrow(field);if(f.rfind("toggle/",0)==0){set_meta("lab_"+field.substr(7),bool(index));refresh_lab(this);return;}if(f=="trial_material"){set_meta("lab_trial_material",ls(chosen_material(this,f,size_t(index))));remove_meta("lab_trial_result");return;}invalidate_laboratory();remove_meta("lab_trial_result");size_t i=size_t(index);
    if(f=="continuous_laser")lab_parameters["continuousLaser"]=bool(index);
    else if(f=="source"){std::vector<std::string> ids={"plate","blueprint","flight","imported"};auto id=ids.at(i);if(id=="imported"){laboratory_action("import_blueprint");return;}Json b;if(id=="plate")b=plate(this);else if(id=="blueprint")b=catalog->normalize_blueprint(editor->blueprint);else{if(!sim->player())throw std::runtime_error("当前没有飞船");b=catalog->normalize_blueprint({{"name",sim->player()->name},{"rootId",text(sim->player()->blueprint,"rootId")},{"parts",sim->player()->parts}});}lab_parameters["blueprint"]=b;lab_parameters["sourceBlueprint"]=b;lab_parameters["targetPartId"]=text(b,"rootId");if(id=="plate")lab_parameters["face"]="top";set_meta("lab_source",ls(id));set_meta("lab_armor_layer",0);}
    else if(f=="target"){lab_parameters["targetPartId"]=lab_parameters["blueprint"]["parts"].at(i)["id"];set_meta("lab_armor_layer",0);}
    else if(f=="family"){lab_parameters["mode"]=i==1?"laser":"impact";}
    else if(f=="projectile"){auto id=lab_projectiles(this).at(i).first;lab_parameters["kind"]=id;lab_parameters["massKg"]=id=="sphere"?1:100;lab_parameters["speedMS"]=id=="sphere"?500:100;lab_parameters["widthM"]=lab_parameters["heightM"]=id=="sphere"?.1:.6;for(auto group:{"guns","kkv"})for(const auto& w:catalog->weapons[group])if(text(w,"id")==id)choose_weapon(this,w);if(!lab_kkv_kind(id)){if(!lab_gun_kind(this,id))lab_parameters.erase("gunId");lab_parameters.erase("kkvSizeId");lab_parameters.erase("kkvWarheadId");lab_parameters["burstDistanceM"]=0.;}if(id=="polygon"&&!lab_parameters.contains("polygon"))lab_parameters["polygon"]=Json::array({{{"x",-.05},{"y",-.05}},{{"x",.05},{"y",-.05}},{{"x",.05},{"y",.05}},{{"x",-.05},{"y",.05}}});}
    else if(f=="kkvWarheadId"){lab_parameters["kkvWarheadId"]=lab_kkv_warheads().at(i).first;lab_parameters["kkvSizeId"]=text(lab_parameters,"kind","basic");const auto selected=kkv_spec(*catalog,lab_parameters);lab_parameters["burstDistanceM"]=number(selected,"burstDistanceKm")*1000;}
    else if(f=="kind"){std::vector<std::string> ids={"sphere","block","polygon"};lab_parameters["kind"]=ids.at(i);lab_parameters.erase("gunId");lab_parameters.erase("kkvSizeId");lab_parameters.erase("kkvWarheadId");if(i==2&&!lab_parameters.contains("polygon"))lab_parameters["polygon"]=Json::array({{{"x",-.05},{"y",-.05}},{{"x",.05},{"y",-.05}},{{"x",.05},{"y",.05}},{{"x",-.05},{"y",.05}}});}
    else if(f=="laser")lab_parameters["laserId"]=catalog->weapons["lasers"].at(i)["id"];
    else if(f=="weapon"){String family=get_meta("lab_weapon_family","gun");choose_weapon(this,catalog->weapons[family=="gun"?"guns":"kkv"].at(i));}
    else if(f=="face"){std::vector<std::string> ids={"front","back","top","bottom"};lab_parameters["face"]=ids.at(i);}
    else if(f=="fireMode")lab_parameters["fireMode"]=i==0?"single":"continuous";
    else if(f=="projectile_material")lab_parameters["materialId"]=chosen_material(this,f,i);
    else if(f=="armor_layer")set_meta("lab_armor_layer",int(index));
    else if(f=="armor_material"){auto before=lab_parameters["blueprint"];try{auto* part=target_part(this);if(part&&!part->value("armor",Json::array()).empty()){auto& layers=(*part)["armor"];layers[std::clamp(active(this,"lab_armor_layer"),0,int(layers.size())-1)]["materialId"]=chosen_material(this,f,i);sync_lab_armor(this);}}catch(...){lab_parameters["blueprint"]=before;throw;}}
    call_deferred("rebuild");
}catch(const std::exception& e){lab_error(this,e.what());}}

void MoonFlightApp::draw_laboratory(MoonFlightCanvas* view,String context){if(!catalog||!lab_parameters.contains("blueprint"))return;auto size=view->get_size();view->draw_rect(Rect2({},size),(lunar_palette::second_sun()?Color::hex(0x254e62ff):Color::hex(0x151514ff)));try{
    if(context=="laboratory_armor"){auto* p=target_part(this);if(!p)return;auto layers=p->value("armor",Json::array());view->draw_rect(Rect2({},size),Color::html(lunar_palette::panel));view->draw_string(ui_font,{10,15},ls("剖面示意 · 内 → 外 / 来袭物 ←"),HORIZONTAL_ALIGNMENT_LEFT,size.x-16,10,Color::html(lunar_palette::muted));view->draw_rect(Rect2({12,25},{32,88}),Color::html("#257d9d"));view->draw_string(ui_font,{14,129},ls("本体"),HORIZONTAL_ALIGNMENT_LEFT,-1,10,Color::html(lunar_palette::text));double total=0;for(const auto& layer:layers)total+=std::max(5.,number(layer,"thicknessMm")*.35)+std::min(22.,number(layer,"gapMm")*.06);double fit=std::min(1.,std::max(1.,double(size.x)-60)/std::max(1.,total)),x=44;for(size_t i=0;i<layers.size();++i){auto layer=layers[i];x+=std::min(22.,number(layer,"gapMm")*.06)*fit;double width=std::max(5.,number(layer,"thicknessMm")*.35)*fit;Rect2 rect({float(x),27},{float(width),84});view->draw_rect(rect,Color::html(ls(text(catalog->materials.at(text(layer,"materialId")),"color","#ccdbe3"))));view->draw_rect(rect,int(i)==active(this,"lab_armor_layer")?Color::html(lunar_palette::bone):Color(.43,.53,.59),false,1);view->draw_string(ui_font,{float(x),128},fmt(i+1,0),HORIZONTAL_ALIGNMENT_LEFT,-1,10,Color::html(lunar_palette::text));x+=width;}return;}
    if(context=="laboratory_results"){
        view->draw_string(ui_font,{16,24},ls("能量与损伤记录"),HORIZONTAL_ALIGNMENT_LEFT,-1,15,Color(.88,.91,.95));if(!lab_parameters.contains("lastReport")){view->draw_string(ui_font,{16,54},ls("运行试验后在此显示能量结果。"),HORIZONTAL_ALIGNMENT_LEFT,-1,12,Color(.56,.65,.74));return;}const auto& report=lab_parameters["lastReport"];double source=std::max(1.,number(report,"sourceEnergyJ")),absorbed=0,residual=0;if(report.contains("laser")){absorbed=number(report["laser"],"absorbedJ");residual=std::max(0.,number(report["laser"],"opticalEnergyJ")-absorbed);}else for(const auto& e:report["events"]){absorbed+=number(e,"absorbedJ");residual+=number(e,"residualJ");}
        std::vector<std::tuple<String,double,Color>> bars={{ls("输入"),source,Color::hex(0x567187ff)},{ls("吸收"),absorbed,Color::hex(0x876b42ff)},{ls("残余 / 未吸收"),residual,Color::hex(0x3a738dff)}};float y=48,width=std::max(30.f,size.x-160);for(const auto& bar:bars){view->draw_string(ui_font,{14,y+12},std::get<0>(bar),HORIZONTAL_ALIGNMENT_LEFT,110,11,Color::html("#b8b5ae"));view->draw_rect(Rect2({112,y},{width,16}),Color::hex(0x30302eff));view->draw_rect(Rect2({112,y},{float(width*std::clamp(std::get<1>(bar)/source,0.,1.)),16}),std::get<2>(bar));view->draw_string(ui_font,{116,y+12},fmt(std::get<1>(bar)/1000,3)+" kJ",HORIZONTAL_ALIGNMENT_LEFT,width-8,10,Color(1,1,1));y+=29;}
        float left=30,top=151,bottom=size.y-22,right=size.x-20;if(bottom>top+20){view->draw_line({left,top},{left,bottom},Color(.35,.43,.51));view->draw_line({left,bottom},{right,bottom},Color(.35,.43,.51));double duration=std::max(.001,number(report,"time"));for(const auto& e:report["events"]){if(!e.contains("energyJ"))continue;float x=left+float(number(e,"time")/duration)*(right-left),height=float(std::clamp(number(e,"absorbedJ")/source,0.,1.))*(bottom-top);view->draw_line({x,bottom},{x,bottom-height},Color::html("#e5dfd2"),3,true);view->draw_circle({x,bottom-height},3,flag(e,"penetrated")?Color(1,.35,.3):Color(.38,.82,.58));}view->draw_string(ui_font,{left+5,bottom-4},ls("时间 / s"),HORIZONTAL_ALIGNMENT_LEFT,-1,10,Color(.55,.64,.72));view->draw_string(ui_font,{right-45,bottom+15},fmt(duration,2),HORIZONTAL_ALIGNMENT_LEFT,-1,10,Color(.55,.64,.72));}return;
    }
    Vector2 pan=has_meta("lab_view_pan")?Vector2(get_meta("lab_view_pan")):Vector2(),origin=size*.5+pan;
    const auto& design=lab_parameters.at("blueprint").at("parts");
    const Json* frame=nullptr;
    if(auto it=lab_parameters.find("lastReport");it!=lab_parameters.end()){
        if(flag(*it,"live"))frame=&*it;
        else for(const auto& sample:lab_array(*it,"timeline")){
            if(number(sample,"time")>lab_elapsed+1e-9)break;
            frame=&sample;
        }
    }
    static const Json no_bodies=Json::array();
    const auto& bodies=frame?lab_array(*frame,"bodies"):no_bodies;
    // A live body already owns its complete parts and current COM. Merging
    // by design ID loses torn sections and recalculates mass on every redraw.
    Json legacy,initial;
    if(frame&&bodies.empty()){
        legacy=design;
        for(auto& p:legacy)for(const auto& q:lab_array(*frame,"parts"))
            if(text(q,"id")==text(p,"id"))p.update(q);
    }
    const Json& parts=legacy.is_null()?design:legacy;
    double theta=0;Vec2d shift;
    if(frame){
        const auto& st=frame->at("state");
        theta=number(st,"theta");shift={number(st,"x")*1000,(number(st,"y")-1e9)*1000};
    }
    if(!frame||!frame->contains("initialMass"))initial=catalog->mass_properties(design);
    const auto& mass=initial.is_null()?frame->at("initialMass"):initial;
    auto point=[](const Json& q){return Vec2d{number(q,"x"),number(q,"y")};};
    auto body_com=[&](const Json& body){
        const auto& stats=lab_object(body,"mass");
        if(stats.contains("com"))return point(stats.at("com"));
        return point(catalog->mass_properties(body.at("parts")).at("com"));
    };
    const auto cm=!bodies.empty()?body_com(bodies.front()):legacy.is_null()?point(mass.at("com")):
                  point(catalog->mass_properties(parts).at("com"));
    auto* part=target_part(this);bool laser=text(lab_parameters,"mode")=="laser";Vec2d incoming{-1,0},preview;
    double radius=std::max(3.,number(mass,"radius",5));
    if(part){std::string face=text(lab_parameters,"face","front");Vec2d normal=face=="front"?Vec2d{1,0}:face=="back"?Vec2d{-1,0}:face=="top"?Vec2d{0,1}:Vec2d{0,-1};incoming=rotate(normal*-1,number(lab_parameters,"angleDeg")*PI/180+number(*part,"angle"));Vec2d lateral{-incoming.y,incoming.x};double distance=std::max(30.,number(mass,"radius",10)*2+10);auto kind=text(lab_parameters,"kind");if(lab_kkv_kind(kind)&&text(lab_parameters,"kkvWarheadId","kinetic")!="kinetic")distance=std::max(distance,number(lab_parameters,"burstDistanceM")*1.4);preview=Vec2d{number(*part,"x"),number(*part,"y")}-Vec2d{number(mass["com"],"x"),number(mass["com"],"y")}-incoming*distance-lateral*number(lab_parameters,"offsetM");}
    double scale=double(get_meta("lab_view_scale",30.));if(bool(get_meta("lab_auto_frame",true))){double left=-radius,right=radius,bottom=-radius,top=radius;if(part&&!laser){double padding=std::max(1.,std::hypot(number(lab_parameters,"widthM",.1),number(lab_parameters,"heightM",.1))/2);left=std::min(left,preview.x-padding);right=std::max(right,preview.x+padding);bottom=std::min(bottom,preview.y-padding);top=std::max(top,preview.y+padding);}scale=std::clamp(std::min(size.x*.78/(right-left+6),size.y*.70/(top-bottom+6)),.5,140.);set_meta("lab_view_scale",scale);origin-=Vector2(float(((left+right)/2+shift.x)*scale),float(-((bottom+top)/2+shift.y)*scale));}
    float grid=float(5*scale);while(grid<16)grid*=5;while(grid>150)grid/=5;for(int i=0;i<std::min(2048,int(size.x/grid)+2);++i){float x=std::fmod(origin.x,grid)+i*grid;view->draw_line({x,0},{x,size.y},Color::hex(0x30302eff));}for(int i=0;i<std::min(2048,int(size.y/grid)+2);++i){float y=std::fmod(origin.y,grid)+i*grid;view->draw_line({0,y},{size.x,y},Color::hex(0x30302eff));}
    auto displacement=shift-rotate(cm,theta);auto drawing_origin=origin+Vector2(float(displacement.x*scale),float(-displacement.y*scale));State lighting;lighting.y=1e9;lighting.theta=theta;view->effect_particle_count=0;view->effect_meshes.clear();view->effect_counts=Json::object();
    // Keep every body's transform alive across the debris pass. This also
    // handles the separate hull sections left by an interrupted frame.
    struct HullView {const Json* parts;Vector2 center;State state;bool layered;};
    std::vector<HullView> hulls;
    const auto* debris=frame&&frame->contains("debris")?&frame->at("debris"):nullptr;
    const bool has_debris=debris&&!debris->empty();
    auto add_hull=[&](const Json& ps,Vector2 at,const State& state){
        hulls.push_back({&ps,at,state,(has_debris||has_venting_wreck(ps))&&has_visible_armor(ps)});
    };
    if(bodies.empty())add_hull(parts,drawing_origin,lighting);
    else for(const auto& body:bodies){
        const auto& ps=body.at("parts");
        const auto bc=body_com(body);
        const auto st=state_from_json(body["state"]);
        const auto delta=Vec2d{st.x*1000,(st.y-1e9)*1000}-rotate(bc,st.theta);
        add_hull(ps,origin+Vector2(float(delta.x*scale),float(-delta.y*scale)),st);
    }
    // Isolated captures can compare cold geometry preparation separately
    // from cached draws. Never include the simulation or PNG encoding here.
    const bool measure=has_meta("fixture_verification");
    const auto started=measure?std::chrono::steady_clock::now():std::chrono::steady_clock::time_point{};
    size_t layered=0;
    for(const auto& h:hulls){
        draw_ship(view,*h.parts,h.center,scale,h.state.theta,false,&h.state,nullptr,h.layered?ShipPass::Interior:ShipPass::All);
        if(h.layered)++layered;
        draw_part_effects(view,*h.parts,h.center,scale,h.state.theta,lab_elapsed);
    }
    if(layered){
        if(has_debris)draw_damage_debris(view,*debris,origin,scale,{0,1e9},lab_elapsed);
        view->effect_counts["debrisBehindArmor"]=layered;
        for(const auto& h:hulls)if(h.layered){
            draw_ship(view,*h.parts,h.center,scale,h.state.theta,false,&h.state,nullptr,ShipPass::Exterior);
        }
    }
    if(frame){
        draw_burst_effects(view,lab_array(lab_parameters.at("lastReport"),"events"),origin,scale,{0,1e9},lab_elapsed);
        if(!layered&&debris)draw_damage_debris(view,*debris,origin,scale,{0,1e9},lab_elapsed);
    }
    if(measure){
        const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-started).count();
        const auto peak=std::max(ms,double(view->get_meta("lab_hull_peak",0.)));
        view->set_meta("lab_hull_peak",peak);
        view->effect_counts["labHullPeakMs"]=peak;
        view->effect_counts["labHullDrawMs"]=ms;
    }
    const bool cutaway=bool(get_meta("lab_cutaway",false));
    if(bool(get_meta("lab_boxes",false))||cutaway){
        auto outline_body=[&](const Json& body_parts,const State& st,Vec2d bc){
            auto project=[&](Vec2d v){
                v=rotate(v-bc,st.theta)+Vec2d{st.x*1000,(st.y-1e9)*1000};
                return origin+Vector2(float(v.x*scale),float(-v.y*scale));
            };
            for(const auto& p:body_parts)if(!flag(p,"destroyed")&&flag(p,"attached",true)){
                bool selected=text(p,"id")==text(lab_parameters,"targetPartId");
                LabApertures holes;
                bool tank_surface=false;
                if(cutaway&&laser&&!flag(p,"cppFragment")){
                    const auto& def=catalog->definition(p);
                    tank_surface=text(def,"category")=="tank"&&text(def,"shape")=="capsule"&&!def.contains("sphereVariant");
                    if(tank_surface&&p.contains("cppImpactSites"))for(const auto& site:p.at("cppImpactSites")){
                        if(!flag(site,"tankMelt")||!flag(site,"penetrated"))continue;
                        auto at=rotate(Vec2d{number(site,"x"),number(site,"y")},number(p,"angle"));
                        holes.emplace_back(project(at+Vec2d{number(p,"x"),number(p,"y")}),number(site,"radiusM")*scale);
                    }
                }
                const auto rings=tank_surface?part_surface_geometry(*catalog,p,false):catalog->collision_polygons(p,!cutaway);
                for(const auto& ring:rings)if(ring.size()>=3){
                    PackedVector2Array points;
                    for(auto v:ring)points.push_back(project(v));
                    points.push_back(points[0]);
                    draw_lab_outline(view,points,holes,selected?Color(1,.82,.28,.9):Color(.5,.85,.65,.7),selected?1.8f:1.f);
                }
            }
        };
        if(bodies.empty()){State st;st.x=shift.x/1000;st.y=1e9+shift.y/1000;st.theta=theta;outline_body(parts,st,cm);}
        else for(const auto& body:bodies)outline_body(body["parts"],state_from_json(body["state"]),body_com(body));
    }
    // Draw the direction at the projectile itself; its velocity can change after impact.
    auto draw_projectile=[&](Vector2 q,const Json& shot,Vec2d direction,double orientation){
        if(q.x<-100||q.x>size.x+100||q.y<-100||q.y>size.y+100)return;
        auto kind=text(shot,"kind");Color color(1,.78,.4);bool gun=ballistic_round(shot);if(!gun)for(const auto& item:catalog->weapons["guns"])if(text(item,"id")==kind){gun=true;break;}
        const bool tracer=gun&&(railgun_optical_round(shot)||shot.contains("tracerBurnS"));
        if(tracer){const auto heat=gun_optical_emission(shot,number(shot,"age"));color=heat.visible?Color(float(heat.rgb[0]*heat.intensity),float(heat.rgb[1]*heat.intensity),float(heat.rgb[2]*heat.intensity),1):Color(0,0,0,1);}
        else if(flag(shot,"chemicalFragment")){const auto heat=thermal_emission(number(shot,"temperatureK",285),.75);color=heat.visible?Color(float(heat.rgb[0]*heat.intensity),float(heat.rgb[1]*heat.intensity),float(heat.rgb[2]*heat.intensity),1):Color(.14,.16,.17,1);}
        if(is_kkv(shot)||lab_kkv_kind(kind)){Json native=shot;native["kkvSizeId"]=text(shot,"kkvSizeId",kind);native["kkvWarheadId"]=text(shot,"kkvWarheadId",text(lab_parameters,"kkvWarheadId","kinetic"));native["state"]["theta"]=orientation;draw_kkv_projectile(*this,view,native,q,scale);}
        else if(kind=="sphere"||kind=="fragment-piece")view->draw_circle(q,float(std::clamp(number(shot,"radiusM",.05)*scale,2.,40.)),color);
        else if(gun){auto dir=rotate(Vec2d{1,0},orientation);const bool cold=tracer&&color.r==0&&color.g==0&&color.b==0;if(cold)view->draw_circle(q,1,color);else view->draw_line(q-Vector2(float(dir.x*12),float(-dir.y*12)),q,color,2,true);}
        else{auto shape=kind=="polygon"?lab_parameters.value("polygon",Json::array()):Json::array({{{"x",-number(lab_parameters,"widthM",.1)/2},{"y",-number(lab_parameters,"heightM",.1)/2}},{{"x",number(lab_parameters,"widthM",.1)/2},{"y",-number(lab_parameters,"heightM",.1)/2}},{{"x",number(lab_parameters,"widthM",.1)/2},{"y",number(lab_parameters,"heightM",.1)/2}},{{"x",-number(lab_parameters,"widthM",.1)/2},{"y",number(lab_parameters,"heightM",.1)/2}}});PackedVector2Array ring;for(const auto& point:shape){auto v=rotate(Vec2d{number(point,"x"),number(point,"y")},orientation);ring.push_back(q+Vector2(float(v.x*scale),float(-v.y*scale)));}if(ring.size()>=3){ring.push_back(ring[0]);view->draw_polyline(ring,Color(1,.9,.7),1,true);}}
        double speed=direction.length();if(speed>1e-12&&kind!="fragment-piece"){Vector2 forward(float(direction.x/speed),float(-direction.y/speed)),side(-forward.y,forward.x),tip=q+forward*28;const Color arrow=tracer?color:Color(1,.87,.55);view->draw_line(q,tip,arrow,1.2,true);view->draw_line(tip,tip-forward*5+side*2.5,arrow,1.2,true);view->draw_line(tip,tip-forward*5-side*2.5,arrow,1.2,true);}
    };
    if(frame)for(const auto& shot:(*frame)["projectiles"]){const auto& st=shot["state"];auto q=origin+Vector2(float(number(st,"x")*1000*scale),float(-(number(st,"y")-1e9)*1000*scale));draw_projectile(q,shot,{number(st,"vx"),number(st,"vy")},number(st,"theta"));}
    if(frame)for(const auto& shot:lab_array(*frame,"weapons")){const auto& st=lab_object(shot,"state");auto q=origin+Vector2(float(number(st,"x")*1000*scale),float(-(number(st,"y")-1e9)*1000*scale));draw_projectile(q,shot,{number(st,"vx"),number(st,"vy")},number(st,"theta"));}
    else if(part&&!laser){Vector2 q=origin+Vector2(float(preview.x*scale),float(-preview.y*scale));Json shot={{"kind",text(lab_parameters,"kind","sphere")},{"radiusM",number(lab_parameters,"widthM",.1)/2}};draw_projectile(q,shot,incoming,std::atan2(incoming.y,incoming.x));}

    if(laser){
        const auto* spec=lab_light_spec(*this);
        const auto distance=number(lab_parameters,"distanceKm",1.);
        const Json* state=frame&&frame->contains("laser")?&frame->at("laser"):nullptr;
        const bool active=!frame||flag(*frame,"sourceActive",
            flag(lab_parameters,"continuousLaser")||lab_elapsed<number(lab_parameters,"durationS",1.)-1.e-9);
        const bool through=active&&state&&flag(*state,"throughPath");
        const bool contact=active&&!through&&frame&&frame->contains("beams")&&!frame->at("beams").empty();
        const auto xy=[](const Json& q){return Vec2d{number(q,"x"),number(q,"y")};};
        if(contact){
            const auto& beams=frame->at("beams");
            for(const auto& beam:beams){
                const auto from=xy(beam.at("from"));
                draw_lab_ray(view,origin,size,scale,from,xy(beam.at("to"))-from,false);
            }
            draw_laser_effects(view,beams,origin,scale,{0,1e9},lab_elapsed);
        }else if(through&&spec&&state->contains("origin")&&state->contains("direction")){
            draw_lab_ray(view,origin,size,scale,xy(state->at("origin")),
                         xy(state->at("direction"))*number(*spec,"rangeKm"),true);
        }else if(active&&part&&!through){
            auto target_pose=rotate(Vec2d{number(*part,"x"),number(*part,"y")}-cm,theta)+shift;
            auto center=origin+Vector2(float(target_pose.x*scale),float(-target_pose.y*scale));
            Vector2 ray(float(incoming.x),float(-incoming.y)),side(ray.y,-ray.x);
            auto aim=center-side*float(number(lab_parameters,"offsetM")*scale);
            view->draw_dashed_line(aim-ray*float(std::max(double(size.x),double(size.y))*2),aim,Color(.36,.34,.43,.65),1.2,6,true);
        }
        // A clear path is evidence of penetration, not a missed target.
        // A source can also reach the near edge of a large, distant hull.
        const bool outside=active&&!through&&!contact&&spec&&distance>number(*spec,"rangeKm");
        String note;
        if(outside)note=ls("超出照射范围  ·  ")+fmt(distance,2)+" km > "+fmt(number(*spec,"rangeKm"),2)+ls(" km  ·  无光斑");
        else if(state&&lab_elapsed>0.){
            note=laser_status_text(*state,active);
            if(contact&&number(*state,"onTargetPowerW")>0.){
                if(number(*state,"passedWalls")<=0)note=ls("表面照射");
                note+=ls("  ·  到达 ")+unit_value(number(*state,"onTargetPowerW"),"W",1);
            }
        }else if(frame&&!active)note=ls("照射完成 · 继续观察");
        if(!note.is_empty()&&size.x>130&&size.y>110){
            auto width=std::min(size.x-28.f,ui_font->get_string_size(note,HORIZONTAL_ALIGNMENT_LEFT,-1,13).x+22.f);
            view->draw_rect(Rect2({14,43},{width,27}),Color(.035,.061,.080,.89));
            view->draw_string(ui_font,{24,61},note,HORIZONTAL_ALIGNMENT_LEFT,width-18.f,13,
                              outside?Color(1,.74,.48):Color(.85,.93,1));
        }
    }else if(frame)draw_laser_effects(view,frame->value("beams",Json::array()),origin,scale,{0,1e9},lab_elapsed);
    view->draw_string(ui_font,{14,24},ls(laser?"局部真空试验台 · 虚线为瞄准示意（非可见激光） · 网格 ":"局部真空试验台 · 网格 ")+fmt(grid/scale,1)+ls(" m · ")+fmt(lab_elapsed,3)+ls(" s"),HORIZONTAL_ALIGNMENT_LEFT,-1,13,Color(.74,.82,.9));view->draw_string(ui_font,{14,size.y-14},lab_parameters.contains("lastReport")?ls(lab_running?"试验运行中；可暂停查看碰撞、泄漏与温度。":"试验已暂停；可继续观察，或修改参数重新运行。"):ls(laser?"照射预览 · 虚线仅表示方向，表面受热后才会发光。":"试验前预览；小箭头位于发射体上，表示飞行方向。"),HORIZONTAL_ALIGNMENT_LEFT,size.x-24,11,Color(.6,.68,.77));
}catch(const std::exception& e){view->draw_string(ui_font,{14,48},ls(e.what()),HORIZONTAL_ALIGNMENT_LEFT,size.x-28,12,Color(1,.5,.4));}}

void MoonFlightApp::laboratory_input(MoonFlightCanvas* view,String context,const Ref<InputEvent>& event){if(context!="laboratory_scene")return;
    // Access optional platform gesture classes through InputEvent properties;
    // the native binding profile need not include the entire mobile API.
    auto zoom_at=[&](double factor,Vector2 position){double old=double(get_meta("lab_view_scale",55.)),next=std::clamp(old*factor,.5,1500.);Vector2 pan=get_meta("lab_view_pan",Vector2()),delta=position-view->get_size()*.5;set_meta("lab_view_pan",delta-(delta-pan)*float(next/old));set_meta("lab_view_scale",next);set_meta("lab_auto_frame",false);};
    if(event->is_class("InputEventMagnifyGesture")){double factor=double(event->get("factor"));if(std::isfinite(factor)&&factor>0)zoom_at(factor,Vector2(event->get("position")));view->accept_event();view->queue_redraw();return;}
    if(event->is_class("InputEventPanGesture")){set_meta("lab_view_pan",Vector2(get_meta("lab_view_pan",Vector2()))-Vector2(event->get("delta"))*12);set_meta("lab_auto_frame",false);view->accept_event();view->queue_redraw();return;}
    if(event->is_class("InputEventScreenTouch")){Dictionary pointers=get_meta("lab_touch_pointers",Dictionary());int index=int(event->get("index"));if(bool(event->get("pressed")))pointers[index]=event->get("position");else pointers.erase(index);set_meta("lab_touch_pointers",pointers);if(bool(event->get("double_tap")))laboratory_action("reset_view");view->grab_focus();view->accept_event();return;}
    if(event->is_class("InputEventScreenDrag")){Dictionary pointers=get_meta("lab_touch_pointers",Dictionary());int index=int(event->get("index"));if(pointers.has(index)){auto keys=pointers.keys();Vector2 old_center,new_center;double old_distance=0,new_distance=0;for(int i=0;i<keys.size();++i)old_center+=Vector2(pointers[keys[i]])/float(keys.size());if(keys.size()==2)old_distance=Vector2(pointers[keys[0]]).distance_to(Vector2(pointers[keys[1]]));pointers[index]=event->get("position");for(int i=0;i<keys.size();++i)new_center+=Vector2(pointers[keys[i]])/float(keys.size());set_meta("lab_view_pan",Vector2(get_meta("lab_view_pan",Vector2()))+new_center-old_center);if(keys.size()==2){new_distance=Vector2(pointers[keys[0]]).distance_to(Vector2(pointers[keys[1]]));if(old_distance>4)zoom_at(new_distance/old_distance,new_center);}set_meta("lab_touch_pointers",pointers);set_meta("lab_auto_frame",false);view->queue_redraw();}view->accept_event();return;}
    Ref<InputEventKey> key=event;if(key.is_valid()&&key->is_pressed()&&key->get_physical_keycode()==KEY_F){laboratory_action("reset_view");view->accept_event();return;}Ref<InputEventMouseButton> button=event;Ref<InputEventMouseMotion> motion=event;if(button.is_valid()){
    auto index=button->get_button_index();if(button->is_double_click()){laboratory_action("reset_view");return;}auto position=button->get_position();double scale=has_meta("lab_view_scale")?double(get_meta("lab_view_scale")):55.;Vector2 pan=has_meta("lab_view_pan")?Vector2(get_meta("lab_view_pan")):Vector2();if(button->is_pressed()&&(index==MOUSE_BUTTON_WHEEL_UP||index==MOUSE_BUTTON_WHEEL_DOWN)){double next=std::clamp(scale*(index==MOUSE_BUTTON_WHEEL_UP?1.12:1/1.12),.5,1500.);auto delta=position-view->get_size()*.5;set_meta("lab_view_pan",delta-(delta-pan)*float(next/scale));set_meta("lab_view_scale",next);set_meta("lab_auto_frame",false);}else if(index==MOUSE_BUTTON_LEFT||index==MOUSE_BUTTON_MIDDLE){set_meta("lab_panning",button->is_pressed());view->grab_focus();}view->accept_event();view->queue_redraw();
}else if(motion.is_valid()&&has_meta("lab_panning")&&bool(get_meta("lab_panning"))){set_meta("lab_view_pan",Vector2(get_meta("lab_view_pan"))+motion->get_relative());set_meta("lab_auto_frame",false);view->accept_event();view->queue_redraw();}}
}
