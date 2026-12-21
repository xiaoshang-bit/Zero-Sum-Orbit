#include "debris.hpp"
#include "local_vacuum_motion.hpp"
#include "collision.hpp"
#include "systems.hpp"
#include "cheats.hpp"
#include "thermal.hpp"
#include "damage_effects.hpp"
#include "flight_optical_sink.hpp"
#include "reactor.hpp"
#include "rtg.hpp"
#include "armor_frame.hpp"
#include "tank_venting.hpp"
#include "truss_geometry.hpp"
#include "fusion_structure.hpp"
#include "simulation_workers.hpp"
#include <array>
#include <unordered_map>
namespace moonflight {
namespace {
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true);}
bool reactor_part(const Simulation& sim,const Json& part){auto it=sim.catalog->parts.find(text(part,"typeId"));return it!=sim.catalog->parts.end()&&is_fission_reactor(*it);}
unsigned char debris_kind(const Simulation& sim,const Json& part){
    auto type=part.find("typeId");const auto found=type!=part.end()&&type->is_string()?sim.catalog->parts.find(type->get_ref<const std::string&>()):sim.catalog->parts.find("");
    if(found==sim.catalog->parts.end())return 0;
    return static_cast<unsigned char>((is_fission_reactor(*found)?1:0)|(is_rtg(*found)?2:0));
}
bool hot_inventory(const Json& part,unsigned char kind){
    return ((kind&1)&&!flag(part,"reactorThermalTransferred")&&(reactor_inventory_energy(part)>1e-6||number(part,"temperatureK",285)>300.))||((kind&2)&&rtg_source_fraction(part)>0);
}
bool wet_fluid(const Json& part){return flag(part,"cppFluidRemnant")&&number(part,"fuelKg")>1e-9;}
bool rtg_part(const Simulation& sim,const Json& part){auto it=sim.catalog->parts.find(text(part,"typeId"));return it!=sim.catalog->parts.end()&&is_rtg(*it);}
bool hot_reactor(const Simulation& sim,const Json& part){return (reactor_part(sim,part)&&!flag(part,"reactorThermalTransferred")&&(reactor_inventory_energy(part)>1e-6||number(part,"temperatureK",285)>300.))||(rtg_part(sim,part)&&rtg_source_fraction(part)>0);}
Vec2d position(State s){return {s.x,s.y};}
State state_of(const Json& d){auto nested=d.find("s");return state_from_json(nested==d.end()?d:*nested);}
void store(Json& d,State s){
    static const std::array<std::string,7> keys={"omega","t","theta","vx","vy","x","y"};
    const std::array<double,7> values={s.omega,s.t,s.theta,s.vx,s.vy,s.x,s.y};
    auto nested=d.find("s");bool normalized=nested!=d.end()&&nested->is_object()&&nested->size()==keys.size();
    if(normalized){size_t i=0;for(const auto& field:nested->items())if(field.key()!=keys[i++]){normalized=false;break;}}
    // The ordinary physical fragment already has this exact seven-key schema.
    // Replace only its scalar values instead of allocating/freeing a new map
    // for every fragment at every substep. Imported extras still normalize by
    // the original complete state replacement rather than persisting silently.
    if(normalized){size_t i=0;for(auto& field:nested->items())field.value()=values[i++];}
    else d["s"]=state_to_json(s);
    // These aliases are ordered in the JSON object. Walk the intervening keys
    // once rather than repeating seven tree searches for every physical body.
    auto& fields=d.get_ref<Json::object_t&>();auto field=fields.lower_bound(keys[0]);
    for(size_t i=0;i<keys.size();++i){
        while(field!=fields.end()&&field->first<keys[i])++field;
        if(field!=fields.end()&&field->first==keys[i])field->second=values[i];
        else field=fields.emplace_hint(field,keys[i],values[i]);
        ++field;
    }
}
Json placed(const Json& part,State s,const Json& mass){auto q=part;auto cm=mass.value("com",Json::object());auto offset=rotate(Vec2d{number(part,"x"),number(part,"y")}-Vec2d{number(cm,"x"),number(cm,"y")},s.theta);q["x"]=s.x*1000+offset.x;q["y"]=s.y*1000+offset.y;q["angle"]=s.theta+number(part,"angle");return q;}
void lifecycle_count(Simulation& sim,const char* cause,size_t amount=1){
    if(!sim.settings.contains("combatBenchmark"))return;
    auto& counts=sim.settings["combatBenchmark"]["debrisLifecycle"];
    counts[cause]=number(counts,cause)+amount;
}
void lifecycle_current(Simulation& sim){if(sim.settings.contains("combatBenchmark"))sim.settings["combatBenchmark"]["debrisLifecycle"]["current"]=sim.debris.size();}
void destroy(Simulation& sim,Json& d,const std::string& reason){d["destroyed"]=true;d["health"]=0;if(d.contains("fuelKg"))d["fuelKg"]=0;d["reason"]=reason;for(auto& ship:sim.ships)for(auto& part:ship.parts)if(text(part,"id")==text(d,"id")&&!flag(part,"attached",true)){part["destroyed"]=true;part["health"]=0;if(part.contains("fuelKg"))part["fuelKg"]=0;}}
void record_part_breakup(Simulation& sim,const std::string& ship_id,const Json& part,const Json& def,const State& state,bool wet){
    const auto category=text(def,"category","structure");
    const double dry=std::max(1.,number(def,"dryMassKg",10.));
    const double impact_e=number(part,"lastDamageEnergyJ",0.);
    const double stored_e=(is_fission_reactor(def)?8e7:0.)+(number(def,"capacityWh")>0?number(part,"chargeWh",0.)*3600.:0.)+(wet?std::max(0.,number(part,"fuelKg"))*2.5e5:0.);
    const double energy=std::max({impact_e,stored_e,dry*2.5e3});
    sim.event("Part destroyed: "+ship_id+" / "+text(part,"id"));
    auto& ev=sim.events.back();
    ev["type"]="part-breakup";ev["time"]=sim.time;ev["shipId"]=ship_id;ev["partId"]=text(part,"id");
    ev["category"]=category;ev["wet"]=wet;ev["reactor"]=is_fission_reactor(def)||is_rtg(def);
    ev["battery"]=number(def,"capacityWh")>0;
    ev["position"]={{"x",state.x},{"y",state.y}};
    ev["velocity"]={{"x",state.vx},{"y",state.vy}};
    ev["massKg"]=dry;ev["radiusM"]=std::max(.25,std::hypot(number(def,"width",1.),number(def,"height",1.))*.5);
    ev["energyJ"]=energy;
    if(auto* optics=FlightOpticalSubscription::for_world(sim)){
        Json flash={{"time",sim.time},{"position",ev["position"]},{"targetSurfaceVelocityMS",{{"x",state.vx*1000.},{"y",state.vy*1000.}}},{"normal",{{"x",std::cos(state.theta)},{"y",std::sin(state.theta)}}},{"opticalEnergyScaleJ",std::max(energy,8e4)}};
        optics->contact(flash);
    }
}
}
bool debris_retains_inventory(const Simulation& sim,const Json& piece){return hot_reactor(sim,piece)||wet_fluid(piece);}
double debris_lifetime_s(const Json& piece){
    // Short gameplay relevance window: actual first impacts remain physical;
    // spent shards and long departed wrecks no longer accumulate for 30 min.
    const double normal=flag(piece,"cppFragment")?(number(piece,"fragmentMassKg")<1?6.:10.):flag(piece,"destroyed")?3.:12.;
    const double retirement=number(piece,"cppDebrisRetireAtAgeS",normal);
    return std::isfinite(retirement)?std::clamp(retirement,0.,normal):normal;
}
struct DebrisEmissionBatch::Index {
    Simulation* simulation;Index* parent=nullptr;Index* shared=nullptr;std::unordered_map<std::string,size_t> ids;size_t fragments=0;bool ready=false;
    explicit Index(Simulation& value):simulation(&value){}
    void prepare(){if(ready)return;ready=true;ids.reserve(simulation->debris.size()+128);for(const auto& piece:simulation->debris)added(piece);}
    void added(const Json& piece){++ids[text(piece,"id")];if(flag(piece,"cppFragment"))++fragments;}
    void removed(const Json& piece){if(!ready)return;auto found=ids.find(text(piece,"id"));if(found!=ids.end()&&!--found->second)ids.erase(found);if(flag(piece,"cppFragment"))--fragments;}
};
thread_local DebrisEmissionBatch::Index* DebrisEmissionBatch::active_=nullptr;
DebrisEmissionBatch::DebrisEmissionBatch(Simulation& simulation):index_(std::make_unique<Index>(simulation)),previous_(active_){index_->parent=active_;for(auto* prior=active_;prior;prior=prior->parent)if(prior->simulation==&simulation){index_->shared=prior->shared?prior->shared:prior;break;}active_=index_.get();}
DebrisEmissionBatch::~DebrisEmissionBatch(){active_=previous_;}
namespace {
struct BulkOwner { State state;std::string id,faction; };
struct BulkJob {
    Json* destination=nullptr;Ship* destination_ship=nullptr;BulkOwner owner;
    Json part,whole,source,reactor_source,rtg_source;
    State state;CollisionRing outline;Vec2d dry_com;FusionRings engine_cells;
    double time=0,dry=0,width=0,height=0,source_inertia=1;
    int pieces=0;bool fission=false,rtg=false,intern_visual=false;
    std::vector<Json> shards;
};
void prepare_bulk_geometry(const Catalog& catalog,const Json& def,BulkJob& job){
            job.width=number(def,"width");job.height=number(def,"height");
            if(def.contains("fusionVariant"))job.engine_cells=fusion_remaining(job.part,def);
            auto source=job.part;source["x"]=source["y"]=source["angle"]=0;source["destroyed"]=false;source["attached"]=true;if(source.contains("fuelKg"))source["fuelKg"]=0;
            for(const auto& ring:part_extent_hull(catalog,source,true))job.outline.insert(job.outline.end(),ring.begin(),ring.end());job.outline=collision_convex_hull(job.outline);if(job.outline.size()<3)return;
            Json source_parts=Json::array();source_parts.push_back(std::move(source));
            auto source_properties=catalog.mass_properties(source_parts,false);auto source_cm=source_properties["com"];job.dry_com={number(source_cm,"x"),number(source_cm,"y")};job.source_inertia=number(source_properties,"inertiaKgM2",1);
            job.source=std::move(source_parts[0]);
}
// Count exactly the members that will receive mass and a collider.
int fracture_count(const Json& part,const Json& def, double dry) {
    if (def.contains("trussVariant"))
        return int(truss_beams(part,number(def,"width"),number(def,"height")).size());
    if(def.contains("fusionVariant"))return int(fusion_remaining(part,def).size());
    return dry<30 ? 4 : dry>1000 ? 10 : 6;
}
// A rod already isolated by the joint graph is a single free rigid body.
// There is no second breakup at the origin of its former bounding rectangle.
bool detached_rod(const Json& part){
    return flag(part,"cppDetachedRod")&&is_truss(part);
}
Json rod_fragment(const Json& part,const Json& def,const Ship& ship,Vec2d com,double time){
    const auto beams=truss_beams(part,number(def,"width"),number(def,"height"));
    const double mass=number(def,"dryMassKg");
    if(beams.size()!=1||!(mass>0.))return nullptr;
    auto beam=beams.front();
    // FragmentOrigin and the clip polygon use the reflected part frame.
    // The artwork retains its mirror flag and original member index.
    if(flag(part,"mirrored")){beam.a.y=-beam.a.y;beam.b.y=-beam.b.y;}
    const auto center=(beam.a+beam.b)*.5,axis=beam.b-beam.a;
    const double length=axis.length(),width=beam.width;
    if(!(length>0.&&width>0.))return nullptr;
    const auto n=Vec2d{-axis.y,axis.x}*(.5*width/length);
    Json polygon=Json::array();
    for(auto q:{beam.a-n,beam.b-n,beam.b+n,beam.a+n})
        polygon.push_back({{"x",q.x-center.x},{"y",q.y-center.y}});
    State state=ship.state;
    const double angle=number(part,"angle");
    const auto offset=rotate(Vec2d{number(part,"x"),number(part,"y")}-com+rotate(center,angle),state.theta);
    state.x+=offset.x/1000.; state.y+=offset.y/1000.;
    state.vx-=state.omega*offset.y/1000.; state.vy+=state.omega*offset.x/1000.;
    state.theta=wrap_angle(state.theta+angle);
    const double inertia=mass*(length*length+width*width)/12.;
    Json source=part;
    for(auto field:{"cppDetachedRod","cppTrussSplitPending","cppTrussContact","cppImpactSites"})source.erase(field);
    source["x"]=source["y"]=source["angle"]=0.;
    source["destroyed"]=false;source["attached"]=true;
    strip_fragment_emitters(source);
    Json fragment={{"age",0.},{"attached",false},{"bornTimeS",time},{"destroyed",false},
        {"breakupEnergyBudgetJ",0.},{"breakupEnergyJ",0.},{"cppFragment",true},
        {"fragmentInertiaKgM2",inertia},{"fragmentMassKg",mass},{"fragmentRadiusM",.5*std::hypot(length,width)},
        {"fragmentOriginX",center.x},{"fragmentOriginY",center.y},{"inertialFallback",false},
        {"health",std::max(.1,mass*.05)},{"hitUntil",state.t+.02},{"temperatureK",number(part,"temperatureK",285.)},
        {"ownerFaction",ship.faction},{"ownerId",ship.id},{"sourcePartId",text(part,"id")},
        {"sourceTypeId",text(part,"typeId")},{"typeId",text(part,"typeId")},
        {"sourceInertiaKgM2",inertia},{"sourceOmega",ship.state.omega}};
    fragment["fragmentPolygon"]=std::move(polygon);
    fragment["fragmentSource"]=std::move(source);
    store(fragment,state);
    return fragment;
}
void build_bulk_shards(BulkJob& job){
    if(job.pieces<1||job.outline.size()<3)return;
    const auto& part=job.part;const auto& ship=job.owner;const auto state=job.state;
    const int pieces=job.pieces;const double dry=job.dry;
        uint32_t seed=2166136261u;for(unsigned char q:ship.id+text(part,"id"))seed=(seed^q)*16777619u;auto random=[&]{seed^=seed<<13;seed^=seed>>17;seed^=seed<<5;return double(seed)/4294967296.;};
        // Fracture partitions retain the authored outer silhouette. The cheap
        // intact-body proxy must not trim curved artwork from the new shards;
        // once born, each shard keeps its own saved fragmentPolygon collider.
        const double width=job.width,height=job.height;const auto& outline=job.outline;
        struct Tile{CollisionRing polygon;Vec2d center,velocity;double area=0,mass=0,inertia=0,spin=0;};std::vector<Tile> tiles;
        double total_area=0;
        if (is_truss(part)||!job.engine_cells.empty()) {
            // Split at the joints. Voronoi cells of the outer hull would
            // create massive, invisible fragments in every empty opening.
            auto members=job.engine_cells.empty()?truss_polygons(part,width,height):std::move(job.engine_cells);
            if (is_truss(part)&&members.size()>size_t(pieces)) return; // keep the whole remnant
            for (auto& ring : members) {
                if(flag(part,"mirrored")){
                    for(auto& q:ring)q.y=-q.y;
                    std::reverse(ring.begin(),ring.end());
                }
                const double area=polygon_area(ring);
                const auto center=polygon_centroid(ring);
                tiles.push_back({std::move(ring),center,{},area});
                total_area+=area;
            }
            // A pierced strut may have dozens of clipping subdivisions.
            // Use the largest real faces as collision proxies for close chips.
            // The weighted centres, total area and source inertia include all
            // faces. Never fill the gaps with a single large convex hull.
            if(tiles.size()>size_t(pieces)){
                std::stable_sort(tiles.begin(),tiles.end(),[](const Tile& a,const Tile& b){return a.area>b.area;});
                for(size_t i=pieces;i<tiles.size();++i){
                    const auto& t=tiles[i];
                    auto distance=[&](const Tile& a){auto v=a.center-t.center;return v.dot(v);};
                    auto& group=*std::min_element(tiles.begin(),tiles.begin()+pieces,
                        [&](const Tile& a,const Tile& b){return distance(a)<distance(b);});
                    group.center=(group.center*group.area+t.center*t.area)/(group.area+t.area);
                    group.area+=t.area;
                }
                tiles.resize(pieces);
            }
        } else {
            std::vector<Vec2d> seeds;double x0=1e100,x1=-1e100,y0=x0,y1=x1;for(auto q:outline){x0=std::min(x0,q.x);x1=std::max(x1,q.x);y0=std::min(y0,q.y);y1=std::max(y1,q.y);}for(int i=0;i<pieces;++i){int col=i%3,row=i/3,rows=(pieces+2)/3;seeds.push_back({x0+(col+.35+.3*random())/3*(x1-x0),y0+(row+.35+.3*random())/rows*(y1-y0)});}
        for(int i=0;i<pieces;++i){auto polygon=outline;for(int j=0;j<pieces&&!polygon.empty();++j)if(j!=i)polygon=clip_convex_halfplane(polygon,seeds[j]-seeds[i],(seeds[j].dot(seeds[j])-seeds[i].dot(seeds[i]))/2);double area=polygon_area(polygon);if(polygon.size()<3||area<1e-10)continue;auto center=polygon_centroid(polygon);tiles.push_back({polygon,center,{},area});total_area+=area;}
        }
        if(tiles.empty()||total_area<=0)return;
        const Vec2d dry_com=job.dry_com;const double source_inertia=job.source_inertia;
        // Preserve the exact footprint. Uniform components use area masses;
        // asymmetric armor/ammunition uses a positive density tilt to recover
        // Catalog's existing dry COM instead of translating the whole picture.
        Vec2d lambda{},mean{};for(int iteration=0;iteration<40;++iteration){double sum=0;mean={};for(auto& tile:tiles){tile.mass=tile.area*std::exp(std::clamp(lambda.dot(tile.center-dry_com),-50.,50.));sum+=tile.mass;mean=mean+tile.center*tile.mass;}mean=mean/std::max(1e-30,sum);for(auto& tile:tiles)tile.mass*=dry/sum;auto error=dry_com-mean;if(error.length()<1e-11)break;double xx=0,xy=0,yy=0;for(const auto& tile:tiles){auto r=tile.center-mean;xx+=tile.mass/dry*r.x*r.x;xy+=tile.mass/dry*r.x*r.y;yy+=tile.mass/dry*r.y*r.y;}double det=xx*yy-xy*xy;if(det<1e-20)break;Vec2d step{(yy*error.x-xy*error.y)/det,(xx*error.y-xy*error.x)/det};double length=step.length();lambda=lambda+step*std::min(1.,4/std::max(1e-12,length));}
        // A pathological imported mass model may place its COM outside the tile
        // centroids. Shift inertial origins only; polygon/source coordinates
        // still reconstruct the original geometry exactly.
        Vec2d residual_com{};for(const auto& tile:tiles)residual_com=residual_com+tile.center*(tile.mass/dry);Vec2d inertial_shift=dry_com-residual_com;
        double orbital=0,raw_intrinsic=0;for(auto& tile:tiles){tile.center=tile.center+inertial_shift-dry_com;auto origin=tile.center+dry_com;for(auto& q:tile.polygon)q=q-origin;double polar=0;for(size_t i=0;i<tile.polygon.size();++i){auto a=tile.polygon[i],b=tile.polygon[(i+1)%tile.polygon.size()];polar+=(a.x*b.y-a.y*b.x)*(a.dot(a)+a.dot(b)+b.dot(b));}tile.inertia=std::max(1e-12,std::abs(polar)*tile.mass/(12*tile.area));orbital+=tile.mass*tile.center.dot(tile.center);raw_intrinsic+=tile.inertia;}
        bool inertial_fallback=orbital>=source_inertia;
        if(inertial_fallback){double factor=std::sqrt(source_inertia*.95/std::max(1e-20,orbital));for(auto& tile:tiles){auto old=tile.center;tile.center=old*factor;for(auto& q:tile.polygon)q=q+old-tile.center;}orbital*=factor*factor;}
        double intrinsic_scale=std::max(1e-12,source_inertia-orbital)/std::max(1e-20,raw_intrinsic);for(auto& tile:tiles)tile.inertia*=intrinsic_scale;
        const Json* impact=nullptr;auto impact_sites=part.find("cppImpactSites");if(impact_sites!=part.end())for(const auto& site:*impact_sites)if((text(site,"kind")=="impact"||text(site,"kind")=="collision")&&(!impact||number(site,"timeS")>number(*impact,"timeS")))impact=&site;
        // No old lastDamageEnergy fallback: thermal/manual destruction cannot
        // turn an unrelated historical hit into a fresh explosion.
        double budget=0;if(impact&&(text(part,"lastDamageKind")=="impact"||text(part,"lastDamageKind")=="collision")&&std::abs(number(*impact,"timeS")-number(part,"cppLastImpactS"))<1e-6&&job.time-number(*impact,"timeS")>=-1e-6&&job.time-number(*impact,"timeS")<=.2)budget=std::max(0.,number(*impact,"breakupEnergyBudgetJ",.03*number(*impact,"incidentJ",number(*impact,"energyJ"))));
        Vec2d normal{1,0},incoming{-1,0},at{};bool penetrated=false;if(impact){auto n=impact->value("normalLocal",Json::object()),v=impact->value("relativeVelocityLocalMS",Json::object());normal={number(n,"x",1),number(n,"y")};normal=normal/std::max(1e-12,normal.length());incoming={number(v,"x",-normal.x),number(v,"y",-normal.y)};at={number(*impact,"x"),number(*impact,"y")};penetrated=flag(*impact,"penetrated");}auto tangent=incoming-normal*incoming.dot(normal);double grazing=tangent.length()/std::max(1e-12,incoming.length());auto unit=[](Vec2d v){return v/std::max(1e-12,v.length());};Vec2d front=unit(normal*(1.1-.6*grazing)+unit(tangent)*(1.8*grazing)),back=unit(incoming);Vec2d mean_kick{};double raw_angular=0;
        for(auto& tile:tiles){auto point=tile.center+dry_com;double near=std::exp(-(point-at).dot(point-at)/std::max(.01,.3*(width*width+height*height))),rear=penetrated?(1-near)*.6:0;auto radial=unit(tile.center);tile.velocity=(front*near+back*rear+radial*.12)*(.5+random())/std::sqrt(std::max(.05,tile.mass/dry));tile.spin=(random()-.5)*2;mean_kick=mean_kick+tile.velocity*(tile.mass/dry);}
        for(auto& tile:tiles){tile.velocity=tile.velocity-mean_kick;raw_angular+=tile.mass*(tile.center.x*tile.velocity.y-tile.center.y*tile.velocity.x)+tile.inertia*tile.spin;}double angular_projection=raw_angular/source_inertia,raw_energy=0;
        for(auto& tile:tiles){tile.velocity=tile.velocity-Vec2d{-tile.center.y,tile.center.x}*angular_projection;tile.spin-=angular_projection;raw_energy+=.5*tile.mass*tile.velocity.dot(tile.velocity)+.5*tile.inertia*tile.spin*tile.spin;}double eject_scale=raw_energy>1e-20?std::sqrt(budget/raw_energy):0,eject_energy=raw_energy*eject_scale*eject_scale;
        State physical_state=state;physical_state.omega=ship.state.omega;auto cm_offset=rotate(dry_com,state.theta);physical_state.x+=cm_offset.x/1000;physical_state.y+=cm_offset.y/1000;physical_state.vx-=ship.state.omega*cm_offset.y/1000;physical_state.vy+=ship.state.omega*cm_offset.x/1000;
        auto visual_source=std::move(job.source);strip_reactor_runtime(visual_source);strip_rtg_runtime(visual_source);strip_fragment_emitters(visual_source);
        const std::string source_type=text(part,"typeId"),source_id=text(part,"id");
        const double source_temperature=number(part,"temperatureK",285);
        for(const auto& tile:tiles){State shard=physical_state;auto offset=rotate(tile.center,state.theta),velocity=rotate(tile.velocity*eject_scale+Vec2d{-tile.center.y*ship.state.omega,tile.center.x*ship.state.omega},state.theta);shard.x+=offset.x/1000;shard.y+=offset.y/1000;shard.vx+=velocity.x/1000;shard.vy+=velocity.y/1000;shard.omega=ship.state.omega+tile.spin*eject_scale;
            double radius=0;Json::array_t polygon;polygon.reserve(tile.polygon.size());
            for(auto q:tile.polygon){radius=std::max(radius,q.length());Json::object_t point;point.emplace_hint(point.end(),"x",q.x);point.emplace_hint(point.end(),"y",q.y);polygon.emplace_back(std::move(point));}
            Json::object_t saved_state;auto state_field=[&](const char* key,double value){saved_state.emplace_hint(saved_state.end(),key,value);};
            state_field("omega",shard.omega);state_field("t",shard.t);state_field("theta",shard.theta);state_field("vx",shard.vx);state_field("vy",shard.vy);state_field("x",shard.x);state_field("y",shard.y);
            // Construct the same complete saved object directly in key order.
            // Initializer-list {key,value} arrays otherwise allocate temporary
            // Json trees for every field of every simultaneous shard.
            Json::object_t fields;auto put=[&](const char* key,auto&& value){fields.emplace_hint(fields.end(),key,std::forward<decltype(value)>(value));};
            put("age",0);put("attached",false);put("bornTimeS",job.time);put("breakupEnergyBudgetJ",budget);put("breakupEnergyJ",eject_energy);
            put("cppFragment",true);put("destroyed",false);put("fragmentInertiaKgM2",tile.inertia);put("fragmentMassKg",tile.mass);
            put("fragmentOriginX",tile.center.x+dry_com.x);put("fragmentOriginY",tile.center.y+dry_com.y);put("fragmentPolygon",std::move(polygon));
            put("fragmentRadiusM",std::max(.0001,radius));put("fragmentSource",job.intern_visual?Json():visual_source);put("health",std::max(.1,tile.mass*.05));put("hitUntil",shard.t+.02);
            put("id",std::string());put("inertialFallback",inertial_fallback);put("omega",shard.omega);put("ownerFaction",ship.faction);put("ownerId",ship.id);put("s",std::move(saved_state));
            put("sourceInertiaKgM2",source_inertia);put("sourceOmega",ship.state.omega);put("sourcePartId",source_id);put("sourceTypeId",source_type);
            put("t",shard.t);put("temperatureK",source_temperature);put("theta",shard.theta);put("typeId",source_type);put("vx",shard.vx);put("vy",shard.vy);put("x",shard.x);put("y",shard.y);
            Json fragment(std::move(fields));if(job.fission)reactor_fragment_state(job.reactor_source,fragment,tile.mass/dry);else if(job.rtg)rtg_fragment_state(job.rtg_source,fragment,tile.mass/dry);
            job.shards.push_back(std::move(fragment));
        }
        if(job.intern_visual)job.source=std::move(visual_source);

}
}

// A failed vessel under a clad frame remains dead hardware on that hull.
// Do this before reserving shard slots or transferring any fluid inventory.
struct RetainingFrames{
    const Ship* owner=nullptr;
    struct Seat {const Json* frame;std::vector<Vec2d> stations;};
    std::vector<Seat> seats;
    void prepare(const Ship& hull){
        if(owner==&hull)return;
        owner=&hull;seats.clear();
        for(const auto& frame:hull.parts){
            if(!is_armor_frame(frame)||!live(frame)||!frame.contains("armor"))continue;
            for(const auto& layer:frame.at("armor"))if(number(layer,"thicknessMm")>0){
                seats.push_back({&frame,armor_frame_profile(frame)});break;
            }
        }
    }
};
static bool retain_armored_vessel(Simulation& sim,Ship& ship,Json& p,RetainingFrames& frames){
    if(is_armor_frame(p))return false;
    const auto& def=sim.catalog->definition(p);
    const auto kind=text(def,"category");
    if(kind!="tank"&&kind!="crew")return false;
    std::string seat;
    double clearance=1e100;
    frames.prepare(ship);
    for(const auto& support:frames.seats){
        const auto& frame=*support.frame;
        // frameProtectedIds can include the entire connected stack. Test the
        // actual station in the frame's local (possibly tapered) envelope.
        const auto q=rotate({number(p,"x")-number(frame,"x"),number(p,"y")-number(frame,"y")},-number(frame,"angle"));
        const auto& stations=support.stations;
        for(size_t i=1;i<stations.size();++i){
            const auto a=stations[i-1],b=stations[i];
            if(q.x<a.x||q.x>b.x||b.x<=a.x)continue;
            const double radius=a.y+(b.y-a.y)*(q.x-a.x)/(b.x-a.x);
            if(std::abs(q.y)>=radius)break;
            const double score=text(frame,"frameHostId")==text(p,"id")?-1.:radius-std::abs(q.y);
            if(score<clearance){seat=text(frame,"id");clearance=score;}
            break;
        }
        if(clearance<0.)break;
    }
    if(seat.empty())return false;
    p["cppArmorWreck"]=true;p["cppWreckFrameId"]=seat;p["cppDebrisSpawned"]=true;
    p["attached"]=true;p["health"]=0.;p["electronicsFailed"]=true;
    if(p.contains("chargeWh"))p["chargeWh"]=0.;
    if(kind=="crew"){
        p["crewDisabled"]=true;p["crewAlive"]=0;
        if(number(p,"pressureLeakKPaS")<=0.)p["pressureLeakKPaS"]=number(p,"pressureKPa",101.325)/3.;
    }else if(number(p,"fuelKg")>0.&&!tank_has_opening(p)){
        // Catastrophic failure with no prior through-hole. Use the last
        // local wound if present, otherwise a single failed shell seam.
        Json site={{"penetrated",true},{"face","top"},{"x",0.},{"y",number(def,"height")*.5},{"radiusM",.012}};
        if(p.contains("cppImpactSites")&&!p["cppImpactSites"].empty()){
            const auto& last=p["cppImpactSites"].back();
            for(const auto* field:{"x","y","face","radiusM"})if(last.contains(field))site[field]=last[field];
        }
        record_tank_puncture(*sim.catalog,p,def,site,Json::object(),0.);
    }
    ship.runtime["separatedHull"]=true;
    return true;
}

void emit_destroyed_debris(Simulation& sim,Ship& ship,const Json& before_mass){
    DebrisEmissionBatch::Index independent(sim);
    auto* matching=DebrisEmissionBatch::active_;while(matching&&matching->simulation!=&sim)matching=matching->parent;
    auto& inventory=matching?(matching->shared?*matching->shared:*matching):independent;
    auto& ids=inventory.ids;auto& fragments=inventory.fragments;
    auto index=[&]{inventory.prepare();};
    auto added=[&](const Json& piece){inventory.added(piece);};
    auto removed=[&](const Json& piece){inventory.removed(piece);};
    RetainingFrames frames;
    auto cm=before_mass.value("com",Json::object());
    for(auto& part:ship.parts)if(flag(part,"destroyed")&&!flag(part,"cppDebrisSpawned")){
        // A locally torn outer frame belongs to the supporting hull sections.
        // Its explicit holes/tears are retained; it is never a solid component
        // that disintegrates into ordinary filled-polygon shards.
        if(is_armor_frame(part)){part["cppDebrisSpawned"]=true;continue;}
        if(flag(part,"cppFusionChips")&&(part.contains("cppFusionModules")||part.contains("cppFusionRings"))){
            // A cut only releases the intersected material. Its impulse budget
            // comes from that contact. Do not enqueue an intact engine or a
            // second explosion at the source part's old bounding-box centre.
            index();
            part.erase("cppFusionChips");
            const auto& def=sim.catalog->definition(part);
            const int pieces=std::min({fracture_count(part,def,number(def,"dryMassKg")),part.contains("cppFusionModules")?2:12,
                int(MAX_PHYSICAL_FRAGMENTS)-int(fragments),int(MAX_DEBRIS_RECORDS)-int(sim.debris.size())});
            if(pieces<1)continue;
            BulkJob job;
            job.part=part;job.owner={ship.state,ship.id,ship.faction};
            job.time=sim.time;job.dry=number(def,"dryMassKg");job.pieces=pieces;
            if(!(job.dry>0.))continue;
            job.state=ship.state;
            auto d=rotate(Vec2d{number(part,"x")-number(cm,"x"),number(part,"y")-number(cm,"y")},ship.state.theta);
            job.state.x+=d.x/1000.;job.state.y+=d.y/1000.;
            job.state.vx-=ship.state.omega*d.y/1000.;job.state.vy+=ship.state.omega*d.x/1000.;
            job.state.theta=wrap_angle(job.state.theta+number(part,"angle"));
            job.intern_visual=true;
            prepare_bulk_geometry(*sim.catalog,def,job);
            build_bulk_shards(job);
            if(job.shards.empty())continue;
            auto visual=sim.retain_debris_visual_source(std::move(job.source));
            for(auto& fragment:job.shards){
                fragment["id"]="df-"+std::to_string(sim.next_id++);
                fragment["fragmentSource"]=visual;
                sim.debris.push_back(std::move(fragment));added(sim.debris.back());lifecycle_count(sim,"emitted");
            }
            part["cppDebrisSpawned"]=true;
            continue;
        }
        if(detached_rod(part)){
            index();
            // The partitioner keeps this span on the hull if it cannot be
            // transferred. Never evict another body just to generate a flash.
            if(fragments>=MAX_PHYSICAL_FRAGMENTS||sim.debris.size()>=MAX_DEBRIS_RECORDS)continue;
            auto rod=rod_fragment(part,sim.catalog->definition(part),ship,{number(cm,"x"),number(cm,"y")},sim.time);
            if(rod.is_null())continue;
            rod["id"]="df-"+std::to_string(sim.next_id++);
            sim.debris.push_back(std::move(rod));
            added(sim.debris.back());lifecycle_count(sim,"emitted");
            ship.runtime["separatedHull"]=true;
            part["cppDebrisSpawned"]=true;
            continue;
        }
        if(retain_armored_vessel(sim,ship,part,frames))continue;
        // Preserve thermal inventory if the bounded debris store is entirely hot.
        if(sim.debris.size()>=MAX_DEBRIS_RECORDS&&std::none_of(sim.debris.begin(),sim.debris.end(),[&](const Json& q){return !hot_reactor(sim,q)&&!wet_fluid(q);}))continue;
        index();ship.runtime["separatedHull"]=true;part["cppDebrisSpawned"]=true;if(ids.find(text(part,"id"))!=ids.end())continue;
        auto offset=rotate(Vec2d{number(part,"x"),number(part,"y")}-Vec2d{number(cm,"x"),number(cm,"y")},ship.state.theta);State state=ship.state;state.x+=offset.x/1000;state.y+=offset.y/1000;state.vx-=ship.state.omega*offset.y/1000;state.vy+=ship.state.omega*offset.x/1000;state.theta=wrap_angle(ship.state.theta+number(part,"angle"));state.omega+=.15;
        // The whole remnant takes thermal ownership immediately. Fracture can
        // legitimately fall back to this record when the shard budget is full
        // or an imported outline cannot be partitioned.
        const auto& def=sim.catalog->definition(part);const auto reactor_source=is_fission_reactor(def)?part:Json();const auto rtg_source=is_rtg(def)?part:Json();
        const bool wet=text(def,"category")=="tank"&&number(part,"fuelKg")>0;
        record_part_breakup(sim,ship.id,part,def,state,wet);
        if(wet)rupture_tank_remnant(*sim.catalog,part,def);
        Json d=part;d["attached"]=false;d["ownerId"]=ship.id;d["age"]=0;d["hitUntil"]=0;
        auto cloud=destruction_cloud(part,def,state);if(!cloud.is_null())d["cppDestructionCloud"]=std::move(cloud);
        if(text(def,"category")=="crew"){part["pressureKPa"]=d["pressureKPa"]=0.;part["pressureLeakKPaS"]=d["pressureLeakKPaS"]=0.;}
        if(wet){d["cppFluidRemnant"]=true;d["temperatureK"]=number(d["cppTankFluid"],"fluidTemperatureK",285);part["fuelKg"]=0;strip_tank_fluid_state(part);part["cppFluidTransferred"]=true;}else if(d.contains("fuelKg"))d["fuelKg"]=0;d["ownerFaction"]=ship.faction;d["bornTimeS"]=sim.time;store(d,state);sim.debris.push_back(std::move(d));added(sim.debris.back());lifecycle_count(sim,"emitted");
        if(is_fission_reactor(def))clear_reactor_inventory(part,true);else if(is_rtg(def))clear_rtg_inventory(part);
        double dry=number(def,"dryMassKg");if(!(dry>0))continue;int pieces=fracture_count(part,def,dry);
        while(fragments+pieces>MAX_PHYSICAL_FRAGMENTS){auto old=std::find_if(sim.debris.begin(),sim.debris.end(),[&](const Json& q){return flag(q,"cppFragment")&&!hot_reactor(sim,q);});if(old==sim.debris.end()){pieces=std::max(0,int(MAX_PHYSICAL_FRAGMENTS)-int(fragments));break;}removed(*old);sim.debris.erase(old);lifecycle_count(sim,"retired");lifecycle_count(sim,"evicted");}
        if(pieces<1)continue;
        BulkJob job;job.part=part;job.owner={ship.state,ship.id,ship.faction};job.state=state;job.time=sim.time;job.dry=dry;job.pieces=pieces;
        job.fission=is_fission_reactor(def);job.rtg=is_rtg(def);job.reactor_source=reactor_source;job.rtg_source=rtg_source;
        prepare_bulk_geometry(*sim.catalog,def,job);build_bulk_shards(job);if(job.shards.empty())continue;
        for(auto& fragment:job.shards){fragment["id"]="df-"+std::to_string(sim.next_id++);sim.debris.push_back(std::move(fragment));added(sim.debris.back());lifecycle_count(sim,"emitted");}
        // The hidden whole-part record and its shards must not both retain the
        // same radionuclide inventory. Only the physical shards own it now.
        if(job.fission||job.rtg)for(auto& q:sim.debris)if(!flag(q,"cppFragment")&&text(q,"id")==text(part,"id")){if(job.fission)clear_reactor_inventory(q,true);else clear_rtg_inventory(q);}

    }
    // Same saved-world bound as restore, retaining hot physical reactor debris.
    while(sim.debris.size()>MAX_DEBRIS_RECORDS){auto disposable=std::find_if(sim.debris.begin(),sim.debris.end(),[&](const Json& q){return !hot_reactor(sim,q)&&!wet_fluid(q);});if(disposable==sim.debris.end())break;removed(*disposable);sim.debris.erase(disposable);lifecycle_count(sim,"retired");lifecycle_count(sim,"evicted");}
    lifecycle_current(sim);
}

// A bounded, synchronous batch: all physical remnants exist before return.
// Pure tasks own their JSON and scalar geometry. No Catalog/Simulation access
// occurs on workers. Completion and source-order commit happen before return.
void emit_destroyed_debris_bulk(Simulation& sim){
    std::vector<Ship*> ships;ships.reserve(sim.ships.size());for(auto& ship:sim.ships)ships.push_back(&ship);
    auto fallback=[&]{DebrisEmissionBatch batch(sim);for(auto* ship:ships)emit_destroyed_debris(sim,*ship,ship->stats);};
    // An explicit caller-owned index must see every append/eviction through
    // its ordinary emitter. Small or saturated bursts retain that same path.
    if(DebrisEmissionBatch::active_||!sim.debris.is_array()){fallback();return;}
    RetainingFrames frames;
    size_t pending=0,fragments=0,additional=0;bool eligible=true;
    for(auto* ship:ships)for(auto& p:ship->parts)if(flag(p,"destroyed")&&!flag(p,"cppDebrisSpawned")){
        if(retain_armored_vessel(sim,*ship,p,frames))continue;
        ++pending;if(is_armor_frame(p)||detached_rod(p))eligible=false;
        if(sim.catalog->definition(p).contains("fusionVariant"))eligible=false;
        if(is_truss(p))additional+=std::max(0,fracture_count(p,sim.catalog->definition(p),0)-10);
    }
    // Most subsequent substeps have thousands of existing shards and no new
    // breakup. Preserve the ordinary empty-pass telemetry without building an
    // unused ID table; oversized imported stores still take the normal trim.
    if(pending==0&&sim.debris.size()<=MAX_DEBRIS_RECORDS){lifecycle_current(sim);return;}
    if(!eligible||pending<8||sim.debris.size()+pending*11+additional>MAX_DEBRIS_RECORDS){fallback();return;}
    std::unordered_map<std::string,bool> ids;ids.reserve(sim.debris.size()+pending);
    for(const auto& d:sim.debris){ids.emplace(text(d,"id"),true);fragments+=flag(d,"cppFragment");}
    for(auto* ship:ships)for(auto& p:ship->parts)if(flag(p,"destroyed")&&!flag(p,"cppDebrisSpawned")&&!ids.emplace(text(p,"id"),true).second)eligible=false;
    if(!eligible||fragments+pending*10+additional>MAX_PHYSICAL_FRAGMENTS){fallback();return;}
    std::vector<BulkJob> jobs;jobs.reserve(pending);
    try{for(auto* ship_ptr:ships){auto& ship=*ship_ptr;auto cm=ship.stats.value("com",Json::object());
        for(auto& original:ship.parts)if(flag(original,"destroyed")&&!flag(original,"cppDebrisSpawned")){
            jobs.emplace_back();auto& job=jobs.back();job.destination=&original;job.destination_ship=&ship;
            job.owner={ship.state,ship.id,ship.faction};job.time=sim.time;job.part=original;auto& part=job.part;part["cppDebrisSpawned"]=true;
            auto offset=rotate(Vec2d{number(part,"x"),number(part,"y")}-Vec2d{number(cm,"x"),number(cm,"y")},ship.state.theta);State state=ship.state;state.x+=offset.x/1000;state.y+=offset.y/1000;state.vx-=ship.state.omega*offset.y/1000;state.vy+=ship.state.omega*offset.x/1000;state.theta=wrap_angle(ship.state.theta+number(part,"angle"));state.omega+=.15;job.state=state;
            const auto& def=sim.catalog->definition(part);job.fission=is_fission_reactor(def);job.rtg=is_rtg(def);
            if(job.fission)job.reactor_source=part;if(job.rtg)job.rtg_source=part;
            const bool wet=text(def,"category")=="tank"&&number(part,"fuelKg")>0;if(wet)rupture_tank_remnant(*sim.catalog,part,def);
            Json d=part;d["attached"]=false;d["ownerId"]=ship.id;d["age"]=0;d["hitUntil"]=0;
            auto cloud=destruction_cloud(part,def,state);if(!cloud.is_null())d["cppDestructionCloud"]=std::move(cloud);
            if(text(def,"category")=="crew"){part["pressureKPa"]=d["pressureKPa"]=0.;part["pressureLeakKPaS"]=d["pressureLeakKPaS"]=0.;}
            if(wet){d["cppFluidRemnant"]=true;d["temperatureK"]=number(d["cppTankFluid"],"fluidTemperatureK",285);part["fuelKg"]=0;strip_tank_fluid_state(part);part["cppFluidTransferred"]=true;}else if(d.contains("fuelKg"))d["fuelKg"]=0;d["ownerFaction"]=ship.faction;d["bornTimeS"]=sim.time;store(d,state);job.whole=std::move(d);
            if(job.fission)clear_reactor_inventory(part,true);else if(job.rtg)clear_rtg_inventory(part);
            const double dry=number(def,"dryMassKg");job.dry=dry;if(!(dry>0))continue;job.pieces=fracture_count(part,def,dry);
            prepare_bulk_geometry(*sim.catalog,def,job);
        }
    }}catch(...){jobs.clear();fallback();return;}
    for(auto& job:jobs)job.intern_visual=true;
    try{
        parallel_batches(jobs.size(),4,[&](size_t begin,size_t end){
            for(size_t i=begin;i<end;++i)build_bulk_shards(jobs[i]);
        });
    }catch(...){jobs.clear();fallback();return;}
    for(auto& job:jobs){*job.destination=std::move(job.part);job.destination_ship->runtime["separatedHull"]=true;
        if(!job.shards.empty()){if(job.fission)clear_reactor_inventory(job.whole,true);else if(job.rtg)clear_rtg_inventory(job.whole);}
        sim.debris.push_back(std::move(job.whole));lifecycle_count(sim,"emitted");
        const auto& job_def=sim.catalog->definition(*job.destination);
        record_part_breakup(sim,job.owner.id,*job.destination,job_def,job.state,flag(*job.destination,"cppFluidTransferred"));
        const uint64_t visual=job.shards.empty()?0:sim.retain_debris_visual_source(std::move(job.source));
        for(auto& shard:job.shards){shard["fragmentSource"]=visual;shard["id"]="df-"+std::to_string(sim.next_id++);sim.debris.push_back(std::move(shard));lifecycle_count(sim,"emitted");}
    }
    lifecycle_current(sim);
}

namespace {
State integrate_debris(State previous,double dt,bool vacuum,const Json& piece,double& residual){
    State next;
    if(vacuum){
        if(!std::isfinite(dt))throw std::invalid_argument("Invalid integration time");
        next=previous;next.x+=previous.vx*dt;
        residual=vacuum_step_y(next.y,previous.vy*dt,piece);
        next.t+=dt;
    }else next=rk4(previous,dt);
    next.theta=wrap_angle(previous.theta+previous.omega*dt);
    return next;
}

const char* environment_contact(State previous,State next,double dt,double radius){
    for(auto id:{"earth","moon"}){
        const auto b=body(id,next.t);
        const Vec2d a=position(previous)-Vec2d{b.x-b.vx*dt,b.y-b.vy*dt};
        const Vec2d z=position(next)-Vec2d{b.x,b.y},segment=z-a;
        const double f=segment.dot(segment)>0?std::clamp(-a.dot(segment)/segment.dot(segment),0.,1.):0;
        const bool earth=std::string_view(id)=="earth";
        if((a+segment*f).length()<=b.r+(earth?ATMOSPHERE_KM:0)+radius)return earth?"atmosphere":"impact";
    }
    return nullptr;
}

// Only ordinary dry fragments have no inventory to update or catalog
// definition to resolve. Each worker produces a numeric result in its own
// slot. Shared records, detached parts, visual IDs and counters stay untouched.
struct ShardMotion {
    State next;
    double age=0,temperature=0,residual=0;
    const char* contact=nullptr;
    unsigned char kind=0;
    bool dry=false,moved=false,keep=false;
};

ShardMotion predict_shard(const Json& d,unsigned char kind,double dt,bool vacuum){
    ShardMotion out;
    out.kind=kind;
    out.dry=kind==0&&flag(d,"cppFragment")&&!wet_fluid(d);
    if(!out.dry)return out;

    const double age=number(d,"age"),lifetime=debris_lifetime_s(d);
    out.age=age+dt;
    out.keep=out.age<lifetime;
    if(age>=lifetime)return out;

    const double mass=number(d,"fragmentMassKg"),radius=number(d,"fragmentRadiusM");
    const State previous=state_of(d);
    out.next=integrate_debris(previous,dt,vacuum,d,out.residual);
    out.moved=true;
    out.temperature=passive_thermal_step(number(d,"temperatureK",285),std::max(1.,mass*500),0,4*PI*std::pow(radius,2),.6,dt);
    if(!flag(d,"destroyed"))out.contact=environment_contact(previous,out.next,dt,radius/1000);
    return out;
}
}

void advance_debris(Simulation& sim,double dt){
    // The immutable type table borrows stable catalog keys only for this pass.
    std::unordered_map<std::string_view,unsigned char> types;
    const bool batch_types=sim.debris.size()>=64;
    if(batch_types&&sim.catalog->parts.is_object()){
        types.reserve(sim.catalog->parts.size());
        for(const auto& item:sim.catalog->parts.items())
            types.emplace(item.key(),static_cast<unsigned char>((is_fission_reactor(item.value())?1:0)|(is_rtg(item.value())?2:0)));
    }
    const auto& lookup=types;
    const bool vacuum=flag(sim.settings,"localVacuum");
    auto predict=[&](const Json& d){
        if(!batch_types)return predict_shard(d,debris_kind(sim,d),dt,vacuum);
        const auto type=d.find("typeId");
        const auto found=lookup.find(type!=d.end()&&type->is_string()?std::string_view(type->get_ref<const std::string&>()):std::string_view{});
        return predict_shard(d,found==lookup.end()?0:found->second,dt,vacuum);
    };
    constexpr size_t grain=128;
    std::vector<ShardMotion> motion;
    if(sim.debris.is_array()&&sim.debris.size()>=2*grain&&simulation_workers()>1&&flag(sim.settings,"parallelDebris",true)){
        const auto& records=sim.debris.get_ref<const Json::array_t&>();
        motion.resize(records.size());
        try{
            parallel_batches(records.size(),grain,[&](size_t begin,size_t end){
                for(size_t i=begin;i<end;++i)motion[i]=predict(records[i]);
            });
        }catch(...){
            // No output was committed. Replay serially to retain original
            // validation order for malformed imported records.
            motion.clear();
        }
    }

    struct Retention {unsigned char kind=0,decision=2;}; // 0 retire,1 keep,2 reread protected inventory
    std::vector<Retention> retention;retention.reserve(sim.debris.size());
    for(auto& d:sim.debris){
        const auto step=motion.empty()?predict(d):motion[retention.size()];
        const auto kind=step.kind;
        retention.push_back({kind,2});
        if(step.dry){
            if(step.moved){
                store(d,step.next);
                if(vacuum)remember_vacuum_step(d,step.residual);
            }
            d["age"]=step.age;
            if(step.moved)d["temperatureK"]=step.temperature;
            if(step.contact)destroy(sim,d,step.contact);
            retention.back().decision=step.keep;
            continue;
        }

        // Wet, thermal and whole remnants may write inventory or consult
        // mutable catalog caches. Handle them on the caller in source order.
        const bool fission=(kind&1)&&!flag(d,"reactorThermalTransferred");
        const bool radioisotope=(kind&2)&&rtg_source_fraction(d)>0;
        if(fission)advance_reactor_remnant(d,sim.catalog->definition(d),dt);
        else if(radioisotope){
            const bool integrated=flag(d,"reactorIntegratedThisStep");
            d.erase("reactorIntegratedThisStep");
            if(!integrated)advance_rtg_remnant(d,sim.catalog->definition(d),sim.time-dt,dt);
        }
        if(number(d,"age")>=debris_lifetime_s(d)&&!hot_inventory(d,kind)&&!wet_fluid(d)){
            d["age"]=number(d,"age")+dt;
            continue;
        }
        double residual=0.;
        State previous=state_of(d),next=integrate_debris(previous,dt,vacuum,d,residual);
        if(vacuum)remember_vacuum_step(d,residual);
        if(wet_fluid(d)){
            double before=number(d,"fuelKg");const auto& def=sim.catalog->definition(d);
            auto vent=advance_tank_venting(*sim.catalog,d,def,dt,false);auto impulse=rotate(vent.impulse_local_ns,next.theta);
            next.vx+=impulse.x/std::max(.001,before)/1000;next.vy+=impulse.y/std::max(.001,before)/1000;
            double inertia=std::max(.001,before*(std::pow(number(def,"width"),2)+std::pow(number(def,"height"),2))/12);
            next.omega+=vent.local_torque_ns/inertia;d["temperatureK"]=number(d["cppTankFluid"],"fluidTemperatureK",285);
        }
        store(d,next);d["age"]=number(d,"age")+dt;
        if(flag(d,"cppFragment")&&!fission&&!radioisotope)
            d["temperatureK"]=passive_thermal_step(number(d,"temperatureK",285),std::max(1.,number(d,"fragmentMassKg")*500),0,4*PI*std::pow(number(d,"fragmentRadiusM"),2),.6,dt);
        if(!flag(d,"destroyed")){
            double radius;
            if(flag(d,"cppFragment"))radius=number(d,"fragmentRadiusM")/1000;
            else{const auto& def=sim.catalog->definition(d);radius=std::hypot(number(def,"width"),number(def,"height"))/2000;}
            if(const auto reason=environment_contact(previous,next,dt,radius))destroy(sim,d,reason);
        }
    }
    auto retire=[&](const Json& d){lifecycle_count(sim,"retired");lifecycle_count(sim,flag(d,"cppDebrisCollisionDisabled")?"contactBudget":flag(d,"destroyed")?"destroyed":"expired");};
    if(sim.debris.is_array()){
        auto& records=sim.debris.get_ref<Json::array_t&>();size_t kept=0;
        for(size_t i=0;i<records.size();++i){auto& d=records[i];
            const auto saved=retention[i];const bool keep=saved.decision<2?saved.decision!=0:hot_inventory(d,saved.kind)||wet_fluid(d)||number(d,"age")<debris_lifetime_s(d);
            if(keep){if(kept!=i)records[kept]=std::move(d);++kept;}else retire(d);
        }
        records.resize(kept);
    }else{
        // Preserve the historical public fallback for non-array imported data.
        Json kept=Json::array();size_t i=0;for(auto& d:sim.debris){const auto saved=retention[i++];const bool keep=saved.decision<2?saved.decision!=0:hot_inventory(d,saved.kind)||wet_fluid(d)||number(d,"age")<debris_lifetime_s(d);if(keep)kept.push_back(std::move(d));else retire(d);}sim.debris=std::move(kept);
    }
    sim.collect_debris_visual_sources();lifecycle_current(sim);
}
void collide_debris(Simulation& sim,const std::map<std::string,State>& before,double dt){resolve_fragment_contacts(sim,before,dt);}
}
