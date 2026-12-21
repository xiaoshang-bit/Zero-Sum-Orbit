#pragma once
#include "simulation.hpp"
namespace moonflight {
// Admit a 1000-part scene, including secondary breakups, without retiring the
// early sources merely to meet a performance target.
// Hot radionuclide and wet fuel inventories retain their existing protection.
inline constexpr std::size_t MAX_PHYSICAL_FRAGMENTS=16384;
inline constexpr std::size_t MAX_DEBRIS_RECORDS=32768;
// A synchronous emission-only batch. No caller may mutate debris or run
// physics/user callbacks until this guard ends; standalone emission remains
// self-contained. Nested batches for separate worlds restore the prior scope.
class DebrisEmissionBatch {
public:
    explicit DebrisEmissionBatch(Simulation&);
    ~DebrisEmissionBatch();
    DebrisEmissionBatch(const DebrisEmissionBatch&)=delete;
    DebrisEmissionBatch& operator=(const DebrisEmissionBatch&)=delete;
private:
    struct Index;
    std::unique_ptr<Index> index_;
    Index* previous_=nullptr;
    static thread_local Index* active_;
    friend void emit_destroyed_debris(Simulation&,Ship&,const Json&);
    friend void emit_destroyed_debris_bulk(Simulation&);
};
void emit_destroyed_debris(Simulation&,Ship&,const Json& before_mass);
// Complete a burst for all current ships at the same simulation instant.
// Geometry/mass preparation and ordered commit remain on the caller thread;
// independent shard construction can run in the simulation worker pool. No
// work survives this call and no inventory/ID mutation occurs on a worker.
void emit_destroyed_debris_bulk(Simulation&);
double debris_lifetime_s(const Json&);
bool debris_retains_inventory(const Simulation&,const Json&);
void advance_debris(Simulation&,double dt);
void collide_debris(Simulation&,const std::map<std::string,State>& before,double dt);
}
