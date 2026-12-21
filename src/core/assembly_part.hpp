#pragma once
#include "catalog.hpp"
#include "truss_geometry.hpp"

namespace moonflight {
// The library and the editor share the initial pose. The catalogue keeps its
// local axes for existing blueprints, saved games and explicit fixture poses.
inline Json make_assembly_part(const Catalog& catalog, const std::string& type,
                               const std::string& id, double x=0., double y=0.) {
    auto part=catalog.default_part(type,id,x,y);
    const auto kind=truss_kind(part);
    if(kind==TrussKind::Tube || kind==TrussKind::Girder || kind==TrussKind::LongGirder)
        part["angle"]=PI/2;
    return part;
}
}
