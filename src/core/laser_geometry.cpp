#include <tuple>
#include "laser_geometry.hpp"
#include <mutex>
#include <sstream>
#include <stdexcept>
namespace moonflight {
namespace {
using L=LaserLayer;using M=LaserMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
std::vector<Vec2d> convex_hull(std::vector<Vec2d> p){if(p.size()<4)return p;std::sort(p.begin(),p.end(),[](Vec2d a,Vec2d b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});std::vector<Vec2d> h;for(auto q:p){while(h.size()>1&&cross(h.back()-h[h.size()-2],q-h.back())<=1e-12)h.pop_back();h.push_back(q);}size_t lower=h.size();for(size_t i=p.size()-1;i-- >0;){auto q=p[i];while(h.size()>lower&&cross(h.back()-h[h.size()-2],q-h.back())<=1e-12)h.pop_back();h.push_back(q);}h.pop_back();return h;}
struct Builder {
    LaserGeometry g;double cx,plane,sx,sy;L layer=L::BaseRear;
    Builder(std::string v,double w,double h,double rw,double rh,double x,double y):cx(x),plane(y),sx(w/rw),sy(h/rh){g.variant=std::move(v);}
    Vec2d at(Vec2d p)const{return {(p.x-cx)*sx,(plane-p.y)*sy};}
    double radius(double r)const{return r*std::min(sx,sy);}
    void poly(std::vector<Vec2d> p,M m=M::WhitePaint,double nx=0,double ny=0,double nz=1,bool detail=false){std::vector<Vec2d> clean;for(auto q:p)if(clean.empty()||(q-clean.back()).length()>1e-8)clean.push_back(q);if(clean.size()>2&&(clean.front()-clean.back()).length()<1e-8)clean.pop_back();p=std::move(clean);for(auto& q:p)q=at(q);g.draw_order.push_back({0,g.patches.size()});g.patches.push_back({layer,std::move(p),m,nx,-ny,nz,detail});}
    void rect(double x,double y,double w,double h,M m=M::WhitePaint,double bevel=2.5){
        if(w<=0||h<=0)return;bevel=std::min({bevel,w*.2,h*.2});poly({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},m);
        if(bevel>0){poly({{x,y},{x+w,y},{x+w-bevel,y+bevel},{x+bevel,y+bevel}},m,0,-.65,.76);poly({{x,y},{x+bevel,y+bevel},{x+bevel,y+h-bevel},{x,y+h}},m,-.55,0,.84);poly({{x,y+h},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+bevel,y+h-bevel}},M::GrayPaint,0,.58,.81);poly({{x+w,y},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+w-bevel,y+bevel}},M::GrayPaint,.55,0,.84);}
    }
    void path(std::vector<Vec2d> p,double r,M m=M::WhitePaint,bool detail=false){for(auto& q:p)q=at(q);g.draw_order.push_back({1,g.tubes.size()});g.tubes.push_back({layer,std::move(p),radius(r),m,detail});}
    void disc(Vec2d c,double r,M m=M::WhitePaint,double inner=0,bool detail=false,double curve=.3){g.draw_order.push_back({2,g.discs.size()});g.discs.push_back({layer,at(c),radius(r),radius(inner),m,detail,curve});}
    void screw(double x,double y,double r=3){g.draw_order.push_back({3,g.fasteners.size()});g.fasteners.push_back({layer,at({x,y}),radius(r)});}
    void screws(std::initializer_list<Vec2d> points,double r=3){for(auto p:points)screw(p.x,p.y,r);}
    void bolt_ring(Vec2d c,double r,int count,double size=3){for(int i=0;i<count;++i){double a=2*PI*i/count;screw(c.x+r*std::cos(a),c.y+r*std::sin(a),size);}}
    void hatch(double x,double y,double w,double h,double handle=0){rect(x,y,w,h,M::GrayPaint,2);rect(x+2,y+2,w-4,h-4,M::WhitePaint,2);screws({{x+7,y+7},{x+w-7,y+7},{x+7,y+h-7},{x+w-7,y+h-7}},2.2);if(handle>0)path({{x+w*.72,y+h*.4},{x+w*.72,y+h*.4+handle}},2,M::Metal,true);}
    void rounded(double x,double y,double w,double h,double r,M material=M::WhitePaint){std::vector<Vec2d> p;for(int corner=0;corner<4;++corner){Vec2d c{corner==0||corner==3?x+r:x+w-r,corner<2?y+r:y+h-r};double start=(-PI+corner*PI/2);for(int i=0;i<=6;++i){double a=start+i*PI/12;p.push_back(c+Vec2d{std::cos(a),std::sin(a)}*r);}}poly(std::move(p),material);}
    void round(Vec2d origin,double angle,std::vector<Vec2d> profile,M material=M::WhitePaint){for(auto& p:profile)p={p.x*sx,p.y*sy};g.draw_order.push_back({4,g.round_bodies.size()});g.round_bodies.push_back({layer,at(origin),angle,std::move(profile),material});}
    void ring(std::vector<Vec2d> p,std::vector<std::vector<Vec2d>>& dest){for(auto& q:p)q=at(q);dest.push_back(std::move(p));}
    void fixed(std::initializer_list<Vec2d> p){ring(p,g.fixed_collision);}
    void moving(std::initializer_list<Vec2d> p){ring(p,g.moving_collision);}
    void sphere_collision(Vec2d center,double r){std::vector<Vec2d> p;for(int i=0;i<16;++i){double a=(i+.5)*PI/8;p.push_back(center+Vec2d{std::cos(a),std::sin(a)}*(r/std::cos(PI/16)));}ring(std::move(p),g.moving_collision);}
    std::vector<Vec2d> cap(Vec2d c,double r,double chord)const{std::vector<Vec2d> p;double a=std::asin(std::clamp((chord-c.y)/r,-.999,.999));for(int i=0;i<=48;++i){double t=PI-a+(PI+2*a)*i/48;p.push_back(c+Vec2d{std::cos(t),std::sin(t)}*r);}return p;}
    void arc(Vec2d c,double r,double a,double b,double thickness,M m,bool detail=false){std::vector<Vec2d> p;for(int i=0;i<=40;++i){double t=(a+(b-a)*i/40)*PI/180;p.push_back(c+Vec2d{std::cos(t),std::sin(t)}*r);}path(std::move(p),thickness,m,detail);}
    void sphere_cap(Vec2d c,double r,double chord){
        // The dark interior replaces only the optical cap, leaving an opaque
        // spherical shell elsewhere. Glass is an independent source-over mesh.
        layer=L::Head;poly(cap(c,r-1,chord),M::Black);const double half=std::sqrt(r*r-(chord-c.y)*(chord-c.y));
        poly({{c.x-half*.77,chord},{c.x-half*.42,chord-62},{c.x+half*.42,chord-62},{c.x+half*.77,chord}},M::Metal,0,-.35,.94);
        round({c.x-1,chord+12},PI/2,{{0,half*.30},{42,half*.30},{59,half*.49},{71,half*.50}},M::Black);
        round({c.x-1,chord-50},PI/2,{{0,half*.47},{10,half*.47},{14,half*.40}},M::Optics);
        path({{c.x-half*.68,chord},{c.x-half*.47,chord-50},{c.x+half*.47,chord-50},{c.x+half*.68,chord}},3,M::Gold,true);
        layer=L::Glass;poly(cap(c,r,chord),M::Glass);g.patches.back().sphere_center=at(c);g.patches.back().sphere_radius=radius(r);
        const double aa=std::asin((chord-c.y)/r)*180/PI;arc(c,r,180-aa,360+aa,2.3,M::Optics);arc(c,r-4,225,270,2.5,M::Highlight);arc(c,r-12,274,311,4.2,M::Highlight);arc(c,r-23,279,308,1.4,M::Highlight,true);
        // Thin edge coating is translucent rather than an opaque white plate.
        path({{c.x-half,chord},{c.x+half,chord}},1.6,M::Optics);
    }
    LaserGeometry finish(Vec2d pivot,Vec2d muzzle,double lo,double hi,double aperture,double mount_half,double pre_angle=0){
        g.pivot=at(pivot);g.muzzle=at(muzzle);g.aperture_radius=aperture;g.mount_half_width=mount_half*sx;g.min_angle=lo*PI/180;g.max_angle=hi*PI/180;
        auto point=[&](Vec2d p){return g.pivot+rotate(p-g.pivot,pre_angle);};
        if(pre_angle!=0){for(auto& p:g.patches)if(p.layer==L::Head||p.layer==L::Glass){for(auto& q:p.points)q=point(q);p.sphere_center=point(p.sphere_center);Vec2d n=rotate({p.nx,p.ny},pre_angle);p.nx=n.x;p.ny=n.y;}for(auto& p:g.tubes)if(p.layer==L::Head||p.layer==L::Glass)for(auto& q:p.points)q=point(q);for(auto& p:g.discs)if(p.layer==L::Head||p.layer==L::Glass)p.center=point(p.center);for(auto& p:g.fasteners)if(p.layer==L::Head||p.layer==L::Glass)p.center=point(p.center);for(auto& p:g.round_bodies)if(p.layer==L::Head||p.layer==L::Glass){p.origin=point(p.origin);p.angle+=pre_angle;}for(auto& ring:g.moving_collision)for(auto& q:ring)q=point(q);g.muzzle=point(g.muzzle);}
        bool first=true;auto add=[&](Vec2d p){if(first){g.bounds_min=g.bounds_max=p;first=false;}else{g.bounds_min.x=std::min(g.bounds_min.x,p.x);g.bounds_min.y=std::min(g.bounds_min.y,p.y);g.bounds_max.x=std::max(g.bounds_max.x,p.x);g.bounds_max.y=std::max(g.bounds_max.y,p.y);}};
        for(const auto& p:g.patches)for(auto q:p.points)add(q);for(const auto& p:g.tubes)for(auto q:p.points){add(q+Vec2d{p.radius,p.radius});add(q-Vec2d{p.radius,p.radius});}for(const auto& p:g.discs){add(p.center+Vec2d{p.radius,p.radius});add(p.center-Vec2d{p.radius,p.radius});}for(const auto& p:g.round_bodies)for(auto q:p.profile){add(p.origin+rotate(q,p.angle));add(p.origin+rotate({q.x,-q.y},p.angle));}return std::move(g);
    }
};
LaserGeometry make_sphere_small(double w,double h){
    Builder b{"sphere-small",w,h,772,788,837,1271};
    b.rect(451,1232,772,39,M::WhitePaint,4);b.poly({{493,1145},{1179,1145},{1223,1232},{451,1232}},M::WhitePaint);b.rect(493,1138,686,13,M::GrayPaint,1.2);
    b.layer=L::Head;b.disc({836,819},338,M::WhitePaint,0,false,.92);b.arc({836,819},336,0,360,1.3,M::Metal,true);b.sphere_cap({836,819},337,590);
    b.layer=L::BaseFront;
    std::vector<Vec2d> yoke{{493,1145},{495,1064},{546,990},{571,935},{589,861},{589,819}};for(int i=0;i<=32;++i){double a=PI+PI*i/32;yoke.push_back({836+247*std::cos(a),819+247*std::sin(a)});}for(auto q:std::vector<Vec2d>{{1084,861},{1099,935},{1130,998},{1178,1064},{1179,1145}})yoke.push_back(q);b.poly(std::move(yoke));
    b.disc({836,819},248,M::WhitePaint,0,false,.65);b.disc({836,819},203,M::RedMark,192,false,.40);b.disc({836,819},61,M::RedMark,0,false,.42);
    b.path({{500,1142},{1171,1142}},1.2,M::Metal,true);b.screws({{514,1161},{1156,1161},{472,1245},{1201,1245}},2.5);
    b.fixed({{451,1232},{493,1145},{1179,1145},{1223,1232},{1223,1271},{451,1271}});b.fixed({{493,1145},{493,821},{543,665},{595,590},{1075,590},{1147,697},{1179,820},{1179,1145}});b.sphere_collision({836,819},338);
    return b.finish({836,819},{836,482},0,180,.09,386,-PI/2);
}
LaserGeometry make_sphere_large(double w,double h){
    Builder b{"sphere-large",w,h,1179,1263,810,1470};
    b.poly({{327,1115},{1295,1115},{1399,1420},{1399,1469},{220,1469},{220,1420}},M::WhitePaint);b.rect(220,1420,1179,49,M::WhitePaint,3);b.poly({{292,1216},{1333,1216},{1348,1257},{277,1257}},M::Metal,0,.25,.97);
    b.layer=L::Head;b.disc({810,704},490,M::WhitePaint,0,false,.94);b.path({{320,699},{1300,699}},2.7,M::Metal);b.path({{320,704},{1300,704}},1.2,M::GrayPaint,true);b.sphere_cap({810,704},489,429);
    b.layer=L::BaseFront;std::vector<Vec2d> yoke{{311,1115},{415,991},{492,882},{533,775},{548,704}};for(int i=0;i<=36;++i){double a=PI+PI*i/36;yoke.push_back({810+262*std::cos(a),704+262*std::sin(a)});}for(auto q:std::vector<Vec2d>{{1084,775},{1123,882},{1200,991},{1307,1115}})yoke.push_back(q);b.poly(std::move(yoke));
    b.poly({{311,1115},{415,991},{492,882},{533,775},{548,704},{555,751},{513,897},{443,1007},{352,1115}},M::GrayPaint,-.24,0,.97);b.poly({{1072,704},{1084,775},{1123,882},{1200,991},{1307,1115},{1261,1115},{1177,1007},{1103,897},{1059,804}},M::GrayPaint,.25,0,.97);
    b.disc({804,706},126,M::Metal,0,false,.70);b.disc({804,706},112,M::GrayPaint,0,false,.77);b.disc({804,706},80,M::Black);b.disc({804,706},65,M::WhitePaint,0,false,.72);b.bolt_ring({804,706},116,12,3.1);
    b.path({{321,1113},{1298,1113}},1.2,M::Metal,true);b.screws({{355,1130},{1264,1130},{259,1438},{1363,1438}},3);
    b.fixed({{220,1420},{327,1115},{1295,1115},{1399,1420},{1399,1469},{220,1469}});b.fixed({{311,1115},{539,729},{637,603},{881,581},{1059,700},{1307,1115}});b.sphere_collision({810,704},490);
    return b.finish({810,704},{810,215},0,180,.225,589.5,-PI/2);
}
LaserGeometry make_side_small(double w,double h){
    Builder b{"side-small",w,h,1168,932,654,1326};
    b.rect(382,1244,544,82,M::WhitePaint,4);b.poly({{407,1170},{900,1170},{926,1244},{382,1244}},M::WhitePaint);b.rect(405,1168,495,14,M::GrayPaint,2);
    b.poly({{410,1168},{410,918},{425,869},{470,841},{814,841},{870,864},{899,918},{899,1168}},M::WhitePaint);
    b.layer=L::Head;
    // Both service loops belong to the elevation cradle in the extreme views.
    b.path({{414,560},{350,559},{319,589},{304,638},{302,760},{289,811},{245,834},{188,847},{157,875},{174,911},{235,939}},14,M::Metal);
    for(int i=0;i<54;++i){double t=double(i)/53;Vec2d p;if(t<.49){double q=t/.49;p={303+20*std::cos(q*PI),590+224*q};}else{double q=(t-.49)/.51;p={295-140*std::sin(q*PI*.85),818+122*q};}b.path({p+Vec2d{-8,-3},p+Vec2d{8,3}},1,M::GrayPaint,true);}
    b.path({{571,560},{549,585},{543,672},{529,777},{491,869},{435,946},{358,1004},{287,1026},{255,1019},{245,990},{247,947}},5.5,M::Black);
    b.round({236,941},0,{{0,51},{13,60},{174,60},{188,49}},M::WhitePaint);b.round({252,941},0,{{0,63},{13,63},{18,59}},M::Metal);
    b.poly({{449,630},{756,630},{756,843},{449,843}},M::GrayPaint);b.rect(450,634,17,210);b.rect(733,634,20,210);
    for(double x:{478.,550.,649.,720.})b.rect(x,686,12,157,M::WhitePaint,1.8);b.round({451,562},0,{{0,150},{13,160},{852,160}},M::WhitePaint);
    for(double x:{451.,734.,1007.})b.round({x,562},0,{{0,162},{15,162},{20,160}},M::WhitePaint);
    b.rect(828,411,100,57,M::WhitePaint,3);b.path({{836,420},{919,420}},1.5,M::Metal,true);b.hatch(548,529,99,69);b.path({{570,558},{552,565},{544,595}},5,M::Black);
    b.round({754,778},0,{{0,45},{164,45},{178,34}},M::WhitePaint);b.rect(760,736,163,81,M::WhitePaint,2);b.screws({{771,750},{910,750},{771,805},{910,805}},2.5);
    b.path({{1302,411},{1302,712}},2,M::Metal);b.path({{1304,449},{1304,673}},3,M::Optics);b.screws({{462,425},{461,697},{746,425},{746,697},{1016,425},{1016,697}},2.4);
    b.layer=L::BaseFront;b.poly({{408,1169},{408,919},{417,881},{443,853},{480,841},{818,841},{858,856},{888,888},{899,927},{899,1169}},M::WhitePaint);
    b.disc({603,1013},135,M::GrayPaint);b.disc({603,1013},124,M::Metal,0,false,.67);b.disc({603,1013},114,M::WhitePaint,0,false,.73);b.disc({603,1013},101,M::GrayPaint,96);b.disc({603,1013},51,M::WhitePaint,0,false,.60);b.bolt_ring({603,1013},128,16,2.4);
    b.path({{420,1158},{888,1158}},1.4,M::Metal,true);b.screws({{426,1221},{884,1221},{401,1280},{906,1280}},2.5);
    b.fixed({{382,1244},{407,1170},{900,1170},{926,1244},{926,1326},{382,1326}});b.fixed({{408,1169},{408,919},{443,853},{480,841},{818,841},{888,888},{899,927},{899,1169}});
    b.moving({{451,402},{1304,402},{1304,723},{451,723}});b.moving({{449,630},{756,630},{756,843},{449,843}});b.moving({{236,881},{423,881},{423,1001},{236,1001}});b.moving({{754,733},{931,733},{931,823},{754,823}});
    return b.finish({603,1013},{1305,562},-10,32,.125,272);
}
LaserGeometry make_side_medium(double w,double h){
    Builder b{"side-medium",w,h,1041,1262,746,1600};
    b.rect(225,1232,1041,368,M::WhitePaint,5);b.rect(245,1179,1002,44,M::WhitePaint,2);b.rect(247,1224,998,7,M::Black,.6);b.rect(462,1070,608,109,M::WhitePaint,3);
    b.poly({{338,594},{378,564},{918,564},{935,988},{1037,1051},{1037,1178},{462,1178},{402,998},{378,964},{378,879},{338,849}},M::GrayPaint,-.19,0,.98);
    b.layer=L::Head;b.round({378,687},0,{{0,183},{50,183},{93,182},{782,182}},M::WhitePaint);b.round({1037,687},0,{{0,180},{20,184},{127,184}},M::WhitePaint);
    b.poly({{392,499},{392,410},{509,356},{709,356},{833,339},{1066,339},{1066,499}},M::WhitePaint);b.poly({{709,356},{833,339},{833,499},{709,499}},M::GrayPaint,0,-.2,.98);b.poly({{840,339},{1066,339},{1066,365},{913,365},{881,341},{840,341}},M::WhitePaint,0,-.35,.94);
    b.path({{834,339},{834,499}},1.7,M::Black);b.path({{714,365},{826,347},{826,491},{714,491}},1.2,M::GrayPaint,true);
    for(double x=642;x<=1030;x+=29)b.rect(x,505,4,364,M::WhitePaint,.5);
    b.path({{1044,559},{1159,559}},1.3,M::GrayPaint);b.path({{1045,690},{1159,690}},1.4,M::GrayPaint);b.path({{1045,813},{1159,813}},1.4,M::GrayPaint);
    b.round({912,909},0,{{0,34},{133,34},{143,25},{195,25}},M::WhitePaint);b.round({1107,909},0,{{0,24},{15,24},{25,15},{31,12}},M::Metal);b.path({{1138,899},{1138,919}},3,M::Optics);
    b.path({{918,943},{918,967},{938,967},{938,942}},3,M::Metal);b.path({{1165,534},{1165,838}},2.4,M::Optics);
    b.hatch(471,441,92,28);b.path({{478,445},{558,445}},3,M::Metal);b.path({{568,340},{653,340}},3,M::Metal);b.rect(574,346,78,7,M::WhitePaint,1);
    b.screws({{659,548},{779,548},{954,548},{1058,548},{954,674},{1058,674},{954,800},{1058,800},{641,520},{641,853}},3.2);
    b.layer=L::BaseFront;b.poly({{402,998},{402,656},{411,605},{434,576},{462,560},{779,560},{811,579},{904,652},{920,652},{920,998},{907,1008},{907,1179},{462,1179},{462,1079}},M::WhitePaint);
    b.rounded(609,644,225,459,50,M::GrayPaint);b.rounded(612,646,219,446,48,M::WhitePaint);
    b.path({{505,638},{505,923}},5,M::Metal);b.path({{500,647},{500,914}},2.8,M::WhitePaint);b.path({{643,833},{643,915}},4,M::Metal);
    for(double y:{715.,864.,1004.}){b.rect(832,y,18,27,M::WhitePaint,2);b.screws({{838,y+7},{844,y+20}},1.6);}
    b.path({{908,1087},{950,1087},{950,1127},{1034,1127}},3,M::Black);b.path({{908,1092},{945,1092},{945,1132},{1034,1132}},2,M::WhitePaint);
    b.path({{523,557},{523,542},{790,542},{790,558}},3,M::Metal,true);b.path({{387,667},{387,939}},2.3,M::Metal,true);b.screws({{505,638},{505,919},{642,834},{643,914}},2.5);
    b.fixed({{225,1232},{1266,1232},{1266,1600},{225,1600}});b.fixed({{245,1179},{1247,1179},{1247,1223},{245,1223}});b.fixed({{402,656},{434,576},{462,560},{779,560},{920,652},{920,998},{1070,1074},{1070,1179},{462,1179},{402,998}});
    b.moving({{392,499},{392,410},{509,356},{709,356},{833,339},{1066,339},{1066,499}});b.moving({{378,505},{1166,505},{1166,869},{378,869}});b.moving({{913,875},{1107,875},{1139,892},{1139,927},{1107,943},{913,943}});
    auto g=b.finish({651,731},{1167,687},0,33,.24,520.5);g.has_ir_optics=true;g.ir_optical_center=b.at({1140,909});return g;
}
LaserGeometry make_side_large(double w,double h){
    Builder b{"side-large",w,h,1292,917,677,1307};
    b.rect(178,1131,997,176,M::WhitePaint,4);b.rect(181,1117,990,14,M::Metal,1.5);b.rect(245,1102,862,15,M::GrayPaint,1.5);
    b.poly({{377,1102},{377,863},{453,774},{896,774},{974,861},{974,1102}},M::WhitePaint);b.rect(397,1089,540,13,M::GrayPaint,2);
    b.layer=L::Head;b.round({397,673},0,{{0,253},{16,259},{482,259},{500,249},{681,231},{1067,221},{1073,221}},M::WhitePaint);
    b.poly({{366,526},{397,499},{397,845},{366,818}},M::WhitePaint);b.round({895,673},0,{{0,249},{10,249},{15,231},{185,231},{189,221},{333,221}},M::WhitePaint);
    b.round({1226,673},0,{{0,221},{10,229},{46,229},{56,221},{242,221}},M::WhitePaint);
    b.path({{1469,455},{1469,890}},2.4,M::Metal);b.path({{1470,513},{1470,833}},3.2,M::Optics);
    for(double x:{447.,676.}){b.rect(x,396,167,21,M::WhitePaint,2);b.path({{x+5,412},{x+162,412}},1,M::Metal,true);for(double xx=x+11;xx<x+160;xx+=28)b.screw(xx,414,1.8);}
    for(double x:{422.,642.,873.})b.path({{x,418},{x,391}},3,M::Metal);for(double y:{577.,645.,706.,774.})b.path({{338,y},{367,y}},2.4,M::Metal);
    for(double x:{1165.,1362.})for(double y:{468.,516.,588.,677.,758.,828.,878.})b.screw(x,y,4.2);for(double y=436;y<892;y+=35)b.screw(904,y,2.2);
    b.path({{1256,474},{1256,544}},2.5,M::Metal);b.path({{1252,483},{1252,541}},2.2,M::GrayPaint,true);
    b.layer=L::BaseFront;b.poly({{454,1102},{454,631},{478,600},{516,506},{559,482},{790,482},{831,505},{876,600},{896,629},{896,1102}},M::WhitePaint);
    b.poly({{454,1102},{454,631},{478,600},{484,1102}},M::GrayPaint,-.27,0,.96);b.poly({{876,600},{896,629},{896,1102},{875,1102}},M::GrayPaint,.22,0,.97);
    b.disc({664,674},161,M::GrayPaint,0,false,.72);b.disc({664,674},151,M::Metal,0,false,.66);b.disc({664,674},142,M::WhitePaint,0,false,.90);b.disc({664,674},103,M::WhitePaint,0,false,.55);b.bolt_ring({664,674},153,32,3.8);
    b.poly({{474,544},{514,503},{537,513},{494,576}},M::GrayPaint);b.poly({{800,516},{817,507},{866,571},{852,596}},M::GrayPaint);
    b.path({{493,572},{530,534},{538,536},{526,572},{500,625},{493,630},{493,610},{505,576}},3,M::Metal);b.path({{808,535},{842,574},{850,596},{846,624},{838,623},{804,575},{802,550}},3,M::Metal);
    b.poly({{477,832},{510,796},{550,796},{593,834},{593,869},{559,913},{518,913},{478,876}},M::GrayPaint);b.poly({{481,832},{514,801},{549,801},{588,835},{588,868},{555,908},{520,908},{482,874}},M::WhitePaint);
    b.rounded(754,795,120,118,25,M::GrayPaint);b.rounded(757,798,114,112,23,M::WhitePaint);
    for(Vec2d c:std::vector<Vec2d>{{535,854},{815,854}})for(int i=0;i<14;++i){double a=2*PI*i/14;b.screw(c.x+48*std::cos(a),c.y+48*std::sin(a),2.2);}
    for(double x:{503.,629.,752.}){b.rounded(x,919,106,145,20,M::GrayPaint);b.rounded(x+2,921,102,140,18,M::WhitePaint);b.path({{x+94,944},{x+91,989}},2,M::Metal);b.path({{x+94,1010},{x+91,1051}},2,M::Metal);}
    for(double y:{657.,790.,920.}){b.path({{452,y},{433,y},{428,y+8},{428,y+67},{438,y+77},{452,y+77}},3,M::WhitePaint);b.path({{898,y},{915,y},{921,y+8},{921,y+67},{912,y+77},{898,y+77}},3,M::WhitePaint);}
    b.path({{462,1097},{878,1097}},1.1,M::Metal,true);b.screws({{583,458},{777,458},{522,510},{822,510},{486,1085},{865,1085}},2.5);
    b.fixed({{178,1131},{1175,1131},{1175,1307},{178,1307}});b.fixed({{245,1102},{1107,1102},{1107,1131},{245,1131}});b.fixed({{377,1102},{377,863},{453,774},{454,631},{516,506},{559,482},{790,482},{876,600},{974,861},{974,1102}});
    b.moving({{397,417},{894,417},{1083,442},{1470,452},{1470,893},{1083,904},{397,932}});b.moving({{366,526},{397,499},{397,845},{366,818}});
    return b.finish({664,674},{1472,673},-13,35,.40,498.5);
}
std::string variant_of(const Json& d){auto v=text(d,"laserVariant");if(!v.empty())return v;const auto id=text(d,"typeId",text(d,"id"));if(id=="laser-sphere-small")return "sphere-small";if(id=="laser-sphere-large")return "sphere-large";if(id=="laser-side")return "side-small";if(id=="laser-side-medium")return "side-medium";if(id=="laser-side-large")return "side-large";return {};}
}
bool is_laser_definition(const Json& d){const auto v=variant_of(d);return v=="sphere-small"||v=="sphere-large"||v=="side-small"||v=="side-medium"||v=="side-large";}
const LaserGeometry& laser_geometry(const Json& d){
    const auto v=variant_of(d);
    const double reference_w=v=="sphere-small"?1.30:v=="sphere-large"?2.50:v=="side-small"?2.10:v=="side-medium"?2.80:4.00;
    const double reference_h=v=="sphere-small"?1.33:v=="sphere-large"?2.68:v=="side-small"?1.68:v=="side-medium"?3.39:2.84;
    // The common reduction is anchored to the actual neutral Phalanx visible
    // length. The latest user override gives the small side laser its own
    // 0.5 reduction from delivered dev33, without compounding both factors.
    constexpr double equipment_scale=3./4.0264615384615388;
    const double design_scale=v=="side-small"?3.5*.5:(v=="side-medium"?2.1:v=="side-large"?2.5:3.5)*equipment_scale;
    const double w=number(d,"width",reference_w*design_scale),h=number(d,"height",reference_h*design_scale);
    if(!is_laser_definition(d)||!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||w>200||h>200)throw std::invalid_argument("Invalid reference laser or dimensions");const auto key=std::make_tuple(v,w,h);static std::map<std::tuple<std::string,double,double>,LaserGeometry> cache;static std::mutex mutex;std::lock_guard<std::mutex> lock(mutex);auto found=cache.find(key);if(found!=cache.end())return found->second;if(cache.size()>=64)throw std::runtime_error("Laser descriptor budget exhausted");auto g=v=="sphere-small"?make_sphere_small(w,h):v=="sphere-large"?make_sphere_large(w,h):v=="side-small"?make_side_small(w,h):v=="side-medium"?make_side_medium(w,h):make_side_large(w,h);
    // The five authored clear pupils are metre values at the dev31 reference
    // size. Keep the optical outlet cue in the same physical scale as its
    // housing, joint, glass and collision bodies. The immutable cache already
    // keys both dimensions; no independently mutable aperture state is added.
    g.aperture_radius*=std::min(w/reference_w,h/reference_h);
    for(auto& r:g.fixed_collision)r=convex_hull(std::move(r));for(auto& r:g.moving_collision)r=convex_hull(std::move(r));return cache.emplace(key,std::move(g)).first->second;
}
double laser_clamp_aim(const Json& d,double aim){const auto& g=laser_geometry(d);double lo=number(d,"gimbalMinDeg",g.min_angle*180/PI)*PI/180,hi=number(d,"gimbalMaxDeg",g.max_angle*180/PI)*PI/180;if(lo>hi)std::swap(lo,hi);return std::clamp(std::isfinite(aim)?aim:0.,lo,hi);}
Vec2d laser_mount_point(const Json&){return {};}
Vec2d laser_pivot(const Json& d){return laser_geometry(d).pivot;}
Vec2d laser_layer_point(const Json& d,LaserLayer layer,Vec2d p,double aim){if(layer==L::Head||layer==L::Glass){const auto& g=laser_geometry(d);return g.pivot+rotate(p-g.pivot,laser_clamp_aim(d,aim));}return p;}
Vec2d laser_muzzle(const Json& d,double aim){return laser_layer_point(d,L::Head,laser_geometry(d).muzzle,aim);}
Vec2d laser_outlet(const Json& d,double aim){return laser_muzzle(d,aim);}
double laser_aperture_radius(const Json& d){return laser_geometry(d).aperture_radius;}
Vec2d laser_ir_optical_center(const Json& d,double aim){const auto& g=laser_geometry(d);return g.has_ir_optics?laser_layer_point(d,L::Head,g.ir_optical_center,aim):laser_muzzle(d,aim);}
std::vector<std::vector<Vec2d>> laser_collision_geometry(const Json& d,double aim){const auto& g=laser_geometry(d);auto out=g.fixed_collision;for(auto r:g.moving_collision){for(auto& p:r)p=laser_layer_point(d,L::Head,p,aim);out.push_back(std::move(r));}return out;}
}
