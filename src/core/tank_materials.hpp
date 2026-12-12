#pragma once
#include "common.hpp"

namespace moonflight {
// Body options are independent of the editable exterior armor stack.
const Json& tank_material_options();
const Json& tank_material_spec(const std::string& id);
std::string tank_material_id(const Json& part,const std::string& fallback="white");
bool tank_has_frame(const Json& part);
double tank_frame_offset(double width,double height);
double tank_frame_mass(double width,double height,double density);
// Cost reference: the original unframed tank/cabin with one 5 mm, zero-gap layer.
// This does not add that layer's mass, dimensions, or state to the part.
double tank_body_protection_mass(const Json& definition,const Json& material,double thickness_mm=5);
}
