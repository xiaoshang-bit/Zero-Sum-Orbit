#pragma once
#include "truss_geometry.hpp"

namespace moonflight {
// The original member index and interval stay in the same unmirrored,
// part-local coordinate system through every split, cut and save cycle.
struct TrussSpan {
    size_t beam;
    double from, to;
    TrussBeam geometry;
};

struct TrussIsland {
    std::vector<TrussSpan> spans;
    double area = 0.; // Sum of length * width, also the mass measure in truss_mass.
    Vec2d center;
};

// Intersect optional cppTrussSpans ownership with all remaining material.
std::vector<TrussSpan> truss_active_spans(const Json& part, double w, double h);
// Largest first, retaining original member order for ties and within each island.
std::vector<TrussIsland> truss_islands(const Json& part, double w, double h);
Json truss_spans_json(const TrussIsland& island);
}
