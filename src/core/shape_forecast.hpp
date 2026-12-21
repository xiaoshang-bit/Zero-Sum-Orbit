#pragma once
#include "celestial_shape.hpp"
#include "celestial_system.hpp"
#include <limits>

namespace moonflight {
// A map sample can span an entire moon. Sweep the same rotating contour as
// the flight simulation, refining the conic / powered arc only near contact.
class ShapeForecast {
    static constexpr double never = std::numeric_limits<double>::infinity();
    std::string reference_;
    double minimum_radius_ = 0., extra_acceleration_ = 0.;
    bool enabled_ = false;
public:
    explicit ShapeForecast(const std::string& reference, double periapsis = 0.,
                           double apoapsis = never, double max_thrust = 0.)
        : reference_(reference), extra_acceleration_(max_thrust) {
        const auto& focus = require_celestial_body(reference);
        minimum_radius_ = std::max(periapsis, focus.radius_km);
        if (irregular_celestial_shape(reference)) {
            const auto& radii = celestial_shape_samples(reference);
            minimum_radius_ = std::max(periapsis, focus.radius_km * *std::min_element(radii.begin(), radii.end()));
            enabled_ = periapsis <= focus.radius_km * celestial_shape_extent(reference);
        }
        double satellite_acceleration = 0.;
        for (const auto& id : celestial_children(reference)) {
            if (!irregular_celestial_shape(id)) continue;
            const auto& moon = require_celestial_body(id);
            const double extent = moon.radius_km * celestial_shape_extent(id);
            const double a = moon.orbit_radius_km, e = moon.eccentricity;
            if (apoapsis < a * (1.-e) - extent || periapsis > a * (1.+e) + extent) continue;
            enabled_ = true;
            const double frequency = 2.*PI / moon.orbit_period_s;
            satellite_acceleration = std::max(satellite_acceleration, a*frequency*frequency / ((1.-e)*(1.-e)));
        }
        extra_acceleration_ += satellite_acceleration;
    }

    const std::string& reference() const { return reference_; }

    template<class Sample>
    double first_impact(const State& a, const State& b, const Sample& at, int depth = 0) const {
        if (!enabled_ || b.t <= a.t) return never;
        // For bounded acceleration A, the chord error is at most A*dt^2/8.
        // A local lower bound avoids using the Sun's surface gravity at 40 AU.
        const auto focus = body(reference_, a.t);
        const double dt = b.t-a.t, distance = std::hypot(a.x-focus.x, a.y-focus.y);
        const double speed = std::hypot(a.vx-focus.vx, a.vy-focus.vy);
        const double speed_bound = std::sqrt(speed*speed + 2.*focus.mu/minimum_radius_) + extra_acceleration_*dt;
        const double r = std::max(minimum_radius_, distance-speed_bound*dt);
        const double error = (focus.mu/(r*r) + extra_acceleration_) * dt*dt/8.;
        const double mid = a.t + dt*.5;
        if (error <= .00005 || depth >= 40 || mid <= a.t || mid >= b.t) {
            const auto hit = sweep_irregular_surface(a,b,reference_);
            return hit.id.empty() ? never : a.t + hit.fraction*dt;
        }
        if (sweep_irregular_surface(a,b,reference_,1.5*error).id.empty()) return never;
        const auto m = at(mid);
        const double first = first_impact(a,m,at,depth+1);
        return std::isfinite(first) ? first : first_impact(m,b,at,depth+1);
    }
};
}
