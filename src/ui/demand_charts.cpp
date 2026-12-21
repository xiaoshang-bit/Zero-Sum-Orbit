#include "lunar_palette.hpp"
#include "godot/app.hpp"
#include "compact_numbers.hpp"
#include "assembly_performance_profile.hpp"
#include "assembly_assessments.hpp"
#include "core/presentation.hpp"
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/range.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/text_server.hpp>
using namespace moonflight;
namespace godot {
namespace {
String s(const std::string& t){return String::utf8(t.c_str());}
String cnum(double value,int digits=2){return s(compact_number(value,digits));}
std::string raw(String s){return s.utf8().get_data();}
// Godot clamps values set before the replacement scroll container has laid
// out its children. Keep the last user offset until the new range is ready.
void remember_report_scroll(double y,MoonFlightApp* app,int64_t id,String key){
    auto* scroll=Object::cast_to<ScrollContainer>(ObjectDB::get_instance(id));
    if(scroll&&!app->refreshing&&scroll->is_inside_tree()&&app->screen&&app->screen->is_ancestor_of(scroll)&&!bool(scroll->get_meta("restore_offset",false)))
        app->set_meta(key,int(y));
}
void restore_report_scroll(MoonFlightApp* app,int64_t id,String key){
    auto* scroll=Object::cast_to<ScrollContainer>(ObjectDB::get_instance(id));
    if(!scroll||!app->screen||!app->screen->is_ancestor_of(scroll)||!bool(scroll->get_meta("restore_offset",false)))return;
    auto* bar=Object::cast_to<Range>(scroll->call("get_v_scroll_bar"));
    if(!bar||!scroll->get_child_count())return;
    auto* content=Object::cast_to<Control>(scroll->get_child(0));
    // A collapsed or headless viewport can legitimately have page = 0 while
    // its content range is valid. The measured content, not page, is the gate.
    if(!content||bar->get_max()<1||bar->get_max()+1<content->get_combined_minimum_size().y)return;
    scroll->set_v_scroll(int(app->get_meta(key,0)));
    scroll->set_meta("restore_offset",false);
}
void track_report_scroll(MoonFlightApp* app,ScrollContainer* scroll,String name){
    if(!scroll)return;
    scroll->set_name(name);
    scroll->set_follow_focus(false);
    const String key="assembly_offset_"+name;
    const int64_t id=scroll->get_instance_id();
    scroll->set_meta("restore_offset",app->has_meta(key));
    auto* bar=Object::cast_to<Range>(scroll->call("get_v_scroll_bar"));
    if(bar)bar->connect("value_changed",callable_mp_static(&remember_report_scroll).bind(app,id,key));
    scroll->connect("sort_children",callable_mp_static(&restore_report_scroll).bind(app,id,key));
}
struct DesignBudgetCache{const BlueprintEditor* editor=nullptr;uint64_t epoch=0;int body=-1;Json parts,data;};
DesignBudgetCache design_budget_cache;
bool same_design_budget(MoonFlightApp* app){return design_budget_cache.editor==app->editor.get()&&design_budget_cache.epoch==app->catalog->definition_epoch()&&design_budget_cache.body==int(app->get_meta("budget_body",0))&&design_budget_cache.parts==app->editor->blueprint["parts"];}
Json budget(MoonFlightApp* app,bool actual){
    if(actual&&app->sim&&app->sim->player()){auto* ship=app->sim->player();auto data=demand_budget(*app->catalog,ship->parts,true,number(ship->runtime,"generationW"));data["thermalLoops"]=ship->runtime.value("cppThermalLoops",Json::object());return data;}
    if(same_design_budget(app))return design_budget_cache.data;
    const int body=int(app->get_meta("budget_body",0));Json data;{AssemblyProfileStage stage(*app,"demand.components_budget");auto groups=app->catalog->components(app->editor->blueprint["parts"]);int index=groups.empty()?0:std::clamp(body,0,int(groups.size())-1);assembly_assessments().prepare(*app->catalog);data=groups.empty()?demand_budget(*app->catalog,Json::array()):assembly_body_assessment(*app->catalog,groups[size_t(index)])["body"]["budget"];}
    design_budget_cache={app->editor.get(),app->catalog->definition_epoch(),body,app->editor->blueprint["parts"],data};return data;
}
std::vector<Json> rows(const Json& b,const std::string& key){std::vector<Json> result;result.push_back({{"name","总需求"},{"value",number(b["totals"],key)}});if(key=="crew")result.push_back({{"name","船体规模 / 指挥"},{"value",number(b["staffing"],"structuralDemand")}});for(const auto& row:b["rows"]){double value=key=="power"?number(row,"powerW"):key=="crew"?number(row,"crew"):text(row,"circuit")==key?number(row,"heatW"):0;if(value>0)result.push_back({{"name",text(row,"id")+" · "+text(row,"name")},{"value",value}});}return result;}
String value(MoonFlightApp* app,double v,const std::string& key){return key=="crew"?cnum(v,2)+s(" 人"):app->unit_value(v,"W",1);}
}
void MoonFlightApp::build_demand_charts(Control* parent,bool actual){
    if(!actual)track_report_scroll(this,Object::cast_to<ScrollContainer>(parent->get_parent()),"AssemblyDemandScroll");
    auto* title=label(parent,tr_text(actual?"当前负载 / 额定参考":"设计额定需求"),16);title->set_name("DemandChartsTitle");title->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);title->set_tooltip_text(tr_text("各独立船体分别计算。额定散热按参考工况计算，实际回路与板面温度持续变化；辐射功率随温度变化。"));
    if(!actual){auto groups=catalog->components(editor->blueprint["parts"]);auto* picker=option(parent,"budget_body");picker->set_name("DemandBodyPicker");picker->set_fit_to_longest_item(false);for(size_t i=0;i<groups.size();++i)picker->add_item(s("船体 ")+String::num_int64(i+1)+s(" · ")+String::num_int64(groups[i].size())+s(" 零件"));picker->set_disabled(groups.size()<2);if(!groups.empty())picker->select(std::clamp(int(get_meta("budget_body",0)),0,int(groups.size())-1));}
    auto data=budget(this,actual);set_meta("demand_data",s(data.dump()));set_meta("demand_updated",Time::get_singleton()->get_ticks_msec());
    auto* legend=label(parent,tr_text(actual?"实条为当前负载，竖线为通电可用额定参考；回路实测温度、辐射和净积热另列。":"实条为额定需求，竖线为参考温度下的额定能力；不代表飞行中的固定温度。RCS 按全部喷口的保守上界，日照外热另列。"),11);legend->set_name("DemandChartsLegend");legend->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    for(const auto& item:std::vector<std::pair<std::string,std::string>>{{"power","电力需求"},{"low",actual?"低温回路":"低温回路 · 额定参考 300 K"},{"high",actual?"高温回路":"高温回路 · 额定参考 600 K"},{"crew","人员管理需求"}}){
        auto* heading=label(parent,s(item.second),14);heading->set_name(s("DemandHeading_"+item.first));set_meta("demand_heading_"+s(item.first),heading);
        auto* scroll=memnew(ScrollContainer);parent->add_child(scroll);scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);scroll->set_custom_minimum_size({0,float(std::min(168.,double(rows(data,item.first).size()*26+8)))});
        auto* chart=make_canvas(scroll,"demand:"+s(item.first));chart->set_name(s("Demand_"+item.first));chart->set_h_size_flags(Control::SIZE_EXPAND_FILL);chart->set_custom_minimum_size({0,float(rows(data,item.first).size()*26+8)});chart->set_meta("actual",actual);chart->set_meta("caption",s(item.second));set_meta("demand_canvas_"+s(item.first),chart);
        if(!actual)track_report_scroll(this,scroll,"AssemblyDemandScroll_"+s(item.first));
        auto* note=label(parent,"",11);note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);set_meta("demand_note_"+s(item.first),note);
    }
}
void MoonFlightApp::draw_demand_chart(MoonFlightCanvas* view){
    const auto key=raw(view->context.substr(7));bool actual=bool(view->get_meta("actual",false));auto now=Time::get_singleton()->get_ticks_msec();
    if(actual&&now-uint64_t(get_meta("demand_updated",uint64_t(0)))>=250){auto b=budget(this,true);set_meta("demand_data",s(b.dump()));set_meta("demand_updated",now);}
    auto b=Json::parse(raw(String(get_meta("demand_data",String("{}")))));if(!b.contains("totals"))return;auto list=rows(b,key);double limit=number(b["capacity"],key),total=number(b["totals"],key),maximum=std::max({1.,limit,total})*1.12;float width=view->get_size().x,height=float(list.size()*26+8);if(std::abs(view->get_custom_minimum_size().y-height)>.1)view->set_custom_minimum_size({0,height});
    const bool paper=lunar_palette::second_sun();
    const Color label_ink=paper?Color::html(lunar_palette::text):Color(.91,.90,.86);
    const Color value_ink=paper?label_ink:Color(.94,.93,.90);
    const Color track_fill=paper?Color::html(lunar_palette::track):Color::hex(0x30302eff);
    const Color amount_fill=Color::html(lunar_palette::fill);
    const Color limit_mark=paper?Color::html("#ac4332"):Color::hex(0xe5dfd2ff);
    const Color warning=paper?Color::html("#a33326"):Color(1,.52,.4);
    view->draw_rect(Rect2({0,0},{width,height}),Color::html(lunar_palette::panel));String tooltip;
    for(size_t i=0;i<list.size();++i){auto row=list[i];float y=4+float(i)*26;double amount=number(row,"value");String name=s(text(row,"name"));tooltip+=name+": "+value(this,amount,key)+"\n";
        float track=std::max(40.f,width*.27f),track_x=std::max(75.f,width*.43f),value_x=track_x+track+6;view->draw_string(ui_font,{4,y+17},name.left(std::max(5,int((track_x-8)/11))),HORIZONTAL_ALIGNMENT_LEFT,track_x-7,11,label_ink);view->draw_rect(Rect2({track_x,y+6},{track,12}),track_fill);view->draw_rect(Rect2({track_x,y+6},{float(track*amount/maximum),12}),i==0&&total>limit+1e-8?Color(.85,.33,.27):amount_fill);float mark=track_x+float(track*limit/maximum);view->draw_line({mark,y+3},{mark,y+21},limit_mark,2);view->draw_string(ui_font,{value_x,y+17},value(this,amount,key),HORIZONTAL_ALIGNMENT_LEFT,std::max(10.f,width-value_x-2),10,value_ink);
    }view->set_tooltip_text(tooltip);
    const bool measured=flag(b,"actual")&&flag(b,"telemetryReady",true);
    String note=tr_text(measured?"可用额定参考 · ":"额定能力 · ")+value(this,limit,key)+s("；")+(total>limit+1e-8?tr_text("参考缺口 ")+value(this,total-limit,key):tr_text("参考余量 ")+value(this,limit-total,key));
    if(key=="crew")note+=flag(b["staffing"],"autonomous")?tr_text(" · 无人模块管理，控制依赖通讯"):s("\n需 ")+cnum(number(b["staffing"],"required"),0)+s(" 人，配备 ")+cnum(number(b["staffing"],"available"),0)+" / "+cnum(number(b["staffing"],"capacity"),0)+s(" 人");
    if(actual&&!measured)note+=s("\n尚无实测，显示额定预算");
    if(key=="low"||key=="high"){
        const auto loops=b.value("thermalLoops",Json::object()),loop=loops.value(key,Json::object());
        if(actual&&!loop.empty()){
            const double net=number(loop,"netHeatW");
            if(has_meta("demand_heading_"+s(key)))if(auto* heading=Object::cast_to<Label>(get_meta("demand_heading_"+s(key)).get_validated_object()))heading->set_text(s(key=="low"?"低温回路 · ":"高温回路 · ")+unit_value(number(loop,"temperatureK",285),"K",1));
            note+=s("\n热源本体 / 板根 ")+unit_value(number(loop,"sourceTemperatureK",number(loop,"temperatureK",285)),"K",1)+" / "+unit_value(number(loop,"radiatorRootTemperatureK",285),"K",1);
            note+=s("\n产热 / 实际辐射 ")+unit_value(number(loop,"sourceHeatW"),"W",1)+" / "+unit_value(number(loop,"radiatedW"),"W",1);
            note+=(net>1?s("\n正在积热 +"):net< -1?s("\n正在冷却 −"):s("\n热量平衡 "))+unit_value(std::abs(net),"W",1)+s(" · 储热 ")+unit_value(number(loop,"storedEnergyJ"),"J",1);
            note+=s("\n回路输运 ")+unit_value(number(loop,"transferW"),"W",1)+" / "+unit_value(number(loop,"transportLimitW"),"W",1)+(flag(loop,"saturated")?s(" · 输运饱和"):s(" · 未饱和"));
        }else if(measured)note+=s("\n当前辐射 ")+unit_value(number(b["actualCooling"],key),"W",1);
        const auto environment=b.value("environment",Json::object());const auto solar=environment.value(measured?"solarAbsorbedW":"solarAbsorbedMaxW",Json::object());
        note+=(measured?s("\n日照外热（已计负载） "):s("\n日照外热上界（另列） "))+unit_value(number(solar,key),"W",1);
    }
    if(has_meta("demand_note_"+s(key)))if(auto* label=Object::cast_to<Label>(get_meta("demand_note_"+s(key)).get_validated_object())){label->set_text(note);label->add_theme_color_override("font_color",total>limit+1e-8?warning:Color::html(lunar_palette::muted));}
}
void MoonFlightApp::update_demand_charts(){
    if(!has_meta("demand_canvas_power")||!screen)return;auto* c=Object::cast_to<Control>(get_meta("demand_canvas_power").get_validated_object());if(!c||!screen->is_ancestor_of(c))return;auto now=Time::get_singleton()->get_ticks_msec();if(now-uint64_t(get_meta("demand_updated",uint64_t(0)))<250)return;if(page=="assembly"&&editor&&(editor->placement_dragging()||same_design_budget(this))){set_meta("demand_updated",now);return;}auto data=budget(this,page=="flight");set_meta("demand_data",s(data.dump()));set_meta("demand_updated",now);
    for(auto key:{"power","low","high","crew"})if(has_meta("demand_canvas_"+s(key)))if(auto* view=Object::cast_to<Control>(get_meta("demand_canvas_"+s(key)).get_validated_object()))if(screen->is_ancestor_of(view))view->queue_redraw();
}
}
