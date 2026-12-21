#pragma once
#include <cstddef>
#include <string>

namespace moonflight {
class Catalog;
struct Ship;
// Number of intact mounts released by this selection, or zero if blocked.
std::size_t separation_group_size(Catalog&,const Ship&,const std::string& part_id);
}
