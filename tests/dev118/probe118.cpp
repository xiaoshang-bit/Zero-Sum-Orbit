#include "core/systems.hpp"
#include "core/truss_geometry.hpp"
#include <iostream>
#include <fstream>
#include "core/truss_connectivity.hpp"
using namespace moonflight;
int main(int argc,char** argv){
    Catalog c;c.load("godot/data");
    auto p=c.default_part("structural-giant-titan","p-titan");
    Json design={{"name","泰坦主桁架 · 斜向试验"},{"rootId","p-titan"},{"parts",Json::array({p})}};
    Json params={{"mode","impact"},{"kind","sphere"},{"face","top"},{"angleDeg",45.},
        {"offsetM",3.},{"targetPartId","p-titan"},{"blueprint",design},{"sourceBlueprint",design},
        {"massKg",100.},{"speedMS",3000.},{"widthM",.35},{"heightM",.35}};
    auto def=c.definition(p);
    auto all=Json{{"memberTable",Json::array()},{"samples",Json::array()},{"parameters",params}};
    for(auto b:intact_truss_beams(p,number(def,"width"),number(def,"height")))
        all["memberTable"].push_back({{"a",{b.a.x,b.a.y}},{"b",{b.b.x,b.b.y}},{"width",b.width}});
    const double dt=argc>2?std::stod(argv[2]):.001;
    const int count=int(std::round(.042/dt));
    for(std::string kind:{"diagonal","straight","low"}){
    params["angleDeg"]=kind=="straight"?0.:45.;params["massKg"]=kind=="low"?.001:100.;
    LaboratorySession lab(c,params);
    auto& data=all["cases"][kind];data["params"]=params;data["samples"]=Json::array();
    size_t last_events=0;
    auto record=[&]() {
        auto r=lab.report(false);
        auto events=Json::array();for(size_t i=last_events;i<r.at("events").size();i++)events.push_back(r.at("events")[i]);last_events=r.at("events").size();
        auto& b=r.at("bodies");
        Json parts=Json::array(),debris=Json::array();
        for(auto& body:b)for(auto& part:body.at("parts")){
            auto& mass=body.at("mass");Json spans=Json::array(),sites=Json::array();
            for(const auto& span:truss_active_spans(part,number(def,"width"),number(def,"height")))spans.push_back({span.beam,span.from,span.to});
            for(auto& x:part.value("cppImpactSites",Json::array())){
                Json item=Json::object();
                for(auto field:{"timeS","incidentJ","residualJ","depositedEnergyJ","visualEjectaEnergyJ","breakupEnergyBudgetJ","x","y","birthState"})if(x.contains(field))item[field]=x[field];
                sites.push_back(std::move(item));
            }
            parts.push_back({{"body",text(body,"id")},{"id",text(part,"id")},{"com",mass.at("com")},{"mass",number(mass,"massKg")},
                     {"state",body.at("state")},{"x",number(part,"x")},{"y",number(part,"y")},{"angle",number(part,"angle")},
                     {"sites",sites},{"active",spans},{"cuts",part.value("cppTrussDamage",Json::array()).size()}});
        }
        for(const auto& d:r.at("debris")){
            Json item=Json::object();
            for(auto field:{"id","cppFragment","destroyed","sourcePartId","fragmentMassKg","fragmentRadiusM","fragmentOriginX","fragmentOriginY","bornTimeS","s","cppTrussSpans","cppTrussOrigin","breakupEnergyJ"})if(d.contains(field))item[field]=d.at(field);
            debris.push_back(std::move(item));
        }
        data["samples"].push_back({{"t",lab.time()},{"parts",parts},{"contacts",r.at("ballistics").at("contacts")},{"events",events},{"debris",debris}});
        if(!events.empty()&&lab.time()<.043)std::cout<<kind<<" t="<<lab.time()<<" bodies="<<b.size()<<" debris="<<debris.size()<<" contacts="<<r.at("ballistics").at("contacts")<<"\n";
    };
    record();for(int i=0;i<count;++i){lab.advance(dt,0.);record();}
    for(int i=0;i<200;++i){lab.advance(.01,0.);record();}
    }
    std::ofstream(argv[1],std::ios::binary)<<all.dump();
}