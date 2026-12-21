#include "core/celestial_shape.hpp"
#include "core/celestial_system.hpp"
#include "core/navigation.hpp"
#include "core/orbit_map_coast.hpp"
#include "core/systems.hpp"
#include <iostream>
#include <stdexcept>

using namespace moonflight;
namespace {
void require(bool value, const std::string& message) {
    if (!value) throw std::runtime_error(message);
}

// Back-propagate a crossing from the moving satellite's center. Neither end
// of the first 20-second map interval is inside the satellite.
State approach(const std::string& id, bool trough = false) {
    const bool bound = id=="haumea";
    const double t = bound ? 300. : trough ? 100. : 7.;
    const auto& radii = celestial_shape_samples(id);
    const auto i = trough ? std::min_element(radii.begin(), radii.end())
                          : std::max_element(radii.begin(), radii.end());
    const double angle = celestial_spin_angle(id,t) + 2.*PI*(i-radii.begin())/radii.size();
    const auto center = body(id,t);
    // Some projected short axes exceed the catalog's volume-equivalent radius.
    const double radius = bound ? .95 : trough ? std::max(*i+.005,(1.+*i)*.5) : 0.;
    const auto offset = rotate({radius*center.r,0.},angle);
    const auto speed = rotate(bound ? Vec2d{-.4,.35} : Vec2d{-6.,.03},angle);
    const State target{center.x+offset.x,center.y+offset.y,center.vx+speed.x,center.vy+speed.y,0.,0.,t};
    return conic_state_at(target,0.,bound ? id : "mars");
}

void contact(const std::string& id, State end) {
    const auto center = body(id,end.t);
    require(std::abs(celestial_surface_gap(id,end)) < .001,id+" missed the rotating outline");
    require(std::hypot(end.x-center.x,end.y-center.y) > center.r,id+" ended on the mean circle");
}

void verify_moon(const std::string& id) {
    const auto start = approach(id);
    require(primary_body(start)=="mars",id+" start must use Mars gravity");
    require(celestial_surface_gap(id,start)>0. && celestial_surface_gap(id,conic_state_at(start,20.,"mars"))>0.,
            id+" must cross between samples");
    const auto leg = planned_map_coast(start,"mars",7680.);
    require(leg.path.impacted && !leg.exits_soi && !leg.path.closed && leg.end.t>0. && leg.end.t<7.,
            id+" first contact was skipped");
    contact(id,leg.end);
    const auto clear = planned_map_coast(approach(id,true),"mars",100.);
    require(!clear.path.impacted && std::abs(clear.end.t-100.)<1.e-5 && celestial_surface_gap(id,clear.end)>0.,
            id+" falsely collided above a depression");
    const auto center=body(id,clear.end.t);
    require(std::hypot(clear.end.x-center.x,clear.end.y-center.y)<center.r*celestial_shape_extent(id),
            id+" fixture did not pass inside the bounding circle");
}

void verify_burn(Catalog& catalog) {
    Simulation sim(&catalog);
    sim.reset(catalog.presets.at(0),false);
    sim.systems_step=update_systems;
    auto& ship = *sim.player();
    ship.state=approach("phobos");
    ship.frame="mars";
    sim.time=ship.state.t;
    const auto node=maneuver_add_node(sim,1.);
    maneuver_edit_node(sim,text(node,"id"),{{"prograde",1000.}});
    const auto preview=maneuver_burn_preview(sim,ship,maneuver_preview(sim,true));
    const auto& leg=preview.at("legs").at(0);
    require(text(leg,"reason")=="impact" && number(leg,"end")<7.,"Powered preview skipped Phobos");
    contact("phobos",state_from_json(leg.at("impact")));
}
}

int main(int argc,char** argv) {
    try {
        Catalog catalog;
        catalog.load(argc>1 ? argv[1] : "godot/data");
        verify_moon("phobos");
        verify_moon("deimos");
        const auto start = approach("haumea",true);
        const auto orbit = orbital_elements(start,"haumea");
        require(number(orbit,"e")<1. && number(orbit,"altitudeKm")>0. && number(orbit,"periapsisAltitudeKm")<0.,
                "Haumea fixture must cross the mean circle on a bound orbit");
        // Both equatorial semiaxes exceed the volume-equivalent radius.
        const auto pass = planned_map_coast(start,"haumea",300.);
        require(pass.path.impacted && pass.end.t>0. && pass.end.t<300.,"Haumea contact was missed");
        contact("haumea",pass.end);
        verify_burn(catalog);
        const auto earth = orbit_path(circular_state("earth",400.),32);
        require(earth.closed && !earth.impacted,"Ordinary Earth orbit changed");
        std::cout<<"Shape forecast passed\n";
        return 0;
    } catch(const std::exception& e) {
        std::cerr<<e.what()<<"\n";
        return 1;
    }
}
