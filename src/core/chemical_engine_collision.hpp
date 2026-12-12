#pragma once
#include "collision.hpp"
namespace moonflight {
// Major bodies and coarse exposed bypasses only. Optical tubes/bolts do not
// become hundreds of independent SAT bodies. Input/output are local metres.
CollisionGeometry chemical_engine_collision_geometry(const Json& definition,bool detailed=false);
}
