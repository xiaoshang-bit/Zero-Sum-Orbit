#include "separation_selftest.hpp"
#include "separation_group.hpp"
#include "simulation.hpp"
#include <set>
#include <stdexcept>

namespace moonflight {
namespace {
const Ship* owner(const Simulation& sim,const std::string& id){
    for(const auto& body:sim.ships)for(const auto& part:body.parts)if(text(part,"id")==id)return &body;
    return nullptr;
}
Vec2d center(const Ship& body){const auto& com=body.stats.at("com");return {number(com,"x"),number(com,"y")};}
bool refused(Simulation& sim,const std::string& id,const std::string& mount="p-ring"){
    auto before=sim.save();
    try{sim.split_ship(id,mount);}
    catch(const std::invalid_argument&){
        auto after=sim.save();
        // The wall clock can tick between saves without a simulation step.
        before.erase("savedAt");after.erase("savedAt");
        return after==before;
    }
    return false;
}
}
Json separation_self_test(Catalog& catalog){
    int checks=0,variants=0;
    auto check=[&](bool ok,const char* reason){
        ++checks;if(!ok)throw std::runtime_error(std::string("Stage separation: ")+reason);
    };
    auto design=[&](const std::string& type,double angle,const std::string& root){
        auto ring=catalog.default_part(type,"p-ring");
        ring["angle"]=angle;
        const bool radial=text(catalog.definition(ring),"separationMode")=="radial";
        const double distance=number(catalog.definition(ring),radial?"height":"width")*.5+.05;
        const Vec2d arm=rotate(radial?Vec2d{.10,distance}:Vec2d{distance,.10},angle);
        auto aft=catalog.default_part("probe-1u","p-aft",-arm.x,-arm.y);
        auto fore=catalog.default_part("probe-1u","p-fore",arm.x,arm.y);
        return Json{{"name","Separation fixture"},{"rootId",root},{"parts",Json::array({aft,ring,fore})}};
    };
    for(bool radial:{false,true})for(const auto* size:{"s","m","l","pinch","titan","bronto"}){
        const std::string type=std::string(radial?"structural-radial-":"structural-decoupler-")+size;
        const auto angle=(variants%4)*PI/2;
        const std::string root=variants%3==0?"p-ring":variants%3==1?"p-fore":"p-aft";
        ++variants;
        Simulation sim(&catalog);sim.reset(design(type,angle,root),false);
        check(sim.ships.size()==1&&sim.player()->connections.size()==2,"connected three-part fixture");
        auto& original=*sim.player();
        original.state.theta=.37;original.state.omega=.022;
        original.runtime["commandThrottle"]=1.;original.runtime["lastEngineJets"]=Json::array({1});
        sim.engine_latched=sim.executing=true;sim.input_turn=.5;
        const auto state=original.state;
        const auto com=center(original);
        const auto local=rotate(radial?Vec2d{0,1}:Vec2d{1,0},angle);
        const auto axis=rotate(local,state.theta);
        const auto full=catalog.definition(original.parts.at(1));
        const char* dimension=radial?"height":"width";
        check(text(full,"separationMode")== (radial?"radial":"axial"),"release mode");
        const auto health=number(full,"hp")*.7;
        original.parts[1]["health"]=health;
        const double mass=number(original.stats,"massKg");
        const double angular=number(original.stats,"inertiaKgM2")*state.omega;
        sim.split_ship(sim.player_id,"p-ring");
        auto aft=owner(sim,"p-aft"),fore=owner(sim,"p-fore"),ring=owner(sim,"p-ring");
        check(sim.ships.size()==2&&aft&&fore&&ring==aft&&aft!=fore&&aft->parts.size()==2&&fore->parts.size()==2,
              "one mounted half per section and no free ring");
        check(sim.player()==(root=="p-fore"?fore:aft)&&!is_orbital_debris(*sim.player()),"player follows command section");
        check(!sim.executing&&!sim.engine_latched&&sim.throttle==0&&sim.input_turn==0,"manual input released");
        double kg=0.,moment=0.;Vec2d momentum;
        std::set<std::string> ids;
        std::string positive_id;
        for(const auto& hull:sim.ships){
            check(number(hull.runtime,"commandThrottle")==0.&&hull.runtime.at("lastEngineJets").empty(),"engines idle");
            check(owner(sim,hull.id)==&hull&&owner(sim,text(hull.blueprint,"rootId"))==&hull,"body identity");
            for(const auto& part:hull.parts){
                check(ids.insert(text(part,"id")).second,"unique part ID");
                if(text(part,"typeId")!=type)continue;
                const int sign=&hull==aft?-1:1;
                const auto& def=catalog.definition(part);
                const Vec2d delta{number(part,"x"),number(part,"y")};
                check(flag(part,"separationSpent")&&number(part,"separationHalf")==sign&&
                      number(part,"separationTimeS",-1)==sim.time,"half signed, spent and timed");
                check((delta-local*(sign*number(full,dimension)*.25)).length()<1e-9,"mid-plane cut without moving end plate");
                check(number(def,dimension)==.5*number(full,dimension)&&number(def,"dryMassKg")==.5*number(full,"dryMassKg"),
                      "physical half length and mass");
                check(std::abs(number(part,"health")-.5*health)<1e-9,"damage shared between halves");
                if(sign>0)positive_id=text(part,"id");
            }
            const double m=number(hull.stats,"massKg");
            const auto delta=rotate(center(hull)-com,state.theta);
            const Vec2d observed{(hull.state.x-state.x)*1000,(hull.state.y-state.y)*1000};
            const Vec2d relative{(hull.state.vx-state.vx)*1000,(hull.state.vy-state.vy)*1000};
            check((observed-delta).length()<.00025&&hull.state.theta==state.theta,"part poses preserved");
            kg+=m;momentum=momentum+relative*m;
            moment+=number(hull.stats,"inertiaKgM2")*hull.state.omega+m*(delta.x*relative.y-delta.y*relative.x);
        }
        check(ids.size()==4&&std::abs(kg-mass)<1e-7,"mass and all parts preserved");
        check(!positive_id.empty()&&positive_id.front()=='p'&&positive_id.size()<=40&&positive_id!="p-ring","new half id");
        check(momentum.length()<1e-8*mass&&std::abs(moment-angular)<1e-8*std::max(1.,std::abs(angular)),"linear and angular momentum");
        auto relative_speed=[&](const Ship& a,const Ship& b){
            auto r=rotate(center(b)-center(a),state.theta);
            return Vec2d{(b.state.vx-a.state.vx)*1000+r.y*a.state.omega,
                         (b.state.vy-a.state.vy)*1000-r.x*a.state.omega}.dot(axis);
        };
        check(std::abs(relative_speed(*ring,*fore)-.5)<1e-8,"positive release follows rotated axis");
        check(refused(sim,ring->id)&&refused(sim,fore->id,positive_id),"neither half can fire twice");
        if(std::string(size)=="s"){
            Simulation loaded(&catalog);loaded.restore(sim.save());
            const auto* used=owner(loaded,"p-ring");
            const auto* other=owner(loaded,positive_id);
            check(used&&other&&used!=other&&refused(loaded,used->id)&&refused(loaded,other->id,positive_id)&&
                  loaded.player_id==sim.player_id,"spent state and control survive restore");
            for(const auto& hull:loaded.ships)for(const auto& part:hull.parts)if(text(part,"typeId")==type)
                check(flag(part,"separationSpent")&&number(part,"separationHalf")==(&hull==used?-1:1),"saved signed halves");
            loaded.advance_local_vacuum(.04);
            check(loaded.ships.size()==sim.ships.size()&&loaded.debris.empty(),"no immediate collisions or extra split");
        }
    }
    // Disconnected branches on one face remain joined by the half-plate.
    // An unrelated ship already owns the first generated identifier.
    {
        auto mount=catalog.default_part("structural-decoupler-s","p-ring");
        const double arm=number(catalog.definition(mount),"width")*.5+.05;
        auto parts=Json::array({mount,catalog.default_part("probe-1u","p-split-1",4.,0.)});
        int serial=0;
        for(int side:{-1,1})for(int slot:{-1,1})
            parts.push_back(catalog.default_part("probe-1u","p-branch-"+std::to_string(++serial),side*arm,slot*.3));
        Simulation sim(&catalog);sim.reset({{"rootId","p-branch-1"},{"parts",parts}},false);
        check(sim.ships.size()==2,"two-sided branched fixture and unrelated ship");
        sim.split_ship(sim.player_id,"p-ring");
        const auto* aft=owner(sim,"p-branch-1");const auto* fore=owner(sim,"p-branch-3");
        check(sim.ships.size()==3&&aft&&fore&&aft!=fore&&aft==owner(sim,"p-branch-2")&&fore==owner(sim,"p-branch-4")&&
              aft->parts.size()==3&&fore->parts.size()==3,"half-plates keep all branches and no loose ring");
        for(const auto& p:fore->parts)check(text(p,"id")!="p-split-1","new half id unique across fleet");
    }
    // A physical bridge of probes runs around the outside of the S ring.
    {
        const auto* type="structural-decoupler-s";
        auto fixture=design(type,0.,"p-aft");
        auto& parts=fixture["parts"];
        parts[0]["y"]=0.;parts[2]["y"]=0.;
        int serial=0;
        auto add=[&](double x,double y){parts.push_back(catalog.default_part("probe-1u","p-bridge-"+std::to_string(++serial),x,y));};
        for(int i=1;i<=9;++i){add(-.2,i*.1);add(.2,i*.1);}
        for(int i=-1;i<=1;++i)add(i*.1,.9);
        Simulation sim(&catalog);sim.reset(fixture,false);
        check(sim.ships.size()==1&&refused(sim,sim.player_id),"bypass refused atomically");
        fixture=design(type,0.,"p-aft");fixture["parts"].erase(2);
        sim.reset(fixture,false);
        check(refused(sim,sim.player_id),"missing terminal refused atomically");
    }
    int radial_variants=0;
    for(const auto* size:{"s","m","l","pinch","titan","bronto"}){
        const std::string type=std::string("structural-radial-")+size;
        ++radial_variants;
        for(int quarter=0;quarter<4;++quarter)for(bool mirror:{false,true}){
            auto mount=catalog.default_part(type,"p-ring");
            const double angle=quarter*PI/2;
            mount["angle"]=angle;mount["mirrored"]=mirror;
            const auto normal=rotate({0,mirror?-1.:1.},angle);
            const auto arm=normal*(number(catalog.definition(mount),"height")*.5+.05);
            const auto base=catalog.default_part("probe-1u","p-base",-arm.x,-arm.y);
            const auto pod=catalog.default_part("probe-1u","p-pod",arm.x,arm.y);
            Simulation sim(&catalog);
            sim.reset({{"rootId","p-base"},{"parts",Json::array({base,mount,pod})}},false);
            check(sim.ships.size()==1&&sim.player()->connections.size()==2,"two seated radial plates");
            sim.player()->state.theta=.53;
            sim.split_ship(sim.player_id,"p-ring");
            auto core=owner(sim,"p-base"),outboard=owner(sim,"p-pod");
            check(sim.ships.size()==2&&core&&outboard&&core!=outboard&&core==sim.player()&&
                  core==owner(sim,"p-ring"),"radial foot remains on mother ship");
            const Vec2d relative{(outboard->state.vx-core->state.vx)*1000,(outboard->state.vy-core->state.vy)*1000};
            check((relative-rotate(normal,.53)*.5).length()<1e-8,"radial mirrored local Y then rotation");
        }
    }
    // Two independent full tanks mount directly to the sides of a crew cabin.
    // Release the first, reload and then release the opposite mirrored mount.
    {
        auto cabin=catalog.default_part("crew-cabin","p-cabin");
        const double deck=number(catalog.definition(cabin),"height")*.5;
        auto parts=Json::array({cabin});
        for(int side:{1,-1}){
            auto mount=catalog.default_part("structural-radial-m",side>0?"p-ring":"p-other");
            const double height=number(catalog.definition(mount),"height");
            mount["y"]=side*(deck+.5*height);mount["mirrored"]=side<0;
            auto tank=catalog.default_part("tank-medium",side>0?"p-right":"p-left");
            tank["y"]=side*(deck+height+.5*number(catalog.definition(tank),"height"));
            parts.push_back(mount);parts.push_back(tank);
        }
        Simulation sim(&catalog);sim.reset({{"parts",parts},{"rootId","p-cabin"}},false);
        check(sim.ships.size()==1&&sim.player()->connections.size()==4,"cabin with two parallel side tanks");
        const double fuel=number(sim.player()->stats,"fuelKg");
        sim.split_ship(sim.player_id,"p-ring");
        check(sim.ships.size()==2&&owner(sim,"p-left")==sim.player()&&owner(sim,"p-right")!=sim.player(),
              "one side release leaves opposite tank attached");
        Simulation loaded(&catalog);loaded.restore(sim.save());
        check(refused(loaded,loaded.player_id),"spent radial mount persists");
        loaded.split_ship(loaded.player_id,"p-other");
        const auto* left=owner(loaded,"p-left");const auto* right=owner(loaded,"p-right");
        check(loaded.ships.size()==3&&left&&right&&left!=right&&loaded.player()==owner(loaded,"p-cabin")&&
              loaded.player()==owner(loaded,"p-ring")&&loaded.player()==owner(loaded,"p-other"),"both feet retained");
        check(fuel>0&&std::abs(number(left->stats,"fuelKg")+number(right->stats,"fuelKg")-fuel)<1e-7,
              "fuel retained in detached tanks");
    }
    // The cabin's shoulder extends past the mounting plane outside the foot.
    // Seat the inner edge against the 60-degree point of its rounded end.
    {
        auto cabin=catalog.default_part("crew-cabin","p-cabin");
        const auto& def=catalog.definition(cabin);
        const double w=number(def,"width"),h=number(def,"height"),cap=std::min(w*.22,h*.35);
        auto mount=catalog.default_part("structural-radial-s","p-ring");
        const double height=number(catalog.definition(mount),"height");
        const double x=(w-cap+number(catalog.definition(mount),"width"))*.5,y=h*.5*std::sin(PI/3);
        mount["x"]=x;mount["y"]=y+.5*height;
        auto pod=catalog.default_part("probe-1u","p-pod",x,y+height+.05);
        Simulation sim(&catalog);
        sim.reset({{"rootId","p-cabin"},{"parts",Json::array({cabin,mount,pod})}},false);
        check(sim.ships.size()==1,"radial foot seated over rounded shoulder");
        sim.split_ship(sim.player_id,"p-ring");
        check(sim.ships.size()==2&&owner(sim,"p-ring")==sim.player(),"off-foot protrusion does not block release");
    }
    {
        auto mount=catalog.default_part("structural-radial-m","p-ring");
        auto parts=Json::array({mount});
        const double arm=number(catalog.definition(mount),"height")*.5+.05;
        int serial=0;
        auto add=[&](double x,double y){parts.push_back(catalog.default_part("probe-1u","p-link-"+std::to_string(++serial),x,y));};
        // Route a bridge around one end of the foot, clear of its side wall.
        for(int side:{-1,1})for(int i=0;i<=14;++i)add(i*.1,side*arm);
        for(int i=1;i<7;++i)add(1.4,-arm+i*.1);
        Simulation sim(&catalog);sim.reset({{"rootId","p-link-1"},{"parts",parts}},false);
        check(sim.ships.size()==1&&refused(sim,sim.player_id),"radial bypass refused without consuming mount");
    }
    const int before_bank=checks;
    // Three standard L collars on a giant truss. A reversed mounting retains
    // its own negative half on the opposite side of the ship.
    for(double spacing:{6.,8.}){
        const double span=number(catalog.parts.at("structural-giant-titan"),"width");
        const double gap=number(catalog.parts.at("structural-decoupler-l"),"width");
        auto parts=Json::array({
            catalog.default_part("structural-giant-titan","p-trunk",-(span+gap)*.5,0.),
            catalog.default_part("structural-giant-titan","p-load",(span+gap)*.5,0.),
            catalog.default_part("structural-decoupler-l","p-ring",0.,0.),
            catalog.default_part("structural-decoupler-l","p-lower",0.,-spacing),
            catalog.default_part("structural-decoupler-l","p-upper",0.,spacing),
            catalog.default_part("probe-1u","p-control",-span-gap*.5-.05,0.)
        });
        parts[4]["angle"]=PI;
        Simulation sim(&catalog);sim.reset({{"rootId","p-control"},{"parts",parts}},false);
        check(sim.ships.size()==1&&separation_group_size(catalog,*sim.player(),"p-ring")==3&&
              separation_group_size(catalog,*sim.player(),"p-upper")==3,"select any parallel collar");
        const auto mass=number(sim.player()->stats,"massKg");
        const auto state=sim.player()->state;
        sim.split_ship(sim.player_id,spacing==6.?"p-upper":"p-ring");
        auto core=owner(sim,"p-trunk"),load=owner(sim,"p-load");
        check(sim.ships.size()==2&&core&&load&&core!=load&&core==sim.player()&&
              core==owner(sim,"p-ring")&&core==owner(sim,"p-lower")&&load==owner(sim,"p-upper"),
              "parallel release preserves controller and local signs");
        std::set<std::string> ids;
        Vec2d momentum;
        for(const auto& hull:sim.ships){
            int halves=0;
            for(const auto& part:hull.parts){
                check(ids.insert(text(part,"id")).second,"unique parallel half ids");
                if(!part.contains("separationHalf"))continue;
                ++halves;
                check(flag(part,"separationSpent")&&std::abs(number(part,"x")-(&hull==core?-gap:gap)*.25)<1e-8,
                      "parallel halves retained on each face");
            }
            check(halves==3,"one half of every collar per hull");
            momentum=momentum+Vec2d{hull.state.vx-state.vx,hull.state.vy-state.vy}*number(hull.stats,"massKg");
        }
        check(ids.size()==9&&momentum.length()<1e-10*mass&&
              std::abs(number(core->stats,"massKg")+number(load->stats,"massKg")-mass)<1e-7,
              "no multiplied impulse or mass loss");
        Simulation restored(&catalog);restored.restore(sim.save());
        check(restored.ships.size()==2&&refused(restored,restored.player_id)&&
              !separation_group_size(catalog,*restored.player(),"p-ring"),"parallel split round trip");
    }
    // Same plane and same parent. Only a shared payload makes a bank.
    for(bool shared:{false,true}){
        auto parts=Json::array({
            catalog.default_part("crew-cabin","p-cabin",0.,0.),
            catalog.default_part("structural-radial-s","p-ring",-.70,1.78),
            catalog.default_part("structural-radial-s","p-other",.70,1.78)
        });
        if(shared){
            parts.push_back(catalog.default_part("crew-cabin","p-twin",0.,3.56));
            parts[2]["mirrored"]=true;
        }else{
            parts.push_back(catalog.default_part("probe-1u","p-load",-.7,2.01));
            parts.push_back(catalog.default_part("probe-1u","p-independent",.7,2.01));
        }
        Simulation sim(&catalog);sim.reset({{"rootId","p-cabin"},{"parts",parts}},false);
        check(sim.ships.size()==1&&separation_group_size(catalog,*sim.player(),"p-ring")==(shared?2u:1u),
              "radial mounts require matching supports");
        if(shared){
            sim.player()->connections.push_back(Json::array({"p-cabin","p-twin"}));
            check(!separation_group_size(catalog,*sim.player(),"p-ring")&&refused(sim,sim.player_id),
                  "independent weld blocks entire bank");
            sim.player()->connections.erase(sim.player()->connections.size()-1);
        }
        sim.split_ship(sim.player_id,"p-ring");
        check(sim.ships.size()==2&&owner(sim,"p-ring")==sim.player()&&
              (shared?owner(sim,"p-other")==owner(sim,"p-twin"):
                      owner(sim,"p-independent")==sim.player()&&separation_group_size(catalog,*sim.player(),"p-other")==1),
              "mirrored bank or independent adjacent payload");
    }
    {
        auto fixture=design("structural-decoupler-s",0.,"p-aft");
        fixture["parts"].push_back(catalog.default_part("structural-decoupler-s","p-next",.4,.10));
        fixture["parts"].push_back(catalog.default_part("probe-1u","p-last",.6,.10));
        Simulation sim(&catalog);sim.reset(fixture,false);
        check(sim.ships.size()==1&&separation_group_size(catalog,*sim.player(),"p-ring")==1,"serial mounts excluded");
        sim.split_ship(sim.player_id,"p-ring");
        const auto* next=owner(sim,"p-next");
        check(next&&next!=sim.player()&&separation_group_size(catalog,*next,"p-next")==1,"following stage remains armed");
    }
    return {{"passed",true},{"assertions",checks},{"variants",variants},{"radialVariants",radial_variants},
            {"standardVariants",6},{"legacyVariants",6},{"parallelAssertions",checks-before_bank}};
}
}
