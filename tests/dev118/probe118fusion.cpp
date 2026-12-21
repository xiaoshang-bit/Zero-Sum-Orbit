#include "core/fusion_structure.hpp"
#include "core/fusion_geometry.hpp"
#include <iostream>
#include <random>
#include <chrono>
using namespace moonflight;
Json metrics=Json::object();
int hits=0,tries=0,limit=0,validations=0;
size_t max_ejecta=0;
double mass_error=0.,inertia_error=0.,ejecta_error=0.;
void require(bool b,const char* what){if(!b)throw std::runtime_error(what);}
void protocol(Json& p,const Json& d,Vec2d q,double r){
    p.erase("cppFusionEjecta");auto before=fusion_structure_mass(p,d);
    bool changed=cut_fusion_structure(p,d,q,r);
    auto after=fusion_structure_mass(p,d);
    ++tries;
    if(!changed){require(before.mass==after.mass,"mass changed after failed cut");return;}
    ++hits;
    require(after.mass<before.mass,"increased mass");
    auto fragments=p.at("cppFusionEjecta");max_ejecta=std::max(max_ejecta,fragments.size());
    if(fragments.size()>64)++limit;
    {
        Json packet={{"cppFusionRings",fragments}};
        auto loss=fusion_structure_mass(packet,d);
        ejecta_error=std::max(ejecta_error,std::abs(loss.mass+after.mass-before.mass));
        require(std::abs(loss.mass+after.mass-before.mass)<.0001,"missing mass");
    }
    require(!cut_fusion_structure(p,d,q,r),"repeated cut at empty area");
}
void validate(Json p,const Json& d){
    ++validations;
    auto copy=Json::parse(p.dump());
    validate_fusion_structure(copy,d);
    auto m=fusion_structure_mass(p,d);
    auto islands=fusion_islands(p,d);
    double mass=0,ix=0;
    for(auto& g:islands){
        Json part={{"cppFusionRings",fusion_rings_json(g)}};
        auto w=fusion_structure_mass(part,d);
        mass+=w.mass;ix+=w.inertia;
        require(w.mass>0&&w.inertia>=(w.moment_x*w.moment_x+w.moment_y*w.moment_y)/w.mass,"bad moment");
        require(fusion_islands(part,d).size()==1,"lost connectivity");
    }
    mass_error=std::max(mass_error,std::abs(mass-m.mass));inertia_error=std::max(inertia_error,std::abs(ix-m.inertia));
    require(std::abs(mass-m.mass)<.0001&&std::abs(ix-m.inertia)<.01,"split mass/inertia loss");
}
void test(const Json& d){
    Json p=Json::object();
    auto variant=text(d,"fusionVariant");
    auto& log=metrics["engines"][variant];
    log["initial_cells"]=fusion_remaining(p,d).size();
    log["initial_mass_kg"]=fusion_structure_mass(p,d).mass;
    require(fusion_islands(p,d).size()==1,"unhit engine not connected");
    require(std::abs(fusion_structure_mass(p,d).mass-number(d,"dryMassKg"))<.001,"stock kg");
    if(variant=="bronto"){
        for(double y:{-10.,-6.,-2.,2.,6.,10.})protocol(p,d,{19.1,y},2.25);
    }else if(variant=="titan"){
        for(double y:{-19.17,-10.6,-7.2,7.2,10.6,19.17})protocol(p,d,{65.,y},1.);
    }else for(double x:{0.,10.8})for(int n:{23,15,0,-15,-23})protocol(p,d,{x,19.25*n/91.},.8);
    std::cout<<variant<<" targeted groups="<<fusion_islands(p,d).size()<<std::endl;validate(p,d);
    auto pieces=fusion_islands(p,d);
    require(pieces.size()==(variant=="z-pinch"?3:2),"wrong partition");
    log["targeted_parts"]=pieces.size();
    for(auto& g:pieces)log["targeted_masses_kg"].push_back(fusion_structure_mass({{"cppFusionRings",fusion_rings_json(g)}},d).mass);
    // Large one-shot cuts test the transient clipping array independently
    // of the downstream cap on dynamic rigid bodies.
    Json wide=Json::object();
    const double radius=.38*number(d,"width");
    protocol(wide,d,{0.,0.},radius);
    log["wide_probe"]={{"radius_m",radius},{"cut_cells",wide.at("cppFusionEjecta").size()},{"remaining_groups",fusion_islands(wide,d).size()}};
    require(wide.at("cppFusionEjecta").size()>64,"wide fixture should cut more than 64 cells");
    std::cout<<variant<<" wide="<<log.at("wide_probe").dump()<<std::endl;
    const int initial_hits=hits;
    size_t max_cells=0,max_vertices=0,max_bytes=0;
    auto shell=fusion_remaining(Json::object(),d);std::mt19937 rng(983);
    for(int repeat=0;repeat<3;++repeat){
        auto begin=std::chrono::steady_clock::now();p=Json::object();
        for(int i=1;i<=125;++i){
            auto& cell=shell[rng()%shell.size()];
            auto a=cell[rng()%cell.size()],b=cell[rng()%cell.size()];
            auto q=a+(b-a)*(.0001*(rng()%10000));double r=.05+.001*(rng()%1300);
            try{
                protocol(p,d,q,r);
                if(i%20==0||i==125)validate(p,d);
            }catch(std::exception& e){
                std::cout<<"FAILED "<<variant<<" repeat="<<repeat<<" shot="<<i<<" "<<e.what()<<std::endl;
                write_json_file("build/truss_dev118/probe118fusion_failed.json",p);throw;
            }
        }
        auto n=fusion_remaining(p,d);
        size_t vertices=0;for(auto& face:n)vertices+=face.size();
        max_vertices=std::max(max_vertices,vertices);
        max_cells=std::max(max_cells,n.size());max_bytes=std::max(max_bytes,p.dump().size());
        auto ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin).count();
        std::cout<<variant<<" random="<<repeat<<" cells="<<p["cppFusionRings"].size()<<" bytes="<<p.dump().size()<<" groups="<<fusion_islands(p,d).size()<<" ms="<<ms<<std::endl;
    }
    log["random_attempts"]=375;log["fresh_material_intersections"]=hits-initial_hits;
    log["peak_final_cells"]=max_cells;log["peak_final_vertices"]=max_vertices;log["peak_final_bytes"]=max_bytes;
}
int main(){for(auto& d:read_json_file("godot/data/parts_52.json"))if(d.contains("fusionVariant"))test(d);
    metrics["checks"]={{"attempts",tries},{"repeat_same_cut_unchanged",hits},{"serialized_roundtrips",validations},
        {"cuts_over_64_cells",limit},{"max_cells_in_cut",max_ejecta},{"max_mass_delta_kg",mass_error},{"max_ejecta_balance_delta_kg",ejecta_error},{"max_inertia_delta_kg_m2",inertia_error}};
    metrics["seed"]=983;metrics["passed"]=true;
    write_json_file("build/truss_dev118/probe118fusion.metrics.json",metrics);
}