#include "custom_campaign.hpp"
#include "blueprint_design.hpp"
#include "default_fleet.hpp"
#include "part_limits.hpp"
#include "panels.hpp"
#include "systems.hpp"
#include "celestial_system.hpp"
#include <set>

namespace moonflight {
namespace {
double bounded(const Json& j,const char* key,double fallback,double lo,double hi){
    auto found=j.find(key);double value=fallback;
    if(found!=j.end()){if(!found->is_number())throw std::invalid_argument(std::string("战役参数必须是数值：")+key);value=found->get<double>();}
    if(!std::isfinite(value)||value<lo||value>hi)throw std::invalid_argument(std::string("战役参数超出范围：")+key);return value;
}
std::string difficulty(const Json& j,const char* key){auto value=text(j,key,"normal");if(value!="easy"&&value!="normal"&&value!="hard"&&value!="extreme")throw std::invalid_argument("无效的 AI 强度");return value;}
}
CampaignOrbitRange campaign_orbit_range(const std::string& body_id){
    const auto& selected=require_celestial_body(body_id);
    if(!selected.campaign_enabled||!selected.map_selectable||selected.parent.empty())throw std::invalid_argument("该天体未开放战役地图："+celestial_name(body_id));
    const double minimum=selected.minimum_orbit_altitude_km;
    const double maximum=selected.soi_radius_km*.8-selected.radius_km;
    if(!std::isfinite(minimum)||minimum<0||!std::isfinite(maximum)||maximum<minimum)
        throw std::invalid_argument("该天体的安全轨道范围无效："+celestial_name(body_id));
    return {minimum,std::clamp(selected.default_orbit_altitude_km,minimum,maximum),maximum};
}
Json normalize_custom_campaign(const Catalog& catalog,const Json& input){
    if(!input.is_object())throw std::invalid_argument("自定义战役配置无效");
    for(const char* field:{"planet","mode"}){const auto value=input.find(field);if(value!=input.end()&&!value->is_string())throw std::invalid_argument(std::string("战役参数必须是天体或模式 ID：")+field);}
    auto default_map=celestial_default_system();const auto maps=celestial_campaign_bodies();
    if(std::find(maps.begin(),maps.end(),default_map)==maps.end()&&!maps.empty())default_map=maps.front();
    const auto planet=text(input,"planet",default_map),mode=text(input,"mode","dogfight");
    const auto orbit=campaign_orbit_range(planet);
    if(mode!="dogfight"&&mode!="orbital")throw std::invalid_argument("请选择近距离狗斗或轨道作战");
    const double altitude=bounded(input,"altitudeKm",orbit.default_km,orbit.minimum_km,orbit.maximum_km);
    const double radius=body(planet,0).r+altitude;
    const double minimum_distance=std::min(.1,radius*.1),maximum_distance=1.95*radius;
    const double distance=bounded(input,"distanceKm",std::clamp(mode=="dogfight"?10.:500.,minimum_distance,maximum_distance),minimum_distance,maximum_distance);
    Json result={{"planet",planet},{"mode",mode},{"altitudeKm",altitude},{"distanceKm",distance},{"friendlyDifficulty",difficulty(input,"friendlyDifficulty")},{"enemyDifficulty",difficulty(input,"enemyDifficulty")}};
    size_t total_parts=0;
    for(const char* side:{"friendly","enemy"}){
        auto found=input.find(side);if(found==input.end()||!found->is_array()||found->empty()||found->size()>16)throw std::invalid_argument("双方编队都必须至少添加一种舰船（最多 16 种）");
        Json fleet=Json::array();size_t count=0;
        for(const auto& entry:*found){
            if(!entry.is_object()||!entry.contains("design"))throw std::invalid_argument("编队缺少舰船蓝图");
            double quantity=bounded(entry,"count",1,1,32);if(quantity!=std::floor(quantity))throw std::invalid_argument("舰船数量必须为整数");
            count+=size_t(quantity);if(count>64)throw std::invalid_argument("每方编队最多 64 艘舰船");
            auto design=pristine_design_blueprint(catalog,catalog.normalize_blueprint(entry.at("design")));
            if(catalog.components(design.at("parts")).size()!=1)throw std::invalid_argument("编队中的每艘船必须连成一体，请先连接蓝图中的分离零件");
            size_t runtime_parts=0;for(const auto& part:design.at("parts")){const auto& d=catalog.definition(part);runtime_parts+=is_panel_leaf(part)?1:size_t(std::max(1.,number(d,"panelCount",1)));}
            if(runtime_parts>MAX_RUNTIME_PARTS/size_t(quantity)||total_parts>MAX_RUNTIME_PARTS-runtime_parts*size_t(quantity))throw std::invalid_argument("编队运行零件总数超过当前上限（展开的每片板面单独计数）");
            total_parts+=runtime_parts*size_t(quantity);
            fleet.push_back({{"design",std::move(design)},{"count",int(quantity)}});
        }
        result[side]=std::move(fleet);
    }
    return result;
}
Json start_custom_campaign(Simulation& simulation,const Json& input){
    auto config=normalize_custom_campaign(*simulation.catalog,input);
    struct CelestialContext {
        std::string previous=active_celestial_system();bool committed=false;
        ~CelestialContext(){if(!committed)set_active_celestial_system(previous);}
    } context;
    Simulation next(simulation.catalog);next.settings=simulation.settings;next.difficulty=simulation.difficulty;
    const auto initializer=simulation.systems_step;
    std::vector<std::string> sides;
    bool first=true;size_t serial=0;
    for(const char* side:{"friendly","enemy"})for(const auto& entry:config.at(side))for(int i=0;i<int(number(entry,"count",1));++i){
        const auto prefix="p-campaign-"+std::string(side)+"-"+std::to_string(++serial);
        auto blueprint=instantiate_default_vessel(entry.at("design"),prefix);
        blueprint["name"]=text(entry.at("design"),"name","舰船")+" "+std::to_string(i+1);
        if(first){next.start_flight(blueprint,false);for(size_t n=0;n<next.ships.size();++n)sides.emplace_back(side);first=false;}
        else{Simulation one(simulation.catalog);one.settings=next.settings;one.start_flight(blueprint,false);for(auto& ship:one.ships){next.ships.push_back(std::move(ship));sides.emplace_back(side);}}
        if(next.ships.size()>2048)throw std::invalid_argument("未连接船体过多，请先在蓝图中连接零件");
    }
    const std::string reference=text(config,"planet"),mode=text(config,"mode");
    set_active_celestial_system(reference);
    next.settings["celestialSystem"]=reference;
    const double altitude=number(config,"altitudeKm"),radius=body(reference,0).r+altitude,distance=number(config,"distanceKm");
    const double separation=2*std::asin(std::clamp(distance/(2*radius),0.,.999999));
    double maximum_radius=.01;size_t counts[2]={0,0},placed[2]={0,0};
    for(size_t i=0;i<next.ships.size();++i){++counts[sides[i]=="friendly"?0:1];maximum_radius=std::max(maximum_radius,number(next.ships[i].stats,"radius")/1000.);}
    const double spacing=std::max(.05,maximum_radius*2.5),common_phase=.35;
    const auto common=circular_state(reference,altitude,common_phase);
    Json summary={{"friendlyShips",counts[0]},{"enemyShips",counts[1]},{"initialRelativeSpeedMS",0},{"mode",mode},{"planet",reference}};
    next.ships.reserve(next.ships.size());
    for(size_t i=0;i<next.ships.size();++i){
        auto& ship=next.ships[i];const bool friendly=sides[i]=="friendly";const size_t team=friendly?0:1;
        const double within=(double(placed[team]++)-(double(counts[team])-1)*.5)*spacing/radius;
        ship.frame=reference;
        ship.state=circular_state(reference,altitude,common_phase+(friendly?-1:1)*separation*.5+within);
        if(mode=="dogfight"){ship.state.vx=common.vx;ship.state.vy=common.vy;}
        ship.state.theta=friendly?common_phase+PI/2:common_phase-PI/2;ship.state.omega=0;ship.hold_angle=ship.state.theta;
        ship.faction=friendly?"friendly":"enemy";ship.ai=!friendly&&next.has_control_hardware(ship);
        ship.runtime["origin"]="custom-campaign";ship.runtime["mode"]="hold";
        ship.runtime["combatAI"]={{"eligible",true},{"active",false},{"autonomous",!friendly},{"phase","search"},{"targetKey",""},{"nextLaunchS",0},{"nextDecisionS",0},{"contactSinceS",-1},{"launchedIds",Json::array()},{"locked",false}};
        next.refresh_ship_stats(ship);
    }
    for(size_t i=0;i<next.ships.size();++i)for(size_t j=i+1;j<next.ships.size();++j){
        const auto& a=next.ships[i];const auto& b=next.ships[j];
        const double actual=std::hypot(a.state.x-b.state.x,a.state.y-b.state.y),safe=(number(a.stats,"radius")+number(b.stats,"radius"))/1000.*1.1;
        if(actual<safe)throw std::invalid_argument("编队距离不足，舰船会重叠；请增加初始距离");
    }
    next.settings["friendlyAiDifficulty"]=config["friendlyDifficulty"];next.settings["enemyAiDifficulty"]=config["enemyDifficulty"];next.settings["customCampaign"]=config;
    for(auto& ship:next.ships)if(ship.faction=="friendly"&&ship.id!=next.player_id&&next.has_control_hardware(ship)&&next.controllable(ship))set_friendly_ai_proxy(next,ship.id,true);
    next.systems_step=initializer;next.paused=true;next.engine_latched=next.fire_latched=false;next.executing=false;
    next.settings["scenarioInitializing"]=true;if(initializer)initializer(next,0);next.settings.erase("scenarioInitializing");
    next.refresh_prediction();next.event("自定义战役已就绪");
    const auto* friendly=next.player();const Ship* enemy=nullptr;for(const auto& ship:next.ships)if(ship.faction=="enemy"){enemy=&ship;break;}
    if(friendly&&enemy)summary["initialRelativeSpeedMS"]=std::hypot(friendly->state.vx-enemy->state.vx,friendly->state.vy-enemy->state.vy)*1000.;
    summary["authoredFleetCount"]=serial;summary["bodyCount"]=next.ships.size();
    simulation=std::move(next);context.committed=true;return summary;
}
}
