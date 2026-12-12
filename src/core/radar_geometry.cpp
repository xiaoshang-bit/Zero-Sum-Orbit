#include <tuple>
#include "radar_geometry.hpp"
#include <map>
#include <mutex>
#include <sstream>
#include <stdexcept>
namespace moonflight {
namespace {
using M=RadarMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
bool not_left(Vec2d a,Vec2d b){return cross(a,b)<=1e-12*std::max(1e-24,a.length()*b.length());}
std::vector<Vec2d> hull(std::vector<Vec2d> p){
    std::sort(p.begin(),p.end(),[](Vec2d a,Vec2d b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});p.erase(std::unique(p.begin(),p.end(),[](Vec2d a,Vec2d b){return (a-b).length()<1e-12;}),p.end());if(p.size()<3)return p;
    std::vector<Vec2d> out;for(auto q:p){while(out.size()>1&&not_left(out.back()-out[out.size()-2],q-out.back()))out.pop_back();out.push_back(q);}size_t lower=out.size();for(auto i=p.rbegin()+1;i!=p.rend();++i){while(out.size()>lower&&not_left(out.back()-out[out.size()-2],*i-out.back()))out.pop_back();out.push_back(*i);}out.pop_back();return out;
}
struct Builder {
    RadarGeometry g;double sx,sy,cx,plane;
    Builder(std::string v,double w,double h,double rw,double rh,double x,double y):sx(w/rw),sy(h/rh),cx(x),plane(y){g.variant=std::move(v);}
    Vec2d at(Vec2d p)const{return {(p.x-cx)*sx,(plane-p.y)*sy};}
    double radius(double r)const{return r*std::min(sx,sy);}
    void poly(std::vector<Vec2d> p,M m=M::White,double nx=0,double ny=0,double nz=1,bool detail=false){for(auto& q:p)q=at(q);g.draw_order.push_back({0,g.patches.size()});g.patches.push_back({std::move(p),m,nx,-ny,nz,detail});}
    void rect(double x,double y,double w,double h,M m=M::White,double bevel=2){
        poly({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},m);bevel=std::min({bevel,w*.25,h*.25});if(bevel<=0)return;
        poly({{x,y},{x+w,y},{x+w-bevel,y+bevel},{x+bevel,y+bevel}},m,0,-.45,.89);poly({{x,y},{x+bevel,y+bevel},{x+bevel,y+h-bevel},{x,y+h}},M::Gray,-.45,0,.89);
        poly({{x,y+h},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+bevel,y+h-bevel}},M::Gray,0,.45,.89);
    }
    void path(std::vector<Vec2d> p,double r,M m=M::Metal,bool detail=false){for(auto& q:p)q=at(q);g.draw_order.push_back({1,g.tubes.size()});g.tubes.push_back({std::move(p),radius(r),m,detail});}
    void disc(Vec2d c,double r,M m=M::Metal,double inner=0,bool detail=false,double curve=.3){g.draw_order.push_back({2,g.discs.size()});g.discs.push_back({at(c),radius(r),radius(inner),m,detail,curve});}
    void screw(double x,double y,double r=2.4){g.draw_order.push_back({3,g.fasteners.size()});g.fasteners.push_back({at({x,y}),radius(r)});}
    void screws(Vec2d a,Vec2d b,int n,double r=2.4){for(int i=0;i<n;++i){double f=n>1?double(i)/(n-1):.5;auto q=a*(1-f)+b*f;screw(q.x,q.y,r);}}
    void body(Vec2d origin,double angle,std::vector<Vec2d> profile,M m=M::White){bool vertical=std::abs(std::sin(angle))>.999;bool horizontal=std::abs(std::cos(angle))>.999;for(auto& p:profile)p={p.x*(vertical?sy:horizontal?sx:std::min(sx,sy)),p.y*(vertical?sx:horizontal?sy:std::min(sx,sy))};g.draw_order.push_back({4,g.round_bodies.size()});g.round_bodies.push_back({at(origin),angle,std::move(profile),m});}
    void collider(std::vector<Vec2d> p){p=hull(std::move(p));for(auto& q:p)q=at(q);g.collision.push_back(std::move(p));}
    void box(double x,double y,double w,double h){collider({{x,y},{x+w,y},{x+w,y+h},{x,y+h}});}
    void bar(Vec2d a,Vec2d b,double r,M m=M::White,bool physical=true){path({a,b},r,m);if(physical){auto d=b-a;double length=d.length();auto n=Vec2d{-d.y/length,d.x/length}*r;collider({a+n,b+n,b-n,a-n});}}
    void face(Vec2d origin,double lo,double hi){g.faces.push_back({at(origin),lo*PI/180,hi*PI/180});}
    void authored_panel(std::vector<Vec2d> outline,bool grid=false,double shear=0,double face_normal_x=2.){
        // The paired apertures are inclined against the tapered housing. Keep
        // their measured eight corners rather than reusing an upright octagon.
        poly(outline,M::Black);Vec2d center{};double low_x=1e9,high_x=-1e9,low_y=1e9,high_y=-1e9;
        for(auto q:outline){center=center+q;low_x=std::min(low_x,q.x);high_x=std::max(high_x,q.x);low_y=std::min(low_y,q.y);high_y=std::max(high_y,q.y);}center=center/double(outline.size());
        auto inner=outline;for(auto& q:inner)q=center+(q-center)*.972;poly(inner,M::White,std::abs(face_normal_x)<=1?face_normal_x:shear>0?-.06:.06,0,.998);
        path({outline[0],outline[1],outline[2]},2.8,M::Gray);path({outline[5],outline[6],outline[7],outline[0]},3.1,M::Metal);
        path({outline[2],outline[3],outline[4]},2.4,M::Gray);path({outline[4],outline[5]},2.8,M::Metal);
        for(size_t i=0;i<outline.size();++i){auto a=outline[i],b=outline[(i+1)%outline.size()];screws(a,b,std::clamp(int((b-a).length()/28),2,16),2.3);}
        const double width=high_x-low_x,height=high_y-low_y,bottom_center=(outline[4].x+outline[5].x)/2;
        poly({{bottom_center-width*.13,high_y},{bottom_center+width*.13,high_y},{bottom_center+width*.065,high_y+height*.075},{bottom_center-width*.065,high_y+height*.075}},M::Black);
        screws({bottom_center-width*.075,high_y+height*.022},{bottom_center+width*.075,high_y+height*.022},3,2.1);
        if(grid){
            auto clipped=[&](Vec2d a,Vec2d c){auto d=c-a;double lo=0,hi=1,area=0;for(size_t i=0;i<inner.size();++i)area+=cross(inner[i],inner[(i+1)%inner.size()]);const double sign=area>0?1.:-1.;
                for(size_t i=0;i<inner.size();++i){const auto edge=inner[(i+1)%inner.size()]-inner[i];const double at=sign*cross(edge,a-inner[i]),change=sign*cross(edge,d);if(std::abs(change)<1e-10){if(at<0)return;}else if(change>0)lo=std::max(lo,-at/change);else hi=std::min(hi,-at/change);if(lo>hi)return;}
                if(hi-lo>1e-8)path({a+d*lo,a+d*hi},.65,M::Metal,true);
            };
            for(int row=1;row<12;++row){const double y=low_y+height*row/12.;clipped({low_x-width,y},{high_x+width,y});}
            for(int col=1;col<9;++col){const double x=low_x+(width-std::abs(shear))*col/9.;clipped({x+std::max(shear,0.),low_y},{x+std::max(-shear,0.),high_y});}
        }
    }
    RadarGeometry finish(double half,double top=0){
        g.mount_half_width=half*sx;g.top_mount_width=top*sx;g.bounds_min={1e100,1e100};g.bounds_max={-1e100,-1e100};auto add=[&](Vec2d p,double r=0.){g.bounds_min.x=std::min(g.bounds_min.x,p.x-r);g.bounds_min.y=std::min(g.bounds_min.y,p.y-r);g.bounds_max.x=std::max(g.bounds_max.x,p.x+r);g.bounds_max.y=std::max(g.bounds_max.y,p.y+r);};
        for(const auto& p:g.patches)for(auto q:p.points)add(q);for(const auto& p:g.tubes)for(auto q:p.points)add(q,p.radius);for(const auto& p:g.discs)add(p.center,p.radius);for(const auto& p:g.fasteners)add(p.center,p.radius*1.13);for(const auto& p:g.round_bodies)for(auto q:p.profile){add(p.origin+rotate({q.x,q.y},p.angle));add(p.origin+rotate({q.x,-q.y},p.angle));}for(const auto& r:g.collision)for(auto q:r)add(q);return std::move(g);
    }
};
RadarGeometry search_small(double w,double h,const std::string& variant="search-small"){
    Builder b{variant,w,h,316,282,800,956};
    b.body({800,956},PI/2,{{0,148},{7,157},{123,158},{165,152},{207,135},{244,103},{271,59},{282,0}});
    b.path({{654,953},{946,953}},1.6,M::Gray,true);b.path({{650,948},{950,948}},.8,M::Metal,true);
    b.collider({{652,956},{643,949},{642,833},{648,791},{665,749},{697,712},{741,685},{800,674},{859,685},{903,712},{935,749},{952,791},{958,833},{957,949},{948,956}});
    b.face({800,833},0,180);return b.finish(148);
}
RadarGeometry search_large(double w,double h){
    Builder b{"search-large",w,h,464,1141,776,1344};
    b.poly({{545,1344},{614,738},{938,738},{1008,1344}},M::White);b.poly({{545,1344},{614,738},{641,738},{581,1344}},M::Gray,-.22,0,.97);b.poly({{938,738},{1008,1344},{987,1344},{923,738}},M::White,.22,0,.97);
    b.poly({{614,738},{703,738},{611,830}},M::Gray,-.12,-.10,.988);b.path({{548,1342},{1006,1342}},1.5,M::Gray,true);
    b.body({776,738},PI/2,{{0,150},{5,153},{24,153}},M::Metal);b.body({776,720},PI/2,{{0,156},{4,156}},M::Black);
    b.body({776,714},PI/2,{{0,155},{59,155},{120,181},{189,212},{279,230},{369,212},{434,172},{485,108},{511,0}});
    b.path({{622,712},{930,712}},1.3,M::Gray,true);b.path({{624,708},{928,708}},1.,M::White,true);
    b.collider({{545,1344},{614,738},{938,738},{1008,1344}});b.box(620,710,312,29);
    b.collider({{621,714},{621,655},{595,594},{564,525},{546,435},{564,345},{604,280},{668,229},{776,203},{884,229},{948,280},{988,345},{1006,435},{988,525},{957,594},{931,714}});
    b.face({776,480},-28.1,205.4);return b.finish(231.5);
}
RadarGeometry phased_panel(double w,double h){
    Builder b{"phased-panel",w,h,344,512,806,1064};
    b.poly({{652,573},{960,573},{960,644},{652,644}},M::Black);
    b.authored_panel({{696,553},{916,553},{976,639},{976,942},{916,1028},{696,1028},{636,942},{636,639}},false,0,0);
    b.rect(762.5,1060,87,4,M::Black,.5);
    b.path({{649,640},{649,614},{675,575},{686,573}},2.8,M::Metal);b.path({{639,940},{645,953},{691,1017}},2.8,M::Metal);
    b.path({{649,642},{649,930}},1.5,M::Gray,true);b.path({{654,642},{654,930}},.7,M::White,true);
    b.collider({{696,553},{916,553},{976,639},{976,942},{916,1028},{849.5,1064},{762.5,1064},{696,1028},{636,942},{636,639}});
    // The upright array, its phase centre and its unchanged 96.8-degree scan
    // width share the same unskewed local frame, with boresight exactly +X.
    b.face({806,790.5},-48.4,48.4);return b.finish(43.5);
}
RadarGeometry phased_medium(double w,double h){
    Builder b{"phased-medium",w,h,1352,610,788,1052};
    b.poly({{112,1052},{239,442},{1337,442},{1464,1052}},M::White);b.poly({{112,1052},{239,442},{264,442},{143,1052}},M::Gray,-.24,0,.97);b.poly({{1337,442},{1464,1052},{1430,1052},{1311,442}},M::Gray,.24,0,.97);
    const std::vector<Vec2d> left{{294,574},{453,574},{487,637},{450,852},{395,912},{236,912},{202,849},{235,637}};auto right=left;for(auto& q:right)q.x=1576-q.x;
    b.authored_panel(left);b.authored_panel(right);
    b.path({{263,620},{264,600},{287,579}},2.2,M::Metal);b.path({{1312,620},{1310,600},{1289,579}},2.2,M::Metal);
    b.path({{115,1050},{1461,1050}},1.2,M::Gray,true);
    b.collider({{112,1052},{239,442},{1337,442},{1464,1052}});
    b.face({361,743},112.3,209.5);b.face({1215,743},-29.5,67.7);return b.finish(676);
}
RadarGeometry phased_large(double w,double h){
    Builder b{"phased-large",w,h,1090,1369,780,1469};
    b.body({780,1469},PI/2,{{0,535},{10,545},{1349,301},{1364,297.5},{1369,297.5}},M::White);
    b.poly({{482.5,100},{1077.5,100},{1064,105},{496,105}},M::White,0,-.18,.984);
    // Small raised mounting lands remain behind the active panels; they are
    // physical body mouldings rather than a full opaque overlay on the faces.
    const std::vector<Vec2d> land{{340,1359},{314,1318},{494,362},{547,319},{591,362},{684,850},{646,1190},{578,1321},{465,1400},{390,1395}};auto other_land=land;for(auto& q:other_land)q.x=1560-q.x;
    b.poly(land,M::White,-.08,0,.997);b.poly(other_land,M::White,.08,0,.997);
    const std::vector<Vec2d> left{{431,966},{601,966},{645,1032},{583,1258},{502,1329},{319,1329},{291,1258},{355,1032}};auto right=left;for(auto& q:right)q.x=1560-q.x;
    b.authored_panel(left,true,109);b.authored_panel(right,true,-109);
    b.path({{303,1259},{324,1126},{354,1029},{371,1001}},3,M::Metal);b.path({{1258,1259},{1235,1126},{1205,1029},{1189,1001}},3,M::Metal);
    b.collider({{245,1469},{235,1459},{479,120},{482.5,105},{482.5,100},{1077.5,100},{1077.5,105},{1081,120},{1325,1459},{1315,1469}});
    b.face({468,1150},94.6,221.0);b.face({1092,1150},-40.7,85.1);return b.finish(535,595);
}
RadarGeometry comm_small(double w,double h){
    Builder b{"comm-small",w,h,308,114,786,886};
    b.rect(755,871,62,15,M::White,1);b.body({786,871},PI/2,{{0,0},{8,64},{24,113},{44,145},{69,154}},M::White);
    b.body({786,802},PI/2,{{0,31},{30,31}},M::Metal);b.path({{633,803},{939,803}},.8,M::Gray,true);
    b.collider({{632,802},{940,802},{930,826},{900,848},{854,865},{817,871},{817,886},{755,886},{755,871},{713,865},{668,848},{642,826}});b.box(755,772,62,31);return b.finish(31);
}
RadarGeometry comm_medium(double w,double h){
    Builder b{"comm-medium",w,h,594,396,790,1009};
    b.rect(760,991,60,18,M::White,1);
    b.body({790,991},PI/2,{{0,0},{11,98},{35,185},{65,254},{90,286},{107,297}},M::White);
    b.bar({525,884},{764,674},4.8);b.bar({691,884},{776,674},4.7);b.bar({888,884},{802,674},4.7);b.bar({1053,884},{813,674},4.8);
    b.body({788,677},PI/2,{{0,29},{64,29}},M::Metal);
    b.collider({{493,884},{1087,884},{1073,917},{1034,946},{978,970},{900,987},{820,992},{820,1009},{760,1009},{760,992},{675,987},{598,970},{540,946},{505,917}});b.box(758,613,59,65);
    b.path({{496,885},{1084,885}},1.1,M::Gray,true);return b.finish(30);
}
RadarGeometry comm_large(double w,double h){
    Builder b{"comm-large",w,h,1018,1032,1256,1321};
    b.poly({{1227,1321},{1227,1284},{1209,1262},{1244,1242},{1274,1288},{1274,1321}},M::Black);b.rect(1226,1317,62,4,M::Metal,.5);
    b.body({1222,1253},PI*.75,{{0,15},{20,15},{26,11},{630,11},{637,8},{1328,1.4},{1341,1.0}},M::White);
    b.body({1222,1253},PI*.75,{{0,19},{22,19},{27,15}},M::Metal);b.body({775,806},PI*.75,{{0,12.5},{16,12.5},{20,8}},M::Metal);
    b.collider({{1227,1321},{1227,1284},{1209,1262},{1244,1242},{1274,1288},{1274,1321}});
    std::vector<Vec2d> rod;for(const auto& body:b.g.round_bodies)for(auto q:body.profile){rod.push_back(body.origin+rotate({q.x,q.y},body.angle));rod.push_back(body.origin+rotate({q.x,-q.y},body.angle));}b.g.collision.push_back(hull(std::move(rod)));
    return b.finish(31);
}
std::string variant(const Json& d){auto v=text(d,"radarVariant");if(!v.empty())return v;const auto id=text(d,"typeId",text(d,"id"));if(id=="radar-search-small")return "search-small";if(id=="radar-search-medium")return "search-medium";if(id=="radar-search-large")return "search-large";if(id=="radar-phased-panel")return "phased-panel";if(id=="radar-phased-medium")return "phased-medium";if(id=="radar-phased-large")return "phased-large";if(id=="antenna-comm-small")return "comm-small";if(id=="antenna-comm-medium")return "comm-medium";if(id=="antenna-comm-large")return "comm-large";return {};}
}
bool is_radar_definition(const Json& d){auto v=variant(d);return v=="search-small"||v=="search-medium"||v=="search-large"||v=="phased-panel"||v=="phased-medium"||v=="phased-large"||v=="comm-small"||v=="comm-medium"||v=="comm-large";}
const RadarGeometry& radar_geometry(const Json& d){
    constexpr double radar_scale=3./4.0264615384615388;
    const auto v=variant(d);const double bw=v=="search-small"?1.6:v=="search-medium"?4.8:v=="search-large"?4.*radar_scale:v=="phased-panel"?2.4*radar_scale:v=="phased-medium"?10.*radar_scale:v=="phased-large"?8.75*1090/595*radar_scale:v=="comm-small"?1.6:v=="comm-medium"?3.6:30.*1018/1341;
    const double bh=v=="search-small"?1.6*282/316:v=="search-medium"?4.8*282/316:v=="search-large"?4.*1141/464*radar_scale:v=="phased-panel"?2.4*512/344*radar_scale:v=="phased-medium"?10.*610/1352*radar_scale:v=="phased-large"?8.75*1369/595*radar_scale:v=="comm-small"?1.6*114/308:v=="comm-medium"?2.4:30.*1032/1341;
    const double w=number(d,"width",bw),h=number(d,"height",bh);if(!is_radar_definition(d)||!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||w>200||h>200)throw std::invalid_argument("Invalid reference radar geometry");const auto key=std::make_tuple(v,w,h);
    static std::map<std::tuple<std::string,double,double>,RadarGeometry> cache;static std::mutex mutex;std::lock_guard<std::mutex> lock(mutex);auto found=cache.find(key);if(found!=cache.end())return found->second;if(cache.size()>=64)throw std::runtime_error("Reference radar descriptor budget exhausted");
    auto g=(v=="search-small"||v=="search-medium")?search_small(w,h,v):v=="search-large"?search_large(w,h):v=="phased-panel"?phased_panel(w,h):v=="phased-medium"?phased_medium(w,h):v=="phased-large"?phased_large(w,h):v=="comm-small"?comm_small(w,h):v=="comm-medium"?comm_medium(w,h):comm_large(w,h);return cache.emplace(key,std::move(g)).first->second;
}
std::vector<std::vector<Vec2d>> radar_collision_geometry(const Json& d){return radar_geometry(d).collision;}
double radar_top_mount_width(const Json& d){return radar_geometry(d).top_mount_width;}
Vec2d radar_mount_point(const Json&){return {};}
double radar_antenna_rod_length(const Json& d){const auto& g=radar_geometry(d);if(g.variant!="comm-large"||g.round_bodies.empty())return 0.;const auto& profile=g.round_bodies.front().profile;return profile.size()<2?0.:profile.back().x-profile.front().x;}
}
