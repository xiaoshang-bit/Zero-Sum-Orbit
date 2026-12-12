#pragma once
#include "catalog.hpp"
namespace moonflight {
// Presentation reads the same definitions and recorded loads as the simulation.
// Before the first resource sample, an actual request returns an explicitly
// marked design envelope (requestedActual=true, actual/telemetryReady=false).
// Design RCS heat bounds independent installed nozzles. Solar exposure bounds
// are separate environment data; actual recorded heat already includes sunlight.
Json demand_budget(const Catalog&,const Json& parts,bool actual=false,double generation_w=-1);
Json exhaust_outlet(const Catalog&,const Json& part,int nozzle_index=-1);
// A main engine may have several physical chambers. Fractions partition its
// existing total thrust/flow; this presentation API does not run the engine.
Json main_engine_exhaust_outlets(const Catalog&,const Json& part);
Json exhaust_appearance(const std::string& fuel,double throttle,double pressure_pa,double radius_m,bool main=true);
}
