#include "infrared_geometry.hpp"
#include <mutex>
#include <sstream>
#include <stdexcept>
namespace moonflight {
namespace {
using L=InfraredLayer;using M=InfraredMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
std::vector<Vec2d> hull(std::vector<Vec2d> p){
    if(p.size()<4)return p;std::sort(p.begin(),p.end(),[](Vec2d a,Vec2d b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});std::vector<Vec2d> out;
    for(auto q:p){while(out.size()>1&&cross(out.back()-out[out.size()-2],q-out.back())<=1e-12)out.pop_back();out.push_back(q);}const size_t lower=out.size();
    for(size_t i=p.size()-1;i-- >0;){auto q=p[i];while(out.size()>lower&&cross(out.back()-out[out.size()-2],q-out.back())<=1e-12)out.pop_back();out.push_back(q);}out.pop_back();return out;
}
bool inside(Vec2d p,const std::vector<Vec2d>& ring){bool in=false;for(size_t i=0,j=ring.size()-1;i<ring.size();j=i++){const auto a=ring[i],b=ring[j];if(((a.y>p.y)!=(b.y>p.y))&&p.x<(b.x-a.x)*(p.y-a.y)/(b.y-a.y)+a.x)in=!in;}return in;}
struct Builder {
    InfraredGeometry g;double sx,sy,cx,plane;L layer=L::BaseRear;
    Builder(std::string v,double w,double h,double rw,double rh,Vec2d mount):sx(w/rw),sy(h/rh),cx(mount.x),plane(mount.y){g.variant=std::move(v);g.source_mount_px=mount;g.mount={0,0};}
    Vec2d at(Vec2d p)const{return {(p.x-cx)*sx,(plane-p.y)*sy};}
    double r(double p)const{return p*std::min(sx,sy);}
    void poly(std::vector<Vec2d> p,M m=M::Metal,double nx=0,double ny=0,double nz=1,bool detail=false){std::vector<Vec2d> clean;for(auto q:p)if(clean.empty()||(q-clean.back()).length()>1e-7)clean.push_back(q);if(clean.size()>2&&(clean.front()-clean.back()).length()<1e-7)clean.pop_back();for(auto& q:clean)q=at(q);g.draw_order.push_back({0,g.patches.size()});g.patches.push_back({layer,std::move(clean),m,nx,-ny,nz,detail});}
    void rect(double x,double y,double w,double h,M m=M::Metal,double bevel=2){
        poly({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},m);bevel=std::min({bevel,w*.2,h*.2});if(bevel<=0)return;
        poly({{x,y},{x+w,y},{x+w-bevel,y+bevel},{x+bevel,y+bevel}},m,0,-.65,.76);
        poly({{x,y},{x+bevel,y+bevel},{x+bevel,y+h-bevel},{x,y+h}},m,-.5,0,.866);
        poly({{x,y+h},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+bevel,y+h-bevel}},M::GrayPaint,0,.55,.835);
        poly({{x+w,y},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+w-bevel,y+bevel}},M::GrayPaint,.55,0,.835);
    }
    void path(std::vector<Vec2d> p,double radius,M m=M::Metal,bool detail=false){for(auto& q:p)q=at(q);g.draw_order.push_back({1,g.tubes.size()});g.tubes.push_back({layer,std::move(p),r(radius),m,detail});}
    void disc(Vec2d p,double radius,M m=M::Metal,double inner=0,bool detail=false,double curvature=.3){g.draw_order.push_back({2,g.discs.size()});g.discs.push_back({layer,at(p),r(radius),r(inner),m,detail,curvature});}
    void screw(Vec2d p,double radius=3){g.draw_order.push_back({3,g.fasteners.size()});g.fasteners.push_back({layer,at(p),r(radius)});}
    void screws(std::initializer_list<Vec2d> p,double radius=3){for(auto q:p)screw(q,radius);}
    void ring(Vec2d p,double radius,int count,double size=3,double phase=0){for(int i=0;i<count;++i){double a=phase+2*PI*i/count;screw(p+Vec2d{std::cos(a),std::sin(a)}*radius,size);}}
    void round(Vec2d origin,double angle,std::vector<Vec2d> profile,M m=M::Metal){for(auto& p:profile)p={p.x*sx,p.y*sy};g.draw_order.push_back({4,g.round_bodies.size()});g.round_bodies.push_back({layer,at(origin),angle,std::move(profile),m});}
    void panel(std::vector<Vec2d> p,std::initializer_list<Vec2d> bolts,M m=M::Metal){poly(p,M::Black);Vec2d c;for(auto q:p)c=c+q;c=c/double(p.size());auto inset=p;for(auto& q:inset)q=q+(c-q)*.014;poly(inset,m);path({p.front(),p[1]},1.3,M::Highlight,true);for(auto q:bolts)screw(q,3.8);}
    void foil(const std::vector<Vec2d>& p,M m){
        poly(p,m);double x0=1e9,y0=1e9,x1=-1e9,y1=-1e9;for(auto q:p){x0=std::min(x0,q.x);x1=std::max(x1,q.x);y0=std::min(y0,q.y);y1=std::max(y1,q.y);}
        // Large folded triangles are actual bounded facets. The shared finish
        // supplies fine wrinkles; this does not rasterize the reference PNG.
        for(int y=0;y<11;++y)for(int x=0;x<11;++x){double t=std::sin((x+3)*43.21+(y+1)*17.87);Vec2d a{x0+(x+.15)*((x1-x0)/11),y0+(y+.12)*((y1-y0)/11)},b=a+Vec2d{(x1-x0)/12,(y1-y0)/55},c=a+Vec2d{(x1-x0)/30,(y1-y0)/12};if(inside(a,p)&&inside(b,p)&&inside(c,p)){double nx=t*.55,ny=std::cos((x+1)*19.3+(y+7)*4.17)*.5;poly({a,b,c},m,nx,ny,std::sqrt(std::max(.01,1-nx*nx-ny*ny)),true);}}
    }
    void collision(std::initializer_list<Vec2d> p,bool moving){std::vector<Vec2d> ring;for(auto q:p)ring.push_back(at(q));(moving?g.moving_collision:g.fixed_collision).push_back(hull(std::move(ring)));}
    InfraredGeometry finish(Vec2d pivot,Vec2d pupil,double rest_degrees,double mount_half,double pupil_radius){
        g.source_pivot_px=pivot;g.source_optical_center_px=pupil;g.pivot=at(pivot);g.optical_center=at(pupil);g.rest_aim=rest_degrees*PI/180;g.min_angle=PI/2;g.max_angle=188*PI/180;
        g.outlet=g.optical_center+Vec2d{std::cos(g.rest_aim),std::sin(g.rest_aim)}*r(1.5);g.mount_half_width=mount_half*sx;g.aperture_radius=r(pupil_radius);
        bool first=true;auto add=[&](Vec2d p){if(first){g.bounds_min=g.bounds_max=p;first=false;}else{g.bounds_min.x=std::min(g.bounds_min.x,p.x);g.bounds_max.x=std::max(g.bounds_max.x,p.x);g.bounds_min.y=std::min(g.bounds_min.y,p.y);g.bounds_max.y=std::max(g.bounds_max.y,p.y);}};
        for(const auto& p:g.patches)for(auto q:p.points)add(q);for(const auto& p:g.tubes)for(auto q:p.points){add(q+Vec2d{p.radius,p.radius});add(q-Vec2d{p.radius,p.radius});}for(const auto& p:g.discs){add(p.center+Vec2d{p.radius,p.radius});add(p.center-Vec2d{p.radius,p.radius});}for(const auto& p:g.fasteners){add(p.center+Vec2d{p.radius,p.radius});add(p.center-Vec2d{p.radius,p.radius});}for(const auto& p:g.round_bodies)for(auto q:p.profile){add(p.origin+rotate(q,p.angle));add(p.origin+rotate({q.x,-q.y},p.angle));}
        return std::move(g);
    }
};

InfraredGeometry small(double w,double h){
    Builder b{"small",w,h,1230,1066,{770.5,1183}};
    // Rear base, concentric slew housing and flexible feed behind the yoke.
    b.rect(429,1135,683,48,M::Metal,5);b.rect(517,1007,499,130,M::Metal,5);b.rect(517,1007,499,24,M::GrayPaint,3);b.rect(521,1033,491,92,M::Metal,3);b.rect(595,925,348,77,M::Metal,3);b.rect(596,925,347,22,M::GrayPaint,2);b.rect(601,949,337,45,M::Metal,2);b.path({{523,1133},{1009,1133}},2.5,M::GrayPaint);b.path({{433,1177},{1107,1177}},1.5,M::Highlight,true);
    b.panel({{754,1054},{847,1054},{847,1129},{754,1129}},{{765,1065},{837,1065},{765,1118},{837,1118}});
    for(double x:{489.,700.,910.,1047.}){b.rect(x-21,1114,42,24,M::Metal,3);b.rect(x-12,1104,24,12,M::GrayPaint,2);b.screw({x,1107},8);}
    for(double x:{565.,993.}){b.rect(x-11,1122,22,15,M::Metal,2);b.screw({x,1126},5);}
    for(double x:{568.,959.}){b.rect(x-19,991,38,15,M::Metal,2);b.screw({x,992},7);}
    b.screws({{536,1052},{645,1052},{882,1052},{1002,1052},{514,1160},{1093,1160},{635,971},{880,971}},6);
    b.path({{843,661},{838,712},{841,768},{862,809},{919,833},{954,865},{971,914},{969,949}},15,M::Black);
    b.path({{844,663},{839,713},{843,767},{864,805},{920,830},{958,865},{974,915},{973,948}},3,M::GrayPaint,true);
    for(int i=0;i<22;++i){double q=double(i)/21;Vec2d p{843+120*q,689+245*q};if(q<.36)p={838+6*q,689+246*q};else if(q<.7)p={841+(q-.36)*330,777+(q-.36)*190};b.path({p+Vec2d{-10,2},p+Vec2d{10,-2}},.8,M::GrayPaint,true);}
    b.rect(939,934,55,64,M::Metal,3);b.screws({{946,944},{986,944}},3);
    // The head includes its rear gold MLI box; no rectangular PNG backing.
    b.layer=L::Head;
    const std::vector<Vec2d> box{{787,264},{828,263},{1192,367},{1232,397},{1244,446},{1182,843},{1155,870},{1097,871},{745,769},{710,724},{752,309}};
    b.foil(box,M::GoldFoil);b.path({{790,265},{824,264},{1193,369},{1232,399},{1243,444},{1181,843},{1155,868},{1097,869},{748,769}},4,M::GoldFoil);
    b.foil({{906,305},{974,322},{899,816},{835,798}},M::SilverFoil);
    b.panel({{984,416},{1205,474},{1150,766},{1129,780},{919,722},{913,707},{968,430}},{{991,430},{1195,483},{1138,761},{930,709}},M::Metal);
    b.panel({{764,421},{898,455},{866,625},{732,591}},{{776,438},{885,467},{855,609},{745,581}},M::Metal);
    for(auto a:std::array<Vec2d,4>{{{804,270},{878,289},{1173,374},{1147,784}}}){b.poly({a+Vec2d{-17,0},a+Vec2d{4,-7},a+Vec2d{23,0},a+Vec2d{19,54},a+Vec2d{-7,48}},M::GrayPaint);b.poly({a+Vec2d{-12,3},a+Vec2d{2,-3},a+Vec2d{17,3},a+Vec2d{14,48},a+Vec2d{-3,44}},M::Metal);b.screw(a+Vec2d{4,10},3);b.screw(a+Vec2d{5,39},3);}
    b.path({{800,283},{873,300}},5,M::Metal);b.screws({{806,283},{864,298},{1170,388},{1191,395},{1120,816},{1154,826}},3);
    constexpr double rest=164.;const double angle=rest*PI/180;
    // Silver tube and precise projecting flange: profile uses the optical axis,
    // so the cylindrical finish follows the barrel rather than the part box.
    b.round({704,502},angle,{{0,211},{20,216},{36,214},{185,214},{202,219},{224,220},{240,214},{367,211}},M::Metal);
    b.round({699,501},angle,{{0,220},{12,222},{29,221},{35,213}},M::GrayPaint);
    b.round({702,502},angle,{{0,218},{8,220},{22,219}},M::Metal);
    b.round({500,443},angle,{{0,224},{9,231},{45,231},{53,222}},M::Metal);
    b.round({496,442},angle,{{0,233},{5,235},{10,233}},M::Highlight);
    b.round({449,429},angle,{{0,220},{19,221},{28,215}},M::Black);
    b.round({429,423},angle,{{0,222},{5,225},{32,225},{39,220}},M::Metal);
    b.round({394,413},angle,{{0,216},{37,216},{45,213}},M::Black);
    b.poly({{111,118},{396,197},{432,205},{334,620},{305,608},{16,520}},M::DarkFabric);
    b.poly({{110,118},{122,121},{29,522},{16,520}},M::Black);b.path({{110,119},{17,520}},2.2,M::GrayPaint);b.path({{395,198},{304,606}},1.5,M::Black);
    // Recessed, shaded rim. The side view does not invent a face-on glass disc.
    b.poly({{110,120},{116,122},{24,520},{18,519}},M::Black);b.path({{111,120},{18,518}},.85,M::Highlight,true);
    for(auto p:std::array<Vec2d,14>{{{455,209},{450,250},{439,312},{420,401},{402,484},{385,552},{366,618},{544,267},{529,326},{521,387},{499,474},{483,548},{464,622},{453,654}}}){b.disc(p,9,M::GrayPaint);b.disc(p,6,M::Metal);b.screw(p,4.3);}
    for(auto p:std::array<Vec2d,8>{{{724,287},{720,318},{717,357},{694,471},{686,527},{672,576},{652,641},{638,674}}}){b.disc(p,7,M::Metal);b.screw(p,4);}
    b.panel({{694,368},{722,375},{711,422},{684,415}},{{698,374},{715,380},{706,414},{691,409}},M::Black);
    b.panel({{518,521},{576,538},{564,579},{507,563}},{{522,528},{569,541},{559,570},{513,560}},M::Black);
    b.screws({{389,313},{343,510},{488,300},{470,384},{448,469},{425,553},{404,633}},3);
    // Foreground stationary bearing and asymmetric source yoke cover the head.
    b.layer=L::BaseFront;
    b.poly({{685,572},{703,521},{746,501},{789,514},{818,553},{813,625},{804,714},{803,810},{815,859},{847,890},{903,900},{943,901},{943,923},{596,923},{595,900},{610,865},{642,851},{653,813},{660,748},{667,665}},M::Metal);
    b.poly({{685,572},{703,521},{714,515},{688,580},{678,666},{670,754},{665,821},{646,864},{617,879},{608,907},{595,921},{595,900},{610,865},{642,851},{653,813},{660,748},{667,665}},M::GrayPaint,-.3,0,.954);
    b.poly({{789,514},{818,553},{813,625},{804,714},{803,810},{815,859},{847,890},{903,900},{943,901},{943,923},{924,917},{853,912},{825,899},{796,864},{785,816},{789,715},{801,622},{804,558}},M::GrayPaint,.32,0,.947);
    b.disc({750,570},102,M::GrayPaint);b.disc({750,570},96,M::Metal,0,false,.44);b.disc({750,570},87,M::Metal,0,false,.6);b.disc({750,570},63,M::GrayPaint);b.disc({750,570},59,M::Metal,0,false,.5);b.ring({750,570},78,8,5,-PI/2);b.path({{600,922},{939,922}},2,M::Highlight);b.screw({610,897},6);
    // Fixed collision[0] is deliberately the true mounting foot, not a bbox.
    b.collision({{429,1135},{1112,1135},{1112,1183},{429,1183}},false);
    b.collision({{517,1007},{1016,1007},{1016,1135},{517,1135}},false);
    b.collision({{595,925},{943,925},{943,1007},{595,1007}},false);
    b.collision({{595,923},{610,865},{653,813},{667,665},{685,521},{789,501},{818,553},{804,810},{847,890},{943,901},{943,923}},false);
    b.collision({{111,118},{432,205},{334,620},{16,520}},true);
    b.collision({{432,190},{758,284},{657,710},{334,620}},true);
    b.collision({{787,264},{1232,397},{1244,446},{1182,843},{1155,870},{710,724},{752,309}},true);
    return b.finish({750,570},{63,319},rest,341.5,162);
}

InfraredGeometry large(double w,double h){
    Builder b{"large",w,h,1215,1085,{774,1185}};
    b.rect(342,1154,864,31,M::Metal,4);b.rect(397,1044,751,111,M::Metal,4);b.rect(399,1020,748,27,M::GrayPaint,3);b.rect(440,968,665,53,M::Metal,4);b.rect(533,912,510,52,M::Metal,4);b.path({{401,1055},{1144,1055}},1.5,M::Highlight);b.path({{399,1125},{1146,1125}},3,M::GrayPaint);
    for(double x:{443.,1096.}){b.rect(x-17,1080,34,48,M::GrayPaint,2);b.rect(x-11,1084,22,44,M::Black,1);}
    for(double x:{372.,431.,756.,1133.,1179.}){b.rect(x-11,1134,22,20,M::Metal,2);b.rect(x-8,1129,16,7,M::GrayPaint,1);b.screw({x,1131},5);}
    b.screws({{446,1034},{480,1034},{552,1034},{580,1034},{951,1034},{973,1034},{1060,1034},{1094,1034},{452,1169},{618,1169},{1027,1169},{1150,1169},{541,1074},{1001,1074},{544,938},{591,938},{692,938},{910,938},{993,938}},4.2);
    b.path({{886,598},{895,652},{901,691},{925,717},{963,727},{1088,727},{1098,700}},13,M::Black);b.path({{886,602},{896,654},{903,689},{927,714},{965,722},{1088,722}},3,M::GrayPaint,true);
    b.path({{907,308},{945,314},{950,351},{936,386},{918,408},{910,449}},11,M::Black);b.path({{910,313},{939,319},{944,349},{931,381},{916,405}},2,M::GrayPaint,true);
    b.rect(959,699,21,44,M::Metal,2);b.rect(1083,699,19,41,M::Metal,2);
    b.layer=L::Head;
    // Rear electronics: separate upper shield and lower gold-wrapped box.
    b.foil({{969,462},{1015,450},{1205,450},{1238,470},{1235,696},{1208,718},{1113,718},{945,690},{933,473}},M::GoldFoil);
    b.foil({{1097,454},{1156,457},{1155,699},{1091,695}},M::SilverFoil);
    b.panel({{952,455},{1104,455},{1105,590},{949,590}},{{963,466},{1090,466},{963,576},{1089,576}},M::Metal);
    b.panel({{948,590},{1105,591},{1106,698},{948,698}},{{963,604},{1089,604},{963,681},{1089,681}},M::Metal);
    b.panel({{1106,483},{1149,484},{1151,587},{1104,586}},{{1115,493},{1141,493},{1114,578},{1140,578}},M::Metal);
    for(double x:{1009.,1168.}){b.rect(x-12,392,24,59,M::Metal,3);b.rect(x-15,441,30,10,M::GrayPaint,2);b.path({{x-7,400},{x-7,441}},1.2,M::Highlight,true);}
    b.panel({{976,175},{1203,134},{1231,139},{1237,379},{1225,391},{977,406},{968,398},{969,191}},{{1007,186},{1206,153},{1007,257},{1207,239},{1007,389},{1205,370}},M::Metal);
    b.path({{980,269},{1234,250}},1.7,M::GrayPaint);b.path({{975,179},{1207,139}},2,M::Highlight);b.rect(930,274,46,44,M::Black,3);b.screws({{940,283},{965,283},{940,309},{965,309}},3);
    // Rear trusses first, with real sky/alpha channels around the central tube.
    for(auto p:std::vector<std::vector<Vec2d>>{{{357,220},{545,248}},{{354,346},{544,273}},{{359,600},{546,496}},{{359,616},{545,615}}}){b.path({p[0],p[1]},11,M::DarkFabric);b.path({p[0]+Vec2d{0,-3},p[1]+Vec2d{0,-3}},2,M::GrayPaint,true);}
    b.poly({{355,348},{548,277},{555,320},{555,612},{356,610}},M::Black);
    b.poly({{359,355},{459,317},{459,573},{359,606}},M::DarkFabric,-.5,0,.866);b.poly({{461,316},{548,283},{548,611},{461,584}},M::DarkFabric,.4,0,.916);
    b.path({{461,320},{461,583}},3,M::Black);b.path({{358,476},{548,475}},2,M::GrayPaint,true);
    b.panel({{625,166},{866,165},{894,187},{896,580},{873,638},{595,644},{567,625},{566,248},{587,204}},{{656,180},{769,177},{860,177},{583,244},{585,328},{588,448},{592,538},{590,618},{655,627},{875,620}},M::Metal);
    b.panel({{659,192},{872,192},{873,309},{659,312}},{{673,202},{765,202},{862,202},{674,300},{767,296},{861,299}},M::Metal);
    b.panel({{577,321},{713,316},{817,319},{815,575},{587,577}},{{592,330},{591,454},{593,558},{805,435},{804,559}},M::Metal);
    b.panel({{817,223},{876,224},{889,240},{889,573},{817,573}},{{826,236},{879,239},{827,327},{880,327},{826,434},{879,434},{827,561},{879,561}},M::Metal);
    b.panel({{713,317},{787,317},{789,382},{713,382}},{{723,327},{780,328},{723,373},{779,373}},M::Metal);
    b.panel({{895,218},{927,221},{931,308},{896,307}},{{905,229},{919,229},{906,297},{920,298}},M::Metal);
    for(double y:{248.,289.,336.,465.,514.,604.}){b.rect(550,y-10,20,20,M::Metal,2);b.screw({559,y},3);}
    // Foreground rods and clevises connect to both end flanges; no floating bars.
    for(auto p:std::vector<std::vector<Vec2d>>{{{359,217},{544,248}},{{359,348},{544,271}},{{359,365},{544,478}},{{359,487},{543,478}}}){b.path({p[0],p[1]},11,M::DarkFabric);b.path({p[0]+Vec2d{0,-3},p[1]+Vec2d{0,-3}},1.6,M::GrayPaint,true);}
    b.path({{359,600},{542,500}},12,M::DarkFabric);b.path({{360,602},{543,502}},1.8,M::GrayPaint,true);b.path({{363,610},{544,615}},10,M::DarkFabric);
    b.path({{384,335},{419,319}},16,M::Metal);b.path({{389,332},{414,321}},8,M::GrayPaint);
    for(auto p:std::array<Vec2d,12>{{{347,200},{352,225},{350,301},{350,338},{353,368},{354,484},{355,517},{354,595},{352,618},{548,245},{546,480},{548,612}}}){b.poly({p+Vec2d{-14,-17},p+Vec2d{11,-15},p+Vec2d{15,16},p+Vec2d{-12,20}},M::Metal);b.screw(p+Vec2d{-6,-7},3.3);b.screw(p+Vec2d{7,8},3.3);}
    // Six-sided light baffle. Hollow side edge and internal vanes are visible,
    // not a face-on glass lens or an opaque rectangle spanning the truss gaps.
    b.poly({{43,100},{293,152},{333,195},{347,278},{345,526},{313,643},{45,691},{24,673},{23,122}},M::DarkFabric);
    b.poly({{43,101},{79,182},{82,590},{57,681},{42,685},{23,671},{23,125}},M::Black);
    for(int i=0;i<9;++i){double y=163+i*64;b.path({{29,y},{72,y-7}},2,M::GrayPaint);b.path({{29,y+3},{70,y-4}},1,M::Highlight,true);}
    b.poly({{43,101},{293,153},{314,253},{80,183}},M::DarkFabric,-.1,-.35,.931);
    b.poly({{80,185},{314,254},{314,512},{83,590}},M::DarkFabric,.05,0,.999);
    b.poly({{83,590},{313,514},{306,641},{57,683}},M::DarkFabric,.05,.36,.932);
    b.poly({{294,153},{332,195},{344,278},{344,526},{312,643},{305,640},{315,513},{315,253}},M::GrayPaint,-.55,0,.835);
    b.path({{43,101},{80,183},{83,590},{57,682}},2.7,M::Metal);b.path({{43,101},{293,153},{314,254},{314,512},{306,642},{57,683}},2,M::Metal);b.path({{80,183},{314,254}},2,M::Metal);b.path({{83,590},{314,512}},2,M::Metal);
    b.screws({{63,111},{91,176},{281,160},{299,243},{93,199},{302,263},{94,576},{302,502},{74,603},{293,627},{64,672},{328,247},{330,522}},3.2);
    b.layer=L::BaseFront;
    // Stationary forward bearing/yoke. Its circle is the real rotation pivot.
    b.poly({{606,479},{621,428},{660,394},{704,381},{751,391},{785,425},{799,477},{824,614},{843,759},{854,832},{881,866},{929,893},{976,908},{1041,912},{1041,962},{533,962},{533,910},{591,898},{635,866},{657,834},{667,785},{672,688},{669,643},{648,607},{618,567}},M::Metal);
    b.poly({{606,479},{621,428},{660,394},{681,388},{641,429},{624,478},{637,548},{664,587},{690,622},{692,688},{688,790},{674,851},{644,884},{603,908},{540,920},{533,962},{533,910},{591,898},{635,866},{657,834},{667,785},{672,688},{669,643},{648,607},{618,567}},M::GrayPaint,-.28,0,.96);
    b.poly({{751,391},{785,425},{799,477},{824,614},{843,759},{854,832},{881,866},{929,893},{976,908},{1041,912},{1041,962},{1025,952},{966,926},{920,912},{871,881},{837,845},{824,766},{806,619},{783,480},{770,437}},M::GrayPaint,.25,0,.968);
    b.disc({700,486},99,M::Black);b.disc({700,486},94,M::Metal,0,false,.6);b.disc({700,486},85,M::GrayPaint);b.disc({700,486},79,M::Metal,0,false,.6);b.ring({700,486},67,8,4.4,PI/8);b.screw({723,801},5);
    b.path({{539,918},{705,919},{705,961}},2,M::GrayPaint);b.path({{903,917},{903,962}},2,M::GrayPaint);b.screws({{545,939},{596,938},{692,938},{913,939},{993,939}},4.5);
    b.collision({{342,1154},{1206,1154},{1206,1185},{342,1185}},false);
    b.collision({{397,1044},{1148,1044},{1148,1154},{397,1154}},false);
    b.collision({{440,968},{1105,968},{1105,1044},{440,1044}},false);
    b.collision({{533,962},{533,910},{635,866},{667,785},{672,688},{648,607},{606,479},{621,428},{660,394},{704,381},{751,391},{785,425},{799,477},{854,832},{929,893},{1041,912},{1041,962}},false);
    b.collision({{43,100},{293,152},{333,195},{347,278},{345,526},{313,643},{45,691},{24,673},{23,122}},true);
    b.collision({{350,210},{568,238},{568,625},{351,625}},true);
    b.collision({{625,166},{866,165},{894,187},{896,580},{873,638},{595,644},{567,625},{566,248},{587,204}},true);
    b.collision({{976,175},{1203,134},{1231,139},{1237,379},{1225,391},{977,406},{968,398},{969,191}},true);
    b.collision({{952,455},{1205,450},{1238,470},{1235,696},{1208,718},{945,690},{933,473}},true);
    return b.finish({700,486},{43,395},178.,432,228);
}

std::string variant(const Json& d){return text(d,"infraredVariant");}
}
bool is_infrared_optical_definition(const Json& d){const auto v=variant(d);return v=="small"||v=="large";}
const InfraredGeometry& infrared_geometry(const Json& d){
    const auto v=variant(d);const double w=number(d,"width",v=="small"?1.6:3.6),h=number(d,"height",v=="small"?1.4:3.2);
    if(!is_infrared_optical_definition(d)||!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||w>200||h>200)throw std::invalid_argument("Invalid infrared optical geometry or dimensions");
    std::ostringstream key;key.precision(17);key<<v<<':'<<w<<':'<<h;static std::map<std::string,InfraredGeometry> cache;static std::mutex mutex;std::lock_guard<std::mutex> lock(mutex);auto found=cache.find(key.str());if(found!=cache.end())return found->second;if(cache.size()>=32)throw std::runtime_error("Infrared geometry descriptor budget exhausted");return cache.emplace(key.str(),v=="small"?small(w,h):large(w,h)).first->second;
}
double infrared_rest_aim(const Json& d){return infrared_geometry(d).rest_aim;}
std::array<double,2> infrared_aim_limits(const Json& d){const auto& g=infrared_geometry(d);return {g.min_angle,g.max_angle};}
double infrared_clamp_aim(const Json& d,double a){const auto& g=infrared_geometry(d);if(!std::isfinite(a))return g.rest_aim;return std::clamp(a,g.min_angle,g.max_angle);}
Vec2d infrared_mount_point(const Json& d){return infrared_geometry(d).mount;}
Vec2d infrared_pivot(const Json& d){return infrared_geometry(d).pivot;}
Vec2d infrared_layer_point(const Json& d,InfraredLayer layer,Vec2d p,double aim){if(layer!=L::Head)return p;const auto& g=infrared_geometry(d);return g.pivot+rotate(p-g.pivot,infrared_clamp_aim(d,aim)-g.rest_aim);}
Vec2d infrared_optical_center(const Json& d,double aim){return infrared_layer_point(d,L::Head,infrared_geometry(d).optical_center,aim);}
Vec2d infrared_outlet(const Json& d,double aim){return infrared_layer_point(d,L::Head,infrared_geometry(d).outlet,aim);}
double infrared_aperture_radius(const Json& d){return infrared_geometry(d).aperture_radius;}
std::vector<std::vector<Vec2d>> infrared_collision_geometry(const Json& d,double aim){
    const auto& g=infrared_geometry(d);
    const double delta=(std::isfinite(aim)?std::clamp(aim,g.min_angle,g.max_angle):g.rest_aim)-g.rest_aim;
    const double cosine=std::cos(delta),sine=std::sin(delta);
    auto out=g.fixed_collision;
    for(auto ring:g.moving_collision){
        for(auto& p:ring){const auto local=p-g.pivot;p=g.pivot+Vec2d{local.x*cosine-local.y*sine,local.x*sine+local.y*cosine};}
        out.push_back(std::move(ring));
    }
    return out;
}
}
