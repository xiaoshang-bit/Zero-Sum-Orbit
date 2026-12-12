#include "surface_attachment.hpp"
#include "armor_frame.hpp"
#include "ciws_geometry.hpp"
#include "kkv.hpp"
#include "kkv_geometry.hpp"
#include "infrared_geometry.hpp"
#include "collision.hpp"
#include "panels.hpp"
#include <map>
#include <set>
#include <stdexcept>

namespace moonflight {
namespace {
constexpr double tolerance=2e-5;
bool live(const Json& p){return !flag(p,"destroyed")&&flag(p,"attached",true)&&(!p.contains("health")||number(p,"health")>0);}
Vec2d origin(const Json& p){return {number(p,"x"),number(p,"y")};}
Vec2d local(const Json& p,Vec2d q){q=rotate(q-origin(p),-number(p,"angle"));if(flag(p,"mirrored"))q.y=-q.y;return q;}
Vec2d world(const Json& p,Vec2d q){if(flag(p,"mirrored"))q.y=-q.y;return rotate(q,number(p,"angle"))+origin(p);}
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Bounds {double l=INFINITY,r=-INFINITY,b=INFINITY,t=-INFINITY;};
Bounds bounds(const CollisionGeometry& rings){Bounds b;for(const auto& ring:rings)for(auto p:ring){b.l=std::min(b.l,p.x);b.r=std::max(b.r,p.x);b.b=std::min(b.b,p.y);b.t=std::max(b.t,p.y);}return b;}
bool overlaps(const Bounds& a,const Bounds& b,double margin=tolerance){return a.l<=b.r+margin&&b.l<=a.r+margin&&a.b<=b.t+margin&&b.b<=a.t+margin;}
struct Edge {Vec2d a,b,n;int side=0,end=0;};
double radius(const CollisionGeometry& rings,double x,int side){double r=-INFINITY;for(const auto& ring:rings)for(size_t i=0;i<ring.size();++i){auto a=ring[i],b=ring[(i+1)%ring.size()];if(x<std::min(a.x,b.x)-1e-8||x>std::max(a.x,b.x)+1e-8)continue;if(std::abs(b.x-a.x)<1e-12){r=std::max({r,side*a.y,side*b.y});continue;}double u=std::clamp((x-a.x)/(b.x-a.x),0.,1.);r=std::max(r,side*(a.y+(b.y-a.y)*u));}return r;}
std::vector<Edge> outer_edges(const Json& frame){
    const auto rings=armor_frame_geometry(frame);const auto profile=armor_frame_profile(frame);std::vector<Edge> result;
    for(const auto& ring:rings){double area=0;for(size_t i=0;i<ring.size();++i)area+=cross(ring[i],ring[(i+1)%ring.size()]);for(size_t i=0;i<ring.size();++i){auto a=ring[i],b=ring[(i+1)%ring.size()],d=b-a;double length=d.length();if(length<1e-10)continue;Vec2d n=area>0?Vec2d{d.y/length,-d.x/length}:Vec2d{-d.y/length,d.x/length};auto mid=(a+b)/2;int side=mid.y<0?-1:1;
        // The outside of the complete stack is a mounting surface. Inner rail
        // faces and the faces inside layer gaps cannot acquire a seat.
        if(n.y*side>1e-8&&std::abs(side*mid.y-radius(rings,mid.x,side))<1e-7)result.push_back({a,b,n,side,0});
        else if(std::abs(d.x)<1e-10&&((n.x<-.99&&std::abs(mid.x-profile.front().x)<1e-8)||(n.x>.99&&std::abs(mid.x-profile.back().x)<1e-8)))result.push_back({a,b,n,side,n.x<0?-1:1});
    }}return result;
}
int first_base(const Json& frame){const auto& nodes=frame.at("frameNodes");for(size_t i=0;i<nodes.size();++i)if(flag(nodes[i],"base"))return int(i);return 0;}
bool station_description(const Json& f,double x,Json& seat){const auto& nodes=f.at("frameNodes");for(size_t i=1;i<nodes.size();++i){double a=number(nodes[i-1],"x"),b=number(nodes[i],"x");if(x<a-1e-7||x>b+1e-7)continue;seat["segment"]=int(i)-1-first_base(f);seat["u"]=std::clamp((x-a)/(b-a),0.,1.);return true;}return false;}
bool has_station(const Json& f,const Json& seat){const auto& nodes=f.at("frameNodes");double segment=number(seat,"segment",NAN),u=number(seat,"u",NAN);if(!std::isfinite(segment)||std::abs(segment)>64||segment!=std::floor(segment))return false;int i=first_base(f)+int(segment);return i>=0&&i+1<int(nodes.size())&&std::isfinite(u)&&u>=0&&u<=1;}
double station(const Json& f,const Json& seat){if(!has_station(f,seat))throw std::invalid_argument("表面挂点所在框架区段不存在");const auto& nodes=f.at("frameNodes");int i=first_base(f)+int(number(seat,"segment"));double u=number(seat,"u");return number(nodes[size_t(i)],"x")*(1-u)+number(nodes[size_t(i+1)],"x")*u;}
double radius_at(const std::vector<Vec2d>& p,double x){for(size_t i=1;i<p.size();++i)if(x<=p[i].x+1e-8){auto a=p[i-1],b=p[i];return a.y+(b.y-a.y)*std::clamp((x-a.x)/(b.x-a.x),0.,1.);}return p.back().y;}
double stack(const Json& f){double s=number(f,"frameBeamM",.025);for(const auto& layer:f.value("armor",Json::array()))s+=(number(layer,"thicknessMm")+number(layer,"gapMm"))/1000;return s;}
bool same_pose(const Json& a,const Json& b){return (origin(a)-origin(b)).length()<1e-8&&std::abs(wrap_angle(number(a,"angle")-number(b,"angle")))<1e-8&&flag(a,"mirrored")==flag(b,"mirrored");}
bool same_geometry(const Catalog& c,const Json& a,const Json& b){const auto x=c.collision_polygons(a),y=c.collision_polygons(b);if(x.size()!=y.size())return false;for(size_t i=0;i<x.size();++i){if(x[i].size()!=y[i].size())return false;for(size_t j=0;j<x[i].size();++j)if((x[i][j]-y[i][j]).length()>1e-10)return false;}return true;}
bool rigid_with_frame(const Json& old,const Json& p,const Json& old_frame,const Json& frame){return (local(old_frame,origin(old))-local(frame,origin(p))).length()<1e-7&&std::abs(wrap_angle((flag(old_frame,"mirrored")?-1:1)*(number(old,"angle")-number(old_frame,"angle"))-(flag(frame,"mirrored")?-1:1)*(number(p,"angle")-number(frame,"angle"))))<1e-7&&(flag(old,"mirrored")!=flag(old_frame,"mirrored"))==(flag(p,"mirrored")!=flag(frame,"mirrored"));}
Json contact_seat(const Json& f,const Json& p,const Edge& e,Vec2d point){Json seat={{"frameId",text(f,"id")},{"kind",e.end?"end":"side"},{"side",e.side}};if(!station_description(f,point.x,seat))return nullptr;auto mount=local(p,world(f,point));seat["mountX"]=mount.x;seat["mountY"]=mount.y;seat["angleOffset"]=wrap_angle((flag(f,"mirrored")?-1:1)*(number(p,"angle")-number(f,"angle"))-std::atan2(e.n.y,e.n.x));seat["relativeMirrored"]=flag(p,"mirrored")!=flag(f,"mirrored");if(e.end){seat["end"]=e.end;const auto profile=armor_frame_profile(f);const double base=e.end<0?profile.front().y:profile.back().y;seat["endStackU"]=std::clamp((e.side*point.y-base)/std::max(1e-12,stack(f)*armor_frame_offset_factor(f,point.x)),0.,1.);}return seat;}
Json find_contact(const Catalog& c,const Json& f,const Json& p,const std::vector<Edge>& edges){
    if(!panel_connection_allowed(f,p))return nullptr;const double separation=c.separation(f,p);if(separation< -tolerance||separation>tolerance)return nullptr;
    auto rings=c.collision_polygons(p);const auto& d=c.definition(p);if(is_infrared_optical_definition(d)){const auto& g=infrared_geometry(d);rings={g.fixed_collision.front()};for(auto& ring:rings)for(auto& q:ring)q=world(p,q);}for(auto& ring:rings)for(auto& q:ring)q=local(f,q);double best=INFINITY;Json result=nullptr;
    for(const auto& e:edges){auto tangent=e.b-e.a;const double length=tangent.length();tangent=tangent/length;for(const auto& ring:rings)for(size_t i=0;i<ring.size();++i){auto a=ring[i],b=ring[(i+1)%ring.size()];if(std::abs((a-e.a).dot(e.n))>tolerance||std::abs((b-e.a).dot(e.n))>tolerance)continue;const double lo=std::max(0.,std::min((a-e.a).dot(tangent),(b-e.a).dot(tangent))),hi=std::min(length,std::max((a-e.a).dot(tangent),(b-e.a).dot(tangent)));if(hi-lo<1e-7)continue;auto point=e.a+tangent*((lo+hi)/2);double score=(world(f,point)-origin(p)).length();if(score<best){auto seat=contact_seat(f,p,e,point);if(!seat.is_null()){best=score;result=std::move(seat);}}}}
    return result;
}
struct Frame {const Json* p;Bounds envelope;std::vector<Edge> edges;};
std::map<std::string,const Json*> index(const Json& ps){std::map<std::string,const Json*> r;for(const auto& p:ps)r.emplace(text(p,"id"),&p);return r;}
void carry_pose(Json& p,const Json& parent,const Json& seat){auto at=world(parent,{number(seat,"relativeX"),number(seat,"relativeY")});p["x"]=at.x;p["y"]=at.y;p["angle"]=wrap_angle(number(parent,"angle")+(flag(parent,"mirrored")?-1:1)*number(seat,"relativeAngle"));const bool mirrored=flag(parent,"mirrored")!=flag(seat,"relativeMirrored");if(mirrored)p["mirrored"]=true;else p.erase("mirrored");}
void capture_carried(const Catalog& c,const Json& ps,Json& seats){
    struct Part {const Json* p;Bounds box;};std::vector<Part> hardware,hosts;
    for(const auto& p:ps)if(live(p)&&!is_armor_frame(p)){auto box=bounds(c.collision_polygons(p));if(armor_frame_host_eligible(c,p)&&!flag(c.definition(p),"armorSupport"))hosts.push_back({&p,box});else hardware.push_back({&p,box});}
    std::vector<size_t> queue;for(size_t i=0;i<hardware.size();++i)if(seats.contains(text(*hardware[i].p,"id")))queue.push_back(i);
    for(size_t cursor=0;cursor<queue.size();++cursor){const auto& parent=hardware[queue[cursor]];if((is_ciws_definition(c.definition(*parent.p))||is_vls_definition(c.definition(*parent.p))))continue;const auto parent_id=text(*parent.p,"id");for(size_t i=0;i<hardware.size();++i){const auto& child=hardware[i];const auto id=text(*child.p,"id");if(seats.contains(id)||!overlaps(parent.box,child.box)||!panel_connection_allowed(*parent.p,*child.p)||std::abs(c.separation(*parent.p,*child.p))>tolerance)continue;
            // A separately supported hull is never pulled along through an
            // accessory. Propagation ends at a direct vessel mounting point.
            bool supported=false;for(const auto& host:hosts)if(overlaps(host.box,child.box)&&std::abs(c.separation(*host.p,*child.p))<=tolerance){supported=true;break;}if(supported)continue;
            auto relative=local(*parent.p,origin(*child.p));seats[id]={{"kind","carried"},{"frameId",text(seats.at(parent_id),"frameId")},{"parentId",parent_id},{"depth",int(number(seats.at(parent_id),"depth"))+1},{"relativeX",relative.x},{"relativeY",relative.y},{"relativeAngle",wrap_angle((flag(*parent.p,"mirrored")?-1:1)*(number(*child.p,"angle")-number(*parent.p,"angle")))},{"relativeMirrored",flag(*parent.p,"mirrored")!=flag(*child.p,"mirrored")}};queue.push_back(i);
        }}
}

void place_part(Json& p,const Json& f,const Json& seat){
    const int side=int(number(seat,"side"));double x=station(f,seat);Vec2d point,normal;bool found=false;double best=-INFINITY;
    if(text(seat,"kind")=="end"){
        const auto profile=armor_frame_profile(f);int end=int(number(seat,"end"));x=end<0?profile.front().x:profile.back().x;double base=end<0?profile.front().y:profile.back().y;point={x,side*(base+number(seat,"endStackU")*stack(f)*armor_frame_offset_factor(f,x))};normal={double(end),0};
        for(const auto& e:outer_edges(f))if(e.end==end&&e.side==side&&point.y>=std::min(e.a.y,e.b.y)-tolerance&&point.y<=std::max(e.a.y,e.b.y)+tolerance)found=true;
    }else for(const auto& e:outer_edges(f))if(!e.end&&e.side==side&&x>=std::min(e.a.x,e.b.x)-1e-8&&x<=std::max(e.a.x,e.b.x)+1e-8){const double u=std::clamp((x-e.a.x)/(e.b.x-e.a.x),0.,1.);auto q=e.a+(e.b-e.a)*u;if(side*q.y>best){point=q;normal=e.n;best=side*q.y;found=true;}}
    if(!found)throw std::invalid_argument("表面挂点已无有效外侧装甲，请移动附属零件后再修改框架");
    const double relative=std::atan2(normal.y,normal.x)+number(seat,"angleOffset");p["angle"]=wrap_angle(number(f,"angle")+(flag(f,"mirrored")?-1:1)*relative);const bool mirrored=flag(seat,"relativeMirrored")!=flag(f,"mirrored");if(mirrored)p["mirrored"]=true;else p.erase("mirrored");Vec2d mount{number(seat,"mountX"),number(seat,"mountY")};if(mirrored)mount.y=-mount.y;auto at=world(f,point)-rotate(mount,number(p,"angle"));p["x"]=at.x;p["y"]=at.y;
}
// The supporting edge can meet a new steeper shoulder beneath a wide part.
// Solve the exact convex translation intervals to keep the complete hardware
// outside the shell while retaining physical contact with that shoulder.
bool forbidden_interval(const CollisionRing& moving,const CollisionRing& fixed,Vec2d direction,double& enter,double& leave){enter=-INFINITY;leave=INFINITY;for(const auto* ring:{&moving,&fixed})for(size_t i=0;i<ring->size();++i){auto d=(*ring)[(i+1)%ring->size()]-(*ring)[i];if(d.length()<1e-12)continue;Vec2d n{-d.y,d.x};double a=INFINITY,b=-INFINITY,c=INFINITY,e=-INFINITY;for(auto p:moving){a=std::min(a,p.dot(n));b=std::max(b,p.dot(n));}for(auto p:fixed){c=std::min(c,p.dot(n));e=std::max(e,p.dot(n));}double speed=direction.dot(n);if(std::abs(speed)<1e-12){if(b<c-1e-10||e<a-1e-10)return false;continue;}double lo=(c-b)/speed,hi=(e-a)/speed;if(lo>hi)std::swap(lo,hi);enter=std::max(enter,lo);leave=std::min(leave,hi);if(enter>leave+1e-10)return false;}return leave>=0&&leave-enter>1e-9;}
void clear_frame_contact(const Catalog& c,Json& p,const Json& f,const Json& seat){
    if(c.separation(p,f)>=-tolerance)return;double relative=(flag(f,"mirrored")?-1:1)*(number(p,"angle")-number(f,"angle"))-number(seat,"angleOffset");Vec2d direction{std::cos(relative),std::sin(relative)};direction=world(f,direction)-origin(f);std::vector<std::pair<double,double>> intervals;const auto moving=c.collision_polygons(p),fixed=c.collision_polygons(f);for(const auto& a:moving)for(const auto& b:fixed){double enter,leave;if(forbidden_interval(a,b,direction,enter,leave))intervals.emplace_back(enter,leave);}std::sort(intervals.begin(),intervals.end());double distance=0;for(auto span:intervals)if(distance>=span.first-1e-8&&distance<=span.second+1e-8)distance=span.second+1e-8;if(!std::isfinite(distance)||distance>50)throw std::invalid_argument("表面变化后没有足够空间承载此零件");auto at=origin(p)+direction*distance;p["x"]=at.x;p["y"]=at.y;
}
void validate_follow(const Catalog& c,const Json& ps,const std::set<std::string>& changed){
    if(changed.empty())return;struct Item {const Json* p;CollisionGeometry rings;Bounds box;};std::vector<Item> items;items.reserve(ps.size());for(const auto& p:ps)if(live(p)){auto rings=c.collision_polygons(p);auto box=bounds(rings);items.push_back({&p,std::move(rings),box});}
    for(const auto& item:items)if(changed.count(text(*item.p,"id"))){const auto& p=*item.p;if(!std::isfinite(number(p,"x"))||!std::isfinite(number(p,"y"))||std::abs(number(p,"x"))>250||std::abs(number(p,"y"))>250)throw std::invalid_argument("表面跟随后的零件位置超出蓝图范围（±250米）");}
    std::sort(items.begin(),items.end(),[](const Item& a,const Item& b){return a.box.l<b.box.l;});
    for(size_t i=0;i<items.size();++i)for(size_t j=i+1;j<items.size()&&items[j].box.l<=items[i].box.r+tolerance;++j){const auto& a=items[i];const auto& b=items[j];if((!changed.count(text(*a.p,"id"))&&!changed.count(text(*b.p,"id")))||!overlaps(a.box,b.box))continue;for(const auto& x:a.rings)for(const auto& y:b.rings){SurfaceContact hit;if(convex_surface_contact(x,y,hit,0)&&hit.depth>tolerance)throw std::invalid_argument("表面跟随后零件与装甲或其他零件冲突，请调整框架或先移走附属零件");}}
}
void validate_other_supports(const Catalog& c,const Json& before,const Json& ps,const Json& seats,const std::set<std::string>& changed){
    if(changed.empty())return;auto current=index(ps);struct Item{const Json* p;Bounds box;};std::vector<Item> items;for(const auto& p:before)if(live(p))items.push_back({&p,bounds(c.collision_polygons(p))});std::sort(items.begin(),items.end(),[](const auto& a,const auto& b){return a.box.l<b.box.l;});
    for(size_t i=0;i<items.size();++i)for(size_t j=i+1;j<items.size()&&items[j].box.l<=items[i].box.r+tolerance;++j){const auto& a=items[i];const auto& b=items[j];const auto aid=text(*a.p,"id"),bid=text(*b.p,"id");if(!overlaps(a.box,b.box)||(!changed.count(aid)&&!changed.count(bid))||!current.count(aid)||!current.count(bid))continue;const auto sa=seats.find(aid),sb=seats.find(bid);if(sa==seats.end()&&sb==seats.end())continue;const auto root_a=sa==seats.end()?aid:text(*sa,"frameId"),root_b=sb==seats.end()?bid:text(*sb,"frameId");if(root_a==root_b)continue;
        // An explicitly moved neighbour has intentionally authored a new seat.
        if((!changed.count(aid)&&!same_pose(*a.p,*current.at(aid)))||(!changed.count(bid)&&!same_pose(*b.p,*current.at(bid))))continue;
        if(std::abs(c.separation(*a.p,*b.p))<=tolerance&&c.separation(*current.at(aid),*current.at(bid))>tolerance)throw std::invalid_argument("表面零件同时连接其他支撑，当前形变无法保留全部挂点，请先解除其中一处连接");
    }
}
}
Json capture_surface_attachments(const Catalog& c,const Json& ps){
    std::vector<Frame> frames;for(const auto& p:ps)if(is_armor_frame(p)&&live(p)){auto edges=outer_edges(p);frames.push_back({&p,bounds(c.collision_polygons(p)),std::move(edges)});}Json result=Json::object();
    for(const auto& p:ps)if(!is_armor_frame(p)&&live(p)){
        const auto envelope=bounds(c.collision_polygons(p));for(const auto& f:frames)if(overlaps(f.envelope,envelope)){
            // Preserve the authored material station through repeated edits;
            // choosing a new contact midpoint on every keystroke causes creep.
            auto saved=p.find("surfaceAttachment");if(saved!=p.end()&&text(*saved,"frameId")==text(*f.p,"id")&&has_station(*f.p,*saved)){try{auto expected=p;place_part(expected,*f.p,*saved);clear_frame_contact(c,expected,*f.p,*saved);if(same_pose(expected,p)&&std::abs(c.separation(*f.p,p))<=tolerance){result[text(p,"id")]=*saved;break;}}catch(const std::invalid_argument&){} }
            auto seat=find_contact(c,*f.p,p,f.edges);if(!seat.is_null()){result[text(p,"id")]=std::move(seat);break;}}
    }capture_carried(c,ps,result);return result;
}
void refresh_surface_attachments(const Catalog& c,Json& ps){const auto seats=capture_surface_attachments(c,ps);for(auto& p:ps){auto it=seats.find(text(p,"id"));if(it==seats.end())p.erase("surfaceAttachment");else p["surfaceAttachment"]=*it;}}
void follow_surface_attachments(const Catalog& c,const Json& before,Json& ps,const Json& attachments){
    const auto old=index(before);const auto current=index(ps);std::set<std::string> changed;std::map<std::string,Json> following;
    std::map<std::string,Json*> editable;for(auto& p:ps)editable.emplace(text(p,"id"),&p);
    for(const auto& item:attachments.items()){
        auto from=old.find(item.key()),to=current.find(item.key()),old_frame=old.find(text(item.value(),"frameId")),frame=current.find(text(item.value(),"frameId"));if(from==old.end()||to==current.end()||old_frame==old.end()||frame==current.end()||!live(*to->second)||!live(*frame->second)||(text(item.value(),"kind")!="carried"&&!has_station(*frame->second,item.value())))continue;
        if(!same_pose(*from->second,*to->second)&&!rigid_with_frame(*from->second,*to->second,*old_frame->second,*frame->second)){
            continue;
        }
        following.emplace(item.key(),item.value());
    }
    for(auto& p:ps){auto seat=following.find(text(p,"id"));if(seat!=following.end()&&text(seat->second,"kind")!="carried"){const auto& f=*current.at(text(seat->second,"frameId"));if(f==*old.at(text(seat->second,"frameId"))&&p==*old.at(text(p,"id")))continue;place_part(p,f,seat->second);clear_frame_contact(c,p,f,seat->second);changed.insert(text(p,"id"));}}
    std::vector<std::pair<std::string,Json>> carried;for(const auto& item:following)if(text(item.second,"kind")=="carried")carried.push_back(item);std::sort(carried.begin(),carried.end(),[](const auto& a,const auto& b){return number(a.second,"depth")<number(b.second,"depth");});
    for(const auto& item:carried)if(changed.count(text(item.second,"parentId"))){const auto* parent=current.at(text(item.second,"parentId"));carry_pose(*editable.at(item.first),*parent,item.second);changed.insert(item.first);}
    validate_follow(c,ps,changed);validate_other_supports(c,before,ps,attachments,changed);
}
}
