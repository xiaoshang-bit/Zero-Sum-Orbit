#pragma once
#include "simulation.hpp"
namespace moonflight {
inline bool flight_cheat(const Json& settings,const Ship& ship,std::string_view key){
    if(ship.faction!="friendly")return false;
    auto value=settings.find(key);if(value!=settings.end()&&value->is_boolean())return value->get<bool>();
    auto legacy=settings.find("cheats");return legacy!=settings.end()&&legacy->is_object()&&flag(*legacy,key);
}
}
