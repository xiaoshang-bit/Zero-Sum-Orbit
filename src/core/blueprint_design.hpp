#pragma once
#include "catalog.hpp"
namespace moonflight {
// A design view is independent of a running vehicle's stores and damage.
// Geometry, materials, authored switches and crew manifest remain editable.
Json pristine_design_blueprint(const Catalog&,const Json&);
}
