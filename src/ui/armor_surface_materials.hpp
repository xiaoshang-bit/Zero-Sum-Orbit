#pragma once
#include "core/catalog.hpp"
#include <array>
#include <string>
#include <vector>

namespace godot {
// Rendering metadata only. Catalog physical properties remain authoritative.
// Kinds: 0 neutral metal, 1 copper, 2 gold, 3 ceramic, 4 polymer,
// 5 reserved fiber, 6 graphite, 7 porous, 8 shared tank carbon,
// 9 ablative filler, 10 glass, 11 MXene, 12 wood.
struct ArmorSurfaceMaterial {
    std::string id,name,family;
    int kind=0;
    std::array<float,3> base_rgb{{.65f,.67f,.69f}};
    float roughness=.45f;
    float pattern_scale=1.f;
    float carbon_contrast=1.f;
    // -1 uses the family-specific armor finish; non-negative values share an
    // authored tank material without copying its capsule shape or rib geometry.
    int reference_finish=-1;
};

std::vector<ArmorSurfaceMaterial> armor_surface_materials(const moonflight::Catalog& catalog);
ArmorSurfaceMaterial armor_surface_material(const moonflight::Catalog& catalog,const std::string& id);
}
