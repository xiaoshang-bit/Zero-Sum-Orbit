#include "celestial_shape.hpp"
#include "celestial_system.hpp"

namespace moonflight {
namespace {
constexpr int count = int(CELESTIAL_SHAPE_SAMPLES);
constexpr double step = 2 * PI / count;
constexpr double tolerance_km = 1e-7; // 0.1 mm, above coordinate roundoff at Haumea

// Body-fixed Phobos silhouette from the Willner, Shi & Oberst (2014) DSK,
// https://naif.jpl.nasa.gov/pub/naif/generic_kernels/dsk/satellites/phobos_2014_09_22.cmt
// Project its 137439 vertices onto XY. In 256 nearest-angle bins take the
// maximum XY radius, smooth with [1,2,1]/4, keep every second sample in km.
constexpr std::array<double, 128> phobos_km = {
    12.283, 12.229, 12.163, 12.183, 12.200, 12.188, 12.138, 12.023,
    11.938, 11.898, 11.851, 11.850, 11.821, 11.687, 11.642, 11.601,
    11.569, 11.506, 11.432, 11.411, 11.417, 11.407, 11.377, 11.342,
    11.310, 11.321, 11.375, 11.398, 11.431, 11.434, 11.419, 11.439,
    11.512, 11.559, 11.563, 11.606, 11.734, 11.813, 11.811, 11.769,
    11.771, 11.760, 11.700, 11.647, 11.647, 11.685, 11.773, 11.819,
    11.792, 11.819, 11.873, 11.909, 11.926, 11.918, 11.959, 12.081,
    12.165, 12.222, 12.300, 12.447, 12.554, 12.633, 12.740, 12.903,
    13.124, 13.362, 13.608, 13.787, 13.791, 13.746, 13.685, 13.598,
    13.672, 13.775, 13.865, 13.900, 13.811, 13.675, 13.586, 13.477,
    13.365, 13.176, 12.969, 12.795, 12.690, 12.630, 12.530, 12.412,
    12.255, 12.105, 11.955, 11.866, 11.802, 11.760, 11.751, 11.781,
    11.805, 11.821, 11.818, 11.847, 11.924, 12.016, 12.208, 12.227,
    11.992, 11.723, 11.530, 11.426, 11.371, 11.395, 11.484, 11.665,
    11.890, 12.246, 12.642, 13.162, 13.592, 13.748, 13.710, 13.524,
    13.279, 13.061, 12.903, 12.805, 12.704, 12.623, 12.521, 12.369,
};

// Deimos from NASA's 24879_Deimos_1_1000.glb (16,649 vertices).
// https://science.nasa.gov/resource/deimos-mars-moon-3d-model/
// Project the longest two axes onto XY, find the outermost projected
// triangle edge along each of the same 256 rays, then filter as above.
constexpr std::array<double,128> deimos_km = {
    7.708, 7.777, 7.811, 7.799, 7.740, 7.665, 7.534, 7.376,
    7.215, 7.037, 6.864, 6.746, 6.662, 6.638, 6.611, 6.576,
    6.528, 6.460, 6.379, 6.308, 6.264, 6.208, 6.137, 6.083,
    6.015, 5.925, 5.826, 5.732, 5.649, 5.570, 5.511, 5.467,
    5.412, 5.376, 5.373, 5.372, 5.383, 5.404, 5.438, 5.477,
    5.521, 5.568, 5.616, 5.658, 5.710, 5.762, 5.807, 5.864,
    5.938, 5.994, 6.065, 6.145, 6.216, 6.288, 6.354, 6.415,
    6.486, 6.583, 6.679, 6.773, 6.893, 6.996, 7.101, 7.170,
    7.223, 7.193, 7.135, 7.091, 7.070, 7.055, 7.062, 7.033,
    6.957, 6.859, 6.797, 6.758, 6.702, 6.601, 6.516, 6.474,
    6.435, 6.360, 6.294, 6.243, 6.206, 6.201, 6.198, 6.191,
    6.145, 6.115, 6.125, 6.132, 6.175, 6.201, 6.167, 6.193,
    6.211, 6.262, 6.312, 6.328, 6.371, 6.366, 6.340, 6.335,
    6.331, 6.305, 6.268, 6.242, 6.242, 6.270, 6.288, 6.287,
    6.338, 6.396, 6.428, 6.467, 6.521, 6.582, 6.651, 6.728,
    6.818, 6.912, 7.011, 7.128, 7.264, 7.417, 7.559, 7.649,
};

template <size_t N>
double spline(const std::array<double,N>& relief, double u) {
    const int n = int(relief.size()), i = int(u);
    const double f = u - i;
    const double a = relief[(i+n-1)%n], b = relief[i%n];
    const double c = relief[(i+1)%n], d = relief[(i+2)%n];
    return b + .5*f*((c-a) + f*((2*a-5*b+4*c-d) + f*(-a+3*b-3*c+d)));
}

struct Profile {
    CelestialRadii radius{}, slope{}, hull_scale{};
    double extent = 0., max_scale = 1.;

    template <typename RadiusAt>
    explicit Profile(RadiusAt at) {
        for (int i=0; i<count; ++i) {
            radius[i] = at(i);
            extent = std::max(extent, radius[i]);
        }
        for (int i=0; i<count; ++i) {
            // Normal of a polar curve is proportional to e_r - (r'/r) e_theta.
            // Convert a small circular hull's normal offset to radial clearance.
            slope[i] = (radius[(i+1)%count] - radius[(i+count-1)%count]) / (2*step*radius[i]);
            hull_scale[i] = std::hypot(1., slope[i]);
            max_scale = std::max(max_scale, hull_scale[i]);
        }
    }
};

const Profile& profile(const std::string& id) {
    if (id == "phobos") {
        static const Profile p([](int i){ return spline(phobos_km, double(i)*phobos_km.size()/count)/11.27; });
        return p;
    }
    if (id == "deimos") {
        static const Profile p([](int i){ return spline(deimos_km, double(i)*deimos_km.size()/count)/6.2; });
        return p;
    }
    if (id == "haumea") {
        // Equatorial semiaxes from the stellar occultation solution of
        // Ortiz et al. (2017), https://doi.org/10.1038/nature24051
        static const Profile p([](int i) {
            return 1./(816.*std::hypot(std::cos(i*step)/1161., std::sin(i*step)/852.));
        });
        return p;
    }
    static const Profile sphere([](int){ return 1.; });
    return sphere;
}

double sample(const CelestialRadii& values, double angle) {
    const double u = std::remainder(angle, 2*PI)/step + count;
    const int i = int(u);
    return values[i%count] + (values[(i+1)%count] - values[i%count]) * (u-i);
}

struct Sweep {
    const Profile& p;
    double mean, margin;
    Vec2d a, delta;
    double closest, spin, turn;

    double radius(double angle) const {
        return mean*sample(p.radius, angle) + margin*sample(p.hull_scale, angle);
    }

    // Each polar radius interval is linear. Its maximum is at one of the
    // endpoints or a sample boundary. The chord's bearing is monotone
    // unless the chord crosses the origin, handled by the caller.
    double max_radius(double low, double high) const {
        if (high-low >= 2*PI) return mean*p.extent + margin*p.max_scale;
        const double span = high-low;
        low = std::remainder(low, 2*PI);
        high = low + span;
        double limit = std::max(radius(low), radius(high));
        const int first = int(std::floor(low/step))+1;
        for (int k=first; k*step<high; ++k) {
            const int i = (k+count)%count;
            limit = std::max(limit, mean*p.radius[i] + margin*p.hull_scale[i]);
        }
        return limit;
    }

    bool first_hit(double lo, double hi, double& fraction, int depth=0) const {
        const Vec2d pos = a + delta*lo;
        const double angle = std::atan2(pos.y, pos.x) - (spin + turn*lo);
        if (pos.length() <= radius(angle) + tolerance_km) {
            fraction = lo;
            return true;
        }
        const double minimum = (a + delta*std::clamp(closest,lo,hi)).length();
        if (minimum > tolerance_km) {
            const Vec2d end = a + delta*hi;
            const double bearing = std::atan2(pos.x*end.y-pos.y*end.x, pos.dot(end));
            const double rotation = turn*(hi-lo);
            const double low = angle + std::min(0.,bearing) - std::max(0.,rotation);
            const double high = angle + std::max(0.,bearing) - std::min(0.,rotation);
            if (minimum > max_radius(low,high) + tolerance_km) return false;
        }
        // Search in chronological order, including narrow grazing contacts
        // with both endpoints outside. Bound work for degenerate intervals.
        const double mid = (lo+hi)*.5;
        if (depth >= 40 || mid == lo || mid == hi) {
            fraction = hi;
            return true;
        }
        return first_hit(lo,mid,fraction,depth+1) || first_hit(mid,hi,fraction,depth+1);
    }
};

void consider(const std::string& id, const State& start, const State& end,
              double margin, CelestialContact& best) {
    const auto* b = celestial_body(id);
    if (!b) return;
    const auto& p = profile(id);
    const Vec2d a = Vec2d{start.x,start.y} - celestial_ephemeris(id,start.t).position;
    const Vec2d z = Vec2d{end.x,end.y} - celestial_ephemeris(id,end.t).position;
    const Vec2d delta = z - a;
    const double speed2 = delta.dot(delta);
    const double closest = speed2 > 0 ? -a.dot(delta)/speed2 : 0.;
    const double bound = b->radius_km*p.extent + margin*p.max_scale + tolerance_km;
    const Vec2d nearest = a + delta*std::clamp(closest, 0., best.fraction);
    if (nearest.dot(nearest) > bound*bound) return;

    const double spin = celestial_spin_angle(id,start.t);
    const double turn = b->spin_period_s ? (end.t-start.t)*2*PI/b->spin_period_s : 0.;
    const Sweep sweep{p,b->radius_km,margin,a,delta,closest,spin,turn};
    double fraction;
    if (!sweep.first_hit(0., best.fraction, fraction)) return;
    const Vec2d hit = a + delta*fraction;
    const double angle = std::atan2(hit.y, hit.x) - (spin+turn*fraction);
    const Vec2d radial = rotate({1.,0.},angle + spin + turn);
    const Vec2d n = radial - Vec2d{-radial.y,radial.x}*sample(p.slope,angle);
    const Vec2d normal = n/n.length();
    const double depth = (radial*sweep.radius(angle) - z).dot(normal);
    best = {id, fraction, normal, std::max(0., depth)};
}
} // namespace

bool irregular_celestial_shape(const std::string& id) {
    return id == "phobos" || id == "deimos" || id == "haumea";
}
const CelestialRadii& celestial_shape_samples(const std::string& id) { return profile(id).radius; }
double celestial_shape_extent(const std::string& id) { return profile(id).extent; }
double celestial_shape_radius(const std::string& id, double angle) {
    return std::isfinite(angle) ? sample(profile(id).radius, angle) : 1.;
}
double celestial_surface_gap(const std::string& id, const State& s) {
    const auto& b = require_celestial_body(id);
    const Vec2d relative = Vec2d{s.x,s.y} - celestial_ephemeris(id,s.t).position;
    if (!irregular_celestial_shape(id)) return relative.length() - b.radius_km;
    const double angle = std::atan2(relative.y,relative.x) - celestial_spin_angle(id,s.t);
    return relative.length() - b.radius_km*celestial_shape_radius(id,angle);
}
CelestialContact sweep_irregular_surface(const State& start, const State& end,
                                         const std::string& reference, double margin_km) {
    CelestialContact best;
    const double margin = std::max(0., margin_km);
    // Phobos extends beyond its Laplace SOI. Contact must also be tested
    // in Mars' frame without changing patched-conic gravity selection.
    if (reference == "mars" || reference == "phobos" || reference == "deimos") {
        consider("phobos",start,end,margin,best);
        consider("deimos",start,end,margin,best);
    } else if (reference == "haumea" || reference == "sun") {
        consider("haumea",start,end,margin,best);
    }
    return best;
}
}
