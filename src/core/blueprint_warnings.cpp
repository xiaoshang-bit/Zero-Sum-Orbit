#include "blueprint_warnings.hpp"
#include "presentation.hpp"
#include <set>
namespace moonflight {
namespace {
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
std::string liquid_name(const Catalog& c,const std::string& id){auto i=c.liquids.find(id);return i==c.liquids.end()?id:text(*i,"name",id);}
}
Json blueprint_body_warnings(const Catalog& c,const Json& parts,int body_index){
    Json issues=Json::array();auto budget=demand_budget(c,parts);std::map<std::string,double> stores;bool probe=false,radio=false;double crew=0,battery=0,thrust=0;Vec2d net_force;int installed_engines=0,ready_engines=0,rcs_units=0;
        auto add=[&](const std::string& code,const std::string& message,Json fields=Json::object()){fields["code"]=code;fields["message"]=message;fields["bodyIndex"]=body_index;issues.push_back(std::move(fields));};
        for(const auto& p:parts)if(live(p)){const auto& d=c.definition(p);const bool enabled=flag(p,"enabled",true)&&!flag(p,"electronicsFailed");
            if(text(d,"category")=="tank"&&number(d,"capacityKg")>0)stores[text(p,"fuelId",text(d,"defaultFuelId"))]+=number(d,"capacityKg");
            if(text(d,"category")=="crew")crew+=std::max(0.,number(p,"crewCount",number(d,"crewCapacity")));
            if(enabled&&text(d,"controllerKind")=="probe")probe=true;
            if(enabled&&(number(d,"communicationPowerW")>0))radio=true;
            if(enabled)battery+=number(d,"capacityWh");
        }
        for(const auto& p:parts)if(live(p)){const auto& d=c.definition(p);const auto category=text(d,"category");const bool enabled=flag(p,"enabled",true)&&!flag(p,"electronicsFailed");
            if(category=="engine"){
                ++installed_engines;if(!enabled||number(d,"thrustN")<=0)continue;
                const auto fuel=text(p,"fuelId",text(d,"fuelId"));Json recipe={{fuel,1.}};auto f=c.fuels.find(fuel);if(stores[fuel]<=1e-8&&f!=c.fuels.end())recipe=f->value("recipe",recipe);
                Json missing=Json::array();for(const auto& requirement:recipe.items())if(requirement.value().is_number()&&requirement.value().get<double>()>0&&stores[requirement.key()]<=1e-8)missing.push_back({{"id",requirement.key()},{"name",liquid_name(c,requirement.key())}});
                if(missing.empty()){++ready_engines;const double force=number(d,"thrustN");thrust+=force;net_force=net_force+rotate({force,0},number(p,"angle"));}else add("engine-propellant-mismatch","燃料与发动机不匹配",{{"partId",text(p,"id")},{"partName",text(d,"name")},{"missing",missing}});
            }else if(category=="rcs"&&enabled){++rcs_units;const auto resource=text(d,"resourceId");Json recipe={{resource,1.}};auto f=c.fuels.find(resource);if(stores[resource]<=1e-8&&f!=c.fuels.end())recipe=f->value("recipe",recipe);Json missing=Json::array();for(const auto& requirement:recipe.items())if(requirement.value().is_number()&&requirement.value().get<double>()>0&&stores[requirement.key()]<=1e-8)missing.push_back({{"id",requirement.key()},{"name",liquid_name(c,requirement.key())}});if(!missing.empty())add("rcs-propellant-missing","RCS 缺少推进剂",{{"partId",text(p,"id")},{"missing",missing}});}
        }
        if(ready_engines==0)add("no-main-thrust",installed_engines?"无可用主推力":"未安装主发动机，无主推力");
        else if(net_force.length()<=std::max(1e-6,thrust*1e-8))add("net-thrust-cancelled","主发动机推力相互抵消，无净推进力");
        if(crew<=0&&!probe)add("no-controller","无人员或无人控制模块，无法操控");
        if(crew<=0&&probe&&!radio)add("probe-radio-missing","无人控制缺少通信天线，无法接收操控指令");
        const double power=number(budget["totals"],"power"),generation=number(budget["capacity"],"power"),required=number(budget["staffing"],"required"),available=number(budget["staffing"],"available");
        if(power>generation+1e-8)add("power-shortfall",battery>0?"持续发电不足，电池将耗尽":"电力不足",{{"requiredW",power},{"availableW",generation},{"batteryWh",battery}});
        if(generation<=1e-8&&battery<=1e-8)add("no-control-power","无可用电源，控制系统无法工作");
        if(required>available+1e-8)add("crew-shortfall","人力短缺",{{"required",required},{"available",available}});
        for(const auto& circuit:{std::string("low"),std::string("high")}){
            const double heat=number(budget["totals"],circuit),cooling=number(budget["capacity"],circuit),solar=number(budget["environment"]["solarAbsorbedMaxW"],circuit);
            const auto name=circuit=="low"?std::string("低温"):std::string("高温");
            if(heat>cooling+1e-8)add(circuit+"-cooling-shortfall",name+"散热能力不足",{{"circuit",circuit},{"requiredW",heat},{"availableW",cooling}});
            else if(heat>0&&(heat+solar>cooling+1e-8||cooling<heat*1.1))add(circuit+"-cooling-margin",name+"散热余量较弱，需预留日照外热",{{"circuit",circuit},{"requiredW",heat},{"availableW",cooling},{"solarBoundW",solar}});
        }
    Json body={{"bodyIndex",body_index},{"partCount",parts.size()},{"budget",budget},{"installedEngines",installed_engines},{"readyEngines",ready_engines},{"netThrustN",net_force.length()},{"rcsUnits",rcs_units},{"crew",crew},{"probeController",probe},{"controlRequiresLink",crew<=0&&probe},{"radioHardware",radio}};
    return {{"issues",std::move(issues)},{"body",std::move(body)}};
}
Json blueprint_warnings_from_groups(const Catalog& c,const Json& blueprint,const std::vector<Json>& groups){
    Json issues=Json::array(),bodies=Json::array();
    if(!blueprint.contains("parts")||!blueprint["parts"].is_array()||blueprint["parts"].empty())return {{"issues",Json::array({{{"code","empty-design"},{"bodyIndex",0},{"message","尚未放置零件"}}})},{"bodies",bodies},{"hasIssues",true}};
    for(size_t index=0;index<groups.size();++index){auto assessed=blueprint_body_warnings(c,groups[index],int(index));for(auto& issue:assessed["issues"])issues.push_back(std::move(issue));bodies.push_back(std::move(assessed["body"]));}
    return {{"issues",issues},{"bodies",bodies},{"hasIssues",!issues.empty()},{"basis","initial-design-installed-nozzle-envelope"}};
}
Json blueprint_warnings(const Catalog& c,const Json& blueprint){
    if(!blueprint.contains("parts")||!blueprint["parts"].is_array()||blueprint["parts"].empty())return blueprint_warnings_from_groups(c,blueprint,{});
    return blueprint_warnings_from_groups(c,blueprint,c.components(blueprint["parts"]));
}
}
