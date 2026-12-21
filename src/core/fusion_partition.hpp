#pragma once
#include "fusion_structure.hpp"
namespace moonflight {
// The first entry owns the old part ID. All positions stay in blueprint space.
std::vector<Json> partition_fusion(const Json& source,const Json& def);
}
