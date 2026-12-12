#include "panel_state_fixtures.hpp"
#include "godot/app.hpp"
#include "core/panels.hpp"
#include <numeric>
using namespace moonflight;
namespace godot {
bool apply_panel_state_fixture(MoonFlightApp& app,const std::string& kind){
    const bool broken=kind=="structures-panel-break";if(!broken&&kind!="structures-panels")return false;
    Json parts=Json::array();auto root=app.catalog->default_part("crew-cabin","p-panel-state-root",0,broken?-number(app.catalog->definition(app.catalog->default_part("crew-cabin","p-probe-size")),"height")/2:0.);parts.push_back(root);
    if(broken){
        for(int solar=0;solar<2;++solar){auto p=app.catalog->default_part(solar?"solar-panel":"radiator-panel",solar?"p-solar-chain":"p-radiator-chain",0,solar?-6.4:6.4);p["panelCount"]=8;p["size"]={{"width",2.5},{"height",1.6}};p["panelFrameMaterialId"]="aluminum";if(!solar)p["radiatorMaterialId"]="graphite-copper";parts.push_back(std::move(p));}
        // Two actual arrays are mounted on opposite crew-cabin ends. The solar
        // root must sit on the lower cabin face rather than its centre.
        parts[2]["y"]=-number(app.catalog->definition(root),"height")-6.4;
    }else{
        for(int i=0;i<5;++i){auto p=app.catalog->default_part("radiator-panel","p-panel-state-"+std::to_string(i),(i<3?i-1:i==3?-.65:.65)*4.3,i<3?2.4:-2.1);p["size"]={{"width",3.5},{"height",3.4}};p["panelFrameMaterialId"]="none";p["radiatorMaterialId"]=i>=3?"graphite-copper":"nb-zr";p["temperatureK"]=i<3?600.+100*i:i==3?600.:1200.;p["cppPanelThermal"]={{"version",1},{"nodesK",i==3?Json::array({900.,700.,500.,300.}):Json::array({number(p,"temperatureK"),number(p,"temperatureK"),number(p,"temperatureK"),number(p,"temperatureK")})}};parts.push_back(std::move(p));}
    }
    app.editor->set_blueprint({{"name",broken?"逐片断裂与尾段分离":"600–800 K 与局部热辐射对照"},{"rootId",root["id"]},{"parts",parts}});app.sim->reset(app.editor->blueprint,false);app.sim->systems_step=nullptr;app.sim->settings["realtimeBudget"]=false;const auto bench=circular_state("earth",400,0);for(auto& ship:app.sim->ships){ship.state=bench;ship.state.theta=ship.state.omega=ship.hold_angle=0.;const auto cm=ship.stats.at("com");ship.state.x+=number(cm,"x")/1000;ship.state.y+=number(cm,"y")/1000;}
    Json before=Json::array();for(const auto& ship:app.sim->ships)before.push_back({{"id",ship.id},{"parts",ship.parts},{"massKg",number(ship.stats,"massKg")}});
    if(broken){for(auto& ship:app.sim->ships)for(auto& p:ship.parts)if(is_panel_leaf(p)&&number(p["cppPanelLeaf"],"index")==3){p["health"]=0.;p["destroyed"]=true;p["attached"]=false;}app.sim->advance_local_vacuum(.01);}
    Json inventory=Json::array();int tails=0;for(auto& ship:app.sim->ships){bool has_root=false;int leaves=0;Json temperatures=Json::array();for(auto& p:ship.parts){has_root=has_root||text(p,"id")==text(root,"id");leaves+=is_panel_leaf(p)&&!flag(p,"destroyed")?1:0;if(number(app.catalog->definition(p),"panelAreaM2")>0){Json nodes=Json::array();for(double value:panel_temperature_nodes(p))nodes.push_back(value);temperatures.push_back({{"id",text(p,"id")},{"nodesK",std::move(nodes)},{"material",text(p,"radiatorMaterialId")},{"health",number(p,"health")}});}}if(broken&&!has_root&&leaves)++tails;inventory.push_back({{"id",ship.id},{"rootBody",has_root},{"liveLeaves",leaves},{"massKg",number(ship.stats,"massKg")},{"temperatureFields",temperatures},{"state",state_to_json(ship.state)}});}
    app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=broken?27:58;app.camera={};app.flight_drawer="";app.flight_part_id.clear();app.sim->set_scene_state({{"presentation","ship"},{"view","ship"}});
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"imposedThermalBench",!broken},{"realHingeBreakup",broken},{"tailBodies",tails},{"before",before},{"after",inventory},{"bodyCount",app.sim->ships.size()},{"temperatureModel","four finite volumes per physical leaf"},{"visibleTemperaturesK",Json::array({600,700,800})},{"pulseComparisonK",1200},{"copperTubeGapsRemainOpticalMask",true}}.dump().c_str()));app.rebuild();return true;
}
}
