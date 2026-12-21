// Load actual dev118 saves, apply a second high dose on another module and restore again.
#include "core/simulation.hpp"
#include "core/fusion_damage.hpp"
#include "core/fusion_structure.hpp"
#include <iostream>
using namespace moonflight;
void require(bool ok,const char* what){if(!ok)throw std::runtime_error(what);}
bool covered(const FusionRings& rings,Vec2d point){
    for(auto& ring:rings){
        Vec2d a=ring.back();
        bool inside=true;
        for(auto b:ring){
            Vec2d v=b-a,w=point-a;
            if(v.x*w.y-v.y*w.x < -1e-9){inside=false;break;}
            a=b;
        }
        if(inside)return true;
    }
    return false;
}
Json geometry(Simulation& sim){
    Json out=Json::object();
    for(auto& body:sim.ships)for(auto& part:body.parts)
        out[text(part,"id")]=part.at("cppFusionRings");
    return out;
}
int main(int argc,char** argv){
    if(argc!=2)return 2;
    try{
        Catalog c;c.load("godot/data");
        Json summary=Json::object();
        for(std::string v:{"bronto","titan","z-pinch"}){
            const auto path=std::string(argv[1])+"/"+v;
            auto check=read_json_file(path+".proof.json");
            Simulation sim(&c);
            sim.restore(read_json_file(path+".save.json"));
            auto& p=sim.player()->parts.at(0);
            auto d=c.definition(p);
            require(check.at("cells")==p.at("cppFusionRings"),"old cells changed");
            require(check.at("sections")==p.at("cppSectionDamage"),"old marks changed");
            const double x=number(check,"pointX"),x2=(v=="z-pinch"?.35:-.31)*number(d,"width");
            auto old=fusion_remaining(p,d);
            require(!covered(old,{x,0.})&&covered(old,{x2,0.}),"unexpected old occupancy");
            Json budget={{"depositedEnergyJ",5000000.},{"fusionContactWorkJ",50000.}};
            require(damage_propulsion_section(c,p,{x2,0.},.25,true,.65,1.,"impact",&budget),"no breach");
            require(flag(p,"cppFusionSplitPending"),"no structural loss");
            sim.split_disconnected();
            auto shape=geometry(sim);
            write_json_file(path+".new.save.json",sim.save());
            Simulation loaded(&c);
            loaded.restore(read_json_file(path+".new.save.json"));
            require(geometry(loaded)==shape,"new cells changed on reload");
            FusionRings material;
            double mass=0.;
            for(auto& body:loaded.ships)for(auto& part:body.parts){
                auto r=fusion_remaining(part,d);
                material.insert(material.end(),r.begin(),r.end());
                mass+=fusion_structure_mass(part,d).mass;
            }
            require(mass<number(check,"mass"),"no mass loss");
            require(!covered(material,{x2,0.}),"second strike missing");
            int samples=0;
            for(int i=-20;i<=20;++i)for(int j=-20;j<=20;++j){
                Vec2d q{x+.025*i,.025*j};
                if(covered(old,q))continue;
                ++samples;require(!covered(material,q),"original opening filled");
            }
            require(samples>0,"empty sample");
            summary[v]={{"oldCells",old.size()},{"oldMassKg",number(check,"mass")},{"remainingCells",material.size()},
                        {"remainingMassKg",mass},{"oldGapSamples",samples},{"bodies",loaded.ships.size()},
                        {"oldDamageIdentical",true},{"newDamageIdentical",true},{"noRegrowth",true},{"secondBreach",true}};
            std::cout<<v<<": "<<summary[v].dump()<<std::endl;
        }
        write_json_file(std::string(argv[1])+"/summary.json",summary);
    }catch(const std::exception& ex){std::cerr<<ex.what()<<std::endl;return 3;}
}