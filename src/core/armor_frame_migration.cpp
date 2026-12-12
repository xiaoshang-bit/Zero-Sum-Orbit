#include "armor_frame.hpp"
#include "collision.hpp"
#include "tank_materials.hpp"
#include "crew_model.hpp"
#include <set>
#include <map>

namespace moonflight {
void migrate_legacy_armor_frames_impl(const Catalog&,Json&);
namespace {
bool alive(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true)&&(!p.contains("health")||number(p,"health")>0);}
bool vessel(const Catalog& c,const Json& p){return c.parts.contains(text(p,"typeId"))&&(text(c.parts.at(text(p,"typeId")),"category")=="tank"||text(c.parts.at(text(p,"typeId")),"category")=="crew");}
bool legacy(const Catalog& c,const Json& p){return !is_armor_frame(p)&&vessel(c,p)&&(text(c.parts.at(text(p,"typeId")),"category")=="tank"?tank_has_frame(p):crew_has_frame(p));}
Vec2d local(const Json& frame,Vec2d point){auto q=rotate(point-Vec2d{number(frame,"x"),number(frame,"y")},-number(frame,"angle"));if(flag(frame,"mirrored"))q.y=-q.y;return q;}
Json bare(Json p){for(auto f:{"armor","tankFrame","crewFrame","tankGroupId","tankShell","tankShellSupport","tankShellMaxRadius"})p.erase(f);return p;}
Json bare_parts(const Catalog& c,const Json& ps){Json result=Json::array();for(const auto& p:ps)if(!is_armor_frame(p))result.push_back(vessel(c,p)?bare(p):p);return result;}
std::set<std::string> component(const Json& edges,const std::string& id){std::set<std::string> found{id};bool changed=true;while(changed){changed=false;for(const auto& edge:edges){auto a=edge[0].get<std::string>(),b=edge[1].get<std::string>();if(found.count(a)||found.count(b)){changed=found.insert(a).second||changed;changed=found.insert(b).second||changed;}}}return found;}
const Json* find(const Json& ps,const std::string& id){for(const auto& p:ps)if(text(p,"id")==id)return &p;return nullptr;}
bool another_vessel(const Catalog& c,const Json& ps,const std::set<std::string>& group,const std::set<std::string>& allowed){for(const auto& p:ps)if(group.count(text(p,"id"))&&!allowed.count(text(p,"id"))&&armor_frame_host_eligible(c,p))return true;return false;}
bool touching(const CollisionGeometry& a,const CollisionGeometry& b,SurfaceContact* selected=nullptr){for(const auto& x:a)for(const auto& y:b){SurfaceContact contact;if(convex_surface_contact(x,y,contact,.010000001)&&contact.depth<=.010001){if(selected)*selected=contact;return true;}}return false;}
struct Seat {std::string host,part;Vec2d point,host_position,part_position;double station=0;};
struct AxialJoin {std::string a,b;double angle=0;};
Json relative_pose(const Json& host,const Json& p){Vec2d origin{number(p,"x"),number(p,"y")};if(p.contains("cppPanelLeaf")&&number(p["cppPanelLeaf"],"index")==0)origin={number(p["cppPanelLeaf"],"originX"),number(p["cppPanelLeaf"],"originY")};auto at=local(host,origin);return {{"x",at.x},{"y",at.y},{"angle",wrap_angle(number(p,"angle")-number(host,"angle"))},{"mirrored",flag(p,"mirrored")!=flag(host,"mirrored")}};}
bool same_pose(const Json& a,const Json& b){return std::hypot(number(a,"x")-number(b,"x"),number(a,"y")-number(b,"y"))<=.010001&&std::abs(wrap_angle(number(a,"angle")-number(b,"angle")))<=1e-6&&flag(a,"mirrored")==flag(b,"mirrored");}
bool rail_present(const Json& frame,double station,int side){auto profile=armor_frame_profile(frame);if(profile.size()<2||station<profile.front().x-1e-7||station>profile.back().x+1e-7)return false;for(const auto& wound:frame.value("frameDamage",Json::array()))if(flag(wound,"frameLost")&&station>=number(wound,"fromM")&&station<=number(wound,"toM")&&(number(wound,"side")==0||number(wound,"side")==side))return false;return true;}
}

void migrate_legacy_armor_frames(const Catalog& c,Json& ps,bool allow_layout){
    bool needed=false,undamaged=true;for(const auto& p:ps){needed=needed||legacy(c,p);undamaged=undamaged&&alive(p);}if(!needed){migrate_legacy_armor_frames_impl(c,ps);return;}
    c.sync_armor_shells(ps,true);std::vector<Seat> seats;std::vector<AxialJoin> joins;
    // Only actual old cage/jacket contact can create an import seat. The solid
    // vessel is removed from this list, so loose interior equipment is ignored.
    for(const auto& host:ps)if(legacy(c,host)&&alive(host)){
        auto shell=part_surface_geometry(c,host,true),core=part_surface_geometry(c,bare(host),false);
        if(shell.size()>=core.size())shell.erase(shell.begin(),shell.begin()+core.size());else shell.clear();
        const auto& d=c.definition(host);double half=number(d,"width")/2,padding=number(d,"tankFrameOffsetM")+number(d,"crewFrameOffsetM");
        for(const auto& p:ps)if(text(p,"id")!=text(host,"id")&&!is_armor_frame(p)&&alive(p)&&!armor_frame_host_eligible(c,p)){
            auto surface=part_surface_geometry(c,p,false);SurfaceContact contact;
            if(touching(shell,surface,&contact)&&!touching(core,surface)&&c.separation(bare(host),p,false)>=-.010001){
                auto point=local(host,contact.point);if(point.x< -half-padding-.010001||point.x>half+padding+.010001)continue;
                seats.push_back({text(host,"id"),text(p,"id"),point,{number(host,"x"),number(host,"y")},{number(p,"x"),number(p,"y")},std::clamp(point.x,-half,half)});
            }
        }
    }
    if(allow_layout&&undamaged){
        for(size_t i=0;i<ps.size();++i)for(size_t j=i+1;j<ps.size();++j){const auto& a=ps[i];const auto& b=ps[j];if(!legacy(c,a)||!legacy(c,b)||!armor_frame_host_eligible(c,a)||!armor_frame_host_eligible(c,b))continue;
            double angle=number(a,"angle");Vec2d axis{std::cos(angle),std::sin(angle)},offset=Vec2d{number(b,"x")-number(a,"x"),number(b,"y")-number(a,"y")};double axial=offset.dot(axis),lateral=std::abs(offset.x*axis.y-offset.y*axis.x);
            const auto& ad=c.definition(a);const auto& bd=c.definition(b);double gap=std::abs(axial)-(number(ad,"width")+number(bd,"width"))/2,allowance=number(ad,"tankFrameOffsetM")+number(ad,"crewFrameOffsetM")+number(bd,"tankFrameOffsetM")+number(bd,"crewFrameOffsetM")+.010001;
            if(lateral>.005||std::abs(std::sin(number(b,"angle")-angle))>1e-6||gap<=1e-7||gap>allowance||!touching(part_surface_geometry(c,a,true),part_surface_geometry(c,b,true)))continue;
            joins.push_back({axial>0?text(a,"id"):text(b,"id"),axial>0?text(b,"id"):text(a,"id"),angle});
        }
        std::map<std::string,Vec2d> original;for(const auto& p:ps)original[text(p,"id")]={number(p,"x"),number(p,"y")};
        for(const auto& join:joins){auto* left=find(ps,join.a);auto* right=find(ps,join.b);if(!left||!right)continue;Vec2d axis{std::cos(join.angle),std::sin(join.angle)};
            auto ordinary=c.connections(bare_parts(c,ps));auto moving=component(ordinary,join.b);if(moving.count(join.a))continue;
            for(const auto& seat:seats)if(moving.count(seat.host)){auto attachment=component(ordinary,seat.part);if(!another_vessel(c,ps,attachment,moving))moving.insert(attachment.begin(),attachment.end());}
            double gap=(Vec2d{number(*right,"x")-number(*left,"x"),number(*right,"y")-number(*left,"y")}).dot(axis)-(number(c.definition(*left),"width")+number(c.definition(*right),"width"))/2;
            if(gap<=1e-7)continue;bool bounded=true;for(const auto& p:ps)if(moving.count(text(p,"id"))){auto target=Vec2d{number(p,"x"),number(p,"y")}-axis*gap;bounded=bounded&&(target-original.at(text(p,"id"))).length()<=2&&std::abs(target.x)<=250&&std::abs(target.y)<=250;}
            if(!bounded)continue;
            for(auto& p:ps)if(moving.count(text(p,"id"))||(is_armor_frame(p)&&moving.count(text(p,"frameHostId")))){p["x"]=number(p,"x")-axis.x*gap;p["y"]=number(p,"y")-axis.y*gap;}
        }
    }
    std::set<std::string> old_frame_ids;for(const auto& p:ps)if(is_armor_frame(p))old_frame_ids.insert(text(p,"id"));
    migrate_legacy_armor_frames_impl(c,ps);
    for(auto& frame:ps)if(is_armor_frame(frame)&&!old_frame_ids.count(text(frame,"id"))){
        Json records=Json::array();for(const auto& seat:seats)if(text(frame,"frameHostId")==seat.host)if(auto* p=find(ps,seat.part)){auto host_delta=Vec2d{number(frame,"x"),number(frame,"y")}-seat.host_position,part_delta=Vec2d{number(*p,"x"),number(*p,"y")}-seat.part_position;if((host_delta-part_delta).length()>1e-7)continue;records.push_back({{"partId",seat.part},{"hostId",seat.host},{"stationM",seat.station},{"side",seat.point.y<0?-1:1},{"localPointM",{{"x",seat.point.x},{"y",seat.point.y}}},{"relativePose",relative_pose(frame,*p)}});}
        if(!records.empty())frame["frameLegacyMounts"]=std::move(records);
    }
}

Json without_legacy_frame_connections(const Catalog& c,const Json& ps,const Json& input){Json out=Json::array();std::set<std::pair<std::string,std::string>> mounts;for(const auto& frame:ps)if(is_armor_frame(frame))for(const auto& record:frame.value("frameLegacyMounts",Json::array())){auto a=text(record,"hostId"),b=text(record,"partId");if(a>b)std::swap(a,b);mounts.emplace(a,b);}std::set<std::pair<std::string,std::string>> physical;if(!mounts.empty())for(const auto& edge:c.connections(bare_parts(c,ps))){auto a=edge[0].get<std::string>(),b=edge[1].get<std::string>();if(a>b)std::swap(a,b);physical.emplace(a,b);}for(const auto& edge:input){auto a=edge[0].get<std::string>(),b=edge[1].get<std::string>();if(a>b)std::swap(a,b);if(!mounts.count({a,b})||physical.count({a,b}))out.push_back(edge);}return out;}

void append_legacy_frame_connections(const Catalog& c,const Json& ps,Json& edges){
    for(const auto& frame:ps)if(is_armor_frame(frame)&&alive(frame)&&frame.contains("frameLegacyMassKg")){
        auto host=armor_frame_anchor(c,frame,ps);if(host.empty())continue;
        for(const auto& record:frame.value("frameLegacyMounts",Json::array())){
            if(text(record,"hostId")!=host||!rail_present(frame,number(record,"stationM"),int(number(record,"side"))))continue;
            auto* p=find(ps,text(record,"partId"));if(!p||!alive(*p)||!same_pose(relative_pose(frame,*p),record.value("relativePose",Json::object())))continue;
            auto point=Vec2d{number(record["localPointM"],"x"),number(record["localPointM"],"y")};if(flag(frame,"mirrored"))point.y=-point.y;point=rotate(point,number(frame,"angle"))+Vec2d{number(frame,"x"),number(frame,"y")};double distance=1e100;for(const auto& ring:part_surface_geometry(c,*p,false))for(size_t i=0;i<ring.size();++i){auto a=ring[i],b=ring[(i+1)%ring.size()],edge=b-a;double t=edge.dot(edge)>0?std::clamp((point-a).dot(edge)/edge.dot(edge),0.,1.):0;distance=std::min(distance,(point-a-edge*t).length());}if(distance>.010001)continue;
            auto attached=component(edges,text(*p,"id"));if(attached.count(host)||another_vessel(c,ps,attached,{host}))continue;
            edges.push_back(Json::array({host,text(*p,"id")}));
        }
    }
}
}
