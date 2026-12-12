#pragma once
#include "orbit.hpp"

namespace moonflight {
struct KkvApproach {
    bool valid=false, reachable=false;
    double time_s=0, burn_dv_ms=0, miss_m=0, relative_speed_ms=0;
    Vec2d direction{};
};
// Forecasts consume measured target state. They neither authorize a launch
// nor apply a free velocity impulse. The simulation still slews and burns.
KkvApproach plan_kkv_approach(State craft,State observation,double available_dv_ms,
    double acceleration_ms2,double turn_rate,double time_left_s,double capture_radius_m,double turn_dv_per_rad=0.);
double kkv_estimated_hit_fraction(const KkvApproach&,double radius_m,double observation_age_s,double echo);
// Return acceleration (km/s²) for the normal flight integrator. Slewing and
// thrust both spend the projectile's actual remaining propellant.
Vec2d steer_kkv_intercept(Json& projectile,State& state,const State& observation,
                          const Json& weapon,bool terminal,double dt);
}
