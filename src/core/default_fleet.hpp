#pragma once
#include "catalog.hpp"
namespace moonflight {
// Resolve only the authored default-layout mount instructions. Ordinary user
// blueprints never pass through this builder and retain their exact layout.
Json prepare_default_blueprints(const Catalog&,const Json&);
// Clone one finished design into a new globally unique identity namespace.
Json instantiate_default_vessel(const Json&,const std::string& prefix);
}
