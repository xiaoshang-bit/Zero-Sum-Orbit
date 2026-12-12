#pragma once
#include "catalog.hpp"

namespace moonflight {
// Available only inside an exact authored-topology evaluation scope. The
// returned immutable rings are pinned through that scope; nullptr requests the
// original physical geometry path. Attachment faces have a separate cache.
const std::vector<std::vector<Vec2d>>* scoped_topology_collision_geometry(const Catalog&,const Json&);
}
