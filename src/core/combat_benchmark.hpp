#pragma once
#include "simulation.hpp"
namespace moonflight {
// Deterministic, live one-friendly vs one-enemy validation scenes. No weapon,
// damage, collision, thermal, ammunition or power rules are overridden.
Json combat_benchmark_cases(const Catalog& catalog);
Json combat_benchmark_blueprint(const Catalog& catalog,const std::string& case_id,const std::string& id_prefix="p-bench");
// Starts an unpaused x1 world with realtimeBudget=false. Explicit stress cases
// use public radar/fire commands; production-AI cases use the normal friendly
// proxy and military enemy controllers without benchmark weapon commands.
// Fleet scale is explicitly 1 to 10 per side; the default workload is 1v1.
void setup_combat_benchmark(Simulation& simulation,const std::string& case_id,uint32_t seed=0x5b5e2026u,int ships_per_side=1);
// Attach telemetry to an already loaded, paused, pristine production world.
// Does not construct ships, issue orders, refill resources, or advance time.
// The caller owns the measurement epoch and unpauses only after this returns.
void begin_private_fleet_measurement(Simulation&,const Json& audited_request);
void combat_benchmark_step(Simulation& simulation,double simulation_seconds);
Json combat_benchmark_summary(const Simulation& simulation);
// Optional exact source events, called only at real successful weapon actions.
// Call sites guard on combatBenchmark so ordinary play never builds telemetry.
void combat_benchmark_record_event(Simulation& simulation,const char* type,const Json& event);
}
