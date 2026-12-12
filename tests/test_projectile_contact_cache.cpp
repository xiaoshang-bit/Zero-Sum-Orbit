#include "core/projectile_contact_cache.hpp"
#include "core/flight_optical_sink.hpp"
#include "core/simulation.hpp"
#include <iostream>
#include <stdexcept>

using namespace moonflight;
using namespace moonflight::projectile_contact_detail;
namespace {
size_t checks=0;
std::string stage;
void check(bool okay,const std::string& reason){++checks;if(!okay)throw std::runtime_error(stage+": "+reason);}
LocalBounds original_bounds(const Catalog& catalog,const Json& part){
    LocalBounds result;
    for(const auto& ring:catalog.collision_polygons(part,true))for(auto vertex:ring){
        result.min_x=std::min(result.min_x,vertex.x);result.min_y=std::min(result.min_y,vertex.y);
        result.max_x=std::max(result.max_x,vertex.x);result.max_y=std::max(result.max_y,vertex.y);
    }
    return result;
}
bool original_inside(const Catalog& catalog,const Json& parts,const std::string& id,Vec2d point,double pad){
    for(const auto& part:parts)if(text(part,"id")==id&&original_bounds(catalog,part).contains(point,pad))return true;
    return false;
}
struct NoopSink final:FlightOpticalSink{
    void round_segment(const Json&,const State&,const State&) override{}
    void contact(const Json&) override{}
};
struct EditingSink final:FlightOpticalSink{
    Ship& ship;
    explicit EditingSink(Ship& value):ship(value){}
    void round_segment(const Json&,const State&,const State&) override{}
    void contact(const Json&) override{ship.parts[0]["id"]="callback-renamed";ship.parts[0]["size"]["width"]=4.0;}
};
}

int main(int argc,char** argv){try{
    Catalog catalog;catalog.load(argc>1?argv[1]:"godot/data");
    int owner=0,other_owner=0;uint64_t epoch=catalog.definition_epoch();
    PartBoundsCache cache;size_t builds=0;
    auto part=catalog.default_part("tank-small","part-a");part["size"]={{"width",2.0},{"height",1.0}};
    Json parts=Json::array({part});
    auto query=[&](const std::string& id,Vec2d at,double pad=.01){
        const bool result=cache.contains(&owner,parts,epoch,id,at,pad,[&](const Json& item,size_t){++builds;return original_bounds(catalog,item);});
        check(result==original_inside(catalog,parts,id,at,pad),"cached result differs from original all-part scan");return result;
    };
    stage="stable repeated continuation";
    check(query("part-a",{0,0}),"initial inside point");const size_t first_builds=builds;
    for(int i=0;i<20;++i){query("part-a",{0,0});query("part-a",{100,100});}
    check(builds==first_builds,"same phase reuses AABB instead of rebuilding collision polygons");
    query("missing-id",{0,0});check(builds==first_builds,"missing ID does not build any geometry");
    const auto initial=original_bounds(catalog,parts[0]);
    query("part-a",{initial.max_x+.02,0},.02);query("part-a",{initial.max_x+.020001,0},.02);
    query("part-a",{initial.max_x+.02,0},-.02);query("part-a",{0,0},std::numeric_limits<double>::quiet_NaN());

    stage="dead and detached all-part lookup";
    parts[0]["destroyed"]=true;check(query("part-a",{0,0}),"dead part keeps its original continuation geometry");
    check(builds==first_builds+1,"live-to-dead transition refreshes AABB rather than assuming alive-only hull data");
    parts[0]["attached"]=false;query("part-a",{0,0});check(builds==first_builds+2,"attached transition is observed within the same cache phase");
    parts[0]["destroyed"]=false;parts[0]["attached"]=true;query("part-a",{0,0});check(builds==first_builds+3,"restored live flags refresh continuation bounds");

    stage="geometry writers invalidate only affected bounds";
    parts[0]["size"]["width"]=4.0;cache.invalidate_part(parts[0]);query("part-a",{1.5,0});
    auto gun=catalog.default_part("gun-ciws-phalanx","part-gun",10,0);parts.push_back(gun);
    query("part-gun",{10,0});const auto before_aim=builds;
    parts[1]["gunAimAngle"] = .57;cache.invalidate_part(parts[1]);
    for(double x:{8.0,9.5,10.0,11.5,13.0})for(double y:{-2.0,0.0,2.0})query("part-gun",{x,y});
    check(builds==before_aim+1,"turret change rebuilds once then reuses exact changed bounds");
    parts[0]["armor"]=Json::array({{{"id","test-armor"},{"materialId","M-14"},{"thicknessMm",50.0},{"gapMm",25.0}}});
    cache.invalidate_part(parts[0]);query("part-a",{2.02,0});
    parts[0]["typeId"]="crew-cabin";cache.invalidate_part(parts[0]);query("part-a",{0,0});
    cache.invalidate(&owner);const auto before_owner=builds;query("part-a",{0,0});check(builds==before_owner+1,"whole-hull writer invalidates owner geometry and bindings");

    stage="duplicate and absent IDs preserve original order";
    auto duplicate=part;duplicate["x"]=100.;parts=Json::array({part,duplicate});cache.invalidate(&owner);
    check(query("part-a",{0,0}),"first duplicate can retain skip");
    check(query("part-a",{100,0}),"later duplicate retains skip when first matching box misses");
    query("part-a",{50,0});parts[0]["destroyed"]=true;query("part-a",{0,0});
    parts[0].erase("id");parts[1]["id"]="";cache.invalidate(&owner);
    query("",{0,0});query("",{100,0});
    stage="array membership and epoch boundaries";
    parts=Json::array({part});cache.invalidate(&owner);query("part-a",{0,0});
    auto added=part;added["id"]="part-added";added["x"]=25.;parts.push_back(added);query("part-added",{25,0});
    parts.erase(parts.begin());query("part-added",{25,0});
    const auto before_epoch=builds;++epoch;query("part-added",{25,0});check(builds==before_epoch+1,"catalog epoch invalidates prior bounds");
    const auto before_other=builds;
    check(cache.contains(&other_owner,parts,epoch,"part-added",{25,0},.01,[&](const Json& item,size_t){++builds;return original_bounds(catalog,item);}),"another owner resolves its own binding");
    check(builds==before_other+1,"different hull owners never borrow each other's cached records");
    cache.clear();const auto before_clear=builds;query("part-added",{25,0});check(builds==before_clear+1,"a new phase starts without old bindings");

    stage="continuation marker transaction";
    auto skip=[&](Json& packet,const std::string& ship_id,Vec2d at,bool use_cache){
        if(text(packet,"contactSkipShipId")!=ship_id)return std::string();
        const auto id=text(packet,"contactSkipPartId");const double pad=number(packet,"radiusM",.01)+.0001;
        const bool inside=use_cache?cache.contains(&owner,parts,epoch,id,at,pad,[&](const Json& item,size_t){++builds;return original_bounds(catalog,item);}):original_inside(catalog,parts,id,at,pad);
        if(inside)return id;
        packet.erase("contactSkipShipId");packet.erase("contactSkipPartId");return std::string();
    };
    for(Vec2d at:std::vector<Vec2d>{{25,0},{100,100}}){
        Json packet={{"contactSkipShipId","hull"},{"contactSkipPartId","part-added"},{"radiusM",.02}},reference=packet;
        check(skip(packet,"hull",at,true)==skip(reference,"hull",at,false)&&packet==reference,"cached continuation clears/retains markers at the original point");
    }
    Json untouched={{"contactSkipShipId","different-hull"},{"contactSkipPartId","part-added"}};const auto before=untouched;
    check(skip(untouched,"hull",{100,100},true).empty()&&untouched==before,"different ship never clears continuation markers");

    stage="explicit read-only optical subscription boundaries";
    Simulation world(&catalog),other_world(&catalog);NoopSink sink;
    check(FlightOpticalSubscription::continuation_cache_allowed(world),"no sink permits internal phase cache");
    {
        FlightOpticalSubscription unknown(&world,&sink);
        check(!FlightOpticalSubscription::continuation_cache_allowed(world),"old two-argument unknown callback disables new cache");
        check(FlightOpticalSubscription::for_world(world)==&sink,"permission gate does not change callback routing");
        {
            FlightOpticalSubscription audited(&world,&sink,true);
            check(FlightOpticalSubscription::continuation_cache_allowed(world),"audited read-only sink opts in");
            {FlightOpticalSubscription nested_unknown(&world,&sink);check(!FlightOpticalSubscription::continuation_cache_allowed(world),"nested unknown callback disables cache");}
            check(FlightOpticalSubscription::continuation_cache_allowed(world),"nested callback exit restores read-only promise");
        }
        check(!FlightOpticalSubscription::continuation_cache_allowed(world),"audited scope exit restores original unknown callback");
        {FlightOpticalSubscription other(&other_world,&sink,true);check(FlightOpticalSubscription::continuation_cache_allowed(world),"different active world has no callback for queried world");}
        check(!FlightOpticalSubscription::continuation_cache_allowed(world),"different-world nested exit restores original restriction");
        {FlightOpticalSubscription no_sink(&world,nullptr);check(FlightOpticalSubscription::continuation_cache_allowed(world),"null sink has no unknown callback");}
        check(!FlightOpticalSubscription::continuation_cache_allowed(world),"null sink scope exit restores restriction");
    }
    check(FlightOpticalSubscription::continuation_cache_allowed(world)&&!FlightOpticalSubscription::for_world(world),"subscription destruction restores absent sink and permission");
    Ship callback_ship;callback_ship.parts=Json::array({part});EditingSink editing(callback_ship);
    {
        FlightOpticalSubscription unrestricted(&world,&editing);
        check(!FlightOpticalSubscription::continuation_cache_allowed(world),"editing sink remains on uncached original path");
        FlightOpticalSubscription::for_world(world)->contact(Json::object());
        check(text(callback_ship.parts[0],"id")=="callback-renamed"&&original_inside(catalog,callback_ship.parts,"callback-renamed",{1.5,0},.01),"unknown callback can still change ID and geometry for the next original scan");
    }
    std::cout<<Json{{"passed",true},{"assertions",checks},{"boundsBuilds",builds},{"scope","phase-bound all-part continuation AABB reuse; dead/detached transitions, duplicate ID order, geometry invalidation, marker clearing and opt-in read-only/nested optical subscriptions; no cross-step/public mutation certificate"}}.dump()<<std::endl;
    return 0;
}catch(const std::exception& error){std::cerr<<Json{{"passed",false},{"assertions",checks},{"error",error.what()}}.dump()<<std::endl;return 1;}}
