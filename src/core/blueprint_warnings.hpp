#pragma once
#include "catalog.hpp"
namespace moonflight {
// Initial design assessment, independent of a running vessel's transient stores.
// Each mechanically independent body is assessed against its own equipment.
Json blueprint_warnings(const Catalog&,const Json& blueprint);
Json blueprint_body_warnings(const Catalog&,const Json& body_parts,int body_index=0);
Json blueprint_warnings_from_groups(const Catalog&,const Json& blueprint,const std::vector<Json>& groups);
}
