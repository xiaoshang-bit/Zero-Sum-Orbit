#pragma once
#include "core/systems.hpp"
#include "core/tracking.hpp"
#include <limits>
#include <map>
#include <set>

namespace godot {
inline bool current_optical_ship_measurement(const moonflight::Json& contact,double now){
    using namespace moonflight;
    const auto kind=text(contact,"kind");
    if((kind!="ship"&&kind!="debris")||flag(contact,"friendly")||flag(contact,"passiveOnly")||flag(contact,"stale")||flag(contact,"warningOnly"))return false;
    auto state=contact.find("state");
    if(state==contact.end()||!state->is_object())return false;
    const double nan=std::numeric_limits<double>::quiet_NaN();
    const double age=now-number(*state,"t",nan);
    return age>=-1e-6&&age<=2.&&std::isfinite(number(*state,"x",nan))&&std::isfinite(number(*state,"y",nan));
}

// A flight draw may use current measurements for a resolved hull. Optical
// flashes and flying rounds are local pixels only and create no sensor track.
class FlightOpticalScene {
    const moonflight::Simulation& sim;
    const moonflight::Ship& player;
    moonflight::Vec2d eye;
    mutable bool measured_ready=false;
    mutable moonflight::Json contact_list;
    mutable std::set<std::string,std::less<>> measured;
    mutable std::map<std::string_view,bool,std::less<>> evaluated;
    void prepare_measurements() const{
        if(measured_ready)return;
        for(const auto& contact:contacts())if(current_optical_ship_measurement(contact,sim.time))measured.insert(moonflight::text(contact,"id"));
        measured_ready=true;
    }
public:
    FlightOpticalScene(const moonflight::Simulation& simulation,const moonflight::Ship& observer,moonflight::Vec2d eye_position)
        :sim(simulation),player(observer),eye(eye_position){}
    // Scoped to this observer and draw only. Never reuse a previous sweep.
    const moonflight::Json& contacts() const{
        if(contact_list.is_null())contact_list=moonflight::known_contacts(sim,player.id);
        return contact_list;
    }
    bool line_visible(moonflight::Vec2d at) const{return moonflight::line_of_sight(eye,at,sim.time);}
    bool visible_fragment(const moonflight::Json& piece,moonflight::Vec2d at) const{
        using namespace moonflight;
        if(!std::isfinite(at.x)||!std::isfinite(at.y))return false;
        const auto owner_id=text(piece,"ownerId");const auto* owner=sim.ship(owner_id);
        const auto origin=text(piece,"ownerFaction",owner?text(owner->runtime,"orbitalDebrisOriginFaction",owner->faction):std::string());
        const bool fleet_observer=player.faction!="neutral"&&!is_orbital_debris(player);
        // Destruction removes the parent's hull, not its surviving nearby
        // material. Affiliation alone never supplies remote optical truth.
        bool visible=fleet_observer&&origin==player.faction&&(at-eye).length()<=2.;
        if(!visible){prepare_measurements();visible=(!owner_id.empty()&&measured.count(owner_id)>0)||measured.count(text(piece,"id"))>0;}
        return visible&&line_visible(at);
    }
    bool visible_hull(const moonflight::Ship& ship) const{
        using namespace moonflight;
        if(ship.crashed)return false;
        auto result=evaluated.find(ship.id);if(result!=evaluated.end())return result->second;
        const Vec2d at{ship.state.x,ship.state.y};
        const bool fleet_observer=player.faction!="neutral"&&!is_orbital_debris(player);
        bool visible=ship.id==player.id||(fleet_observer&&!is_orbital_debris(ship)&&ship.faction==player.faction);
        if(!visible&&fleet_observer&&is_orbital_debris(ship)&&text(ship.runtime,"orbitalDebrisOriginFaction")==player.faction&&(at-eye).length()<=2.)visible=true;
        if(!visible){
            prepare_measurements();
            visible=measured.count(ship.id)>0;
        }
        visible=visible&&line_visible(at);
        evaluated.emplace(ship.id,visible);return visible;
    }
};
}
