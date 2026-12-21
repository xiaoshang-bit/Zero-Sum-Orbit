#pragma once
#include "common.hpp"

namespace moonflight {
enum class TrussRole { Rail, Crossbar, Brace, Socket, Spine, Stay, Stringer };
struct TrussBeam {
    Vec2d a, b;     // centres of the cut faces, local metres
    double width;
    TrussRole role;
};
enum class TrussKind { None, Tube, Square, Girder, LongGirder, Giant, Adapter };
TrussKind truss_kind(const Json& part);
// Span of the local +X flange in metres, for adapter parts.
double truss_narrow_span(const Json& part);
inline bool is_truss(const Json& part) { return truss_kind(part) != TrussKind::None; }
// cppTrussDamage stores {beam,from,to} in this stable, uncut member order.
// The interval is measured from a to b in fractions of the original length.
std::vector<TrussBeam> intact_truss_beams(const Json& part, double w, double h);
void validate_truss_damage(const Json& part, double w, double h);
// point is in unmirrored local metres, loss_fraction is relative to initial HP.
// A confirmed through event may cross further, disconnected spans of this
// same part. The direction is in the same material coordinates as point.
bool damage_truss_member(Json& part, double w, double h, Vec2d point, double loss_fraction,
                         Vec2d through_direction={}, double surface_tolerance=0.);
std::vector<TrussBeam> truss_beams(const Json& part, double w, double h);
std::vector<std::vector<Vec2d>> truss_polygons(const Json& part, double w, double h);
struct TrussMass { double inertia, moment_x, moment_y, mass; };
TrussMass truss_mass(const Json& part, double w, double h, double mass);
}
