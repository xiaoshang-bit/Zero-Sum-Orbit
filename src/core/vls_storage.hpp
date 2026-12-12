#pragma once
#include "common.hpp"
namespace moonflight {
inline constexpr int MAX_VLS_SLOTS=16;
struct VlsStorageLayout {
    bool internal=false;
    int capacity=1,columns=1,rows=1;
    double module_width_m=0,module_height_m=0;
    std::vector<Vec2d> slot_centers;
};
VlsStorageLayout vls_storage_layout(const Json& definition,const Json& part);
int vls_storage_capacity(const Json& definition,const Json& part);
int vls_module_count(const Json& definition,const Json& part);
int vls_slot_module_index(const Json& definition,const Json& part,int slot);
}
