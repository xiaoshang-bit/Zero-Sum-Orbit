#pragma once
#include "common.hpp"
namespace moonflight {
constexpr double MU_EARTH=398600.435507,MU_MOON=4902.800118,R_EARTH=6371,R_MOON=1737.4,EARTH_MOON_DISTANCE=384400,ATMOSPHERE_KM=100;
struct State {double x=0,y=0,vx=0,vy=0,theta=0,omega=0,t=0;};
struct Body {double x=0,y=0,vx=0,vy=0,mu=0,r=0;};
Body body(const std::string& id,double t);
State circular_state(const std::string& body_id="earth",double altitude_km=400,double phase=0);
// Osculating conic for map presentation. Root-frame axes are anchored to
// the primary body's current position; timestamps retain maneuver flight time.
struct OrbitPath {std::vector<State> points;std::string reference;bool closed=false,impacted=false;State impact;};
State conic_state_at(State state,double absolute_time);
State conic_state_at(State state,double absolute_time,const std::string& reference);
OrbitPath orbit_path(State state,int samples=384,double maximum_seconds=604800);
// SOI selection chooses the primary for patched two-body dynamics. States
// and events remain continuous in the common inertial root frame.
double lunar_soi_radius();
// Optional burns contain absolute `time` and root-inertial `dvx`/`dvy` in km/s.
// Forecast sampling and adaptive integration have separate, bounded budgets.
Json lunar_approach(State state,double horizon_s=604800,int point_budget=640,const Json& burns=Json::array());
Vec2d gravity(double x,double y,double t);
// Patched-conic reference selection API. Gravity uses one SOI-selected
// primary at a time. Orbital integration uses its moving local origin, then
// returns root-inertial states; selecting another frame never relocates a ship.
void set_gravity_frame(const std::string& frame);
std::string gravity_frame();
State rk4(State s,double h,Vec2d acceleration={});
State rk4_thrust(State s,double h,const std::function<Vec2d(double)>& acceleration);
Json orbital_elements(State s,const std::string& body_id="earth");
Json state_to_json(State s);
State state_from_json(const Json& j);
// Adaptive local integration step. curvatureFactor=.006 preserves legacy precision;
// high-warp idle coast may opt into a larger bounded factor while still
// integrating every resource/collision pass.
double safe_step(State s,double cap=20,double curvatureFactor=.006);
std::string primary_body(State s);
bool segment_occluded(Vec2d a,Vec2d b,double t);
double sunlight_visibility(Vec2d position,double t);
}

