#pragma once
#include "common.hpp"
#include <utility>
#include <array>
namespace moonflight {
// One synchronous resource call owns this view. Reads use typed scalar values;
// writes still update canonical JSON at the original statement, including the
// original integer/double/boolean type. External helper barriers explicitly pull
// only the records they can mutate. No cross-step or pointer-only certificate.
class ResourcePartState {
public:
    enum Field:size_t { angle, attached, chargeWh, cppThermalAccountedTemperatureK, cppWeaponHeatAccountedJ, crewAlive, crewDisabled, destroyed, electronicsFailed, enabled, externalHeatW, fuelKg, generatorLevel, gunAimAngle, health, infraredAimAngle, laserAimAngle, laserSurfaceCapacityJK, laserSurfaceEnergyJ, lastGeneratorPowerW, lastGeneratorWasteW, lastRadiatedHeatW, mirrored, pressureKPa, pressureLeakKPaS, radiatorDeployment, reactorDecayHeatW, reactorScrammed, solarDeployment, temperatureK, thermalRunaway, weaponHeatGeneratedJ, x, y, Count };
    explicit ResourcePartState(Json& part):part_(&part){pull();}
    double number(Field f,double fallback=0) const {const auto& v=values_[f];return v.number?v.numeric:fallback;}
    bool flag(Field f,bool fallback=false) const {const auto& v=values_[f];return v.boolean?v.logical:fallback;}
    struct Write {
        ResourcePartState* owner;Field field;
        template<class T> Write& operator=(T&& value){owner->assign(field,std::forward<T>(value));return *this;}
    };
    Write value(Field f){return {this,f};}
    void refresh(Field f){auto& v=values_[f];if(v.json){read(v,v.json);return;}auto at=part_->find(keys_[f]);if(at!=part_->end())read(v,&*at);}
    void pull(){
        values_.fill(Value{});
        const auto* object=part_->get_ptr<const Json::object_t*>();if(!object)return;
        auto at=object->begin();
        for(size_t i=0;i<Count;++i){const std::string_view key=keys_[i];
            while(at!=object->end()&&std::string_view(at->first)<key)++at;
            if(at!=object->end()&&std::string_view(at->first)==key)read(values_[i],const_cast<Json*>(&at->second));
        }
    }
private:
    struct Value {Json* json=nullptr;double numeric=0;bool number=false,boolean=false,logical=false;};
    static void read(Value& v,Json* p){v.json=p;v.number=p->is_number();v.boolean=p->is_boolean();if(v.number)v.numeric=p->get<double>();if(v.boolean)v.logical=p->get<bool>();}
    template<class T> void assign(Field f,T&& value){auto& v=values_[f];Json* target=v.json;if(!target)target=&(*part_)[keys_[f]];*target=std::forward<T>(value);read(v,target);}
    Json* part_;std::array<Value,Count> values_{};
    inline static constexpr const char* keys_[Count]={"angle","attached","chargeWh","cppThermalAccountedTemperatureK","cppWeaponHeatAccountedJ","crewAlive","crewDisabled","destroyed","electronicsFailed","enabled","externalHeatW","fuelKg","generatorLevel","gunAimAngle","health","infraredAimAngle","laserAimAngle","laserSurfaceCapacityJK","laserSurfaceEnergyJ","lastGeneratorPowerW","lastGeneratorWasteW","lastRadiatedHeatW","mirrored","pressureKPa","pressureLeakKPaS","radiatorDeployment","reactorDecayHeatW","reactorScrammed","solarDeployment","temperatureK","thermalRunaway","weaponHeatGeneratedJ","x","y"};
};
}
