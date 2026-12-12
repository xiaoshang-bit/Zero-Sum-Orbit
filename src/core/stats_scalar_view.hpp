#pragma once
#include "common.hpp"
#include <array>

namespace moonflight {
// Read-only, borrowed scalar lookup for one synchronous statistics capture.
// The source object must not be mutated or replaced during this view's lifetime;
// never retain this view across a writer, callback, simulation step or cache.
// Each absent/wrong-type field preserves common.hpp number()/flag() fallback
// behavior. Numeric values (including NaN and signed zero) are not normalized.
class StatsScalarView {
public:
    // This order matches the lexicographically sorted keys below, allowing one
    // merge over nlohmann::json's ordered object rather than 21 tree lookups.
    enum Field : size_t {
        angle,attached,chargeWh,crewDisabled,destroyed,electronicsFailed,enabled,
        fuelKg,generatorLevel,gunAimAngle,health,infraredAimAngle,laserAimAngle,
        mirrored,radiatorDeployment,reactorDecayHeatW,reactorScrammed,
        solarDeployment,temperatureK,x,y,Count
    };

    explicit StatsScalarView(const Json& part){
        const auto* object=part.get_ptr<const Json::object_t*>();
        if(!object)return;
        auto at=object->begin();const auto end=object->end();
        for(size_t index=0;index<Count&&at!=end;++index){
            const std::string_view key=keys_[index];
            while(at!=end&&std::string_view(at->first)<key)++at;
            if(at!=end&&std::string_view(at->first)==key){values_[index]=&at->second;++at;}
        }
    }

    double number(Field field,double fallback=0) const {
        const Json* value=values_[field];
        return value&&value->is_number()?value->get<double>():fallback;
    }
    bool flag(Field field,bool fallback=false) const {
        const Json* value=values_[field];
        return value&&value->is_boolean()?value->get<bool>():fallback;
    }

private:
    std::array<const Json*,Count> values_{};
    inline static constexpr const char* keys_[Count]={
        "angle","attached","chargeWh","crewDisabled","destroyed",
        "electronicsFailed","enabled","fuelKg","generatorLevel","gunAimAngle",
        "health","infraredAimAngle","laserAimAngle","mirrored",
        "radiatorDeployment","reactorDecayHeatW","reactorScrammed",
        "solarDeployment","temperatureK","x","y"
    };
};
static_assert(StatsScalarView::Count==21,"The statistics capture view has exactly 21 scalar fields");
}
