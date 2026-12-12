#pragma once
#include "orbit.hpp"
#include <limits>
namespace moonflight {
// Reachable displacement from a straight coast under arbitrary legal control.
// Infinite delta-v denotes a ship whose fuel constraint is intentionally ignored.
inline double ballistic_maneuver_reach(double acceleration_km_s2,double delta_v_km_s,double seconds){
    if(!std::isfinite(acceleration_km_s2)||acceleration_km_s2<0||std::isnan(delta_v_km_s)||delta_v_km_s<0||!std::isfinite(seconds)||seconds<0)return INFINITY;
    if(seconds==0)return 0;
    return std::min(delta_v_km_s*seconds,.5*acceleration_km_s2*seconds*seconds);
}
inline double ballistic_relative_gravity_bound(const State& packet,Vec2d target_position,Vec2d target_velocity,double seconds,double maneuver_km,double epoch_padding_km=0){
    constexpr double fallback=.024;
    if(!std::isfinite(seconds)||seconds<0||!std::isfinite(maneuver_km)||maneuver_km<0)return fallback;
    const Vec2d position{packet.x,packet.y},velocity{packet.vx,packet.vy};
    // First prove a separation bound with the old exterior acceleration limit.
    // It encloses every possible target control direction, not just its current
    // AI steering command. An unsafe celestial clearance keeps the old bound.
    double separation=(position-target_position).length()+(velocity-target_velocity).length()*seconds+.5*fallback*seconds*seconds+maneuver_km+epoch_padding_km;
    separation=separation*(1+1e-12)+1e-9;
    constexpr double exterior_acceleration=MU_EARTH/(R_EARTH*R_EARTH)+MU_MOON/(R_MOON*R_MOON);
    constexpr double celestial_rate_squared=(MU_EARTH+MU_MOON)/(EARTH_MOON_DISTANCE*EARTH_MOON_DISTANCE*EARTH_MOON_DISTANCE);
    double gradient=0;
    for(const auto* id:{"earth","moon"}){
        const auto planet=body(id,packet.t);const Vec2d center{planet.x,planet.y},planet_velocity{planet.vx,planet.vy};
        const double center_acceleration=center.length()*celestial_rate_squared;
        const double radial_min=(position-center).length()-(velocity-planet_velocity).length()*seconds-.5*(exterior_acceleration+center_acceleration)*(1+1e-12)*seconds*seconds-separation;
        // Every point on the joining segment must remain outside this sphere.
        // There the largest eigenvalue of the point-mass gravity Jacobian is
        // 2*mu/r^3, so the mean-value bound covers relative gravitational motion.
        if(!std::isfinite(radial_min)||radial_min<=planet.r)return fallback;
        gradient+=2*planet.mu/(radial_min*radial_min*radial_min);
    }
    const double bound=gradient*separation*(1+1e-10)+1e-12;
    return std::isfinite(bound)?std::min(fallback,bound):fallback;
}
// A concave projected separation reaches its minimum at an interval endpoint.
// This certifies an entire departing path, rather than inflating its near start
// by the maximum maneuver that could only be reached at the horizon's end.
inline bool ballistic_projection_separated(Vec2d relative_position,Vec2d relative_velocity,double seconds,double acceleration_km_s2,double gravity_bound,double radius_km){
    const double distance=relative_position.length();
    const double loss=.5*(acceleration_km_s2+gravity_bound)*seconds*seconds;
    if(!std::isfinite(distance)||!std::isfinite(loss)||!std::isfinite(radius_km)||distance<=0||seconds<0||acceleration_km_s2<0||gravity_bound<0)return false;
    const double end=distance+relative_position.dot(relative_velocity)/distance*seconds-loss;
    const double tolerance=1e-9+1e-12*(distance+relative_velocity.length()*seconds+loss+std::abs(radius_km));
    return distance>radius_km+tolerance&&end>radius_km+tolerance;
}

}
