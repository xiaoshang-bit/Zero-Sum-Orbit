#include "decal_catalog.hpp"
#include "catalog.hpp"
#include "tank_materials.hpp"
#include "crew_model.hpp"
#include "armor_frame.hpp"
#include <map>
#include <set>

namespace moonflight {
namespace {
struct ShellNode {size_t index;double station=0,length=0,radius=0,cap=0,padding=0;bool forward=true,support=false;};
bool joinable(const Catalog& c,const Json& p){if(is_armor_frame(p))return false;const auto& b=c.parts.at(text(p,"typeId"));const auto cat=text(b,"category");return flag(b,"armorAllowed",cat=="tank"||cat=="crew")&&(cat!="tank"||(text(p,"tankModel")=="capsule"&&tank_has_frame(p)))&&(cat!="crew"||crew_has_frame(p));}
ShellNode node(const Catalog& c,const Json& p,size_t index){const auto& b=c.parts.at(text(p,"typeId"));double w=number(b,"width"),h=number(b,"height");if(p.contains("size")){w=number(p["size"],"width",w);h=number(p["size"],"height",h);}if(number(b,"plateDepthM")>0)std::swap(w,h);auto cat=text(b,"category");double padding=cat=="tank"&&tank_has_frame(p)?tank_frame_offset(w,h):cat=="crew"&&crew_has_frame(p)?crew_frame_offset(w,h):0;return {index,0,w,h/2+padding,cat=="tank"||padding>0?0:cat=="crew"?std::min(w*.22,h*.35):0,padding,true,flag(b,"armorSupport")};}
Json own_profile(const ShellNode& n){return Json::array({{{"x",-n.length/2+n.cap-n.padding},{"r",n.radius}},{{"x",n.length/2-n.cap+n.padding},{"r",n.radius}}});}
double radius_at(const std::vector<Vec2d>& nodes,double x){if(nodes.empty()||x<nodes.front().x-1e-8||x>nodes.back().x+1e-8)return 0;for(size_t i=1;i<nodes.size();++i)if(x<=nodes[i].x+1e-9){auto a=nodes[i-1],b=nodes[i];return std::abs(b.x-a.x)<1e-10?std::max(a.y,b.y):a.y+(b.y-a.y)*(x-a.x)/(b.x-a.x);}return nodes.back().y;}
std::vector<Vec2d> sorted_nodes(std::vector<Vec2d> nodes){std::sort(nodes.begin(),nodes.end(),[](auto a,auto b){return a.x<b.x;});std::vector<Vec2d> out;for(auto n:nodes){if(!out.empty()&&std::abs(out.back().x-n.x)<1e-9)out.back().y=std::max(out.back().y,n.y);else out.push_back(n);}return out;}
}

// Port of the HTML tankChain / syncTankShells / supportShellProfile behavior.
// Profiles are derived in metres; every group member keeps its own resources.
void Catalog::sync_armor_shells(Json& ps,bool repair) const {
    std::map<std::string,std::vector<size_t>> groups;
    for(size_t i=0;i<ps.size();++i){auto& p=ps[i];p.erase("tankShell");p.erase("tankShellSupport");p.erase("tankShellMaxRadius");if(!parts.contains(text(p,"typeId"))||!joinable(*this,p)){if(repair)p.erase("tankGroupId");continue;}auto n=node(*this,p,i);p["tankShell"]=own_profile(n);if(!text(p,"tankGroupId").empty())groups[text(p,"tankGroupId")].push_back(i);}
    for(const auto& group:groups){const auto& ids=group.second;if(ids.empty())continue;auto& anchor=ps[ids.front()];double angle=number(anchor,"angle");Vec2d axis{std::cos(angle),std::sin(angle)},origin{number(anchor,"x"),number(anchor,"y")};std::vector<ShellNode> chain;bool valid=ids.size()>1,support=false;
        for(auto i:ids){const auto& p=ps[i];auto n=node(*this,p,i);auto offset=Vec2d{number(p,"x"),number(p,"y")}-origin;n.station=offset.dot(axis);n.forward=std::cos(number(p,"angle")-angle)>0;valid=valid&&std::abs(std::sin(number(p,"angle")-angle))<=1e-6&&std::abs(-offset.x*axis.y+offset.y*axis.x)<=.005;support=support||n.support;chain.push_back(n);}
        std::sort(chain.begin(),chain.end(),[](auto a,auto b){return a.station<b.station;});
        if(!support)for(size_t i=1;i<chain.size();++i)valid=valid&&std::abs(chain[i].station-chain[i].length/2-chain[i-1].station-chain[i-1].length/2)<=.005;
        if(!valid){if(repair)for(auto i:ids)ps[i].erase("tankGroupId");continue;}
        // Destroyed members split the existing fairing into surviving sections.
        std::vector<std::vector<ShellNode>> sections(1);for(auto n:chain){if(flag(ps[n.index],"destroyed")||!flag(ps[n.index],"attached",true)){if(!sections.back().empty())sections.emplace_back();continue;}sections.back().push_back(n);}
        for(const auto& list:sections){if(list.empty())continue;double max_radius=0;for(auto n:list)max_radius=std::max(max_radius,n.radius);
            std::vector<Vec2d> envelope;
            if(support){std::vector<Vec2d> controls;std::vector<std::vector<Vec2d>> cores;for(auto n:list){controls.push_back({n.station-n.length/2+n.cap-n.padding,n.radius});controls.push_back({n.station+n.length/2-n.cap+n.padding,n.radius});if(!n.support){std::vector<Vec2d> core;for(int side:{-1,1})for(int j=0;j<=20;++j){double a=side>0?PI*j/40:PI/2+PI*j/40;double x=side*(n.length/2-n.cap)+n.cap*std::cos(a),r=n.radius*std::sin(a);core.push_back({n.station+(n.forward?x:-x),r});}cores.push_back(sorted_nodes(std::move(core)));}}
                controls=sorted_nodes(std::move(controls));std::set<double> stations;for(auto q:controls)stations.insert(q.x);for(const auto& core:cores)for(auto q:core)if(q.x>controls.front().x&&q.x<controls.back().x)stations.insert(q.x);
                // Add exact crossings so a narrow support never clips a rounded cap.
                for(const auto& core:cores)for(size_t i=1;i<controls.size();++i)for(size_t j=1;j<core.size();++j){double lo=std::max(controls[i-1].x,core[j-1].x),hi=std::min(controls[i].x,core[j].x);if(hi-lo<1e-9)continue;double dl=radius_at({controls[i-1],controls[i]},lo)-radius_at({core[j-1],core[j]},lo),dr=radius_at({controls[i-1],controls[i]},hi)-radius_at({core[j-1],core[j]},hi);if(dl*dr<0)stations.insert(lo+(hi-lo)*dl/(dl-dr));}
                for(double x:stations){double r=radius_at(controls,x);for(const auto& core:cores)r=std::max(r,radius_at(core,x));while(envelope.size()>1){auto a=envelope[envelope.size()-2],b=envelope.back();if(std::abs((b.y-a.y)*(x-b.x)-(r-b.y)*(b.x-a.x))>1e-9)break;envelope.pop_back();}envelope.push_back({x,r});}
            }
            for(size_t i=0;i<list.size();++i){auto n=list[i];std::vector<Vec2d> profile;
                if(support&&!envelope.empty()){double lo=i?(list[i-1].station+n.station)/2:envelope.front().x,hi=i+1<list.size()?(list[i+1].station+n.station)/2:envelope.back().x;lo=std::max(lo,envelope.front().x);hi=std::min(hi,envelope.back().x);profile.push_back({lo-n.station,radius_at(envelope,lo)});for(auto q:envelope)if(q.x>lo+1e-9&&q.x<hi-1e-9)profile.push_back({q.x-n.station,q.y});profile.push_back({hi-n.station,radius_at(envelope,hi)});}
                else {if(i){auto p=list[i-1];double f=p.cap+n.cap>0?p.cap/(p.cap+n.cap):.5;profile.push_back({-n.length/2,p.radius+(n.radius-p.radius)*f});}profile.push_back({-n.length/2+n.cap-(i?0:n.padding),n.radius});profile.push_back({n.length/2-n.cap+(i+1<list.size()?0:n.padding),n.radius});if(i+1<list.size()){auto q=list[i+1];double f=n.cap+q.cap>0?n.cap/(n.cap+q.cap):.5;profile.push_back({n.length/2,n.radius+(q.radius-n.radius)*f});}}
                if(!n.forward){for(auto& q:profile)q.x=-q.x;std::reverse(profile.begin(),profile.end());}Json encoded=Json::array();for(auto q:profile)encoded.push_back({{"x",q.x},{"r",q.y}});ps[n.index]["tankShell"]=encoded;ps[n.index]["tankShellSupport"]=support;ps[n.index]["tankShellMaxRadius"]=max_radius;
            }
        }
    }
}

Json Catalog::cost_estimate(const Json& ps) const {
    // Layer samples mutate in place; they must not reuse the simulation's
    // immutable-per-tick shortcut while accumulating each layer's own price.
    struct CostCacheScope {bool& enabled;bool previous;explicit CostCacheScope(bool& value):enabled(value),previous(value){enabled=false;}~CostCacheScope(){enabled=previous;}} cache_scope(tick_cache_enabled_);
    double core=0,armor=0,fuel=0,decals=0,tank_material=0,tank_frame=0,crew_frame=0,independent_frame=0;
    static const std::map<std::string,double> rates{{"tank",18},{"engine",220},{"crew",120},{"power",90},{"thermal",45},{"rcs",260},{"control",500},{"sensor",800},{"weapon",450},{"structure",12}},liquid_rates{{"liquid-oxygen",.3},{"kerosene",1.5},{"liquid-methane",1},{"liquid-hydrogen",6}};
    for(const auto& p:ps){
        decals+=part_decal_cost(p);
        const auto& d=definition(p);auto cat=text(d,"category");double rate=rates.count(cat)?rates.at(cat):30;
        if(number(d,"plateDepthM")>0)rate=number(materials.at(text(p,"plateMaterialId","M-14")),"priceUSDkg",25);
        if(is_armor_frame(p))independent_frame+=number(d,"frameMaterialCostUSD");else if((d.contains("fusionVariant")||d.contains("sphereVariant")||d.contains("ntrVariant")||d.contains("chemicalVariant")||d.contains("rcsVariant")||d.contains("batteryVariant")||d.contains("ciwsVariant")||d.contains("vlsVariant")||text(d,"generatorKind")=="rtg")&&number(d,"baseCostUSD")>0)core+=number(d,"baseCostUSD");else core+=(number(d,"coreDryMassKg",number(d,"dryMassKg"))-number(d,"tankFrameMassKg")-number(d,"crewFrameMassKg"))*rate;
        tank_material+=number(d,"tankMaterialCostUSD");tank_frame+=number(d,"tankFrameCostUSD");crew_frame+=number(d,"crewFrameCostUSD");
        auto sample=p;sample["armor"]=Json::array();double previous=0;
        for(const auto& l:p.value("armor",Json::array())){sample["armor"].push_back(l);double mass=number(definition(sample),"armorMassKg");armor+=(mass-previous)*number(materials.at(text(l,"materialId")),"priceUSDkg",25);previous=mass;}
        auto id=text(p,"fuelId");double liquid_price=liquid_rates.count(id)?liquid_rates.at(id):2;if(liquids.contains(id))liquid_price=number(liquids.at(id),"priceUSDkg",liquid_price);fuel+=std::max(0.,number(p,"fuelKg"))*liquid_price;
    }
    return {{"coreUSD",core},{"armorUSD",armor},{"fuelUSD",fuel},{"tankMaterialUSD",tank_material},{"tankFrameUSD",tank_frame},{"crewFrameUSD",crew_frame},{"frameUSD",independent_frame},{"decalUSD",decals},{"totalUSD",core+armor+fuel+tank_material+tank_frame+crew_frame+independent_frame+decals}};
}
}
