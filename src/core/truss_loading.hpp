#pragma once
#include "truss_geometry.hpp"

namespace moonflight {
// Work available to resist a passing projectile, evaluated before the cut.
double truss_contact_work(const Json& part,const Json& def,const Json& hit);
double truss_member_load(Json& part,const Json& def,const Json& hit,Vec2d point,
                         double tolerance,double fallback_fraction);
}
