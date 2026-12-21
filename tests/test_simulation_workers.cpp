#include "core/simulation.hpp"
#include "core/simulation_workers.hpp"
#include <atomic>
#include <chrono>
#include <set>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>
using namespace moonflight;
namespace {
void check(bool success,const char* reason){if(!success)throw std::runtime_error(reason);}
void pool_test(){
    set_simulation_workers(8);
    check(!parallel_batches(0,1,[](size_t,size_t){throw std::logic_error("empty work");}),"empty");
    check(parallel_batches(15,8,[](size_t a,size_t b){check(!a&&b==15,"short range");})==1,"inline");
    const auto frame=gravity_frame();
    for(auto ref:{"sun","earth","moon"}){
        set_gravity_frame(ref);
        std::array<std::atomic<int>,131> hits{};
        for(auto& x:hits)x=0;
        std::array<std::thread::id,131> owners;
        check(parallel_batches(131,10,[&](size_t a,size_t b){
            check(gravity_frame()==ref,"gravity frame mismatch");
            check(parallel_batches(99,1,[](size_t,size_t){})==1,"nested dispatch");
            for(size_t i=a;i<b;++i){++hits[i];owners[i]=std::this_thread::get_id();}
        })==8,"worker count");
        for(auto& v:hits)check(v==1,"range overlap or gap");
        check(std::set<std::thread::id>(owners.begin(),owners.end()).size()==8,"threads missing");
    }
    set_gravity_frame(frame);
    bool caught=false;
    try{parallel_batches(8,1,[](size_t first,size_t){if(first==4)throw std::logic_error("failure");});}
    catch(const std::logic_error&){caught=true;}
    check(caught,"worker exception lost");
    shutdown_simulation_workers();
    check(parallel_batches(8,1,[](size_t,size_t){})==8,"restart");
}
Simulation fixture(Catalog& catalog,size_t hulls,size_t copies){
    Simulation sim(&catalog);
    sim.reset(catalog.presets.at(0),false);
    sim.settings["realtimeBudget"]=false;
    auto& hull=*sim.player();
    if(copies>1){
        for(size_t i=0;i<copies*24;++i){
            auto p=catalog.default_part(i%13==0?"generator-fission":i%5==0?"tank-small":"battery-5kwh","p-extra-"+std::to_string(i));
            p["x"]=(int(i%24)-12)*3.;
            p["y"]=20.+(i/24)*5.;
            p["temperatureK"]=270.+i%13;
            hull.parts.push_back(std::move(p));
        }
        for(auto& part:hull.parts)if(part.contains("solarDeployed"))part["solarDeployed"]=false;
        sim.refresh_ship_stats(hull);
    }
    const Ship prototype=hull;
    for(size_t i=1;i<hulls;++i){
        auto copy=prototype;
        copy.id="coast"+std::to_string(i);
        copy.state=circular_state("earth",400.,2*PI*i/hulls);
        sim.ships.push_back(std::move(copy));
    }
    sim.paused=false;
    return sim;
}
Json measure(Catalog& catalog,size_t hulls,size_t copies,double warp,bool thrust){
    using Clock=std::chrono::steady_clock;
    Json results=Json::array();
    std::string baseline;
    for(size_t n:{1u,4u,8u}){
        set_simulation_workers(n);
        auto sim=fixture(catalog,hulls,copies);
        const auto parts=sim.player()->parts.size();
        sim.set_warp_request(warp);
        sim.engine_latched=thrust;
        sim.throttle=.3;
        sim.tick(.01);
        auto start=Clock::now();
        constexpr int steps=10;
        for(int i=0;i<steps;++i)sim.tick(.01);
        auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count()/steps;
        check(sim.ships.size()==hulls&&sim.player()->parts.size()==parts,"scene changed size");
        check(sim.time>0&&!sim.player()->crashed,"no progression");
        if(warp>10)check(sim.actual_warp>10,"high warp not exercised");
        if(copies>1)check(parts>=96,"large hull path inactive");
        auto saved=sim.save();saved.erase("savedAt");saved["cppSettings"].erase("lastPerformanceMs");
        auto state=saved.dump();
        if(n==1)baseline=state;
        else if(baseline!=state){
            std::cerr<<Json::diff(Json::parse(baseline),saved).dump().substr(0,800)<<"\n";
            throw std::runtime_error("authoritative save mismatch");
        }
        results.push_back({{"participants",n},{"msPerTick",ms},{"simTime",sim.time},{"partsPerHull",parts}});
    }
    return {{"ships",hulls},{"warp",warp},{"thrust",thrust},{"timings",results},{"identical",true}};
}
}
int main(int argc,char** argv){
    try {
        Catalog catalog;catalog.load(argc>1?argv[1]:"godot/data");
        pool_test();
        Json scenarios=Json::array();
        scenarios.push_back(measure(catalog,12,1,1,false));
        scenarios.push_back(measure(catalog,48,1,1,false));
        scenarios.push_back(measure(catalog,24,1,100,false));
        scenarios.push_back(measure(catalog,1,12,1,true));
        scenarios.push_back(measure(catalog,1,12,100,false));
        Json report={{"test","test_simulation_workers"},{"passed",true},{"scenarios",scenarios}};
        if(argc==4&&std::string(argv[2])=="--output")std::ofstream(argv[3])<<report.dump(2)<<"\n";
        std::cout<<report.dump(2)<<"\n";
        set_simulation_workers(0);
        shutdown_simulation_workers();
        return 0;
    }catch(const std::exception& e){std::cerr<<e.what()<<"\n";return 1;}
}
