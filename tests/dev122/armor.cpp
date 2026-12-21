// Headless regression for continuous gunfire in the armor laboratory.
#include "core/systems.hpp"
#include "core/armor_frame.hpp"
#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
using namespace moonflight;
using Clock=std::chrono::steady_clock;
double ms(Clock::time_point since){return std::chrono::duration<double,std::milli>(Clock::now()-since).count();}

Json design(Catalog& c,const std::string& name){
    if(name!="plate"&&name!="long"){
        std::ifstream in(name);
        Json j;in>>j;return c.normalize_blueprint(j);
    }
    auto host=c.default_part(name=="long"?"tank-large":"tank-small","p-core");
    host["fuelKg"]=0.;
    auto frame=c.default_part("armor-frame","p-frame");
    fit_armor_frame(c,frame,host);
    frame["armor"]=Json::array({{{"id","a1"},{"materialId","M-14"},{"thicknessMm",3.},{"gapMm",0.}}});
    if(name=="long"){
        frame["frameNodes"]=default_armor_frame_nodes(16.,5.);
        frame["armor"].push_back({{"id","a2"},{"materialId","M-14"},{"thicknessMm",3.},{"gapMm",40.}});
    }
    return c.normalize_blueprint({{"format","orbital-flight-blueprint"},{"version",5},{"name","CIWS regression"},{"rootId","p-frame"},{"parts",Json::array({frame,host})}});
}
double area(const std::vector<std::vector<Vec2d>>& polygons){
    double result=0;
    for(const auto& polygon:polygons){
        double accum=0;
        for(size_t i=0;i<polygon.size();++i){
            auto a=polygon[i],b=polygon[(i+1)%polygon.size()];accum+=a.x*b.y-a.y*b.x;
        }
        result+=std::abs(accum)*.5;
    }
    return result;
}
Json summary(const Json& report){
    const auto& ballistics=report.at("ballistics");
    int perforations=0,dead=0,frames=0,detached=0,openings=0,wounds=0,total=0,panels=0;
    double projection=0,physical=0,health=0;
    Json details=Json::array();
    for(const auto& event:report.at("events"))
        if(text(event,"type")=="kinetic-contact"&&flag(event,"penetrated"))++perforations;
    for(const auto& p:report.at("parts")){
        ++total;
        if(flag(p,"destroyed"))++dead;
        if(!is_armor_frame(p))continue;
        ++frames;
        const bool attached=flag(p,"attached",true)&&!flag(p,"destroyed");
        if(!attached)++detached;
        int layers=int(p.at("armor").size());
        double sheet=0,body=0;
        for(int j=0;j<layers;++j){
            const auto geom=armor_frame_layer_geometry(p,j);
            body+=area(geom);
            panels+=int(geom.size());
            sheet+=area(armor_frame_layer_projection(p,j));
        }
        int cuts=int(armor_frame_openings(p).size()),spans=int(p.value("frameDamage",Json::array()).size());
        openings+=cuts;wounds+=spans;
        if(attached){projection+=sheet;physical+=body;health+=number(p,"health");}
        details.push_back({{"id",text(p,"id")},{"live",attached},{"layers",layers},{"sheet",sheet},{"physical",body},{"holes",cuts},{"spans",spans}});
    }
    return {{"t",report.at("time")},{"fired",ballistics.at("fired")},{"scheduled",ballistics.at("scheduled")},{"perforations",perforations},{"contacts",ballistics.at("contacts")},{"active",ballistics.at("active")},
      {"bodies",report.at("bodies").size()},{"debris",report.at("debris").size()},{"events",report.at("events").size()},
      {"parts",total},{"destroyed",dead},{"frames",frames},{"detached",detached},{"openings",openings},{"wounds",wounds},{"panels",panels},
      {"area",physical},{"projected",projection},{"health",health},{"detail",details},{"steps",report.at("totalSteps")}};
}
int main(int argc,char** argv) try{
    if(argc!=11&&argc!=12){std::cerr<<"out scenario id gun ammo duration distanceKm offset angle linger [verify]\n";return 2;}
    std::ofstream out(argv[1]);if(!out)return 3;
    Catalog c;c.load("godot/data");
    auto bp=design(c,argv[2]);
    double duration=std::stod(argv[6]),end=duration+std::stod(argv[10]);
    Json params={{"mode","impact"},{"kind",argv[4]},{"gunId",argv[4]},{"gunAmmoType",argv[5]},
      {"face","top"},{"angleDeg",std::stod(argv[9])},{"offsetM",std::stod(argv[8])},{"targetPartId",argv[3]},
      {"blueprint",bp},{"sourceBlueprint",bp},{"shotDistanceKm",std::stod(argv[7])},{"fireMode","continuous"},
      {"fireDurationS",duration},{"ammoRounds",1000}};
    for(const auto& gun:c.weapons.at("guns"))if(text(gun,"id")==argv[4])
        params["ammoRounds"]=std::min(1000,int(number(gun,"capacityRounds")));
    LaboratorySession lab(c,params);
    Json display;
    double sim=0,reporting=0;
    auto refresh=[&](){
#ifdef TEST_DEV121
        auto next=lab.report(false);
#else
        auto next=lab.live_report();
        lab.recycle_live_report(display);
#endif
        display=std::move(next);
    };
    // Validation is kept separate from the benchmark. Exercise both buffers,
    // including growth, truncation and reuse after a hull separates.
    const bool verify=argc==12&&std::string(argv[11])=="verify";
#ifdef TEST_DEV121
    if(verify)throw std::runtime_error("No live snapshot API on the baseline");
#else
    Json initial;
#endif
    int n=0;
    while(true){
        auto start=Clock::now();
        if(n)lab.advance(std::min(.05,end-lab.time()),0.);
        double step=ms(start);sim+=step;
        start=Clock::now();
        refresh();
        double copy=ms(start);reporting+=copy;
#ifndef TEST_DEV121
        if(verify){
            auto expected=lab.report(false);
            if(!n)initial=c.mass_properties(expected.at("blueprint").at("parts"));
            expected["live"]=true;
            expected["initialMass"]=initial;
            for(int repeat=0;repeat<3;++repeat){
                if(repeat)refresh();
                if(expected!=display){
                    for(const auto& item:expected.items())
                        if(!display.contains(item.key())||display.at(item.key())!=item.value())
                            throw std::runtime_error("live report differs for "+item.key()+" at "+std::to_string(lab.time()));
                    throw std::runtime_error("stale fields in live report");
                }
            }
        }
#endif
        const auto& report=display;
        auto r=summary(report);
        r["verified"]=verify;
        r["ms"]=step;r["simMs"]=sim;r["copyMs"]=copy;r["reportMs"]=reporting;
        out<<r.dump()<<std::endl;
        if(lab.time()>=end-1e-8){
            if(std::getenv("MOONFLIGHT_BENCH_FRAME")){
                Json frames=Json::array();
                for(const auto& part:report.at("parts"))if(is_armor_frame(part))frames.push_back(part);
                std::ofstream file(std::string(argv[1])+".frames.json");
                file<<frames.dump(2)<<'\n';
            }
            break;
        }
        ++n;
    }
    return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<std::endl;return 1;}
