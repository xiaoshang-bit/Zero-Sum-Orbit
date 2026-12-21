#pragma once
#include "common.hpp"

namespace moonflight {
class Catalog;
struct Ship;
// Cost at one actual sweep contact, before the material is removed.
double fusion_contact_work(const Json& definition,const Json& hit);
// True for a direct or cumulative breach at this point. Standalone tanks
// pass this result to the standard tank-fluid puncture handler.
bool damage_propulsion_section(Catalog& catalog,Json& part,Vec2d point,double loss_fraction,
                               bool penetrated,double radius_m,double now,std::string_view cause="impact",
                               const Json* contact=nullptr);
double propulsion_section_factor(const Json& part);
bool propulsion_leak_pending(const Json& part);
// Advance the three Daedalus feed buffers against the inventory left after
// thrust. Return actual kg to debit once through the normal flight fuel path.
double advance_propulsion_leaks(const Catalog& catalog,Ship& ship,double dt,bool infinite_fuel);
}
