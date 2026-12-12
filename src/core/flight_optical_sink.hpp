#pragma once
#include "orbit.hpp"

namespace moonflight {
class Simulation;

// Installed only for the local flight canvas during a physics tick. Tests,
// saved games, targeting and simulations without a viewport do not subscribe.
struct FlightOpticalSink {
    virtual void round_segment(const Json& round,const State& start,const State& end)=0;
    virtual void contact(const Json& event)=0;
    virtual ~FlightOpticalSink()=default;
};
class FlightOpticalSubscription {
    inline static thread_local const Simulation* current_world=nullptr;
    inline static thread_local FlightOpticalSink* current_sink=nullptr;
    inline static thread_local bool current_read_only_world=false;
    const Simulation* previous_world;
    FlightOpticalSink* previous_sink;
    bool previous_read_only_world;
public:
    // Only audited sinks that never write into this Simulation may opt in.
    // Existing two-argument subscriptions remain unrestricted callbacks.
    FlightOpticalSubscription(const Simulation* world,FlightOpticalSink* sink,bool read_only_world=false)
        :previous_world(current_world),previous_sink(current_sink),previous_read_only_world(current_read_only_world){current_world=world;current_sink=sink;current_read_only_world=read_only_world;}
    ~FlightOpticalSubscription(){current_world=previous_world;current_sink=previous_sink;current_read_only_world=previous_read_only_world;}
    FlightOpticalSubscription(const FlightOpticalSubscription&)=delete;
    static FlightOpticalSink* for_world(const Simulation& world){return current_world==&world?current_sink:nullptr;}
    static bool continuation_cache_allowed(const Simulation& world){return current_world!=&world||!current_sink||current_read_only_world;}
};
}
