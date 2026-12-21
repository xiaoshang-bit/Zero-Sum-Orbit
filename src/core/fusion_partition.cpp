#include "fusion_partition.hpp"
#include <array>

namespace moonflight {
namespace {
double distance_squared(const FusionRings& cells,Vec2d p){
    double best=1.e100;
    for(const auto& cell:cells){
        auto a=cell.back();
        bool inside=true;
        for(auto b:cell){
            const auto v=b-a,w=p-a;
            inside=inside&&v.x*w.y-v.y*w.x>=-1.e-10;
            auto r=w-v*std::clamp(w.dot(v)/std::max(1.e-20,v.dot(v)),0.,1.);
            best=std::min(best,r.dot(r));
            a=b;
        }
        if(inside)return 0.;
    }
    return best;
}
bool reaches(const FusionRings& cells,double x,bool mount){
    for(const auto& cell:cells)for(auto v:cell)
        if(mount?v.x>=x-1.e-6:v.x<=x+1.e-6)return true;
    return false;
}
void isolate(Json& site){
    for(auto key:{"leakKgS","bufferKg","bufferSeconds"})site[key]=0.;
}
}

std::vector<Json> partition_fusion(const Json& source,const Json& def){
    const bool modular=source.contains("cppFusionModules");
    std::vector<std::string> masks;
    std::vector<FusionRings> islands;
    if(modular){
        masks=fusion_module_islands(source,def);
        for(const auto& mask:masks)islands.push_back(fusion_remaining(Json{{"cppFusionModules",mask}},def));
    }else islands=fusion_islands(source,def);
    if(islands.empty())return {};
    const double w=number(def,"width"),h=number(def,"height");
    const bool was_detached=flag(source,"cppFusionDetached");
    const auto variant=text(def,"fusionVariant");
    auto mount=std::find_if(islands.begin(),islands.end(),[&](const FusionRings& g){return reaches(g,.5*w,true);});
    if(mount!=islands.end()){
        if(modular)std::iter_swap(masks.begin(),masks.begin()+(mount-islands.begin()));
        std::iter_swap(islands.begin(),mount);
    }
    // A puncture on a newly empty face belongs to the nearest surviving
    // surface. Never copy the same fuel timer or impact cloud to every island.
    auto owner=[&](Vec2d point){
        size_t result=0;
        double best=1.e100;
        for(size_t i=0;i<islands.size();++i){
            const double d=distance_squared(islands[i],point);
            if(d<best){result=i;best=d;}
        }
        return result;
    };
    std::vector<Json> pieces;
    Json base=source;
    for(auto key:{"cppSectionDamage","cppImpactSites","cppFusionRings","cppFusionModules","cppFusionWear","cppFusionSplitPending","cppFusionEjecta"})
        base.erase(key);
    base["cppFusionOrigin"]=text(source,"cppFusionOrigin",text(source,"id"));
    int lost=int(number(source,"cppFusionLostVessels"));
    std::array<size_t,3> vessels{};
    if(variant=="bronto"||variant=="titan"){
        const bool titan=variant=="titan";
        const double cx=w*(.5-(titan?153./425.:143./479.));
        const double pitch=h*(titan?142./726.:84./648.);
        for(int j=0;j<3;++j){
            Vec2d center{cx,(j-1)*pitch};
            vessels[j]=owner(center);
            if(vessels[j]!=0||distance_squared(islands[0],center)>.25*pitch*pitch)lost|=1<<j;
        }
    }
    for(size_t i=0;i<islands.size();++i){
        auto& p=pieces.emplace_back(base);
        if(modular)p["cppFusionModules"]=masks[i];
        else p["cppFusionRings"]=fusion_rings_json(islands[i]);
        const bool detached=was_detached||i!=0||!reaches(islands[i],.5*w,true);
        if(detached)p["cppFusionDetached"]=true;
        if(detached||!reaches(islands[i],-.5*w,false)){
            p["cppFusionInert"]=true;
            p["enabled"]=false;
            p.erase("lastArmorImpact");
        }
        if(lost)p["cppFusionLostVessels"]=lost;
        if(i)p.erase("cppLastImpactS");
    }
    if(auto wear=source.find("cppFusionWear");wear!=source.end()){
        const auto& modules=fusion_module_cells(def);
        for(auto it=wear->begin();it!=wear->end();++it){
            const auto index=std::stoul(it.key());
            if(modular){
                for(size_t i=0;i<masks.size();++i)if(masks[i].at(index)=='1')
                    pieces[i]["cppFusionWear"][it.key()]=*it;
            }else pieces[owner(modules.at(index).front().front())]["cppFusionWear"][it.key()]=*it;
        }
    }
    for(const auto* key:{"cppSectionDamage","cppImpactSites"}){
        auto entries=source.find(key);
        if(entries==source.end())continue;
        const bool impact=std::string_view(key)=="cppImpactSites";
        for(auto site:*entries){
            const auto idx=int(number(site,"index",-1));
            const bool vessel=!impact&&text(site,"section")=="vessel"&&idx>=0&&idx<3;
            auto i=vessel?vessels[idx]:owner({number(site,"x"),number(site,"y")*(impact&&flag(source,"mirrored")?-1.:1.)});
            if(vessel&&(flag(pieces[i],"cppFusionDetached")||(lost&(1<<idx))))isolate(site);
            pieces[i][key].push_back(std::move(site));
        }
    }
    return pieces;
}
}
