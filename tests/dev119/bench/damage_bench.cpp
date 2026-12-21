// Standalone CPU timing for sustained hits, using the actual laboratory solver.
#include "core/systems.hpp"
#include <chrono>
#include <fstream>
#include <iostream>
using namespace moonflight;
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point a,Clock::time_point b){return std::chrono::duration<double,std::milli>(b-a).count();}
int main(int argc,char** argv){
    if(argc!=6)return 2;
    try{
        Catalog c;c.load("godot/data");
        std::ofstream out(argv[1]);
        if(!out)return 6;
        auto type=std::string(argv[2]);double offset=std::stod(argv[3]),duration=std::stod(argv[4]);
        int ticks=std::stoi(argv[5]);
        auto part=c.default_part(type,"probe-engine");
        Json design={{"name","Sustained fire"},{"rootId","probe-engine"},{"parts",Json::array({part})}};
        Json params={{"mode","impact"},{"kind","ciws-1130"},{"gunId","ciws-1130"},{"gunAmmoType","ap"},
            {"face","top"},{"angleDeg",0.},{"offsetM",offset},{"targetPartId","probe-engine"},
            {"blueprint",design},{"sourceBlueprint",design},{"shotDistanceKm",.20},
            {"fireMode","continuous"},{"fireDurationS",duration},{"ammoRounds",200}};
        LaboratorySession lab(c,params);
        auto start=Clock::now();
        for(int i=1;i<=ticks;++i){
            auto begin=Clock::now();lab.advance(.01,0.);auto next=Clock::now();
            auto report=lab.report(false);auto finish=Clock::now();
            int n=0,detached=0,destroyed=0,opened=0,cells=0,coords=0,modules=0,wear=0,removed=0;
            for(const auto& body:report.at("bodies"))for(const auto& p:body.at("parts")){
                if(text(p,"typeId")!=type)continue;
                if(flag(p,"destroyed")){++destroyed;continue;}
                ++n;
                if(flag(p,"cppFusionDetached"))++detached;
                if(p.contains("cppSectionDamage"))for(const auto& mark:p.at("cppSectionDamage"))if(flag(mark,"penetrated"))++opened;
                if(p.contains("cppFusionWear"))wear+=int(p.at("cppFusionWear").size());
                if(p.contains("cppFusionRings")){
                    cells+=int(p.at("cppFusionRings").size());
                    for(const auto& ring:p.at("cppFusionRings"))coords+=int(ring.size());
                }
                auto mod=text(p,"cppFusionModules");
                for(char ch:mod){++modules;if(ch=='0')++removed;}
            }
            const auto& stats=report.at("ballistics");
            Json row={{"step",i},{"elapsedS",lab.time()},{"stepMs",ms(begin,next)},{"reportMs",ms(next,finish)},
                {"bodies",report.at("bodies").size()},{"parts",n},{"detached",detached},{"destroyed",destroyed},
                {"openings",opened},{"debris",report.at("debris").size()},{"cells",cells},{"vertices",coords},
                {"moduleSlots",modules},{"wearEntries",wear},{"slotsMissing",removed},
                {"contacts",number(stats,"contacts")},{"fired",number(stats,"fired")}};
            out<<row.dump()<<std::endl;
            if(i%10==0)std::cout<<row.dump()<<std::endl;
            if(ms(start,finish)>36000.)return 3;
        }
    } catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 5;}
}
