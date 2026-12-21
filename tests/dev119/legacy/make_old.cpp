// Linked against unmodified dev118 release objects. Let that engine make its own save.
#include "core/simulation.hpp"
#include "core/fusion_damage.hpp"
#include "core/fusion_structure.hpp"
#include <iostream>
using namespace moonflight;
int main(int argc,char** argv){
    if(argc!=2)return 2;
    try{
        Catalog c;c.load("godot/data");
        for(auto id:{"engine-daedalus-bronto","engine-daedalus-titan","engine-z-pinch"}){
            auto p=c.default_part(id,"p-probe");
            auto d=c.definition(p);
            auto v=text(d,"fusionVariant");
            Simulation sim(&c);
            sim.reset({{"name","legacy probe"},{"rootId","p-probe"},{"parts",Json::array({p})}},false);
            auto& part=sim.player()->parts.at(0);
            const double x=(v=="z-pinch"?.453:-.435)*number(d,"width");
            Json budget={{"depositedEnergyJ",250000.},{"fusionContactWorkJ",50000.}};
            if(!damage_propulsion_section(c,part,{x,0.},.01,true,.35,0.,"impact",&budget)||
               !part.contains("cppFusionRings"))throw std::runtime_error("dev118 could not cut "+v);
            sim.split_disconnected();
            auto& damaged=sim.player()->parts.at(0);
            auto path=std::string(argv[1])+"/"+v;
            write_json_file(path+".save.json",sim.save());
            write_json_file(path+".proof.json",Json{{"pointX",x},{"cells",damaged.at("cppFusionRings")},{"sections",damaged.at("cppSectionDamage")},{"mass",fusion_structure_mass(damaged,d).mass}});
            std::cout<<v<<" legacy cells "<<damaged.at("cppFusionRings").size()<<std::endl;
        }
    }catch(const std::exception& ex){std::cerr<<ex.what()<<std::endl;return 3;}
}