#include "core/simulation.hpp"
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

using namespace moonflight;
namespace {
int checks=0;
Json evidence=Json::array();
void require(bool value,const std::string& message){++checks;if(!value)throw std::runtime_error(message);}
template<class F>void invalid(F action,const char* message){bool caught=false;try{action();}catch(const std::invalid_argument&){caught=true;}require(caught,message);}
Json authoritative_save(const Simulation& sim){
    auto saved=sim.save();saved.erase("savedAt");
    // Wall-clock measurements and the explicit reference budget switch are
    // outside the authoritative world, resources, events and RNG comparison.
    if(saved.contains("cppSettings")){saved["cppSettings"].erase("lastPerformanceMs");saved["cppSettings"].erase("realtimeBudget");}
    return saved;
}
Simulation fixture(Catalog& catalog){Simulation sim(&catalog);sim.reset(catalog.presets.at(0),false);return sim;}
void budget_case(Catalog& catalog,double multiplier){
    auto sim=fixture(catalog);sim.set_warp_request(multiplier);sim.settings["realtimeBudget"]=true;
    // Ordinary adaptive angular stepping must produce more than one substep
    // even at 0.1x. No collision or integration tolerance is overridden.
    sim.player()->state.omega=5.;
    auto reference=sim;reference.settings["realtimeBudget"]=false;
    int calls=0,reference_calls=0;
    sim.systems_step=[&](Simulation&,double){if(++calls==1)std::this_thread::sleep_for(std::chrono::milliseconds(25));};
    reference.systems_step=[&](Simulation&,double){++reference_calls;};
    const double real_dt=.25,duration=real_dt*multiplier,before=sim.time;
    sim.tick(real_dt);reference.advance(duration);
    require(calls>1,"slow-warp fixture really crosses a budget boundary with remaining substeps");
    require(calls==reference_calls,"slow-warp tick retains every conservative reference substep");
    require(std::abs(sim.time-before-duration)<1e-10,"manual <=1x completes the admitted frame duration");
    require(std::abs(sim.actual_warp-multiplier)<1e-9&&sim.warp==multiplier,"budget pressure never substitutes another slow multiplier");
    require(!sim.physics_limited,"wall-clock budget does not mark completed manual time as truncated");
    require(authoritative_save(sim)==authoritative_save(reference),"budget pressure preserves full world, resources, damage, events and RNG");
    evidence.push_back({{"case","manual-budget"},{"requested",multiplier},{"realDt",real_dt},{"advanced",sim.time-before},{"actualWarp",sim.actual_warp},{"substeps",calls},{"physicsLimited",sim.physics_limited}});
}
}
int main(int argc,char** argv){
    std::string data="godot/data",output;
    for(int i=1;i<argc;++i){if(std::string(argv[i])=="--output"&&i+1<argc)output=argv[++i];else data=argv[i];}
    Json report={{"test","test_manual_slow_warp"},{"passed",false}};
    try{
        Catalog catalog;catalog.load(data);
        require(TIME_WARP_VALUES.size()==9,"shared warp table has the two slow selections and all seven legacy selections");
        for(int i=0;i<static_cast<int>(TIME_WARP_VALUES.size());++i){
            const double w=TIME_WARP_VALUES[i];
            require(valid_time_warp(w)&&time_warp_index(w)==i,"shared table and lookup agree");
            auto sim=fixture(catalog);sim.set_warp_request(w);
            require(sim.warp==w,"request accepts every shared multiplier");
            sim.set_scene_state({{"warp",w},{"paused",true}});
            require(sim.scene_state().at("warp")==w,"scene state preserves every shared multiplier");
            auto saved=sim.save();Simulation loaded(&catalog);loaded.restore(saved);
            require(loaded.warp==w&&loaded.paused,"legacy and manual slow save multipliers round trip");
            evidence.push_back({{"case","save-roundtrip"},{"requested",w},{"loaded",loaded.warp}});
        }
        {
            auto sim=fixture(catalog);sim.settings["realtimeBudget"]=false;
            sim.engine_latched=true;sim.throttle=.2;sim.input_turn=.1;
            for(double w:{.1,.5,1.,.5,.1,1.}){
                sim.set_warp_request(w);
                require(sim.engine_latched&&sim.throttle==.2&&sim.input_turn==.1&&!sim.player_controls_locked(),"slow selections preserve manual commands");
                const double before=sim.time;sim.tick(.02);
                require(std::abs((sim.time-before)/.02-w)<1e-9,"slow selections change immediately without an easing ramp");
            }
            sim.set_scene_state({{"warp",.5},{"paused",false}});const double before=sim.time;sim.tick(.02);
            require(std::abs((sim.time-before)/.02-.5)<1e-9,"scene slow selection takes effect immediately");
            sim.paused=true;sim.tick(.02);require(sim.actual_warp==0&&sim.warp==.5,"pause preserves selected slow warp");
        }
        {
            auto sim=fixture(catalog);sim.set_warp_request(.5);const auto before=authoritative_save(sim);
            for(double bad:{-1.,0.,.01,.2,.9,2.,5.,1e7,std::numeric_limits<double>::infinity(),std::numeric_limits<double>::quiet_NaN()}){
                require(!valid_time_warp(bad)&&time_warp_index(bad)==-1,"off-table and nonfinite warp are invalid");
                invalid([&]{sim.set_warp_request(bad);},"invalid request is rejected");
                require(authoritative_save(sim)==before,"invalid request is transactional");
            }
            for(const auto& bad:std::vector<Json>{Json(.2),Json(2.),Json("0.5"),Json(nullptr)}){
                invalid([&]{sim.set_scene_state({{"warp",bad}});},"invalid scene multiplier is rejected");
                require(authoritative_save(sim)==before,"invalid scene is transactional");
                auto malformed=sim.save();malformed["scene"]["warp"]=bad;
                invalid([&]{sim.restore(malformed);},"invalid saved multiplier is rejected");
                require(authoritative_save(sim)==before,"invalid restore is transactional");
            }
            sim.set_warp_request(.5*(1.+1e-10));require(sim.warp==.5,"accepted floating-point tolerance canonicalizes the selected value");
        }
        for(double w:{.1,.5,1.})budget_case(catalog,w);
        {
            auto sim=fixture(catalog);sim.set_warp_request(10.);sim.player()->state.omega=5.;
            int calls=0;sim.systems_step=[&](Simulation&,double){++calls;std::this_thread::sleep_for(std::chrono::milliseconds(25));};
            const double before=sim.time;sim.tick(.25);
            require(calls==1&&sim.physics_limited&&sim.time-before<2.5,"accelerated ticks retain the existing wall-clock budget");
            require(sim.warp==10.,"accelerated budget pressure does not change the requested multiplier");
            evidence.push_back({{"case","accelerated-budget"},{"requested",sim.warp},{"advanced",sim.time-before},{"actualWarp",sim.actual_warp},{"substeps",calls},{"physicsLimited",sim.physics_limited}});
        }
        {
            auto sim=fixture(catalog);sim.player()->state.omega=5.;
            int calls=0;sim.systems_step=[&](Simulation&,double){++calls;std::this_thread::sleep_for(std::chrono::milliseconds(25));};
            sim.advance(.25);
            require(calls==1&&sim.physics_limited&&sim.time<.25,"direct advance preserves its original budget semantics");
        }
        {
            auto sim=fixture(catalog);sim.settings["realtimeBudget"]=false;
            sim.engine_latched=true;sim.input_turn=1.;sim.set_warp_request(100.);
            require(sim.player_controls_locked()&&!sim.engine_latched&&sim.input_turn==0,"high warp retains the manual control lock");
            sim.set_warp_request(.1);require(!sim.player_controls_locked(),"manual slow selection immediately releases a high-warp lock");
            sim.settings["warpPolicy"]={{"crashOrbit",true}};sim.set_warp_request(1000.);sim.tick(.001);
            require(sim.warp==1.&&std::abs(sim.actual_warp-1.)<1e-9,"crash protection still immediately caps a high request at 1x");
            sim.settings["warpPolicy"]={{"incomingKkv",true}};sim.set_warp_request(1000.);sim.tick(.001);
            require(sim.warp==10.&&sim.warp_limit()==10.,"incoming KKV protection still caps a high request at 10x");
        }
        report["passed"]=true;
    }catch(const std::exception& error){report["error"]=error.what();}
    report["assertions"]=checks;report["evidence"]=evidence;
    report["scope"]="Controlled callback pressure; no FPS or wall-time-throughput claim. Existing 250ms admitted-dt clamp and 200000-step safety guard remain.";
    if(!output.empty()){std::ofstream stream(output);if(!stream){std::cerr<<"Cannot write report: "<<output<<"\n";return 2;}stream<<report.dump(2)<<"\n";}
    std::cout<<report.dump(2)<<"\n";return report.at("passed").get<bool>()?0:1;
}
