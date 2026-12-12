#include <tuple>
#include "ciws_geometry.hpp"
#include <mutex>
#include <sstream>
#include <stdexcept>
namespace moonflight {
namespace {
using L=CiwsLayer;using M=CiwsMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Builder {
    CiwsGeometry g;double cx,plane,sx,sy;L layer=L::BaseRear;
    Builder(std::string variant,double width,double height,double reference_width,double reference_height,double center_x,double mount_y):cx(center_x),plane(mount_y),sx(width/reference_width),sy(height/reference_height){g.variant=std::move(variant);}
    Vec2d at(Vec2d p)const{return {(cx-p.x)*sx,(plane-p.y)*sy};}
    double radius(double r)const{return r*std::min(sx,sy);}
    void poly(std::vector<Vec2d> p,M m=M::WhitePaint,double nx=0,double ny=0,double nz=1,bool detail=false){for(auto& q:p)q=at(q);g.draw_order.push_back({0,g.patches.size()});g.patches.push_back({layer,std::move(p),m,-nx,-ny,nz,detail});}
    void rect(double x,double y,double w,double h,M m=M::WhitePaint,double bevel=2.5){
        if(w<=0||h<=0)return;bevel=std::min({bevel,w*.2,h*.2});poly({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},m);
        if(bevel>0){poly({{x,y},{x+w,y},{x+w-bevel,y+bevel},{x+bevel,y+bevel}},m,0,.65,.76);poly({{x,y},{x+bevel,y+bevel},{x+bevel,y+h-bevel},{x,y+h}},m,-.55,0,.84);poly({{x,y+h},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+bevel,y+h-bevel}},M::GrayPaint,0,-.58,.81);poly({{x+w,y},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+w-bevel,y+bevel}},M::GrayPaint,.55,0,.84);}
    }
    void path(std::vector<Vec2d> p,double r,M m=M::WhitePaint,bool detail=false){for(auto& q:p)q=at(q);g.draw_order.push_back({1,g.tubes.size()});g.tubes.push_back({layer,std::move(p),radius(r),m,detail});}
    void disc(Vec2d c,double r,M m=M::WhitePaint,double inner=0,bool detail=false,double curvature=.30){g.draw_order.push_back({2,g.discs.size()});g.discs.push_back({layer,at(c),radius(r),radius(inner),m,detail,curvature});}
    void screw(double x,double y,double r=3){g.draw_order.push_back({3,g.fasteners.size()});g.fasteners.push_back({layer,at({x,y}),radius(r)});}
    void screws(std::initializer_list<Vec2d> p,double r=3){for(auto q:p)screw(q.x,q.y,r);}
    void bolt_ring(Vec2d c,double r,int count,double size=3){for(int i=0;i<count;++i){double a=2*PI*i/count;screw(c.x+r*std::cos(a),c.y+r*std::sin(a),size);}}
    void hatch(double x,double y,double w,double h,double handle=0){rect(x,y,w,h,M::GrayPaint,2);rect(x+3,y+3,w-6,h-6,M::WhitePaint,2);screws({{x+8,y+8},{x+w-8,y+8},{x+8,y+h-8},{x+w-8,y+h-8}},2.5);if(handle>0)path({{x+w*.6-handle/2,y+h*.55},{x+w*.6+handle/2,y+h*.55}},2,M::Steel,true);}
    void round(Vec2d origin,double angle,std::vector<Vec2d> profile,M m=M::WhitePaint){for(auto& q:profile)q={q.x*sy,q.y*sx};g.draw_order.push_back({4,g.round_bodies.size()});g.round_bodies.push_back({layer,at(origin),angle,std::move(profile),m});}
    void ring(std::vector<Vec2d> p,std::vector<std::vector<Vec2d>>& dest){for(auto& q:p)q=at(q);dest.push_back(std::move(p));}
    void fixed(std::initializer_list<Vec2d> p){ring(p,g.fixed_collision);}
    void moving(std::initializer_list<Vec2d> p){ring(p,g.moving_collision);}
    void barrel(Vec2d a,Vec2d b,double r,int count=1,double separation=10){
        const auto d=b-a;const double len=d.length();const Vec2d n{-d.y/len,d.x/len};
        for(int i=0;i<count;++i){double offset=(i-(count-1)/2.)*separation;auto p=a+n*offset,q=b+n*offset;path({p,q},r,M::Gunmetal);path({p+(q-p)*.02,q-(q-p)*.02},r*.16,M::Steel,true);}
    }
    void magazine(double x,double y,double w,double h){
        layer=L::Magazine;rect(x,y,w,h,M::WhitePaint,3.5);g.magazine_center=at({x+w/2,y+h/2});g.magazine_top=at({x,y}).y;g.magazine_width=w*sx;g.magazine_height=h*sy;ring({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},g.magazine_collision);
        // Reference boxes are plain coated metal, without invented LEDs or a
        // sampled repeating texture. The small edge seams remain vector detail.
        path({{x+3,y+3},{x+w-3,y+3}},1.1,M::Steel,true);layer=L::BaseRear;
    }
    void mount(double x,double y,double w,double h){
        // Bottom of the real flange meets the mount plane. The central feed
        // neck is narrower so an armor hood can retain a real shoulder seat.
        rect(x,y,w,h,M::GrayPaint,2);rect(x-8,y+h-6,w+16,6,M::Steel,1.2);g.mount_neck_width=w*.38*sx;
    }
    CiwsGeometry finish(Vec2d pivot,Vec2d muzzle,double min_deg,double max_deg){
        g.pivot=at(pivot);g.muzzle=at(muzzle);g.muzzles={g.muzzle};g.min_angle=min_deg*PI/180;g.max_angle=max_deg*PI/180;
        bool first=true;auto add=[&](Vec2d p){if(first){g.bounds_min=g.bounds_max=p;first=false;}else{g.bounds_min.x=std::min(g.bounds_min.x,p.x);g.bounds_min.y=std::min(g.bounds_min.y,p.y);g.bounds_max.x=std::max(g.bounds_max.x,p.x);g.bounds_max.y=std::max(g.bounds_max.y,p.y);}};
        for(const auto& p:g.patches)for(auto q:p.points)add(q);for(const auto& p:g.tubes)for(auto q:p.points){add(q+Vec2d{p.radius,p.radius});add(q-Vec2d{p.radius,p.radius});}for(const auto& d:g.discs){add(d.center+Vec2d{d.radius,d.radius});add(d.center-Vec2d{d.radius,d.radius});}for(const auto& r:g.round_bodies)for(auto q:r.profile){add(r.origin+rotate({q.x,q.y},r.angle));add(r.origin+rotate({q.x,-q.y},r.angle));}
        return std::move(g);
    }
};
CiwsGeometry make_1130(double w,double h){
    Builder b{"1130",w,h,1167,933,884.5,968};b.magazine(462,968,845,310);
    // Reference slewing bearing: actual trapezoid webs and open dark bays.
    b.poly({{480,957},{505,881},{1255,881},{1290,957}},M::Gunmetal);b.rect(500,865,769,15,M::Steel,2);
    for(auto q:std::vector<Vec2d>{{511,883},{581,883},{768,883},{992,883},{1207,883}}){b.poly({q,{q.x+37,q.y},{q.x+49,q.y+67},{q.x-21,q.y+67}},M::GrayPaint,-.2,.15,.97);b.poly({{q.x+7,q.y+7},{q.x+28,q.y+7},{q.x+33,q.y+57},{q.x-12,q.y+57}},M::Recess);}
    b.mount(500,960,769,8);b.g.mount_neck_width=396*.38*b.sx;b.rect(687,830,398,35,M::WhitePaint,2);
    // The central feed neck is behind the actual dark slewing bearing. A tall
    // white mount block would cover all of its webs and reflected-metal plate.
    b.rect(785,881,216,76,M::Gunmetal,2);b.rect(804,889,176,52,M::Steel,3);
    b.layer=L::BaseRear;
    b.poly({{752,355},{1008,352},{1102,362},{1185,384},{1308,406},{1308,830},{612,830},{628,724},{675,465}},M::WhitePaint);
    b.poly({{612,830},{641,830},{710,450},{752,355},{675,465}},M::GrayPaint,-.30,.07,.95);
    b.poly({{675,465},{899,352},{1008,352},{823,386},{704,454}},M::GrayPaint,0,.25,.97);
    b.rect(1030,360,75,10,M::WhitePaint);b.rect(1060,383,126,23,M::WhitePaint);b.rect(1020,345,21,12,M::WhitePaint);
    b.path({{1310,663},{1332,663},{1344,675},{1344,741},{1336,755},{1310,760}},3.2,M::Steel);
    b.rect(1308,650,7,143,M::WhitePaint);b.path({{624,686},{616,684},{610,716}},3,M::Steel);b.rect(620,671,10,36,M::WhitePaint);
    b.layer=L::Elevating;
    b.barrel({183,525},{721,525},4.3,7,9.3);for(double x:{193.,277.,455.})b.rect(x-4,486,x==455?17:10,76,M::Gunmetal,1.1);
    // Open truss is built from separate bars; its triangular gaps see through.
    b.path({{461,476},{741,428}},8.3);b.path({{461,582},{712,623}},8.3);b.path({{461,476},{461,582}},8);
    b.path({{461,532},{726,532}},8);b.path({{461,476},{598,532},{710,449}},7);b.path({{461,582},{598,532},{708,610}},7);
    b.path({{530,465},{612,508},{612,451}},7);b.path({{530,593},{611,554},{611,607}},7);b.path({{612,451},{612,607}},7);
    b.rect(715,481,143,83,M::Gunmetal,3);b.rect(760,437,160,49,M::GrayPaint,2);
    b.layer=L::BaseFront;
    b.disc({953,555},176,M::GrayPaint);b.disc({953,555},164,M::WhitePaint,0,false,.78);b.disc({953,555},173,M::WhitePaint,166,false,.44);b.disc({953,555},153,M::WhitePaint,147);b.bolt_ring({953,555},169,12,3.4);
    b.hatch(802,519,55,80);b.poly({{991,536},{1094,572},{1070,637},{968,602}},M::GrayPaint);b.poly({{993,541},{1088,575},{1065,630},{974,599}},M::WhitePaint);b.screws({{1010,552},{1071,574},{993,602},{1051,625}},3);
    b.rect(1147,410,151,398,M::WhitePaint,3);b.hatch(1144,431,124,117);b.path({{1271,471},{1271,503}},2,M::Steel,true);
    for(double y:{435.,535.,635.,735.,809.})b.screws({{1153,y},{1298,y}},2);b.path({{650,610},{638,663},{627,722}},2,M::Steel,true);
    b.fixed({{752,355},{1010,352},{1185,384},{1308,406},{1308,830},{612,830},{675,465}});b.fixed({{480,957},{505,865},{1269,865},{1290,968},{480,968}});b.fixed({{688,829},{1084,829},{1084,968},{688,968}});
    b.moving({{183,487},{462,475},{744,428},{744,622},{462,582},{183,562}});
    return b.finish({940.6,538.7},{183,525},-30,90);
}
CiwsGeometry make_phalanx(double w,double h){
    Builder b{"phalanx",w,h,1042,1469,846,1353};b.magazine(463,1353,767,247);b.mount(525,1315,643,38);b.rect(503,1345,690,8,M::Steel,1);
    b.layer=L::BaseRear;b.poly({{657,1206},{750,849},{944,849},{1038,1206},{1038,1315},{657,1315}},M::WhitePaint);
    // Visible feeder drums and linked belts follow the upper assembly in the
    // supplied extreme-pitch views. The below-deck magazine remains fixed.
    b.layer=L::Elevating;
    std::vector<Vec2d> radome{{0,190},{470,190},{570,190}};for(int i=1;i<=14;++i){double a=PI*.5*i/14;radome.push_back({570+139*std::sin(a),190*std::cos(a)});}b.round({846,840},PI/2,std::move(radome),M::Radome);
    b.path({{658,369},{1036,369}},2.8,M::WhitePaint);b.rect(658,823,380,16,M::Steel,1.3);
    for(double x:{665.,700.,735.,768.,1004.,1023.})for(double y=374;y<815;y+=36)b.screw(x,y,x==768?2.3:1.4);
    for(double y:{390.,500.,766.}){b.hatch(786,y,61,21);b.path({{794,y+4},{794,y+17}},2,M::Steel,true);}
    b.hatch(853,603,63,22);for(double y:{449.,568.,680.}){b.rect(966,y,20,31,M::GrayPaint,1);b.screws({{971,y+5},{981,y+25}},2);}
    for(double y:{374.,640.,765.})b.path({{1027,y},{1062,y},{1053,y+20},{1029,y+20}},3,M::Steel);b.path({{1035,408},{1046,426},{1046,452}},1.5,M::Steel,true);b.path({{1034,750},{1047,725},{1047,711}},1.5,M::Steel,true);
    b.rect(642,840,410,220,M::WhitePaint,3);b.rect(643,842,409,27,M::GrayPaint,1);
    b.barrel({188,950},{643,950},4.8,5,8.6);b.rect(188,927,91,48,M::Gunmetal,2);
    for(double x=196;x<278;x+=13)for(double y:{933.,946.,959.,970.})b.rect(x,y,7,2.3,M::Recess,.4);
    b.path({{497,913},{638,848},{638,1043},{497,990},{497,913}},7.5);b.path({{497,913},{633,1043}},7.5);b.path({{497,990},{633,853}},7.5);b.rect(634,839,10,218,M::Steel,1);
    b.round({1100,1150},0,{{0,49},{13,73},{35,86},{475,86},{497,73},{512,49}},M::WhitePaint);
    for(double x:{602.,644.,1048.,1094.})b.path({{x,1070},{x,1230}},3,M::Steel);
    b.path({{591,1134},{607,1188},{657,1216},{920,1216},{1070,1198},{1105,1132}},5,M::Brass);
    for(int i=0;i<54;++i){double t=double(i)/53.;Vec2d p{602+494*t,1182+34*std::sin(PI*t)};b.path({p+Vec2d{-4,-7},p+Vec2d{4,7}},2,M::Brass,true);}
    b.disc({578,1120},24,M::GrayPaint);b.disc({1115,1120},24,M::GrayPaint);
    b.path({{1051,982},{1071,1000},{1088,1043},{1118,1094}},8,M::Gunmetal);b.rect(1051,984,48,36,M::WhitePaint,3);b.path({{1101,1058},{1121,1099}},13,M::WhitePaint);
    b.layer=L::BaseFront;
    b.poly({{750,842},{944,842},{1038,1207},{1038,1314},{657,1314},{657,1207}},M::WhitePaint);b.poly({{657,1207},{758,1207},{758,1314},{657,1314}},M::GrayPaint,-.22,-.16,.96);b.poly({{935,1207},{1038,1207},{1038,1314},{935,1314}},M::GrayPaint,.23,-.16,.96);
    b.hatch(760,861,170,104);b.path({{901,885},{901,942}},3,M::Steel,true);b.disc({901,886},4,M::GrayPaint);b.disc({901,941},4,M::GrayPaint);
    b.hatch(788,982,118,175,57);b.hatch(758,1209,178,103);b.path({{846,1233},{846,1290}},3,M::Steel,true);b.disc({846,1234},4,M::GrayPaint);b.disc({846,1289},4,M::GrayPaint);
    for(double y:{945.,1051.,1154.,1238.}){
        const double t=std::clamp((y-842)/365.,0.,1.),left=750-93*t,right=944+94*t;
        // Each hollow clamp is welded into the actual sloping pedestal edge.
        // The earlier generic offset formula left these lower lugs in midair.
        b.path({{left+4,y-7},{left-23,y-7},{left-43,y+4},{left-42,y+11},{left-13,y+17},{left+4,y+10},{left+4,y-7}},4,M::WhitePaint);b.rect(left-2,y-10,8,25,M::WhitePaint,1);
        b.path({{right-4,y-7},{right+23,y-7},{right+43,y+4},{right+42,y+11},{right+13,y+17},{right-4,y+10},{right-4,y-7}},4,M::WhitePaint);b.rect(right-6,y-10,8,25,M::WhitePaint,1);
    }
    for(double y:{873.,901.,934.})for(double x:{790.,827.,864.,900.})if(y==873||x==900)b.screw(x,y,2.7);
    for(double y:{1008.,1046.,1085.,1127.,1148.})b.screws({{800,y},{896,y}},2.4);for(double x:{682.,1004.})b.hatch(x,1276,17,24);
    b.fixed({{657,1207},{750,842},{944,842},{1038,1207},{1038,1315},{657,1315}});b.fixed({{503,1345},{525,1315},{1168,1315},{1193,1353},{503,1353}});
    b.moving({{658,269},{687,186},{766,137},{848,130},{940,153},{1007,210},{1036,269},{1036,839},{658,839}});b.moving({{188,927},{498,914},{642,840},{1052,840},{1052,1060},{642,1060},{498,990},{188,975}});b.moving({{556,1078},{1110,1078},{1147,1110},{1147,1250},{589,1250},{556,1150}});
    return b.finish({835.6,922.1},{188,950},-15,90);
}
CiwsGeometry make_millennium(double w,double h){
    Builder b{"millennium",w,h,1520,478,1216.5,894};b.magazine(937,894,559,203);b.mount(999,860,446,34);
    b.layer=L::BaseRear;b.poly({{928,630},{1494,630},{1565,744},{1494,860},{936,860},{704,772}},M::WhitePaint);b.poly({{1494,630},{1565,744},{1494,860},{1465,810},{1515,745},{1463,676}},M::GrayPaint,.44,0,.90);b.poly({{704,772},{936,860},{1494,860},{1463,834},{951,830},{749,765}},M::GrayPaint,0,-.33,.94);
    b.layer=L::Elevating;b.barrel({45,679},{1065,690},9);b.rect(46,667,68,24,M::Gunmetal,2);b.poly({{147,663},{164,695},{710,766},{1048,752},{1065,676},{928,630},{842,619}},M::WhitePaint);b.poly({{164,688},{710,757},{1048,744},{1048,752},{710,766},{164,695}},M::GrayPaint,0,-.4,.92);b.path({{145,661},{528,642},{839,620},{927,630}},1.6,M::Steel,true);for(double x:{182.,340.,504.,661.,812.})b.screw(x,669-(x-182)*.048,2.2);
    b.layer=L::BaseFront;b.poly({{928,630},{1494,630},{1537,696},{1467,809},{940,809},{704,772}},M::WhitePaint);b.poly({{940,809},{1467,809},{1494,860},{936,860},{704,772}},M::GrayPaint,0,-.30,.95);b.poly({{1494,630},{1565,744},{1537,744},{1467,649}},M::GrayPaint,.28,.10,.95);
    b.path({{931,638},{1488,638},{1555,744},{1487,850},{941,850},{724,773}},1.2,M::Steel,true);b.path({{1467,649},{1537,744},{1467,809}},1.6,M::GrayPaint,true);b.path({{1027,640},{1049,680},{1496,680}},1.4,M::GrayPaint,true);
    b.hatch(1357,697,88,60);b.path({{1372,711},{1430,711}},1,M::Steel,true);b.screws({{942,643},{981,647},{1020,646},{1075,647},{1135,647},{1199,647},{1259,647},{1320,646},{1382,646},{1442,646},{1486,647},{1514,693},{1536,732},{1508,784},{1480,836},{1411,839},{1334,839},{1256,839},{1179,839},{1101,839},{1023,838},{946,837},{782,784},{850,805}},2.3);
    b.fixed({{928,630},{1494,630},{1565,744},{1494,860},{936,860},{704,772}});b.fixed({{999,860},{1445,860},{1445,894},{999,894}});b.moving({{45,667},{147,657},{842,619},{1065,676},{1048,752},{710,766},{164,695},{45,691}});
    auto g=b.finish({1002.3,694.6},{45,679},-35,72);g.has_actuator=true;g.actuator_fixed=b.at({1040,659});g.actuator_moving=b.at({803,643});g.actuator_radius=b.radius(4);return g;
}
CiwsGeometry make_kashtan(double w,double h){
    Builder b{"kashtan",w,h,1035,1141,813.5,998};b.magazine(311,998,1005,427);b.mount(553,947,520,51);b.rect(522,987,579,11,M::Steel,1.2);
    b.layer=L::BaseRear;b.poly({{674,285},{1074,285},{1094,699},{1005,947},{621,947},{591,450}},M::WhitePaint);b.poly({{591,450},{621,947},{650,926},{622,451},{691,285},{674,285}},M::GrayPaint,-.23,0,.97);b.poly({{1074,285},{1094,699},{1005,947},{979,928},{1065,692},{1053,287}},M::GrayPaint,.25,0,.96);
    b.rect(680,287,389,12,M::GrayPaint,1.2);b.rect(632,927,370,19,M::WhitePaint,2);b.disc({878,493},205,M::GrayPaint);b.disc({878,493},195,M::WhitePaint,0,false,.68);b.disc({878,493},205,M::WhitePaint,198);b.bolt_ring({878,493},201,20,3);
    b.path({{1052,316},{1087,316},{1087,369}},3,M::Steel);b.path({{1078,618},{1122,618},{1122,694},{1095,708}},3,M::Steel);b.path({{616,621},{583,621},{583,683},{615,698}},3,M::Steel);b.hatch(984,723,60,80);b.rect(1038,803,17,68,M::GrayPaint,2);b.path({{1046,815},{1046,856}},3,M::Steel,true);
    b.layer=L::Elevating;b.barrel({282,495},{760,495},36);for(double y:{483.,507.})b.barrel({282,y},{760,y},10);b.path({{284,495},{755,495}},1.1,M::Recess,true);b.rect(281,459,38,72,M::Gunmetal,1.5);b.path({{295,459},{560,459}},2,M::Steel,true);for(double x:{438.,465.})b.rect(x-4,414,10,147,M::WhitePaint,1.5);
    b.path({{461,421},{690,437}},10,M::WhitePaint);b.path({{465,555},{687,494}},10,M::WhitePaint);b.path({{464,554},{791,666}},10,M::WhitePaint);b.path({{687,438},{793,664}},9,M::WhitePaint);b.screws({{463,423},{463,555},{689,438},{692,494},{790,664}},5.5);
    b.poly({{687,426},{1062,426},{1062,599},{733,599},{687,497}},M::WhitePaint);b.poly({{687,426},{1062,426},{1062,441},{699,441},{699,498},{687,497}},M::GrayPaint,0,.27,.96);b.hatch(803,458,183,111);b.path({{817,477},{968,477}},1.2,M::Steel,true);b.screws({{717,444},{1050,444},{746,581},{1050,581}},3.4);
    b.layer=L::BaseFront;for(double x=652;x<=995;x+=26)b.screw(x,934,4);b.hatch(644,742,58,92);b.path({{663,764},{663,813}},2.4,M::Steel,true);b.path({{621,866},{609,884},{609,915},{628,929}},3,M::Steel);
    b.fixed({{674,285},{1074,285},{1094,699},{1005,947},{621,947},{591,450}});b.fixed({{522,987},{553,947},{1073,947},{1101,998},{522,998}});b.moving({{281,459},{442,414},{687,426},{1062,426},{1062,599},{791,666},{465,562},{281,531}});
    auto g=b.finish({878.65,492.73},{282,495},-30,80);g.muzzles={b.at({282,483}),b.at({282,507})};return g;
}
CiwsGeometry make_railgun_sniper(double w,double h){
    // Coordinates traced from the neutral source image. The second image's
    // enclosure is translated (-172,+294) px; undoing that translation gives
    // a 42-degree barrel rotation about (1258.70,863.36), hidden by the casing.
    Builder b{"railgun-sniper",w,h,1896,1180,1178.5,1218};
    b.magazine(820,1218,716,315);
    // Independent slewing rings stay on the mounting plane at every elevation.
    b.layer=L::BaseRear;b.rect(848,1199,642,19,M::Steel,1.3);
    b.rect(915,1180,508,19,M::Steel,1.2);b.rect(1004,1164,331,16,M::Steel,1);
    b.g.mount_neck_width=331*b.sx;
    b.poly({{918,948},{1547,948},{1395,1145},{1342,1145},{1342,1164},{997,1164},{997,1145},{954,1145}},M::WhitePaint);
    b.poly({{918,948},{941,948},{974,1144},{954,1145}},M::GrayPaint,-.38,0,.92);
    b.fixed({{918,948},{1547,948},{1395,1145},{1342,1164},{997,1164},{954,1145}});
    b.fixed({{848,1199},{915,1180},{1004,1164},{1335,1164},{1423,1180},{1490,1199},{1490,1218},{848,1218}});
    // The silver tube runs continuously into the receiver, with two thin
    // muzzle flanges and a larger telescoping sleeve, all behind the housing.
    b.layer=L::Elevating;
    b.path({{60,645},{525,645}},30,M::Steel);
    b.path({{520,645},{1310,645}},44,M::Steel);
    b.path({{64,645},{127,645}},36,M::Steel);
    b.rect(63,599,3.8,93,M::Steel,.6);b.rect(74,599,3.8,93,M::Steel,.6);
    b.path({{61,638},{61,652}},1.4,M::Recess,true);
    b.moving({{60,609},{127,609},{127,615},{520,615},{520,601},{1310,601},{1310,689},{520,689},{520,675},{127,675},{127,681},{60,681}});
    // The whole faceted enclosure is fixed. Rendering it last gives the same
    // occlusion at both supplied mechanical stops, without an invented pivot disc.
    b.layer=L::BaseFront;
    b.poly({{742,730},{997,354},{1642,354},{1954,443},{1954,948},{742,948}},M::WhitePaint);
    b.poly({{742,730},{997,354},{1642,354},{1642,403},{998,403}},M::GrayPaint,0,.35,.94);
    b.poly({{742,730},{997,354},{998,403},{768,740},{768,927},{742,927}},M::GrayPaint,-.38,.12,.92);
    b.poly({{1642,354},{1954,443},{1642,403}},M::GrayPaint,.30,.33,.89);
    b.poly({{1642,403},{1954,443},{1954,948},{1642,948}},M::GrayPaint,.38,0,.93);
    b.rect(726,927,919,21,M::WhitePaint,1);
    // Rounded access doors, their narrow reveal, hinges and black latch slots
    // are visible in the supplied source; no arbitrary piping/LEDs are added.
    auto door=[&](double x){
        std::vector<Vec2d> edge;const double y=708,W=99,H=158,R=24;
        for(auto corner:std::array<Vec2d,4>{{{x+W-R,y+R},{x+W-R,y+H-R},{x+R,y+H-R},{x+R,y+R}}}){
            const int k=int(edge.size()/7);for(int i=0;i<=6;++i){double a=(-PI/2+k*PI/2)+i*PI/12;edge.push_back(corner+Vec2d{std::cos(a),std::sin(a)}*R);}
        }
        b.poly(edge,M::GrayPaint,0,0,1,true);
        for(auto& p:edge)p={x+W/2+(p.x-x-W/2)*.978,y+H/2+(p.y-y-H/2)*.986};b.poly(edge,M::WhitePaint,0,0,1,true);
        for(double hy:{753.,816.}){b.rect(x+W,hy,7,22,M::WhitePaint,.5);b.rect(x+W+6,hy+6,5,10,M::Steel,.4);b.screw(x+W+4,hy+3,1.6);b.screw(x+W+4,hy+19,1.6);}
        b.rect(x+8,y+84,7,7,M::GrayPaint,.4);b.rect(x+10,y+89,4,3,M::Recess,.2);
    };door(1081);door(1455);
    b.fixed({{742,730},{997,354},{1642,354},{1954,443},{1954,948},{742,948}});
    return b.finish({1258.698221130788,863.355217685493},{60,645},0,42);
}

std::vector<Vec2d> convex_hull(std::vector<Vec2d> p){if(p.size()<4)return p;std::sort(p.begin(),p.end(),[](Vec2d a,Vec2d b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});std::vector<Vec2d> h;for(auto q:p){while(h.size()>1&&cross(h.back()-h[h.size()-2],q-h.back())<=1e-12)h.pop_back();h.push_back(q);}size_t lower=h.size();for(size_t i=p.size()-1;i-- >0;){auto q=p[i];while(h.size()>lower&&cross(h.back()-h[h.size()-2],q-h.back())<=1e-12)h.pop_back();h.push_back(q);}h.pop_back();return h;}
}
bool is_ciws_definition(const Json& d){const auto v=text(d,"ciwsVariant");return v=="1130"||v=="phalanx"||v=="millennium"||v=="kashtan"||v=="railgun-sniper";}
const CiwsGeometry& ciws_geometry(const Json& d){
    constexpr double equipment_scale=3./4.0264615384615388;
    const auto variant=text(d,"ciwsVariant");const double width=number(d,"width",variant=="railgun-sniper"?6.:(variant=="millennium"?5.444:variant=="1130"?4.38:variant=="phalanx"?4.008:3.62)*equipment_scale),height=number(d,"height",variant=="railgun-sniper"?6.*1180/1896:(variant=="millennium"?1.7121:variant=="1130"?3.5:variant=="phalanx"?5.65:4.)*equipment_scale);
    if(!is_ciws_definition(d)||!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0||width>200||height>200)throw std::invalid_argument("Invalid CIWS model or dimensions");
    const auto key=std::make_tuple(variant,width,height);static std::map<std::tuple<std::string,double,double>,CiwsGeometry> cache;static std::mutex mutex;std::lock_guard<std::mutex> lock(mutex);const auto found=cache.find(key);if(found!=cache.end())return found->second;
    // Four non-resizable catalog models need four entries. Keep references
    // stable and reject arbitrary unbounded dimension storms explicitly.
    if(cache.size()>=64)throw std::runtime_error("CIWS descriptor budget exhausted");auto g=variant=="1130"?make_1130(width,height):variant=="phalanx"?make_phalanx(width,height):variant=="millennium"?make_millennium(width,height):variant=="railgun-sniper"?make_railgun_sniper(width,height):make_kashtan(width,height);
    for(auto& r:g.fixed_collision)r=convex_hull(std::move(r));for(auto& r:g.moving_collision)r=convex_hull(std::move(r));return cache.emplace(key,std::move(g)).first->second;
}
double ciws_clamp_aim(const Json& d,double aim){const auto& g=ciws_geometry(d);const double lo=number(d,"gimbalMinDeg",g.min_angle*180/PI)*PI/180,hi=number(d,"gimbalMaxDeg",g.max_angle*180/PI)*PI/180;return std::clamp(std::isfinite(aim)?aim:0.,lo,hi);}
Vec2d ciws_mount_point(const Json&){return {};}
double ciws_neck_half_width(const Json& d){return ciws_geometry(d).mount_neck_width*.5;}
double ciws_magazine_scale(const Json& d){const double base=std::max(1.,number(d,"ciwsBaseCapacityRounds",number(d,"capacityRounds",1)));return std::clamp(number(d,"capacityRounds",base)/base,1./base,100.);}
Vec2d ciws_pivot(const Json& d){return ciws_geometry(d).pivot;}
Vec2d ciws_muzzle(const Json& d,double aim){const auto& g=ciws_geometry(d);return g.pivot+rotate(g.muzzle-g.pivot,ciws_clamp_aim(d,aim));}
Vec2d ciws_muzzle_for_shot(const Json& d,double aim,size_t ordinal){const auto& g=ciws_geometry(d);const auto source=g.muzzles.empty()?g.muzzle:g.muzzles[ordinal%g.muzzles.size()];return g.pivot+rotate(source-g.pivot,ciws_clamp_aim(d,aim));}
Vec2d ciws_layer_point(const Json& d,CiwsLayer layer,Vec2d point,double aim){if(layer==CiwsLayer::Elevating){const auto& g=ciws_geometry(d);return g.pivot+rotate(point-g.pivot,ciws_clamp_aim(d,aim));}if(layer==CiwsLayer::Magazine){const double top=ciws_geometry(d).magazine_top;point.y=top+(point.y-top)*ciws_magazine_scale(d);}return point;}
Vec2d ciws_magazine_center(const Json& d){return ciws_layer_point(d,CiwsLayer::Magazine,ciws_geometry(d).magazine_center);}
std::vector<std::vector<Vec2d>> ciws_magazine_geometry(const Json& d,double){const auto& g=ciws_geometry(d);auto out=g.magazine_collision;double scale=ciws_magazine_scale(d),depth=0.0;for(auto& r:out)for(auto& p:r)p.y=g.magazine_top+(p.y-g.magazine_top)*scale-depth;return out;}
std::vector<std::vector<Vec2d>> ciws_fixed_gun_geometry(const Json& d){return ciws_geometry(d).fixed_collision;}
std::vector<std::vector<Vec2d>> ciws_collision_geometry(const Json& d,double aim){const auto& g=ciws_geometry(d);auto out=ciws_fixed_gun_geometry(d);auto mag=ciws_magazine_geometry(d);out.insert(out.end(),mag.begin(),mag.end());const double angle=ciws_clamp_aim(d,aim);for(auto r:g.moving_collision){for(auto& p:r)p=g.pivot+rotate(p-g.pivot,angle);out.push_back(std::move(r));}return out;}
bool ciws_magazine_contains(const Json& d,Vec2d point,double){for(const auto& ring:ciws_magazine_geometry(d)){bool pos=false,neg=false;for(size_t i=0;i<ring.size();++i){double v=cross(ring[(i+1)%ring.size()]-ring[i],point-ring[i]);pos|=v>1e-9;neg|=v< -1e-9;}if(!(pos&&neg))return true;}return false;}
}
