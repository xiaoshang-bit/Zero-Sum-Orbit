#pragma once
#include "core/catalog.hpp"
#include "core/rcs_geometry.hpp"
namespace godot {
// An unselected authored RCS stays on its shared mesh path. Selection uses
// the same physical rings as other parts; no global debug flag is involved.
inline std::vector<std::vector<moonflight::Vec2d>> rcs_selection_contours(const moonflight::Catalog& catalog,const moonflight::Json& part,bool selected){
    if(!selected||!moonflight::is_rcs_definition(catalog.definition(part)))return {};
    return catalog.collision_polygons(part,false);
}
}
