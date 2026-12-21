#pragma once
#include "common.hpp"

namespace moonflight {
// The catalog checks that the fluid exists. This predicate also serves the
// inspector, which passes each candidate from the catalog's liquid list.
bool can_store_liquid(const Json& tank_definition,const std::string& liquid_id);
std::vector<std::vector<Vec2d>> fusion_engine_geometry(const Json& definition);
double fusion_outlet_radius(const Json& definition);
// Local part coordinates before blueprint mirroring or rotation. Dimensions
// for spherical pressure shells are in metres, matching the collision rings.
struct PropulsionSection {
    const char* name="";
    int index=0;
    Vec2d center{},radii{};
};
PropulsionSection propulsion_section_at(const Json& definition,Vec2d point);
}
