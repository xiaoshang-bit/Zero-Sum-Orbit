#pragma once
#include "catalog.hpp"
namespace moonflight {
class Simulation;
bool is_vls_definition(const Json&);
void sync_vls_hatches(const Catalog&,Json& parts,double time_s);
bool is_kkv(const Json&);
std::string kkv_size_id(const Json&);
std::string kkv_warhead_id(const Json&);
std::string kkv_payload_kind(const Json&);
bool vls_allows_size(const Json& definition,const std::string& size);
Json kkv_spec(const Catalog&,const Json& part_or_projectile);
void normalize_vls_loadout(const Catalog&,Json& part,const Json& base);
void configure_vls_definition(const Catalog&,const Json& part,const Json& base,Json& derived);
Vec2d vls_cell_center(const Json& definition,int cell);
Json* find_kkv(Simulation&,const std::string& id);
const Json* find_kkv(const Simulation&,const std::string& id);
bool controllable_kkv(const Simulation&,const Json&);
bool kkv_ai_enabled(const Json&);
void set_kkv_ai(Simulation&,const std::string& id,bool enabled);
void set_kkv_target(Simulation&,const std::string& id,const std::string& key);
void command_kkv(Simulation&,const std::string& id,double throttle,double turn,Vec2d rcs={});
void validate_kkv_state(const Json&);
}
