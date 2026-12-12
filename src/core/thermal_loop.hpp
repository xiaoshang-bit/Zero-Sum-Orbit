#pragma once
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace moonflight {
// The junction is massless: all energy remains in existing part/panel cells.
// Finite conductance and pump/heat-pipe capacity limit transport, while the
// surfaces themselves continue radiating according to their actual T^4.
struct ThermalLoopContact {
    double temperature_k=285,capacity_j_k=1,conductance_w_k=0;
    double limit_w=std::numeric_limits<double>::infinity(),heat_j=0;
};
inline double exchange_thermal_loop(std::vector<ThermalLoopContact>& contacts,double dt){
    double low=std::numeric_limits<double>::infinity(),high=-low;
    for(auto& c:contacts){c.heat_j=0;low=std::min(low,c.temperature_k);high=std::max(high,c.temperature_k);}
    if(contacts.empty())return 285;
    if(dt<=0||low==high)return low;
    auto leaving=[&](const ThermalLoopContact& c,double hub){
        const double g=std::max(0.,c.conductance_w_k),capacity=std::max(1e-9,c.capacity_j_k);
        const double effective=dt*g/(1+dt*g/capacity),limit=std::max(0.,c.limit_w)*dt;
        return std::clamp(effective*(c.temperature_k-hub),-limit,limit);
    };
    // Backward-Euler star network. The monotone scalar balance imposes
    // sum(Q)=0 without inventing a fluid reservoir or a heat sink at a rating.
    for(int i=0;i<64;++i){double hub=(low+high)*.5;if(hub==low||hub==high||high-low<=1e-12*std::max(1.,std::abs(hub)))break;double balance=0;for(const auto& c:contacts)balance+=leaving(c,hub);if(balance>0)low=hub;else high=hub;}
    const double hub=(low+high)*.5;
    double sum=0;
    for(auto& c:contacts){c.heat_j=-leaving(c,hub);sum+=c.heat_j;}
    // Remove only roundoff by reducing a transfer of the excess sign. This
    // cannot exceed a flow limit, heat a disconnected contact or move a node
    // beyond the original temperature envelope, even at extreme time steps.
    for(auto& c:contacts){if(sum>0&&c.heat_j>0){double correction=std::min(sum,c.heat_j);c.heat_j-=correction;sum-=correction;}else if(sum<0&&c.heat_j<0){double correction=std::max(sum,c.heat_j);c.heat_j-=correction;sum-=correction;}if(sum==0)break;}
    return hub;
}
}
