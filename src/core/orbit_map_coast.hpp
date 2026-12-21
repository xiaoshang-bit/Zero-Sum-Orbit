#pragma once
#include "orbit.hpp"

namespace moonflight {
// A planned coast ends at the first impact, outward SOI crossing, next
// maneuver or completed revolution. The next patch uses inertial coordinates.
// Reuse the same focus and osculating elements throughout one sampled arc.
State sample_conic(State source,double time,const std::string& reference,
                    const Body& focus,const Json& elements);
struct MapCoast { OrbitPath path; State end; bool exits_soi=false; };
MapCoast planned_map_coast(State start,const std::string& reference,double stop);
State planned_coast_state_at(State start,double time);
}
