#pragma once
#include "simulation.hpp"
namespace moonflight {
// A self-contained scenario: each fleet entry contains a real design and count.
// Construction is transactional; an invalid setup leaves the current flight intact.
struct CampaignOrbitRange {double minimum_km=0,default_km=0,maximum_km=0;};
// All selectable maps and altitude limits come from the current celestial
// registry. Stable body IDs are stored in scenarios, never UI item indices.
CampaignOrbitRange campaign_orbit_range(const std::string& body_id);
Json normalize_custom_campaign(const Catalog&,const Json&);
Json start_custom_campaign(Simulation&,const Json&);
}
