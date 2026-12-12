#pragma once
#include "simulation.hpp"

namespace moonflight {
// 100-target legacy case, or 500 primary targets + 500 vulnerable receivers,
// each an independent body, plus one surviving observer. All
// propellant, ammunition, thermal, collision and fragmentation rules are live.
void setup_fragment_benchmark(Simulation&,const std::string& case_id);
void trigger_fragment_benchmark(Simulation&);
Json fragment_benchmark_summary(const Simulation&);
// Called only after a real fragment/part solver contact with positive impulse.
void record_fragment_benchmark_contact(Simulation&,const Json& piece,const Ship&,
    const Json& target,bool swept,double normal_impulse_ns,double dissipated_energy_j,
    bool target_was_destroyed);
}
