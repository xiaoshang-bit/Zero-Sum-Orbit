#pragma once
#include <algorithm>
#include <cmath>
#include <limits>

namespace moonflight::visual {
struct ShadowProjectionBox {
    double min_u=INFINITY, min_v=INFINITY, max_u=-INFINITY, max_v=-INFINITY;
    void include(double u,double v) {
        min_u=std::min(min_u,u); max_u=std::max(max_u,u);
        min_v=std::min(min_v,v); max_v=std::max(max_v,v);
    }
};

// In sun coordinates a cast ring sweeps exactly from (u,v) to (u-reach,v).
// Rotation back to part space preserves distances. Every outer/hole feather
// extends by at most its physical width; keep a guard for both conversions
// through float and the precision-5 clipper. Keep ambiguous inputs.
inline bool shadow_ring_reaches_receiver(const ShadowProjectionBox& caster,
        const ShadowProjectionBox& receiver,double reach,double scale) {
    if (!(scale>0 && reach>=0) || !std::isfinite(scale+reach)) return true;
    const double magnitude=std::max({std::abs(caster.min_u),std::abs(caster.max_u),
        std::abs(caster.min_v),std::abs(caster.max_v),std::abs(receiver.min_u),
        std::abs(receiver.max_u),std::abs(receiver.min_v),std::abs(receiver.max_v),reach});
    if (!std::isfinite(magnitude)) return true;
    const double guard=1.75/scale+.015+.001+16*std::numeric_limits<float>::epsilon()*magnitude;
    return !(caster.min_u-reach>receiver.max_u+guard || caster.max_u+guard<receiver.min_u ||
             caster.min_v>receiver.max_v+guard || caster.max_v+guard<receiver.min_v);
}
}
