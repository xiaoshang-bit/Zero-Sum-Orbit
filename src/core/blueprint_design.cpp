#include "blueprint_design.hpp"
#include "panels.hpp"
#include "reactor.hpp"
#include "rtg.hpp"
#include "tank_venting.hpp"
#include "thermal_runtime.hpp"
namespace moonflight {
Json pristine_design_blueprint(const Catalog& catalog,const Json& input){
    if(!input.is_object()||!input.contains("parts")||!input["parts"].is_array())throw std::invalid_argument("Invalid design blueprint");
    Json design=input;design.erase("cppThermalLoops");if(design.contains("cppRuntime")&&design["cppRuntime"].is_object())design["cppRuntime"].erase("cppThermalLoops");design["parts"]=collapse_panel_parts(catalog,input["parts"]);
    for(auto& part:design["parts"]){
        part.erase("separationTimeS");
        strip_panel_thermal(part);strip_reactor_runtime(part);strip_rtg_runtime(part);strip_tank_fluid_state(part);strip_thermal_runtime(part);
        for(const char* key:{"health","attached","destroyed","temperatureK","crewAlive","leakKgS","leakAngle","pressureKPa","pressureLeakKPaS","crewDisabled","electronicsFailed","thermalRunaway","radiationDamage","breached","crewInjury","weaponAimBias","gunChargeJ","gunChemicalHeatJ","lastLaserPowerW","lastLaserOpticalW","laserExposureS","gunAimAngle","laserAimAngle","infraredAimAngle","shellDamageSites","cppFrameOpenings","frameDamage","frameTornLeft","frameTornRight","tankMaterialProtection","cppLastCollisionS","cppContactSolvedTimeS","cppDebrisSpawned","cppArmorWreck","cppWreckFrameId","cppPulseAbsorbedJ","cppPulseTimeS","cppPulseFace","cppPulseTemperatureK","cppDestructionCloud","cppImpactSites","cppTrussDamage","cppTrussSpans","cppTrussWear","cppTrussContact","cppTrussOrigin","cppTrussSplitPending","cppFusionRings","cppFusionModules","cppFusionWear","cppFusionOrigin","cppFusionSplitPending","cppFusionEjecta","cppFusionInert","cppFusionDetached","cppFusionLostVessels","cppSectionDamage","cppDamageSerial","cppLastImpactS","cppFlashRemainingKg","cppFlashInitialKg","cppFlashStartS","cppVaporKgS","lastDamageEnergyJ","lastDamageKind","lastArmorImpact","vlsLastLaunchS","radiatorDeployment","solarDeployment","externalHeatW","lastWasteHeatW","lastGeneratorPowerW","lastGeneratorWasteW","thermalSolarW","solarVisibility","armorFlashUntilS","frameThermalAblationW","frameThermalAblatedJ"})part.erase(key);
        if(part.contains("armor"))for(auto& layer:part["armor"]){layer.erase("integrity");layer.erase("damageSites");}
        const auto& base=catalog.parts.at(text(part,"typeId"));
        if(base.contains("weaponId")){int count=int(number(part,"cellCount",1));part["ammo"]=count;part["ammoSlots"]=Json::array();for(int i=0;i<count;++i)part["ammoSlots"].push_back(true);}
        if(base.contains("gunId"))part["ammo"]=number(part,"ciwsAmmoCapacity",number(base,"capacityRounds"));
        for(const char* key:{"ciwsMagazineReacted","ciwsMagazineReaction","ciwsMagazineResidueKg","ciwsCookoffRounds","ciwsFiredRounds","ciwsExpelledProjectileKg","ciwsSpentCaseKg","ciwsPropellantExpelledKg","lastGunMuzzleLocalM","lastGunBarrelIndex","lastLaserWasteHeatW","lastInfraredServoW"})part.erase(key);
        const auto& definition=catalog.definition(part);
        if(definition.contains("capacityKg"))part["fuelKg"]=number(definition,"capacityKg");
        if(definition.contains("capacityWh"))part["chargeWh"]=number(definition,"capacityWh");
    }
    return catalog.normalize_blueprint(design);
}
}
