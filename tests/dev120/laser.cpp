// Standalone regression. Use the real laboratory and catalogue, without Godot or saves.
#include "core/systems.hpp"
#include "core/armor_frame.hpp"
#include <iostream>
#include <fstream>
using namespace moonflight;

Json exercise(Catalog& c, bool armor, double angle, double offset=0, int tanks=1, double limit=0){
    Json host=c.default_part("tank-small","p-lab-core");
    host["fuelKg"]=0.;
    Json parts=Json::array();
    if(armor){
        auto frame=c.default_part("armor-frame","p-lab");
        fit_armor_frame(c,frame,host);
        frame["armor"]=Json::array({{{"id","a-lab"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}}});
        parts.push_back(frame);
    }
    parts.push_back(host);
    if(tanks==2){
        host["id"]="p-second";host["y"]=-3.;
        parts.push_back(host);
    }
    const std::string id=armor?"p-lab":"p-lab-core";
    Json design=c.normalize_blueprint({{"format","orbital-flight-blueprint"},{"version",5},
        {"name","Independent frame armor laboratory"},{"rootId",id},{"parts",parts}});
    Json params={{"mode","laser"},{"laserId","side-large"},{"distanceKm",.1},{"durationS",limit>0?limit:10.},
        {"continuousLaser",limit==0},{"angleDeg",angle},{"offsetM",offset},{"face","top"},
        {"initialTemperatureK",285.},{"targetPartId",id},{"blueprint",design},{"recordTimeline",true}};
    LaboratorySession lab(c,params);
    Json live=Json::array(),rows=Json::array();
    for(int i=0;i<=60;++i){
        if(i)lab.advance(.05,0.);
        auto r=lab.report(false);
        live.push_back(r);
        const auto& laser=r.at("laser");
        const auto& beams=r.at("beams");
        rows.push_back({{"t",lab.time()},{"active",lab.source_active()},{"status",r.at("status")},
            {"walls",laser.at("passedWalls")},{"through",laser.at("throughPath")},
            {"part",beams.empty()?"":text(beams.back(),"targetPartId")},
            {"power",laser.at("onTargetPowerW")},{"absorbed",laser.at("absorbedJ")},
            {"optical",laser.at("opticalEnergyJ")},{"exposure",laser.at("exposureS")}});
    }
    auto result=lab.report(true);
    auto& timeline=result.at("timeline");
    for(const auto& frame:timeline){
        auto& sample=live.at(size_t(std::lround(number(frame,"time")/.05)));
        for(auto key:{"time","beams","sourceActive","laser","parts"})
            if(frame.at(key)!=sample.at(key))throw std::runtime_error(std::string("timeline differs: ")+key);
        if(frame.at("laserStatus")!=sample.at("status"))throw std::runtime_error("timeline status");
    }
    if(timeline.empty()||timeline.back().at("time")!=result.at("time"))throw std::runtime_error("missing last sample");
    return {{"angle",angle},{"offset",offset},{"timelineChecked",timeline.size()},{"rows",rows},
        {"events",result["events"]},{"parts",result["parts"]}};
}

int main(int argc,char** argv) try {
    if(argc!=2)return 2;
    Catalog c;c.load("godot/data");
    Json data;
    data["plate"]=exercise(c,true,45);
    data["armored"]=exercise(c,true,0);
    data["oblique"]=exercise(c,true,30);
    data["bare"]=exercise(c,false,45);
    data["off_axis"]=exercise(c,false,-30,.32);
    data["tandem"]=exercise(c,false,0,0,2);
    data["finite"]=exercise(c,false,0,0,1,.475);
    data["finite_rear"]=exercise(c,false,0,0,1,.775);
    data["miss"]=exercise(c,true,45,3.);
    std::ofstream out(argv[1]);out<<data.dump(2)<<'\n';return out?0:3;
} catch(const std::exception& e){
    std::cerr<<e.what()<<std::endl;
    return 4;
}
