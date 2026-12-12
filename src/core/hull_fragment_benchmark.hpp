#pragma once
#include "simulation.hpp"

namespace moonflight {
// Distinct protocol from the independent-body fragment benchmark: one actual
// connected 1000-part vessel (500 primarys + 500 vulnerable structural
// receivers), plus a safe observer. Normal resources and physics remain live.
void setup_hull_fragment_benchmark(Simulation&,const std::string& case_id);
// Arms the next positive-dt production systems callback. The callback first
// runs update_systems, damages all primarys at the current simulation time,
// and leaves emission/separation/recentering to the ordinary advance stages.
void schedule_hull_fragment_benchmark(Simulation&);
// Called after the substep's normal separation/statistics stages. Idempotent,
// metadata only; records an unavailable certificate if the caller is late.
void capture_hull_fragment_benchmark_birth(Simulation&);
Json hull_fragment_benchmark_summary(const Simulation&);
// Routed by the existing physical contact hook, after a positive real impulse.
void record_hull_fragment_benchmark_contact(Simulation&,const Json& piece,
    const Ship&,const Json& target,bool swept,double normal_impulse_ns,
    double dissipated_energy_j,bool target_was_destroyed);
}
