// Offline dev118 regression. Exercise the actual Lab solver with no editor,
// synthesized breaches, save slots, game executable or installed resources.
#include "core/systems.hpp"
#include "core/fusion_damage.hpp"
#include "core/fusion_structure.hpp"
#include "core/damage_effects.hpp"
#include <fstream>
#include <iostream>
#include <stdexcept>
using namespace moonflight;
namespace {
Json select_fields(const Json& p,std::initializer_list<const char*> fields){
    auto out=Json::object();
    for(auto key:fields)if(p.contains(key))out[key]=p.at(key);
    return out;
}
Json metrics(const Json& r,const Json& def,bool details){
    int detached=0,inert=0,fragments=0,open=0,punctures=0,cells=0,destroyed=0;
    double attached_factor=0.,solid=0.,scrap=0.,debit=0.,area_loss=0.;
    Json parts=Json::array();
    for(auto& body:r.at("bodies"))for(auto& p:body.at("parts")){
        if(text(p,"typeId")!=text(def,"id"))continue;
        if(flag(p,"destroyed")){++destroyed;continue;}
        const double f=propulsion_section_factor(p);
        if(flag(p,"cppFusionDetached"))++detached;else attached_factor=std::max(attached_factor,f);
        if(flag(p,"cppFusionInert"))++inert;
        if(p.contains("cppFusionRings"))cells+=int(p.at("cppFusionRings").size());
        solid+=fusion_structure_mass(p,def).mass;
        if(p.contains("cppSectionDamage"))for(auto& q:p.at("cppSectionDamage")){
            if(flag(q,"penetrated")){++open;if(text(q,"section")=="vessel")++punctures;}
            debit+=number(q,"lostKg");
        }
        if(details){
            validate_damage_visual_state(p);
            validate_fusion_structure(p,def);
            auto item=select_fields(p,{"id","health","cppFusionDetached","cppFusionInert","cppFusionLostVessels",
                "cppSectionDamage","cppDamageSerial","cppFusionSplitPending"});
            item["factor"]=f;item["massKg"]=number(body.at("mass"),"massKg");
            item["body"]=text(body,"id");item["state"]=body.at("state");
            item["islands"]=fusion_islands(p,def).size();
            item["pendingLeak"]=propulsion_leak_pending(p);
            item["contacts"]=Json::array();
            if(p.contains("cppImpactSites"))for(auto& site:p.at("cppImpactSites"))
                item["contacts"].push_back(select_fields(site,{"x","y","timeS","incidentJ","radiusM","kind",
                      "depositedEnergyJ","visualEjectaEnergyJ","penetrated"}));
            parts.push_back(std::move(item));
        }
    }
    for(auto& d:r.at("debris"))if(flag(d,"cppFragment")){
        ++fragments;scrap+=number(d,"fragmentMassKg");
    }
    area_loss=number(def,"dryMassKg")-solid;
    Json data={{"time",number(r,"time")},{"bodies",r.at("bodies").size()},{"detached",detached},
        {"inert",inert},{"factor",attached_factor},{"cells",cells},{"destroyed",destroyed},
        {"opened",open},{"vessels",punctures},{"lostFuelKg",debit},{"fragments",fragments},
        {"removedKg",area_loss},{"fragmentKg",scrap},{"sourceJ",number(r,"sourceEnergyJ")}};
    if(r.contains("ballistics")){
        data["contacts"]=number(r.at("ballistics"),"contacts");
        data["fired"]=number(r.at("ballistics"),"fired");
    }
    if(r.contains("laser"))data["laser"]=select_fields(r.at("laser"),{"temperatureK","surfaceTemperatureK","absorbedJ"});
    if(details)data["parts"]=std::move(parts);
    return data;
}
Json scenario(Catalog& c,const std::string& type,double offset,double width,double mass,Json extra){
    auto p=c.default_part(type,"probe-engine");
    Json design={{"name","dev118 engine structure probe"},{"rootId","probe-engine"},{"parts",Json::array({p})}};
    Json params={{"mode","impact"},{"kind","sphere"},{"face","top"},{"angleDeg",0.},
        {"offsetM",offset},{"targetPartId","probe-engine"},{"blueprint",design},{"sourceBlueprint",design},
        {"massKg",mass},{"speedMS",3000.},{"widthM",width},{"heightM",width}};
    if(extra.is_object())params.update(extra);
    return params;
}
// Use a copy of an actual laboratory contact to check the closed feed valves
// against nonempty tanks. The lab itself contains only the engine under test.
Json check_feed(Catalog& c,const Json& live){
    auto d=c.default_part("tank-sphere-small","p-D",100.);
    auto he=c.default_part("tank-sphere-small","p-He3",110.);
    d["fuelId"]="liquid-deuterium";d["fuelKg"]=4.;
    he["fuelId"]="liquid-helium3";he["fuelKg"]=9.;
    auto reset=live;
    for(auto& mark:reset["cppSectionDamage"])
        for(auto key:{"initialBufferKg","bufferKg","bufferSeconds","leakKgS","lostKg"})mark.erase(key);
    auto debit=[&](Json p){
        Ship ship;ship.parts=Json::array({p,d,he});
        return advance_propulsion_leaks(c,ship,.04,false);
    };
    auto detached=reset,cutoff=reset,inert=reset;
    detached["cppFusionDetached"]=true;cutoff["cppFusionLostVessels"]=7;inert["cppFusionInert"]=true;
    const auto active=debit(reset),isolated=debit(detached),lost=debit(cutoff),unpowered=debit(inert);
    if(!(active>0.&&isolated==0.&&lost==0.&&unpowered==active&&propulsion_section_factor(inert)==0.))
        throw std::runtime_error("Feed branch leak isolation mismatch");
    return {{"normal",active},{"detached",isolated},{"allLost",lost},{"inert",unpowered}};
}
Json run(Catalog& c,const Json& params){
    auto def=c.parts.at(text(params.at("blueprint").at("parts").front(),"typeId"));
    const bool laser=text(params,"mode")=="laser",gun=params.contains("gunId");
    LaboratorySession lab(c,params);
    Json out={{"parameters",params},{"samples",Json::array()}};
    double first_cut=-1,first_split=-1,peak_f=0.,last_contacts=-1.,last_bodies=-1.,peak_b=1.;
    const double until=laser?number(params,"durationS"):(gun?.30:.22);
    for(double left=until;left>1.e-9;){
        auto dt=std::min(left,laser?.05:.005);
        lab.advance(dt,0.);left-=dt;
        auto r=lab.report(false);
        auto sample=metrics(r,def,false);
        const auto t=lab.time(),contacts=number(sample,"contacts"),bodies=number(sample,"bodies");
        const bool new_hole=number(sample,"cells")>0&&first_cut<0.;
        if(new_hole)first_cut=t;
        if(bodies>1.&&first_split<0.)first_split=t;
        peak_f=std::max(peak_f,number(sample,"fragments"));peak_b=std::max(peak_b,bodies);
        if(new_hole||contacts!=last_contacts||last_bodies!=bodies||left<=1.e-9||(laser&&int(t*20+.5)%10==0))
            out["samples"].push_back(std::move(sample));
        last_contacts=contacts;last_bodies=bodies;
    }
    auto r=lab.report(false);
    out["final"]=metrics(r,def,true);
    if(number(out.at("final"),"vessels")>0.&&r.at("parts").size()==1)
        out["final"]["leakCheckKg"]=check_feed(c,r.at("parts").front());
    out["firstCutS"]=first_cut;out["firstSplitS"]=first_split;
    out["peakBodies"]=peak_b;out["peakFragments"]=peak_f;
    out["events"]=Json::array();
    for(const auto& e:r.at("events"))if(e.is_object())
        out["events"].push_back(select_fields(e,{"type","time","kind","partId","bodyId","energyJ","depositedEnergyJ",
            "structuralAbsorbedJ","residualJ","penetrated","stopped","angleDeg","speedMS","outgoingSpeedMS"}));
    return out;
}
}
int main(int argc,char** argv){
    if(argc<2)return 2;
    const std::string filter=argc>2?argv[2]:"";
    Catalog c;c.load("godot/data");
    const std::string z="engine-z-pinch",t="engine-daedalus-titan",b="engine-daedalus-bronto";
    Json all=Json::object();int errors=0;
    auto trial=[&](std::string key,std::string type,double offset,double diameter,double mass,Json extra=Json::object()){
        if(key.find(filter)==std::string::npos)return;
        std::cout<<key<<" "<<std::flush;
        try{
            auto res=run(c,scenario(c,type,offset,diameter,mass,extra));
            auto summary=res.at("final");summary.erase("parts");summary["firstCutS"]=res.at("firstCutS");
            summary["firstSplitS"]=res.at("firstSplitS");summary["peakFragments"]=res.at("peakFragments");
            std::cout<<summary.dump()<<std::endl;all[key]=std::move(res);
        }catch(const std::exception& e){
            all[key]["error"]=e.what();std::cerr<<e.what()<<std::endl;++errors;
        }
        std::ofstream(argv[1],std::ios::binary)<<all.dump(1);
    };
    // Normal incidence through each engine's support bay. In the lab,
    // offsetM for face=top is the negative of the mounting-axis x position.
    trial("z-split",z,0.,1.6,100.);
    trial("titan-split",t,-150.*(.5-(204.-164.)/425.),2.05,100.);
    trial("bronto-split",b,-60.*(.5-(243.-153.)/479.),1.65,100.);
    trial("z-graze",z,0.,.35,.001);
    trial("z-block",z,0.,1.6,100.,{{"kind","block"}});
    trial("titan-vessel",t,142.*256./726.,.25,.1,{{"face","front"}});
    trial("bronto-vessel",b,-60.*(.5-(293.-153.)/479.),.45,.5);
    trial("z-repeat",z,0.,.03,.4,{{"gunId","ciws-1130"},{"kind","ciws-1130"},{"gunAmmoType","ap"},
         {"fireMode","continuous"},{"fireDurationS",.04},{"ammoRounds",5},{"shotDistanceKm",.05}});
    trial("z-laser",z,0.,.1,1.,{{"mode","laser"},{"laserId","large"},{"distanceKm",1.},{"durationS",4.}});
    return errors?1:0;
}
