#include "default_fleet.hpp"
#include "armor_frame.hpp"
#include "blueprint_design.hpp"
#include "collision.hpp"
#include <array>
#include <map>
#include <limits>
namespace moonflight {
namespace {
std::array<double,4> bounds(const Catalog& catalog,const Json& part){
    std::array<double,4> box{INFINITY,INFINITY,-INFINITY,-INFINITY};
    for(const auto& ring:part_surface_geometry(catalog,part,false))for(auto p:ring){box[0]=std::min(box[0],p.x);box[1]=std::min(box[1],p.y);box[2]=std::max(box[2],p.x);box[3]=std::max(box[3],p.y);}
    if(!std::isfinite(box[0]))throw std::invalid_argument("Default vessel has no mounting surface");return box;
}
double surface_separation(const Catalog& catalog,const Json& a,const Json& b){
    double best=INFINITY;
    for(const auto& aa:part_surface_geometry(catalog,a,false))for(const auto& bb:part_surface_geometry(catalog,b,false)){
        double gap=-INFINITY;for(const auto* ring:{&aa,&bb})for(size_t i=0;i<ring->size();++i){auto edge=(*ring)[(i+1)%ring->size()]-(*ring)[i];double length=edge.length();if(length<1e-12)continue;Vec2d n{-edge.y/length,edge.x/length};double alo=INFINITY,ahi=-INFINITY,blo=INFINITY,bhi=-INFINITY;for(auto v:aa){double x=v.dot(n);alo=std::min(alo,x);ahi=std::max(ahi,x);}for(auto v:bb){double x=v.dot(n);blo=std::min(blo,x);bhi=std::max(bhi,x);}gap=std::max({gap,blo-ahi,alo-bhi});}best=std::min(best,gap);
    }return best;
}
void dock(const Catalog& catalog,Json& part,const Json& parent,const Json& mount){
    auto a=bounds(catalog,parent),b=bounds(catalog,part);const auto side=text(mount,"side");double offset=number(mount,"offsetM");Vec2d inward;
    if(side=="right"){part["x"]=a[2]-b[0];part["y"]=number(parent,"y")+offset;inward={-1,0};}
    else if(side=="left"){part["x"]=a[0]-b[2];part["y"]=number(parent,"y")+offset;inward={1,0};}
    else if(side=="top"){part["x"]=number(parent,"x")+offset;part["y"]=a[3]-b[1];inward={0,-1};}
    else if(side=="bottom"){part["x"]=number(parent,"x")+offset;part["y"]=a[1]-b[3];inward={0,1};}
    else throw std::invalid_argument("Invalid default vessel mount side");
    if(surface_separation(catalog,part,parent)<=1e-7)return;
    double low=0,high=.05;const auto original=part;auto at=[&](double distance){Json value=original;value["x"]=number(original,"x")+inward.x*distance;value["y"]=number(original,"y")+inward.y*distance;return value;};
    while(surface_separation(catalog,at(high),parent)>0&&high<20)high*=2;
    if(surface_separation(catalog,at(high),parent)>0)throw std::invalid_argument("Default mount cannot reach its parent");
    for(int i=0;i<36;++i){double middle=(low+high)*.5;if(surface_separation(catalog,at(middle),parent)>0)low=middle;else high=middle;}part=at(high);
}
}
Json prepare_default_blueprints(const Catalog& catalog,const Json& inputs){
    Json result=Json::array();for(const auto& raw:inputs){
        if(number(raw,"defaultLayoutVersion")!=1){result.push_back(raw);continue;}
        Json blueprint=raw,parts=Json::array();std::map<std::string,size_t> known;
        for(const auto& item:raw.at("parts")){
            Json part=catalog.default_part(text(item,"typeId"),text(item,"id"));for(const auto& field:item.items())if(field.key()!="defaultMount"&&field.key()!="defaultFrameHost")part[field.key()]=field.value();
            // Catalogue defaults initially describe one launcher cell. Resolve
            // the authored count before any geometry/definition query.
            if(item.contains("cellCount")){part.erase("ammoSlots");part["ammo"]=number(part,"cellCount",1);}
            if(item.contains("defaultFrameHost")){auto host=known.find(text(item,"defaultFrameHost"));if(host==known.end())throw std::invalid_argument("Unknown default frame host");fit_armor_frame(catalog,part,parts.at(host->second));}
            else if(item.contains("defaultMount")){auto parent=known.find(text(item["defaultMount"],"parentId"));if(parent==known.end())throw std::invalid_argument("Unknown default mount parent");try{dock(catalog,part,parts.at(parent->second),item["defaultMount"]);}catch(const std::exception& error){throw std::invalid_argument("Default mount "+text(raw,"name")+" / "+text(part,"id")+": "+error.what());}}
            if(!known.emplace(text(part,"id"),parts.size()).second)throw std::invalid_argument("Duplicate default vessel part");parts.push_back(std::move(part));
        }
        blueprint.erase("defaultLayoutVersion");blueprint["parts"]=std::move(parts);blueprint=pristine_design_blueprint(catalog,blueprint);
        auto components=catalog.components(blueprint["parts"]);if(components.size()!=1)throw std::invalid_argument("Default vessel has disconnected real mounts: "+text(blueprint,"name"));
        for(const auto& part:blueprint["parts"])if(is_armor_frame(part)&&armor_frame_anchor(catalog,part,blueprint["parts"]).empty())throw std::invalid_argument("Default armor frame is not fitted to its cylinder");
        result.push_back(std::move(blueprint));
    }return result;
}
Json instantiate_default_vessel(const Json& source,const std::string& prefix){
    Json result=source;std::map<std::string,std::string> ids;size_t index=0;for(const auto& part:source.at("parts"))ids.emplace(text(part,"id"),prefix+"-"+std::to_string(++index));
    result["rootId"]=ids.at(text(source,"rootId"));for(auto& part:result["parts"]){const auto old=text(part,"id");part["id"]=ids.at(old);if(part.contains("frameHostId"))part["frameHostId"]=ids.at(text(part,"frameHostId"));if(part.contains("frameProtectedIds")){Json protected_ids=Json::array();for(const auto& id:part["frameProtectedIds"])if(ids.count(id.get<std::string>()))protected_ids.push_back(ids.at(id.get<std::string>()));part["frameProtectedIds"]=std::move(protected_ids);}}
    return result;
}
}
