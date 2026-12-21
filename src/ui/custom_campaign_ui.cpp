#include "custom_campaign_ui.hpp"
#include "godot/app.hpp"
#include "core/custom_campaign.hpp"
#include "core/systems.hpp"
#include "core/celestial_system.hpp"
#include "lunar_slots.hpp"
#include "lunar_palette.hpp"
#include "radar_scope.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/h_box_container.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/classes/scroll_container.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/classes/timer.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& value){return String::utf8(value.c_str());}
std::string raw(const String& value){return value.utf8().get_data();}
std::string default_campaign_body(){const auto maps=celestial_campaign_bodies();const auto preferred=celestial_default_system();if(std::find(maps.begin(),maps.end(),preferred)!=maps.end())return preferred;return maps.empty()?std::string():maps.front();}
std::vector<std::pair<std::string,String>> campaign_maps(){
    std::vector<std::pair<std::string,String>> out;
    for(const auto& id:celestial_campaign_bodies()){
        const auto& body=require_celestial_body(id);String label=u(body.name);
        if(!body.parent.empty())label+=u(" · ")+u(celestial_name(body.parent));
        out.push_back({id,label});
    }return out;
}
CampaignOrbitRange selected_orbit(const std::string& id){return campaign_orbit_range(id);}
Json defaults(MoonFlightApp& app){auto fallback=text(app.preferences,"aiDifficulty","normal");auto level=[&](const char* key){auto value=text(app.preferences,key,fallback);return value=="easy"||value=="normal"||value=="hard"||value=="extreme"?value:std::string("normal");};auto id=default_campaign_body();double altitude=id.empty()?400.:selected_orbit(id).default_km;return {{"planet",id},{"mode","dogfight"},{"altitudeKm",altitude},{"distanceKm",10},{"friendlyDifficulty",level("friendlyAiDifficulty")},{"enemyDifficulty",level("enemyAiDifficulty")},{"friendly",Json::array({{{"source","preset:0"},{"count",1}}})},{"enemy",Json::array({{{"source","preset:"+std::to_string(app.catalog->presets.size()>2?2:0)},{"count",1}}})}};}
Json setup(MoonFlightApp& app){if(app.has_meta("campaign_setup"))return Json::parse(raw(String(app.get_meta("campaign_setup"))));auto found=app.preferences.find("customCampaignSetup");return found!=app.preferences.end()&&found->is_object()?*found:defaults(app);}
void store(MoonFlightApp& app,const Json& value){app.set_meta("campaign_setup",u(value.dump()));}
VBoxContainer* column(Control* parent){auto* out=memnew(VBoxContainer);parent->add_child(out);out->set_h_size_flags(Control::SIZE_EXPAND_FILL);out->add_theme_constant_override("separation",9);return out;}
HBoxContainer* row(Control* parent){auto* out=memnew(HBoxContainer);parent->add_child(out);out->set_h_size_flags(Control::SIZE_EXPAND_FILL);out->add_theme_constant_override("separation",9);return out;}
std::vector<std::pair<std::string,String>> sources(MoonFlightApp& app){
    std::vector<std::pair<std::string,String>> result={{"current",u("当前编辑的蓝图")}};
    for(size_t i=0;i<app.catalog->presets.size();++i)result.push_back({"preset:"+std::to_string(i),u("预设 · ")+u(text(app.catalog->presets[i],"name","舰船"))});
    for(int i=0;i<8;++i)result.push_back({"slot:"+std::to_string(i),u("蓝图槽位 ")+String::num_int64(i+1).pad_zeros(2)+(FileAccess::file_exists(lunar_slot_path(true,i))?String():u(" · 空"))});
    return result;
}
Json design(MoonFlightApp& app,const std::string& key){
    if(key=="current")return app.editor->blueprint;
    if(key.rfind("preset:",0)==0){const auto i=std::stoul(key.substr(7));if(i<app.catalog->presets.size())return app.catalog->presets[i];}
    if(key.rfind("slot:",0)==0){const auto i=std::stoul(key.substr(5));if(i<8&&FileAccess::file_exists(lunar_slot_path(true,int(i))))return read_lunar_document(lunar_slot_path(true,int(i)));throw std::invalid_argument("所选蓝图槽位为空，请更换舰船");}
    throw std::invalid_argument("所选舰船来源无效");
}
OptionButton* select(MoonFlightApp& app,Control* parent,const char* caption,const String& field,const std::vector<std::pair<std::string,String>>& values,const std::string& selected){
    auto* block=column(parent);app.label(block,u(caption),13);auto* out=app.option(block,field);out->set_meta("campaign_field",field);out->set_fit_to_longest_item(false);out->set_h_size_flags(Control::SIZE_EXPAND_FILL);out->set_custom_minimum_size({125,36});
    int index=0;for(const auto& item:values){out->add_item(item.second);out->set_item_metadata(index,u(item.first));if(item.first==selected)out->select(index);++index;}return out;
}
std::vector<std::pair<std::string,String>> levels(){return {{"easy",u("简单")},{"normal",u("标准")},{"hard",u("困难")},{"extreme",u("极限")}};}
void remember_scroll(MoonFlightApp& app){if(auto* scroll=Object::cast_to<ScrollContainer>(app.screen->find_child("CampaignSetupScroll",true,false)))app.set_meta("campaign_scroll_y",scroll->get_v_scroll());}
std::pair<std::string,size_t> fleet_field(const std::string& key,std::string& field){const auto a=key.find(':'),b=key.find(':',a==std::string::npos?0:a+1);if(a==std::string::npos||b==std::string::npos)throw std::invalid_argument("无效的编队字段");field=key.substr(b+1);return {key.substr(0,a),std::stoul(key.substr(a+1,b-a-1))};}
}
void build_custom_campaign(MoonFlightApp& app){
    app.canvas=app.make_canvas(app.screen,"menu");app.canvas->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    const auto size=app.get_size();auto* frame=app.panel(app.screen,{24,22},size-Vector2(48,44));const float width=size.x-48,height=size.y-44;
    auto* title=app.label(frame,u("自定义战役"),29);app.place(title,{22,16},{width-160,45});
    auto* back=app.button(frame,u("返回"),"campaign_back",{90,36});app.place(back,{width-112,21},{90,36});
    auto* explanation=app.label(frame,u("选择战场和双方舰船编队。首艘我方舰船由玩家操控，其余我方舰船与敌军启用同一套 AI。"),14);app.place(explanation,{22,67},{width-44,40});explanation->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    if(bool(app.get_meta("campaign_loading",false))){auto* loading=app.label(frame,u("正在部署舰队…"),24);app.place(loading,{30,height*.4f},{width-60,80});loading->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_CENTER);return;}
    auto config=setup(app);store(app,config);
    auto* scroll=memnew(ScrollContainer);frame->add_child(scroll);scroll->set_name("CampaignSetupScroll");app.place(scroll,{22,116},{width-44,height-204});scroll->set_horizontal_scroll_mode(ScrollContainer::SCROLL_MODE_DISABLED);
    auto* content=column(scroll);content->set_custom_minimum_size({width-68,0});
    auto* basic=row(content);
    const auto selected=text(config,"planet",default_campaign_body());
    auto maps=campaign_maps();
    if(maps.empty()){auto* empty=app.label(content,u("当前天体目录没有开放战役的地图，请检查 campaignEnabled 和安全轨道属性。"),16);empty->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);return;}
    const bool available=std::any_of(maps.begin(),maps.end(),[&](const auto& map){return map.first==selected;});
    if(!available)maps.push_back({selected,u("缺失或禁用天体：")+u(selected)});
    auto* planet=select(app,basic,"战场天体","campaign/planet",maps,selected);planet->set_name("CampaignPlanetSelect");
    if(!available)planet->set_item_disabled(int(maps.size()-1),true);
    const auto fallback=default_campaign_body();const auto orbit=selected_orbit(available?selected:fallback);
    const auto& display_body=require_celestial_body(available?selected:fallback);
    const double altitude_km=std::clamp(number(config,"altitudeKm",orbit.default_km),orbit.minimum_km,orbit.maximum_km);
    const double radius=display_body.radius_km+altitude_km;
    select(app,basic,"作战模式","campaign/mode",{{"dogfight",u("近距离狗斗")},{"orbital",u("轨道作战")}},text(config,"mode","dogfight"));
    auto* altitude=column(basic);auto* altitude_value=app.spin(altitude,u("轨道高度 / km"),"campaign/altitudeKm",altitude_km,orbit.minimum_km,orbit.maximum_km,std::max(.001,orbit.default_km*.01));altitude_value->set_meta("campaign_field",String("campaign/altitudeKm"));
    altitude_value->set_tooltip_text(u("安全轨道范围由天体属性与引力范围决定"));
    auto* distance=column(basic);auto* distance_value=app.spin(distance,u("编队中心距离 / km"),"campaign/distanceKm",number(config,"distanceKm",10),std::min(.1,radius*.1),1.95*radius,.1);distance_value->set_name("CampaignDistance");distance_value->set_meta("campaign_field",String("campaign/distanceKm"));
    auto* note=app.label(content,text(config,"mode")=="dogfight"?u("狗斗：双方初始高度相同、相对速度为零，随后按重力正常演化。初始距离过小时会提示舰船重叠。"):u("轨道作战：双方分别以各自位置的圆轨道速度进入战场，保留真实相对运动。"),13);note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
    auto* fleet_columns=row(content);const auto choices=sources(app);
    for(const char* side:{"friendly","enemy"}){
        const bool friendly=std::string(side)=="friendly";auto* block=column(fleet_columns);block->set_custom_minimum_size({(width-100)*.5f,0});
        auto* heading=app.label(block,u(friendly?"我方编队":"敌军编队"),21);heading->add_theme_color_override("font_color",lunar_palette::second_sun()?Color::html(friendly?"#116047":"#a83224"):(friendly?Color(.5,.85,.6):Color(.94,.55,.48)));
        select(app,block,"AI 强度","campaign/"+String(friendly?"friendlyDifficulty":"enemyDifficulty"),levels(),text(config,friendly?"friendlyDifficulty":"enemyDifficulty","normal"));
        const auto& entries=config.at(side);for(size_t i=0;i<entries.size();++i){
            const String stem="campaign/"+String(side)+":"+String::num_int64(i)+":";auto* line=row(block);
            auto* pick=app.option(line,stem+String("design"));pick->set_meta("campaign_field",stem+String("design"));pick->set_fit_to_longest_item(false);pick->set_custom_minimum_size({150,35});pick->set_h_size_flags(Control::SIZE_EXPAND_FILL);pick->set_name("CampaignFleet_"+String(side)+"_"+String::num_int64(i));
            int index=0;for(const auto& item:choices){pick->add_item(item.second);if(item.first.rfind("slot:",0)==0&&!FileAccess::file_exists(lunar_slot_path(true,int(std::stoul(item.first.substr(5))))))pick->set_item_disabled(index,true);if(item.first==text(entries[i],"source"))pick->select(index);++index;}
            auto* quantity=app.spin(line,u("数量"),stem+String("count"),number(entries[i],"count",1),1,32,1);quantity->set_meta("campaign_field",stem+String("count"));quantity->set_custom_minimum_size({66,35});
            auto* remove=app.button(line,u("移除"),"campaign_remove:"+String(side)+":"+String::num_int64(i),{55,35});remove->set_name("CampaignRemove_"+String(side)+"_"+String::num_int64(i));remove->set_disabled(entries.size()==1);
        }
        auto* add=app.button(block,u("添加舰船编队"),"campaign_add:"+String(side),{180,36});add->set_name("CampaignAdd_"+String(side));add->set_disabled(entries.size()>=16);
    }
    scroll->set_deferred("scroll_vertical",int(app.get_meta("campaign_scroll_y",0)));
    auto* start=app.button(frame,u("开始自定义战役"),"campaign_start",{220,43});start->set_name("CampaignStart");start->set_disabled(!available);app.place(start,{width-244,height-63},{220,43});
    auto* message=app.label(frame,String(app.get_meta("campaign_feedback",String())),13);message->set_name("CampaignFeedback");message->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);message->add_theme_color_override("font_color",lunar_palette::second_sun()?Color::html("#a83224"):Color(1,.5,.4));app.place(message,{22,height-66},{width-300,55});
}
bool custom_campaign_action(MoonFlightApp& app,const String& command){
    if(command=="campaign_custom"){app.set_meta("campaign_loading",false);app.set_meta("campaign_feedback",String());app.navigate("custom_campaign");return true;}
    if(command=="campaign_back"){app.set_meta("campaign_loading",false);app.set_meta("start_mode_preview",String("campaign"));app.navigate("start");return true;}
    if(!command.begins_with("campaign_"))return false;
    auto config=setup(app);const auto c=raw(command);
    if(c.rfind("campaign_add:",0)==0){auto side=c.substr(13);if((side=="friendly"||side=="enemy")&&config.at(side).size()<16){remember_scroll(app);config[side].push_back({{"source","preset:0"},{"count",1}});store(app,config);app.rebuild();}return true;}
    if(c.rfind("campaign_remove:",0)==0){auto split=c.find(':',16);if(split==std::string::npos)return true;auto side=c.substr(16,split-16);auto index=std::stoul(c.substr(split+1));if((side=="friendly"||side=="enemy")&&config.at(side).size()>1&&index<config.at(side).size()){remember_scroll(app);config[side].erase(index);store(app,config);app.rebuild();}return true;}
    if(command=="campaign_start"){
        if(app.page!="custom_campaign"||bool(app.get_meta("campaign_loading",false)))return true;
        app.set_meta("campaign_loading",true);app.rebuild();
        auto* delay=memnew(Timer);app.screen->add_child(delay);delay->set_name("CampaignDeployTimer");delay->set_one_shot(true);delay->set_wait_time(.1);delay->connect("timeout",callable_mp(&app,&MoonFlightApp::action).bind("campaign_start_commit"));delay->start();return true;
    }
    if(command=="campaign_start_commit"){
        if(app.page!="custom_campaign"||!bool(app.get_meta("campaign_loading",false)))return true;
        try{
            Json resolved=config;for(const char* side:{"friendly","enemy"})for(auto& entry:resolved[side]){entry["design"]=design(app,text(entry,"source"));entry.erase("source");}
            app.sim->systems_step=update_systems;auto summary=moonflight::start_custom_campaign(*app.sim,resolved);
            app.preferences["customCampaignSetup"]=config;app.save_preferences();app.editor->set_blueprint(app.sim->editing_blueprint());
            app.started=true;app.refitting=false;app.paused_before_menu=true;app.map_view=text(config,"mode")=="orbital";app.map_focus="ship";app.camera={};
            app.flight_keys.clear();app.flight_drawer="";app.flight_part_id.clear();app.set_meta("custom_campaign_summary",u(summary.dump()));app.set_meta("campaign_loading",false);reset_radar_scope_state(&app);app.navigate("flight");
            app.ship_scale=std::clamp(300./std::max(1.,number(app.sim->player()->stats,"radius")),.05,28.);app.show_message(u("自定义战役已就绪 · 按 P 或 ▶ 开始"));
        }catch(const std::exception& error){app.set_meta("campaign_loading",false);app.set_meta("campaign_feedback",u(error.what()));app.rebuild();}
        return true;
    }
    return false;
}
bool custom_campaign_option(MoonFlightApp& app,int64_t index,const String& field){
    if(!field.begins_with("campaign/")||index<0)return false;auto config=setup(app);const auto key=raw(field.substr(9));
    if(key=="planet"){
        auto* select=Object::cast_to<OptionButton>(app.screen->find_child("CampaignPlanetSelect",true,false));
        if(!select||index>=select->get_item_count()||select->is_item_disabled(int(index)))return true;
        const auto id=raw(String(select->get_item_metadata(int(index))));const auto orbit=selected_orbit(id);
        config[key]=id;config["altitudeKm"]=orbit.default_km;
        const double radius=require_celestial_body(id).radius_km+orbit.default_km;
        config["distanceKm"]=std::clamp(number(config,"distanceKm",10),std::min(.1,radius*.1),1.95*radius);
    }
    else if(key=="mode"&&index<2){config[key]=index==0?"dogfight":"orbital";
        const auto id=text(config,"planet",default_campaign_body());const double radius=require_celestial_body(id).radius_km+number(config,"altitudeKm",selected_orbit(id).default_km);
        config["distanceKm"]=std::clamp(index==0?10.:500.,std::min(.1,radius*.1),1.95*radius);
    }
    else if((key=="friendlyDifficulty"||key=="enemyDifficulty")&&index<4)config[key]=levels()[size_t(index)].first;
    else{std::string property;auto [side,row_index]=fleet_field(key,property);const auto choices=sources(app);if((side=="friendly"||side=="enemy")&&row_index<config.at(side).size()&&property=="design"&&size_t(index)<choices.size())config[side][row_index]["source"]=choices[size_t(index)].first;}
    remember_scroll(app);store(app,config);if(key=="planet"||key=="mode")app.rebuild();return true;
}
bool custom_campaign_numeric(MoonFlightApp& app,double value,const String& field){
    if(!field.begins_with("campaign/"))return false;auto config=setup(app);const auto key=raw(field.substr(9));
    if(key=="altitudeKm"||key=="distanceKm")config[key]=value;
    else{std::string property;auto [side,row_index]=fleet_field(key,property);if((side=="friendly"||side=="enemy")&&row_index<config.at(side).size()&&property=="count")config[side][row_index]["count"]=int(std::clamp(std::round(value),1.,32.));}
    store(app,config);
    if(key=="altitudeKm")if(auto* distance=Object::cast_to<SpinBox>(app.screen->find_child("CampaignDistance",true,false))){
        const auto id=text(config,"planet",default_campaign_body());
        const double radius=require_celestial_body(id).radius_km+value,minimum=std::min(.1,radius*.1),maximum=1.95*radius;
        const double next=std::clamp(number(config,"distanceKm",10),minimum,maximum);
        config["distanceKm"]=next;store(app,config);distance->set_block_signals(true);distance->set_min(minimum);distance->set_max(maximum);distance->set_value(next);distance->set_block_signals(false);
    }
    return true;
}
}
