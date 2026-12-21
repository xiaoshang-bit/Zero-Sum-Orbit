#include "engine_status_ui.hpp"
#include "flight_hud_shared.hpp"
#include "core/cheats.hpp"
#include "core/systems.hpp"
#include "plume_control_preview.hpp"
#include <set>
using namespace moonflight;
namespace godot {
using flight_ui::s;
namespace {
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
std::string liquid_name(const Catalog& c,const std::string& id){auto f=c.liquids.find(id);return f==c.liquids.end()?id:text(*f,"name",id);}
String reason_text(MoonFlightApp& app,const Json& entry){
    const auto reason=text(entry,"reason");
    if(reason=="missing-propellant"){String names;for(const auto& requirement:entry["requirements"])if(flag(requirement,"missing")){if(!names.is_empty())names+=s("、");names+=app.tr_text(text(requirement,"name"));}return s("缺少")+names;}
    if(reason=="thermal-trip")return s("过热保护 · 等待冷却");if(reason=="thermal-failed")return s("高温损坏 · 已失效");
    if(reason=="disabled")return s("已停用");if(reason=="failed")return s("损毁或电子设备故障");
    if(reason=="power-unavailable")return s("供电不足");if(reason=="control-unavailable")return s("控制不可用");return s("已就绪");
}
}
Json flight_engine_operating_status(const MoonFlightApp& app){
    if(!app.sim||!app.catalog||!app.sim->player())return {{"reason","no-ship"},{"engines",Json::array()}};
    const auto& sim=*app.sim;const auto& ship=*sim.player();const auto& catalog=*app.catalog;
    std::map<std::string,double> propellants;
    for(const auto& part:ship.parts)if(live(part)){const auto& d=catalog.definition(part);if(number(d,"capacityKg")>0)propellants[text(part,"fuelId",text(d,"defaultFuelId"))]+=std::max(0.,number(part,"fuelKg"));}
    const bool infinite_fuel=flight_cheat(sim.settings,ship,"infiniteFuel"),infinite_power=flight_cheat(sim.settings,ship,"infiniteElectricity");
    const double generation=number(ship.runtime,"generationW"),energy=number(ship.stats,"energyWh"),base_power=number(ship.runtime,"basePowerW")+number(ship.runtime,"externalPowerW");
    const bool proxy=friendly_ai_proxy_enabled(ship)&&!sim.pilot_override();const double throttle=proxy?std::clamp(number(ship.runtime,"lastAppliedThrottle",number(ship.runtime,"commandThrottle")),0.,1.):sim.throttle;
    const bool controlled=sim.controllable(ship);Json engines=Json::array();int eligible=0;double requested_power=0;
    for(const auto& part:ship.parts){const auto& d=catalog.definition(part);if(text(d,"category")!="engine")continue;
        const auto fuel=text(part,"fuelId",text(d,"fuelId"));Json recipe={{fuel,1.}};auto spec=catalog.fuels.find(fuel);if(propellants[fuel]<=1e-8&&spec!=catalog.fuels.end())recipe=spec->value("recipe",recipe);
        Json requirements=Json::array();bool missing=false;
        for(const auto& component:recipe.items()){const double available=propellants[component.key()];const bool absent=component.value().get<double>()>0&&available<=1e-8;missing|=absent;requirements.push_back({{"liquidId",component.key()},{"name",liquid_name(catalog,component.key())},{"availableKg",available},{"missing",absent}});}
        std::string reason="ready";
        if(flag(part,"engineThermalFailed"))reason="thermal-failed";else if(!live(part)||flag(part,"electronicsFailed"))reason="failed";else if(flag(part,"engineThermalTrip"))reason="thermal-trip";else if(!flag(part,"enabled",true))reason="disabled";else if(missing&&!infinite_fuel)reason="missing-propellant";
        if(reason=="ready"){++eligible;requested_power+=number(d,"powerW");}
        engines.push_back({{"partId",text(part,"id")},{"name",text(d,"name")},{"fuelId",fuel},{"requirements",requirements},{"minimumThrottle",0.},{"referenceMinimumThrottle",number(d,"minThrottle")},{"reason",reason}});
    }
    const bool power_available=infinite_power||energy>1e-8||generation+1e-8>=std::max(1.,base_power+requested_power);
    std::string reason=engines.empty()?"no-engine":"ready";
    if(!engines.empty()){if(!eligible)reason=text(engines.front(),"reason");else if(!power_available)reason="power-unavailable";else if(!controlled)reason="control-unavailable";else if(throttle<=0)reason="zero-throttle";}
    const auto preview=paused_main_exhaust_preview(app,ship);double preview_thrust=0;if(preview)for(const auto& jet:*preview)preview_thrust+=number(jet,"forceN");
    return {{"reason",reason},{"engines",engines},{"eligibleEngines",eligible},{"controllable",controlled},{"powerAvailable",power_available},{"generationW",generation},{"requiredPowerW",base_power+requested_power},{"energyWh",energy},{"throttle",throttle},{"engineLatched",sim.engine_latched},{"actualThrustN",number(ship.runtime,"lastThrustN")},{"aiProxy",proxy},{"pausedControlPreview",preview.has_value()},{"previewThrustN",preview_thrust}};
}
void update_flight_engine_status(MoonFlightApp& app){
    const auto status=flight_engine_operating_status(app);const auto code=text(status,"reason");String text=s("主发动机 · ");
    if(flag(status,"aiProxy"))text+=s("AI 代理 · 指令 ")+app.unit_value(number(status,"throttle")*100,"%",0)+s(" · 实际 ")+app.unit_value(number(status,"actualThrustN"),"N",1);
    else if(flag(status,"pausedControlPreview")&&(code=="ready"||code=="zero-throttle"))text+=flag(status,"engineLatched")?s("暂停 · 节流预览 ")+app.unit_value(number(status,"throttle")*100,"%",0):s("暂停 · 发动机关闭");
    else if(code=="no-engine"||code=="no-ship")text+=s("未安装");else if(code=="zero-throttle")text+=s("节流为 0");else if(code=="ready")text+=flag(status,"engineLatched")?(number(status,"actualThrustN")>1e-8?s("实际推力 ")+app.unit_value(number(status,"actualThrustN"),"N",1):s("点火指令已发送")):s("已就绪 · 等待点火");else if(code=="power-unavailable")text+=s("供电不足");else if(code=="control-unavailable")text+=s("控制不可用");else text+=reason_text(app,status["engines"][0]);
    String detail=text+s("\n当前发电 ")+app.unit_value(number(status,"generationW"),"W",0)+s(" · 当前电池储能 ")+app.unit_value(number(status,"energyWh"),"Wh",1)+s("\n控制及已就绪主机用电 ")+app.unit_value(number(status,"requiredPowerW"),"W",0);
    for(const auto& engine:status["engines"]){detail+=s("\n")+app.tr_text(moonflight::text(engine,"name"))+s("：")+reason_text(app,engine);for(const auto& requirement:engine["requirements"])detail+=s("\n  ")+app.tr_text(moonflight::text(requirement,"name"))+s(" · 本船可用 ")+app.unit_value(number(requirement,"availableKg"),"kg",1);}
    flight_ui::caption(&app,"flight_engine_caption",text);if(auto* label=flight_ui::object<Label>(&app,"flight_engine_caption"))label->set_tooltip_text(detail);if(auto* button=flight_ui::object<Button>(&app,"flight_engine_button"))button->set_tooltip_text(detail);
    app.set_meta("flight_engine_diagnostics",s(status.dump()));
}
}
