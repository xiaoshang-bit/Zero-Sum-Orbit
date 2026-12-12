#pragma once
#include "common.hpp"

namespace moonflight {
struct CelestialColor {double r=.7,g=.7,b=.7;};
struct CelestialBody {
    std::string id,name,parent,system,galaxy_id,system_id,data_source;
    double radius_km=0,mu=0;
    // Parent-relative coplanar Kepler ellipse. phase0 is mean anomaly at epoch.
    double orbit_radius_km=0,orbit_period_s=0,phase0=0,spin_period_s=0;
    CelestialColor color{};
    bool primary=false;
    double soi_radius_km=0;
    double eccentricity=0,argument_periapsis=0,epoch_s=0,orbit_direction=1;
    // Kept in the catalog even though the current map is a 2-D top-down
    // projection. Future 3-D/tilted-orbit views can consume these values
    // without changing the package schema.
    double inclination_rad=0,ascending_node_rad=0;
    double atmosphere_km=0,minimum_orbit_altitude_km=0,default_orbit_altitude_km=0;
    bool map_selectable=true,campaign_enabled=true;
    size_t depth=0;
    // Reserved future renderer/material binding. The outline map ignores it.
    std::string material_id;
    std::string material_profile_id;
    std::string surface_texture_id,night_texture_id,cloud_texture_id,ring_texture_id;
    double atmosphere_strength=0;
    CelestialColor base_color{.5,.52,.56}, atmosphere_color{.54,.72,.96};
};
struct CelestialEphemeris {Vec2d position,velocity;};

// All positions/velocities share one inertial root frame, km and km/s.
// Loading is an idle-world transaction. References expire on successful load;
// revision changes only on commit, and all ephemeris caches notice that revision.
Json default_celestial_catalog();
const Json& celestial_catalog_document();
uint64_t celestial_catalog_revision();
void load_celestial_catalog(const Json& document);
void load_celestial_catalog_documents(const Json& base,const std::vector<Json>& extensions);
void load_celestial_catalog_file(const std::string& path);
size_t load_celestial_catalog_directory(const std::string& path);
std::string celestial_root_id();
std::string celestial_default_system();

const std::vector<CelestialBody>& celestial_bodies();
const CelestialBody* celestial_body(const std::string& id);
const CelestialBody& require_celestial_body(const std::string& id);
bool celestial_known(const std::string& id);
std::string celestial_name(const std::string& id);
CelestialColor celestial_color(const std::string& id);
std::vector<std::string> celestial_children(const std::string& parent);
std::vector<std::string> celestial_map_bodies();
std::vector<std::string> celestial_campaign_bodies();
CelestialEphemeris celestial_ephemeris(const std::string& id,double t);
CelestialEphemeris celestial_relative_ephemeris(const std::string& id,double t);
CelestialEphemeris celestial_relative_ephemeris(const std::string& id,const std::string& reference,double t);
std::vector<Vec2d> celestial_orbit_points(const std::string& id,int samples=192);
double celestial_soi_radius(const std::string& id);
std::string soi_body(double x,double y,double t);
std::vector<std::string> soi_chain(const std::string& id);

struct TransferPlan {
    std::string from,to;
    double departure_s=0,dv1_ms=0,dv2_ms=0,time_of_flight_s=0,phase_angle_rad=0,r1_km=0,r2_km=0;
    bool valid=false,approximation=false;
    std::string reason;
};
// Same-parent Hohmann estimate, including inward transfer. Elliptical catalog
// orbits are explicitly marked as mean-circular estimates, never exact guidance.
TransferPlan hohmann_transfer(const std::string& from,const std::string& to,double t);
struct FrameOrigin {Vec2d position,velocity;};
bool celestial_frame_known(const std::string& id);
FrameOrigin celestial_frame_origin(const std::string& id,double t);
std::string celestial_frame_parent(const std::string& id);
struct LambertTransfer {
    bool valid=false;
    Vec2d injection_velocity,arrival_velocity;
    double time_of_flight_s=0;
    std::string reason;
};
LambertTransfer solve_lambert_transfer(Vec2d departure,Vec2d arrival,double mu,double tof_s,bool prograde=true);
LambertTransfer lambert_transfer(const std::string& from,const std::string& to,double t,double tof_s);
std::vector<std::string> celestial_system_primaries();
void set_active_celestial_system(const std::string& primary);
std::string active_celestial_system();
const std::vector<std::string>& active_celestial_bodies();
Vec2d earth_heliocentric(double t);
}
