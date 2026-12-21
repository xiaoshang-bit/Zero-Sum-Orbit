#include "core/debris.hpp"
#include "core/simulation_workers.hpp"
#include <chrono>
#include <iostream>

using namespace moonflight;
namespace {
int checks=0;
void require(bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);}
constexpr double dt=1./60.;
void step(Simulation& sim){sim.time+=dt;advance_debris(sim,dt);}

Json shards(size_t count){
    Json records=Json::array();
    records.get_ref<Json::array_t&>().reserve(count);
    for(size_t i=0;i<count;++i){
        State s=circular_state(i%3?"earth":"moon",400.+i%9,i*.017);
        s.omega=i*.003-.15;
        auto d=state_to_json(s);
        d["s"]=state_to_json(s);
        d["id"]="piece-"+std::to_string(i);
        d["typeId"]="structural-side-plate";
        d["cppFragment"]=true;
        d["age"]=.01*(i%10);
        d["fragmentRadiusM"]=.02+.01*(i%11);
        d["fragmentMassKg"]=.25+.25*(i%17);
        d["temperatureK"]=340.+i%29;
        records.push_back(std::move(d));
    }
    return records;
}

void mixed(Simulation& sim,size_t count,bool vacuum){
    sim.settings["combatBenchmark"]=Json::object();
    sim.settings["localVacuum"]=vacuum;
    auto& ship=sim.ships.emplace_back();
    ship.id="fixture";ship.state=circular_state();
    sim.debris=shards(count);
    auto& d=sim.debris;
    d[0]["s"]=state_to_json(circular_state("earth",80.));
    ship.parts.push_back({{"id","piece-0"},{"attached",false},{"health",20.}});
    State lunar=circular_state("moon",.001);
    lunar.vx-=.4;
    d[1]["s"]=state_to_json(lunar);
    d[2].erase("s");
    d[3]["s"]["extra"]=1;
    d[4]["age"]=15.;
    d[5]["cppDebrisRetireAtAgeS"]=number(d[5],"age")+dt;
    d[5]["cppDebrisCollisionDisabled"]=true;
    d[6]["destroyed"]=true;
    d[7].erase("cppFragment");
    d[8].erase("typeId");
    d.back()["age"]=5.999;
    d.back()["fragmentMassKg"]=.25;
    for(int i=0;i<4;++i)step(sim);
    require(sim.debris.size()==count-3,"expiry or early retirement changed");
    require(text(d[0],"reason")=="atmosphere"&&text(d[1],"reason")=="impact","celestial contacts lost");
    require(flag(ship.parts[0],"destroyed"),"detached part was not updated");
    require(d[2].at("s").size()==7&&d[3].at("s").size()==7,"imported states not normalized");
    require(number(d[2],"temperatureK")<342.,"no cooling");
}

void burst(Simulation& sim){
    sim.settings["combatBenchmark"]=Json::object();
    auto& ship=sim.ships.emplace_back();
    ship.id="burst";ship.state=circular_state();
    for(int i=0;i<64;++i){
        Json p=sim.catalog->default_part(i?"structural-side-plate":"tank-small","source-"+std::to_string(i),i*5.,0.);
        p["destroyed"]=true;
        if(!i)p["fuelKg"]=20.;
        ship.parts.push_back(std::move(p));
    }
    emit_destroyed_debris_bulk(sim);
    require(sim.debris.size()>=256,"burst fixture did not create enough shards");
    require(flag(sim.debris[0],"cppFluidRemnant"),"wet remnant was not created");
    for(int i=0;i<3;++i)step(sim);
}

void compare(const Simulation& a,const Simulation& b){
    require(a.debris.dump()==b.debris.dump(),"record values, identities or ordering differ");
    require(a.rng_state==b.rng_state&&a.next_id==b.next_id,"RNG or ID sequence differs");
    if(!a.ships.empty()){
        require(a.ships[0].parts.dump()==b.ships[0].parts.dump(),"source part state differs");
        require(a.settings.at("combatBenchmark")==b.settings.at("combatBenchmark"),"lifecycle counters differ");
    }
}

void malformed(Simulation& sim){
    sim.debris=shards(519);
    sim.debris[500]["s"]=nullptr;
    bool rejected=false;
    try{step(sim);}catch(const std::invalid_argument&){rejected=true;}
    require(rejected,"invalid imported state must stop at the original record");
    require(number(sim.debris[499],"t")==dt&&number(sim.debris[501],"t")==0,
            "partial update before invalid state changed");
}

void check_cases(Catalog& c){
    for(bool vacuum:{false,true})for(size_t count:{37u,255u,256u,1153u}){
        set_gravity_frame(vacuum?"earth":"moon");
        const auto frame=gravity_frame();
        Simulation reference(&c);
        reference.settings["parallelDebris"]=false;
        set_simulation_workers(1);
        mixed(reference,count,vacuum);
        for(size_t n:{4u,8u}){
            Simulation candidate(&c);
            set_simulation_workers(n);
            mixed(candidate,count,vacuum);
            compare(reference,candidate);
            require(gravity_frame()==frame,"caller gravity frame changed");
        }
    }

    set_simulation_workers(1);
    Simulation reference(&c);
    reference.settings["parallelDebris"]=false;
    malformed(reference);
    set_simulation_workers(4);
    Simulation invalid(&c);
    malformed(invalid);
    compare(reference,invalid);

    set_simulation_workers(1);
    Simulation emitter(&c);
    emitter.settings["parallelDebris"]=false;
    burst(emitter);
    for(size_t n:{4u,8u}){
        Simulation candidate(&c);
        set_simulation_workers(n);
        burst(candidate);
        compare(emitter,candidate);
        require(emitter.expanded_debris_records().dump()==candidate.expanded_debris_records().dump(),
                "visual source reconstruction differs");
    }
}

Json timing(Catalog& c){
    constexpr int steps=16;
    const auto source=shards(2048);
    Json rows=Json::array();
    std::string expected;
    for(size_t n:{1u,4u,8u}){
        set_simulation_workers(n);
        Simulation sim(&c);
        sim.debris=source;
        if(n==1)sim.settings["parallelDebris"]=false;
        for(int i=0;i<3;++i)step(sim);
        const auto start=std::chrono::steady_clock::now();
        for(int i=0;i<steps;++i)step(sim);
        const auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
        if(n==1)expected=sim.debris.dump();
        else require(expected==sim.debris.dump(),"timed motion differs");
        rows.push_back({{"requestedParticipants",n},{"records",source.size()},{"steps",steps},{"msPerStep",ms/steps}});
    }
    return rows;
}
}

int main(int argc,char** argv){
    std::string data="godot/data",output;
    for(int i=1;i<argc;++i){
        if(std::string(argv[i])=="--output"&&i+1<argc)output=argv[++i];
        else data=argv[i];
    }
    Json report={{"test","test_debris_parallel"},{"passed",false}};
    try{
        Catalog catalog;catalog.load(data);
        check_cases(catalog);
        report["advanceDebris"]=timing(catalog);
        report["passed"]=true;
    }catch(const std::exception& e){report["error"]=e.what();}
    report["assertions"]=checks;
    if(!output.empty())write_json_file(output,report);
    std::cout<<report.dump(2)<<"\n";
    return flag(report,"passed")?0:1;
}
