#include "simulation.hpp"
#include "armor_frame.hpp"
#include "collision.hpp"
#include "separation_group.hpp"
#include <set>
#include <stdexcept>

namespace moonflight {
namespace {
struct Section {
    Json parts=Json::array();
    int side=0;
    Vec2d offset;
};
bool live(const Json& part){return flag(part,"attached",true)&&!flag(part,"destroyed");}
Vec2d position(const Json& object){return {number(object,"x"),number(object,"y")};}
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
[[noreturn]] void invalid_split(){throw std::invalid_argument("分离结构异常，已取消操作");}

std::set<std::string> occupied_ids(const Simulation& sim){
    std::set<std::string> used;
    for(const auto& ship:sim.ships){
        used.insert(ship.id);
        for(const auto& part:ship.parts)used.insert(text(part,"id"));
    }
    for(const auto& piece:sim.debris)used.insert(text(piece,"id"));
    return used;
}
bool ready(const Json& part){
    return live(part)&&flag(part,"enabled",true)&&number(part,"health",1.)>0&&
           !flag(part,"separationSpent")&&!part.contains("separationHalf");
}
bool standard_mount(const Json& part){
    const auto id=text(part,"typeId");
    if(id.rfind("structural-decoupler-",0)!=0&&id.rfind("structural-radial-",0)!=0)return false;
    const auto size=id.substr(id.rfind('-')+1);
    return size=="s"||size=="m"||size=="l";
}
Vec2d mount_axis(const Json& part,bool radial){
    const auto local=radial?Vec2d{0,flag(part,"mirrored")?-1.:1.}:Vec2d{1,0};
    return rotate(local,number(part,"angle"));
}

struct Mount {
    const Json* part;
    Vec2d axis;
    bool radial;
};
// Remove the possible bank temporarily to identify its two independent
// supports. A shared parent alone is insufficient: separate payloads sharing
// a bulkhead must remain independently releasable.
std::vector<Mount> parallel_mounts(Catalog& catalog,const Ship& parent,Mount first){
    std::vector<Mount> mounts{first};
    if(!standard_mount(*first.part))return mounts; // legacy oversized collars
    const auto origin=position(*first.part);
    std::map<std::string,size_t> index{{text(*first.part,"id"),0}};
    for(const auto& part:parent.parts){
        if(&part==first.part||!standard_mount(part)||!ready(part))continue;
        const bool radial=text(catalog.definition(part),"separationMode")=="radial";
        const auto axis=mount_axis(part,radial);
        if(std::abs(cross(axis,first.axis))>1e-8||std::abs((position(part)-origin).dot(first.axis))>1e-5)continue;
        index.emplace(text(part,"id"),mounts.size());
        mounts.push_back({&part,axis,radial});
    }
    if(mounts.size()==1)return mounts;
    Json parts=Json::array(),edges=Json::array();
    for(const auto& part:parent.parts)if(live(part)&&!index.count(text(part,"id")))parts.push_back(part);
    std::vector<std::pair<size_t,std::string>> contacts;
    for(const auto& edge:parent.connections){
        const auto a=index.find(edge[0].get<std::string>()),b=index.find(edge[1].get<std::string>());
        if(a==index.end()&&b==index.end())edges.push_back(edge);
        else if(a==index.end())contacts.emplace_back(b->second,edge[0].get<std::string>());
        else if(b==index.end())contacts.emplace_back(a->second,edge[1].get<std::string>());
    }
    std::map<std::string,size_t> group;
    const auto supports=catalog.components(parts,edges);
    for(size_t i=0;i<supports.size();++i)
        for(const auto& part:supports[i])group.emplace(text(part,"id"),i);
    std::vector<std::set<size_t>> attached(mounts.size());
    for(const auto& contact:contacts){
        auto found=group.find(contact.second);
        if(found!=group.end())attached[contact.first].insert(found->second);
    }
    std::vector<Mount> bank{first};
    if(attached.front().size()>=2)
        for(size_t i=1;i<mounts.size();++i)if(attached[i]==attached.front())bank.push_back(mounts[i]);
    return bank;
}

// Only the part of a hull directly above a mounting plate can touch that
// face. A curved tank or a truss can project past its plane elsewhere.
int radial_face(const Catalog& catalog,const Json& part,Vec2d origin,Vec2d axis,double width,double half){
    const Vec2d tangent{axis.y,-axis.x};
    const auto surface=part_surface_geometry(catalog,part);
    int face=0;
    for(int side:{-1,1}){
        const double span=width*.5-1e-7;
        double closest=1e100;
        for(const auto& poly:surface)for(size_t i=0;i<poly.size();++i){
            const auto a=poly[i]-origin,b=poly[(i+1)%poly.size()]-origin;
            const double u=a.dot(tangent),v=b.dot(tangent);
            if(std::abs(u)<=span)closest=std::min(closest,side*a.dot(axis));
            // Clip edges too: both endpoints of a broad panel can be outside.
            for(const double x:{-span,span})if((u<x&&v>x)||(v<x&&u>x))
                closest=std::min(closest,side*(a+(b-a)*((x-u)/(v-u))).dot(axis));
        }
        if(std::abs(closest-half)<=.010000001){
            if(face)return 0;
            face=side;
        }
    }
    return face;
}

// Classify the actual mounting neighbours, not the centres of their branches.
// A folded stage may have its centre of mass behind the face it is mounted on.
std::vector<Section> partition(Catalog& catalog,const Ship& parent,const std::vector<Mount>& mounts){
    std::map<std::string,size_t> index;
    for(size_t i=0;i<mounts.size();++i)index.emplace(text(*mounts[i].part,"id"),i);
    std::map<std::string,std::vector<size_t>> neighbours;
    std::set<std::string> remaining;
    Json parts=Json::array(),edges=Json::array();
    for(const auto& part:parent.parts)if(live(part)&&!index.count(text(part,"id"))){
        remaining.insert(text(part,"id"));
        parts.push_back(part);
    }
    for(const auto& edge:parent.connections){
        const auto a=index.find(edge[0].get<std::string>()),b=index.find(edge[1].get<std::string>());
        if(a==index.end()&&b==index.end())edges.push_back(edge);
        else if(a==index.end())neighbours[edge[0].get<std::string>()].push_back(b->second);
        else if(b==index.end())neighbours[edge[1].get<std::string>()].push_back(a->second);
    }
    std::vector<Section> result;
    std::vector<unsigned> faces(mounts.size());
    for(auto& group:catalog.components(parts,edges)){
        int side=0;
        for(const auto& part:group){
            const auto key=text(part,"id");
            // A frame crossing the cut must not be silently duplicated or lost.
            if(!remaining.erase(key))invalid_split();
            const auto hits=neighbours.find(key);
            if(hits==neighbours.end())continue;
            for(auto i:hits->second){
            const auto& ring=*mounts[i].part;
            const auto axis=mounts.front().axis;
            const auto width=number(catalog.definition(ring),"width");
            const auto half=(mounts[i].radial?number(catalog.definition(ring),"height"):width)*.5;
            int face=0;
            if(mounts[i].radial)face=radial_face(catalog,part,position(ring),axis,width,half);
            else{
                double low=1e100,high=-1e100;
                for(const auto& polygon:catalog.collision_polygons(part,false))for(auto point:polygon){
                    const double x=(point-position(ring)).dot(axis);
                    low=std::min(low,x);high=std::max(high,x);
                }
                // Match the catalogue's 1 cm mounting tolerance.
                face=low>high?0:low>=half-.010000001?1:high<=-half+.010000001?-1:0;
            }
            if(!face)throw std::invalid_argument("分离器侧面存在连接，请检查装配");
            if(side&&face!=side)throw std::invalid_argument("两侧仍有其他连接，无法分离");
            faces[i]|=face>0?1u:2u;
            side=face;
            }
        }
        if(!side)invalid_split();
        result.push_back({std::move(group),side,{}});
    }
    if(!remaining.empty())invalid_split();
    for(auto mask:faces)if(mask!=3u)throw std::invalid_argument("分离器两端须连接独立结构");
    return result;
}

void stop_stage(Ship& hull){
    auto& r=hull.runtime;
    r["separatedHull"]=true;
    r["mode"]="manual";r["brake"]=false;
    for(auto key:{"commandThrottle","throttle","turn","rcsAxial","rcsLateral","lastAppliedThrottle",
                  "lastThrustN","lastNetThrustN","lastMassFlowKgS"})r[key]=0.;
    for(auto key:{"lastEngineJets","lastRcsJets"})r[key]=Json::array();
    for(auto key:{"desiredAngle","cppThermalLoops"})r.erase(key);
    for(auto key:{"navigation","maneuverPlan","rendezvous","friendlyAIProxy"}){
        auto item=r.find(key);
        if(item!=r.end()&&item->is_object())(*item)[std::string(key)=="friendlyAIProxy"?"enabled":"active"]=false;
    }
    if(auto plan=r.find("maneuverPlan");plan!=r.end()&&plan->is_object())
        (*plan)["status"]="分离完成 · 请重新检查节点预算";
    for(auto& part:hull.parts)for(auto key:{"gunFiring","laserFiring"})if(part.contains(key))part[key]=false;
}
}

std::size_t separation_group_size(Catalog& catalog,const Ship& parent,const std::string& part_id){
    if(parent.crashed)return 0;
    for(const auto& part:parent.parts)if(text(part,"id")==part_id&&ready(part)){
        const auto mode=text(catalog.definition(part),"separationMode");
        if(mode!="radial"&&mode!="axial")return 0;
        const bool radial=mode=="radial";
        try{
            const auto bank=parallel_mounts(catalog,parent,{&part,mount_axis(part,radial),radial});
            partition(catalog,parent,bank);
            return bank.size();
        }catch(const std::invalid_argument&){return 0;}
    }
    return 0;
}

void Simulation::separate_stage(Ship& parent,const Json& ring,bool radial){
    if(!live(ring)||!flag(ring,"enabled",true)||number(ring,"health",1.)<=0)
        throw std::invalid_argument("分离器已失效");
    if(flag(ring,"separationSpent")||ring.contains("separationHalf"))throw std::invalid_argument("分离器已使用");
    if(is_advancing)invalid_split();
    const auto axis=mount_axis(ring,radial);
    const auto bank=parallel_mounts(*catalog,parent,{&ring,axis,radial});
    auto branches=partition(*catalog,parent,bank);
    // Split at the physical mid-plane. Each half keeps its own mounting
    // surface fixed in the parent frame and carries all branches on that face.
    const auto occupied=occupied_ids(*this);
    size_t serial=0;
    std::vector<Section> sections;
    for(int side:{-1,1}){
        Section carrier{Json::array(),side,{}};
        for(auto& branch:branches)if(branch.side==side)
            for(auto& part:branch.parts)carrier.parts.push_back(std::move(part));
        for(const auto& mount:bank){
            const auto& full=catalog->definition(*mount.part);
            const double quarter=number(full,mount.radial?"height":"width")*.25;
            const double health=number(*mount.part,"health",number(full,"hp"))*.5;
            // The mate may have been rotated 180 degrees or mirrored. The
            // signed half is local, while the carrier side is ship-relative.
            const int local_side=axis.dot(mount.axis)>0.?side:-side;
            auto half=*mount.part;
            if(local_side>0){
                std::string id;
                do{id="p-split-"+std::to_string(++serial);}while(occupied.count(id));
                half["id"]=id;
            }
            half["separationHalf"]=local_side;
            half["separationSpent"]=true;
            half["separationTimeS"]=time;
            const auto center=position(*mount.part)+mount.axis*(local_side*quarter);
            half["x"]=center.x;half["y"]=center.y;
            half["health"]=std::min(health,number(catalog->definition(half),"hp"));
            carrier.parts.push_back(std::move(half));
        }
        sections.push_back(std::move(carrier));
    }
    const auto root=text(parent.blueprint,"rootId",parent.id);
    size_t identity=sections.size(),root_index=sections.size();
    for(size_t i=0;i<sections.size();++i)for(const auto& part:sections[i].parts){
        if(text(part,"id")==parent.id)identity=i;
        if(text(part,"id")==root)root_index=i;
    }
    // Body IDs remain part IDs even if an earlier accident destroyed that part.
    if(identity==sections.size())identity=root_index;
    if(std::any_of(parent.parts.begin(),parent.parts.end(),[](const Json& p){return flag(p,"cppArmorWreck");})){
        std::vector<Json> groups;
        groups.reserve(sections.size());
        for(auto& section:sections)groups.push_back(std::move(section.parts));
        distribute_armor_wrecks(parent.parts,groups,identity<sections.size()?identity:0);
        for(size_t i=0;i<sections.size();++i){
            sections[i].parts=std::move(groups[i]);
            // A destroyed identity part can follow its frame to the other side.
            for(const auto& part:sections[i].parts)if(text(part,"id")==parent.id)identity=i;
        }
    }
    if(identity==sections.size())invalid_split();
    for(const auto& p:parent.parts)if(!live(p)&&!flag(p,"cppArmorWreck"))sections[identity].parts.push_back(p);

    const auto mass=catalog->mass_properties(parent.parts,false);
    const auto centre=position(mass.at("com"));
    const auto direction=rotate(axis,parent.state.theta);
    std::vector<Ship> hulls(sections.size());
    double total_mass=0.,weighted_side=0.,inertia=0.;
    const bool active=parent.id==player_id;
    size_t command=identity;
    int best=-1;
    for(size_t i=0;i<hulls.size();++i){
        auto& hull=hulls[i];auto& section=sections[i];
        hull.parts=std::move(section.parts);
        const auto local_root=i==root_index?root:text(hull.parts.front(),"id");
        hull.id=i==identity?parent.id:local_root;
        if(hull.id.empty()||(i!=identity&&ship(hull.id)))invalid_split();
        hull.frame=parent.frame;hull.state=parent.state;hull.hold_angle=parent.state.theta;
        hull.faction=text(parent.runtime,"orbitalDebrisOriginFaction",parent.faction);
        hull.runtime={{"origin",text(parent.runtime,"origin","player")},{"radarEnabled",flag(parent.runtime,"radarEnabled",true)},
                      {"communicationsEnabled",flag(parent.runtime,"communicationsEnabled",true)},{"commandLink",{{"connected",false}}}};
        inherit_separated_command(parent,hull);
        hull.connections=catalog->connections(hull.parts);
        if(catalog->components(hull.parts,hull.connections).size()!=1)invalid_split();
        refresh_stats(hull);
        const double kg=number(hull.stats,"massKg");
        if(!(kg>0.))invalid_split();
        section.offset=rotate(position(hull.stats.at("com"))-centre,parent.state.theta);
        total_mass+=kg;weighted_side+=kg*section.side;
        inertia+=number(hull.stats,"inertiaKgM2")+kg*section.offset.dot(section.offset);
        // Prefer the selected root among equally capable stages. If the
        // controls went with the other half, follow them before the fleet.
        const int score=(controllable(hull)?8:has_control_hardware(hull)?4:0)
                        +(i==root_index?2:0)+(section.side<0?1:0);
        if(score>best){command=i;best=score;}
        hull.blueprint={{"rootId",local_root},{"parts",hull.parts}};
    }
    if(std::abs(total_mass-number(mass,"massKg"))>1e-8*total_mass||!(inertia>0.))invalid_split();
    // Subtract the mass-weighted mean kick to give adjacent stages 0.5 m/s
    // relative clearance. A common rotation cancels off-axis angular impulse
    // without giving touching points any relative spin on the separation plane.
    constexpr double step=.25;
    // The inertia floor for tiny, newly individual bodies can change the
    // effective inertia even before applying a kick.
    double spin=(number(mass,"inertiaKgM2")-inertia)*parent.state.omega/inertia;
    for(size_t i=0;i<hulls.size();++i)
        spin-=cross(sections[i].offset,direction)*number(hulls[i].stats,"massKg")
              *step*(sections[i].side-weighted_side/total_mass)/inertia;
    for(size_t i=0;i<hulls.size();++i){
        auto& hull=hulls[i];auto& state=hull.state;
        const auto offset=sections[i].offset;
        const auto kick=direction*(step*(sections[i].side-weighted_side/total_mass));
        state.omega+=spin;
        state.x+=offset.x/1000.;state.y+=offset.y/1000.;
        state.vx+=(kick.x-state.omega*offset.y)/1000.;
        state.vy+=(kick.y+state.omega*offset.x)/1000.;
        if(i==command){
            hull.runtime=parent.runtime;hull.ai=parent.ai;hull.target_id=parent.target_id;
            hull.name=parent.name;
            auto design=parent.blueprint;
            design["rootId"]=hull.blueprint["rootId"];
            hull.blueprint=std::move(design);
        }else hull.name=parent.name+" · 分离结构";
        stop_stage(hull);
        hull.blueprint["name"]=hull.name;hull.blueprint["parts"]=hull.parts;
        refresh_stats(hull,false);
    }

    // Publish only after validating the complete split, never holding a
    // reference into ships across a vector reallocation.
    const auto command_id=hulls[command].id;
    const auto index=static_cast<size_t>(&parent-ships.data());
    ships.reserve(ships.size()+hulls.size()-1);
    controller_cache_.clear();mass_cache_.clear();stats_cache_.clear();
    ships[index]=std::move(hulls[identity]);
    for(size_t i=0;i<hulls.size();++i)if(i!=identity)ships.push_back(std::move(hulls[i]));
    if(active){
        player_id=command_id;
        engine_latched=fire_latched=executing=false;
        throttle=input_turn=input_axial=input_lateral=pilot_hold_angle=0.;
        pilot_attitude.clear();mode="manual";
    }
    refresh_orbital_roles();
    if(active)refresh_prediction();
    event(radial?"侧边分离完成":"轴向分离完成");
}
}
