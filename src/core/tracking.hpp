#pragma once
#include "simulation.hpp"
namespace moonflight {
std::string canonical_target_key(const std::string& key);
Json update_sensor_tracks(Simulation&,Ship&,Json detections);
// All presentation/navigation queries cross this boundary: foreign truth states,
// hulls, equipment and condition never cross it.
Json known_contacts(const Simulation&,const std::string& observer_id="");
// Offline sensors revoke enemy observations immediately, even while paused.
// Friendly telemetry and celestial ephemerides remain independent.
bool radar_observations_available(const Ship&);
void invalidate_sensor_tracks(Simulation&,Ship&);
// Display-only fits retain their last measured orbit after designation changes
// or contact loss. They never make an unobserved target available to guidance.
Json known_orbit_contacts(const Simulation&,const std::string& observer_id="");
Json known_contact(const Simulation&,const std::string& key,const std::string& observer_id="");
bool target_orbit_available(const Simulation&,const std::string& key,const std::string& observer_id="");
}
