#include "infrared_fixtures.hpp"
#include "godot/app.hpp"
using namespace moonflight;
namespace godot {
bool apply_infrared_fixture(MoonFlightApp& app,const std::string& kind){
    const bool distant=kind=="ir-distant",epsilon=kind=="ir-emissivity";
    if(kind!="ir-hotspots"&&!distant&&!epsilon)return false;
    auto controller=app.catalog->default_part("crew-cabin","p-ir-observer");
    app.editor->set_blueprint({{"name","红外成像测试观察端"},{"rootId","p-ir-observer"},{"parts",Json::array({controller})}});app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);
    auto* observer=app.sim->player();observer->parts.push_back(app.catalog->default_part("ir-optical-large","p-ir-camera"));observer->parts.push_back(app.catalog->default_part("battery-5kwh","p-ir-power"));observer->stats=app.catalog->mass_properties(observer->parts);observer->state=circular_state("earth",400,0);observer->state.theta=0;
    Ship target;target.id="p-ir-target";target.name="冷热与发射率参考目标";target.faction="enemy";target.state=observer->state;target.state.theta=0;double distance=distant?1000.:.1;target.state.y+=distance;Json inventory=Json::array();
    const int count=epsilon?2:6;
    for(int i=0;i<count;++i){auto part=app.catalog->default_part("radiator-panel","p-ir-surface-"+std::to_string(i),epsilon?(i-.5)*4.:(i%3-1)*4.,epsilon?0:(i<3?2.:-2.));part["size"]={{"width",3.},{"height",2.5}};part["panelFrameMaterialId"]="none";part["radiatorMaterialId"]=epsilon?(i==0?"al-polished":"al-white"):i==4?"graphite-copper":"al-white";part["temperatureK"]=epsilon?500.:i==0?200.:i==2?500.:i==4?1200.:285.;part["attached"]=true;part["destroyed"]=false;part["health"]=number(app.catalog->definition(part),"hp");
        if(!epsilon&&i==3){part["laserSurfaceTemperatureK"]=1500.;part["lastLaserPowerW"]=18000.;part["cppImpactSites"]=Json::array({{{"x",.70},{"y",.45},{"radiusM",.13},{"kind","laser"},{"face","top"},{"timeS",0.},{"penetrated",false},{"energyJ",1000.}}});}
        const auto& definition=app.catalog->definition(part);inventory.push_back({{"id",text(part,"id")},{"temperatureK",number(part,"temperatureK")},{"emissivity",number(definition,"emissivity")},{"material",text(part,"radiatorMaterialId")},{"laserSurfaceTemperatureK",number(part,"laserSurfaceTemperatureK")}});target.parts.push_back(part);
    }
    target.blueprint={{"name",target.name},{"rootId",text(target.parts[0],"id")},{"parts",target.parts}};target.stats=app.catalog->mass_properties(target.parts);target.runtime["origin"]="infrared-render-fixture";
    app.sim->target_id="ship:"+target.id;app.sim->ships.push_back(target);observer=app.sim->player();
    observer->runtime["radar"]={{"online",true},{"rangeKm",distance*1.1},{"contacts",Json::array({{{"key",app.sim->target_id},{"id",target.id},{"kind","ship"},{"name",target.name},{"state",state_to_json(target.state)},{"distanceKm",distance},{"locked",true},{"enemy",true}}})}};
    // A controlled optical bench imposes acquisition. Detector-image physics
    // remains real; this fixture does not test radar lock or detection range.
    observer->runtime["infrared"]={{"signal",true},{"partId","p-ir-camera"},{"targetId",app.sim->target_id},{"distanceKm",distance},{"attenuation",1.},{"resolution",320.},{"reason","Infrared image acquired"},{"bandMinUm",8.},{"bandMaxUm",14.},{"apertureM",1.},{"netdK",.06}};
    app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=32;app.camera={};app.flight_drawer="";app.flight_part_id.clear();
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"initialThermalState",true},{"imposedAcquisition",true},{"scope","radiometric image formation; no detection-range claim"},{"distanceKm",distance},{"inventory",inventory}}.dump().c_str()));app.rebuild();return true;
}
}
