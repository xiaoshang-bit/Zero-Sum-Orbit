#include <tuple>
#include <cstring>
#include <mutex>
#include "rcs_geometry.hpp"
#include "rcs_spec.hpp"
#include "collision.hpp"
#include <stdexcept>
namespace moonflight {
namespace {
struct Reference {double x0,x1,y0,y1,height;bool source_up=false;};
Reference reference(const std::string& v){
    if(v=="hydrazine")return {15,257,8,383,.180};
    if(v=="hall-xenon")return {7,266,8,330,.200};
    if(v=="cold-nitrogen")return {12,268,14,364,.120};
    if(v=="af-m315e")return {8,261,8,382,.220};
    if(v=="mmh-nto")return {7,276,9,381,.260};
    if(v=="large-hydrogen")return {34,990,58,1450,.600,true};
    if(v=="large-methalox")return {52,971,20,1446,.500,true};
    throw std::invalid_argument("Unknown current RCS geometry");
}
struct Builder {
    RcsGeometry g;Reference r;double scale,xscale,cx,cy;
    Builder(Reference ref,double height,double width):r(ref),scale(height/(r.y1-r.y0)),xscale(width/(r.x1-r.x0)),cx((r.x0+r.x1)/2),cy((r.y0+r.y1)/2){g.single_height=height;g.single_width=width;}
    Vec2d point(double x,double y)const{const double sign=r.source_up?-1.:1.;return {-(x-cx)*xscale*sign,(y-cy)*scale*sign};}
    void collider(std::vector<Vec2d> p){auto ring=collision_convex_hull(std::move(p));const size_t maximum=r.source_up?12:16;if(ring.size()>maximum){std::vector<Vec2d> smaller;for(size_t i=0;i<maximum;++i)smaller.push_back(ring[i*ring.size()/maximum]);ring=collision_convex_hull(std::move(smaller));}if(ring.size()>=3)g.collision.push_back(std::move(ring));}
    void cylinder(std::string role,double x,std::initializer_list<Vec2d> profile,NtrMaterial material=NtrMaterial::Steel,bool hit=false,bool smooth=false){
        const double mid=(profile.begin()->x+(profile.end()-1)->x)/2;RcsSurface s{role,point(x,mid),r.source_up?-PI/2:PI/2,{},material,smooth};std::vector<Vec2d> ring;
        for(auto q:profile){s.profile.push_back({(q.x-mid)*scale,q.y*xscale});ring.push_back(point(x-q.y,q.x));}for(auto q=profile.end();q!=profile.begin();){--q;ring.push_back(point(x+q->y,q->x));}g.surfaces.push_back(std::move(s));if(hit)collider(std::move(ring));
    }
    void tube_x(std::string role,double x0,double x1,double y,double radius,NtrMaterial material=NtrMaterial::Steel,bool hit=false){RcsSurface s{role,point((x0+x1)/2,y),r.source_up?0.:PI,{{-(x1-x0)*xscale/2,radius*scale},{(x1-x0)*xscale/2,radius*scale}},material};g.surfaces.push_back(std::move(s));if(hit)collider({point(x0,y-radius),point(x1,y-radius),point(x1,y+radius),point(x0,y+radius)});}
    void box(std::string role,double x0,double y0,double x1,double y1,NtrMaterial material=NtrMaterial::Steel,bool hit=false,bool detail=false){std::vector<Vec2d> p={point(x0,y0),point(x1,y0),point(x1,y1),point(x0,y1)};g.plates.push_back({role,p,material,detail});if(hit)collider(p);}
    void plate(std::string role,std::initializer_list<Vec2d> source,NtrMaterial material=NtrMaterial::Steel,bool hit=false,bool front=false){std::vector<Vec2d> p;for(auto q:source)p.push_back(point(q.x,q.y));g.plates.push_back({role,p,material,false,front});if(hit)collider(p);}
    void mount(double x,double y,double half_w,double half_h,double bore){g.mount_holes.push_back({point(x,y),{half_w*xscale,half_h*scale},bore*std::min(scale,xscale)});}
    void bolt(double x,double y,double radius=3.,NtrMaterial material=NtrMaterial::PolishedSteel){g.fasteners.push_back({point(x,y),radius*std::min(scale,xscale),material});}
    void plate_bolts(double x0,double y0,double x1,double y1,double inset=6){for(double x:{x0+inset,x1-inset})for(double y:{y0+inset,y1-inset})bolt(x,y,2.8);}
    void band(double x,double y,double radius,double span=7.,bool bolts=true,NtrMaterial material=NtrMaterial::PolishedSteel){cylinder("retaining-band",x,{{y-span/2,radius*.95},{y-span*.32,radius},{y+span*.32,radius},{y+span/2,radius*.95}},material);if(bolts)for(double f:{-.78,-.40,0.,.40,.78})bolt(x+f*radius,y,std::max(2.,span*.38));}
    void gold_band(double x,double y,double radius,double span=12.,int count=7){band(x,y,radius,span,false);for(int i=0;i<count;++i){const double f=count==1?0.:-.86+1.72*i/(count-1);bolt(x+radius*f,y,std::max(2.5,span*.31),NtrMaterial::Brass);}}
    void pipe(std::initializer_list<Vec2d> p,double radius=2.,NtrMaterial material=NtrMaterial::Steel,bool rear=false){std::vector<Vec2d> points;for(auto q:p)points.push_back(point(q.x,q.y));g.pipes.push_back({std::move(points),radius*std::min(scale,xscale),material,rear});}
    void text(std::string word,double x,double y,double height){g.labels.push_back({word,point(x,y),height*scale,r.source_up?0.:PI});}
    void nozzle(double x,std::initializer_list<Vec2d> profile,NtrMaterial material=NtrMaterial::PolishedSteel){
        const double y0=profile.begin()->x,direction=(profile.end()-1)->x>=y0?1.:-1.;RcsSurface s{"nozzle",point(x,y0),(r.source_up?-PI/2:PI/2)+(direction<0?PI:0),{},material,true};std::vector<Vec2d> ring;
        for(auto q:profile){s.profile.push_back({std::abs(q.x-y0)*scale,q.y*xscale});ring.push_back(point(x-q.y,q.x));}for(auto q=profile.end();q!=profile.begin();){--q;ring.push_back(point(x+q->y,q->x));}g.surfaces.push_back(std::move(s));collider(std::move(ring));const auto last=*(profile.end()-1);g.nozzles.push_back({point(x,y0),point(x,last.x),last.y*xscale,-PI/2});
    }
};
void hydrazine(Builder& b){
    b.box("rear-bracket",73,38,201,264,NtrMaterial::DarkSteel);
    b.cylinder("propellant-canister",137,{{61,48},{72,61},{91,66},{205,66},{222,58},{231,45}},NtrMaterial::Steel,true,true);
    b.cylinder("fill-neck",138,{{8,16},{17,18},{60,18}},NtrMaterial::Steel);b.band(138,23,20,8,false);b.band(138,47,22,8,false);
    b.band(137,81,68,16);b.band(137,216,67,15);b.cylinder("lower-manifold",137,{{231,24},{242,29},{265,29},{278,21},{293,13}},NtrMaterial::Steel,true);
    b.band(137,252,30,10);b.band(137,280,18,9,false);b.nozzle(137,{{292,9},{303,12},{320,19},{344,30},{365,40},{383,47}});b.band(137,295,12,5,false);b.band(137,381,48,4,false);
    b.cylinder("left-solenoid",34,{{64,13},{75,17},{150,17},{162,12}},NtrMaterial::Steel,true);for(double y:{78,103,133,155})b.band(34,y,y==78?19.:18.,7,false);
    b.box("right-electronic-box",207,125,248,198,NtrMaterial::Graphite,true);b.box("right-electronic-lid",215,133,246,192,NtrMaterial::DarkSteel,false,true);b.plate_bolts(209,127,249,198,5);
    b.box("bottom-valve-driver",199,234,227,276,NtrMaterial::Graphite);b.tube_x("left-port",52,85,103,10);b.tube_x("lower-feed-valve",82,118,255,13);b.tube_x("right-lower-union",159,193,257,9);
    b.pipe({{111,35},{111,15},{89,15},{34,34},{34,65}},2.5);b.pipe({{34,162},{34,238},{48,252},{81,252}},2.4);b.pipe({{165,41},{174,18},{184,18},{191,36}},2.);b.pipe({{191,36},{202,90},{218,90},{224,119}},2.2,NtrMaterial::Graphite);
    b.pipe({{207,216},{226,216},{226,199}},2.2);b.pipe({{184,72},{185,54},{186,48}},1.5);for(double y:{103,145,177,212})b.bolt(207,y,3.2);
    b.tube_x("upper-left-head-union",103,128,39,7);b.tube_x("upper-right-head-union",151,173,41,6);b.tube_x("electronics-standoff",199,215,137,4);b.tube_x("electronics-standoff",199,215,184,4);b.tube_x("right-service-fitting",227,257,89,5);
    b.text("N2H4",138,146,20);b.text("CAUTION",138,172,9);b.text("HYPERGOLIC",138,183,8);
}
void hall(Builder& b){
    b.box("rear-chassis",76,39,245,226,NtrMaterial::DarkSteel);b.box("left-electronic-box",10,99,61,164,NtrMaterial::Graphite,true);b.plate_bolts(11,100,62,164,6);
    b.box("front-power-conditioner",126,51,263,191,NtrMaterial::Steel,true);b.plate_bolts(126,51,263,191,8);b.box("front-lid-rim",132,57,258,185,NtrMaterial::PolishedSteel,false,true);b.box("front-lid",134,59,256,183,NtrMaterial::Steel,false,true);
    b.box("gold-heat-sink",71,45,122,179,NtrMaterial::Brass);for(int i=0;i<7;++i)b.box("heat-sink-fins",73+i*6.4,49,75+i*6.4,177,NtrMaterial::DarkSteel,false,true);
    b.cylinder("left-metering-valve",81,{{66,10},{75,13},{159,13},{171,10}},NtrMaterial::Steel,true);for(double y:{80,113,155})b.band(81,y,15,7,false);
    b.tube_x("upper-regulator",99,202,27,9);for(double x:{107.,138.,184.})b.tube_x("upper-union",x-5,x+5,27,13);b.tube_x("left-supply-line",21,77,75,7,NtrMaterial::Brass);
    b.cylinder("thruster-mount",154,{{194,36},{203,47},{218,47},{230,37},{237,39}},NtrMaterial::Steel);b.band(154,205,49,10);b.band(154,229,43,7);
    b.nozzle(154,{{238,46},{247,55},{299,55},{312,51},{319,36},{324,25}});b.band(154,245,55,6,false);b.band(154,312,52,5,false);b.cylinder("ceramic-annulus",154,{{318,25},{324,25}},NtrMaterial::DarkSteel);
    b.box("rear-yoke",199,202,212,302,NtrMaterial::Steel);b.bolt(206,290,3.5);b.tube_x("lower-feed-valve",18,111,305,8,NtrMaterial::Steel,true);for(double x:{31.,61.,99.})b.tube_x("lower-union",x-4,x+4,305,11,NtrMaterial::Brass);
    b.pipe({{233,49},{233,29},{211,22},{203,26}},3.,NtrMaterial::Graphite);b.pipe({{15,166},{15,215},{34,253},{95,271}},3.1,NtrMaterial::Graphite);b.pipe({{27,164},{26,212},{45,249},{99,263}},2.3,NtrMaterial::Graphite);b.pipe({{40,163},{38,205},{54,239},{101,252}},2.,NtrMaterial::Graphite);
    b.pipe({{115,212},{115,235},{91,246},{92,276},{109,285}},2.8);b.pipe({{31,310},{31,327.8},{72,327.8},{80,303}},2.2,NtrMaterial::Brass);b.pipe({{66,170},{66,207},{101,224}},2.3);
    for(double x:{85.,116.,201.,225.})b.cylinder("underside-fastener",x,{{191,3},{202,3}},NtrMaterial::PolishedSteel);b.text("XE",181,84,19);b.text("ELECTRIC",184,108,9);b.text("THRUSTER",184,119,9);
    b.cylinder("upper-cable-clamp",128,{{8,6},{14,10},{27,10}},NtrMaterial::Graphite);b.tube_x("left-service-union",7,30,305,6);b.box("front-lid-edge",263,53,266,190,NtrMaterial::PolishedSteel);
    b.box("hazard-label",228,151,249,174,NtrMaterial::Brass,false,true);b.text("!",238,163,11);
}
void cold(Builder& b){
    b.box("rear-mount-plate",81,180,224,286,NtrMaterial::Steel,true);
    b.cylinder("nitrogen-bottle",60,{{62,13},{67,30},{80,43},{99,48},{195,48},{218,32},{231,15}},NtrMaterial::Steel,true,true);b.band(60,194,46,5,false);b.cylinder("bottle-fill-valve",66,{{14,8},{27,11},{47,9},{64,8}},NtrMaterial::Steel);b.band(66,30,12,6,false,NtrMaterial::DarkSteel);
    b.cylinder("bottle-outlet",61,{{230,9},{249,11},{260,9}},NtrMaterial::Steel);b.band(61,252,14,8,false,NtrMaterial::Brass);
    b.box("upper-solenoid-block",132,117,257,196,NtrMaterial::Steel,true);b.box("upper-lid-bevel",183,122,254,191,NtrMaterial::PolishedSteel,false,true);b.box("upper-lid",187,126,251,188,NtrMaterial::Steel,false,true);b.plate_bolts(184,119,258,195,8);
    b.box("lower-manifold-block",119,194,229,269,NtrMaterial::Steel,true);b.plate_bolts(119,194,229,269,8);b.box("lower-seam",178,197,181,264,NtrMaterial::DarkSteel,false,true);
    b.tube_x("bottle-neck",105,144,144,13);b.tube_x("lower-port",103,144,218,13);for(double y:{146.,218.})b.tube_x("port-union",112,130,y,17);
    b.cylinder("top-pressure-fitting",208,{{65,14},{75,15},{84,10},{111,9},{119,12}},NtrMaterial::Steel);b.band(208,71,18,8,false);b.band(208,101,14,6,false);
    b.cylinder("lower-nozzle-valve",183,{{266,16},{277,17},{289,10}},NtrMaterial::Steel);b.band(183,272,19,7,false);b.nozzle(183,{{287,9},{303,13},{322,22},{342,33},{364,43}});b.band(183,362,44,4,false);
    b.pipe({{80,62},{93,66},{118,68},{125,85},{125,121}},2.1,NtrMaterial::Graphite);b.pipe({{80,253},{102,253},{111,243},{118,243}},2.2,NtrMaterial::Brass);b.pipe({{226,199},{228,215},{248,221}},3.1);b.tube_x("side-service-port",231,257,221,11,NtrMaterial::DarkSteel);b.band(208,112,13,5,false);
    for(double y:{124.,183.,201.,254.})b.bolt(175,y,3.2);b.tube_x("fill-elbow-union",72,90,61,5);b.tube_x("bottle-discharge-union",74,90,253,6);b.tube_x("side-port-rim",257,268,221,13,NtrMaterial::DarkSteel);b.box("side-number-plate",214,128,239,141,NtrMaterial::Graphite,false,true);
}
void green(Builder& b){
    b.box("rear-rail",92,44,228,274,NtrMaterial::DarkSteel);
    b.cylinder("green-propellant-canister",175,{{62,36},{75,55},{91,63},{218,63},{237,54},{249,34}},NtrMaterial::Steel,true,true);b.band(175,82,65,16);b.band(175,236,65,15);
    b.cylinder("green-fill-cap",176,{{8,17},{20,21},{47,21},{61,17}},NtrMaterial::GreenPaint);b.band(176,22,23,8,false,NtrMaterial::GreenPaint);b.band(176,51,23,7,false);
    b.box("upper-left-control",17,58,90,146,NtrMaterial::Steel,true);b.plate_bolts(17,58,90,146,8);b.box("upper-box-face",22,63,85,141,NtrMaterial::Steel,false,true);
    b.box("lower-left-control",11,158,91,233,NtrMaterial::Steel,true);b.plate_bolts(11,158,91,233,8);b.box("lower-box-face",16,163,86,228,NtrMaterial::Steel,false,true);
    for(double y:{82.,110.,134.,179.,205.,223.})b.tube_x("control-manifold-union",88,120,y,7);b.cylinder("lower-feed-regulator",174,{{247,27},{260,29},{280,19},{291,12}},NtrMaterial::Steel,true);b.band(174,260,31,10);b.band(174,284,16,7,false);
    b.nozzle(174,{{292,10},{307,15},{329,25},{352,40},{382,55}});b.band(174,294,13,5,false);b.band(174,380,56,4,false);
    b.pipe({{145,36},{134,34},{85,18},{74,23},{71,56}},2.6);b.pipe({{43,235},{43,294},{53,308},{98,308},{108,297},{109,277}},2.5);b.pipe({{108,270},{131,270},{138,257}},2.3,NtrMaterial::Brass);b.pipe({{214,37},{235,43},{246,63},{246,109}},2.6,NtrMaterial::Graphite);b.pipe({{247,110},{249,184},{241,212},{237,220}},2.5,NtrMaterial::Graphite);
    b.cylinder("right-relief-valve",247,{{109,8},{122,9},{190,9},{203,7}},NtrMaterial::DarkSteel);b.band(247,133,11,6,false);b.band(247,186,11,6,false);b.tube_x("pressure-service-port",225,259,100,4,NtrMaterial::Brass);
    b.tube_x("upper-cap-elbow",132,160,36,7);b.tube_x("upper-right-cap-elbow",194,221,37,6);b.tube_x("lower-return-valve",96,134,274,8);b.tube_x("lower-main-feed-union",132,151,258,7);b.tube_x("left-lid-stud",8,24,84,6);b.tube_x("right-service-nut",255,261,100,5,NtrMaterial::Brass);
    b.text("AF-M315E",176,143,15);b.text("GREEN",176,180,10);b.text("PROPELLANT",176,193,9);
}
void hypergolic(Builder& b){
    b.box("rear-left-rail",42,24,104,304,NtrMaterial::DarkSteel);b.box("rear-right-rail",181,24,241,304,NtrMaterial::DarkSteel);
    b.cylinder("central-feed-manifold",143,{{81,13},{97,18},{135,18},{153,22},{171,25},{211,25},{236,20},{253,16},{275,15}},NtrMaterial::Steel,true,true);b.band(143,109,19,8,false);b.band(143,143,21,10,false);b.band(143,202,27,14);b.band(143,245,23,10);
    b.box("left-Mmh-metering",37,68,113,148,NtrMaterial::Steel,true);b.box("right-Nto-metering",174,68,252,148,NtrMaterial::Steel,true);b.plate_bolts(37,68,113,148,7);b.plate_bolts(174,68,252,148,7);
    b.box("left-lower-valve",28,110,111,156,NtrMaterial::Steel);b.box("right-lower-valve",177,110,260,156,NtrMaterial::Steel);b.plate_bolts(29,110,111,156,7);b.plate_bolts(177,110,260,156,7);
    b.cylinder("left-pressure-sensor",64,{{15,9},{26,11},{60,11},{70,9}},NtrMaterial::Steel);b.band(64,55,12,5,false,NtrMaterial::RedPaint);b.cylinder("right-pressure-sensor",216,{{9,9},{24,11},{60,11},{70,9}},NtrMaterial::Steel);b.band(216,55,12,5,false,NtrMaterial::BluePaint);
    b.cylinder("left-black-actuator",39,{{29,10},{41,12},{68,12}},NtrMaterial::Graphite);b.cylinder("right-black-actuator",243,{{25,10},{38,12},{68,12}},NtrMaterial::Graphite);
    b.cylinder("left-accumulator",78,{{157,9},{165,14},{188,14},{203,8}},NtrMaterial::Steel);b.cylinder("right-accumulator",207,{{157,9},{165,14},{188,14},{203,8}},NtrMaterial::Steel);
    b.cylinder("left-lower-solenoid",29,{{170,7},{182,9},{220,9},{235,6}},NtrMaterial::DarkSteel);b.band(29,191,10,5,false,NtrMaterial::GreenPaint);b.cylinder("right-lower-solenoid",253,{{170,7},{181,9},{220,9},{235,6}},NtrMaterial::DarkSteel);b.band(253,195,10,5,false,NtrMaterial::RedPaint);
    b.cylinder("main-nozzle-throat",143,{{258,16},{272,19},{280,15}},NtrMaterial::Steel);b.band(143,270,22,8,false);b.nozzle(143,{{279,14},{293,22},{313,35},{335,48},{357,62},{381,74}});b.band(143,281,18,5,false);b.band(143,379,76,4,false);
    b.box("left-mount-foot",50,318,81,344,NtrMaterial::Steel);b.box("right-mount-foot",212,318,242,344,NtrMaterial::Steel);b.bolt(64,330,5);b.bolt(226,330,5);
    b.pipe({{80,64},{80,22},{96,22},{119,33},{128,55},{128,83}},2.6);b.pipe({{202,63},{202,21},{183,21},{160,34},{155,57},{155,82}},2.6);b.pipe({{107,71},{123,71},{127,92}},2.);b.pipe({{181,71},{162,71},{159,92}},2.);
    b.pipe({{38,103},{17,103},{17,152},{26,166}},2.4);b.pipe({{251,105},{269,105},{269,153},{255,168}},2.4);b.pipe({{49,156},{49,213},{70,232},{114,232},{123,218}},2.8);b.pipe({{237,156},{237,213},{217,232},{172,232},{163,218}},2.8);
    b.pipe({{29,232},{28,267},{45,291},{101,311}},3.,NtrMaterial::Graphite);b.pipe({{253,232},{254,266},{238,290},{185,310}},3.,NtrMaterial::Graphite);b.pipe({{56,157},{56,201},{71,220},{117,220}},1.8,NtrMaterial::Brass);b.pipe({{228,156},{228,201},{212,220},{169,220}},1.8,NtrMaterial::Brass);
    b.pipe({{80,202},{80,215},{116,251}},2.2);b.pipe({{205,202},{205,215},{169,251}},2.2);b.tube_x("left-main-union",107,127,215,9);b.tube_x("right-main-union",160,181,215,9);
    b.tube_x("left-pressure-union",72,88,61,6);b.tube_x("right-pressure-union",202,211,62,5);b.tube_x("left-outer-driver",7,29,86,8,NtrMaterial::Graphite);b.tube_x("right-outer-driver",254,276,86,8,NtrMaterial::Graphite);b.box("rear-cable-support",74,304,217,320,NtrMaterial::DarkSteel);
    b.text("MMH",74,133,13);b.text("NTO",214,133,13);
}
void large_hydrogen(Builder& b){
    using M=NtrMaterial;
    b.box("rear-frame",373,756,651,1366,M::DarkSteel);
    b.box("base-crossmember",153,1352,871,1424,M::Steel);
    b.plate("left-slanted-support",{{145,1321},{171,1344},{374,1126},{348,1101}},M::Steel,true,true);
    b.plate("right-slanted-support",{{879,1321},{853,1344},{650,1126},{676,1101}},M::Steel,true,true);
    b.cylinder("central-pressure-body",512,{{692,143},{754,148},{875,99},{1052,104},{1239,99},{1450,82}},M::Steel,true);
    b.nozzle(512,{{584,151},{552,164},{491,192},{315,264},{160,322},{70,350},{58,364}},M::Steel);
    b.band(512,64,365,12,false);b.band(512,491,194,6,false);b.gold_band(512,583,164,15,9);
    b.cylinder("slotted-throat-adapter",512,{{592,151},{608,145},{680,119},{695,117}},M::Steel);
    b.plate("left-throat-recess",{{390,609},{411,606},{439,675},{416,680},{401,658}},M::Graphite,false,true);
    b.plate("centre-throat-recess",{{494,608},{529,608},{532,616},{531,675},{525,681},{500,681},{493,674}},M::Graphite,false,true);
    b.plate("right-throat-recess",{{634,609},{613,606},{585,675},{608,680},{623,658}},M::Graphite,false,true);
    b.gold_band(512,697,146,13,9);b.gold_band(512,718,145,11,9);b.gold_band(512,760,136,12,9);
    for(double x:{414.,610.})b.pipe({{x,505},{x+(x<512?15.:-15.),568}},2.,M::DarkSteel);
    for(double y:{832.,885.,955.,1013.,1060.,1251.,1284.,1365.,1418.}){
        const double radius=y<1090?106.:y<1300?105.:116.;b.gold_band(512,y,radius,y==1251?19.:12.,7);
    }
    b.cylinder("lower-mount-neck",512,{{1423,91},{1442,84},{1450,81}},M::Steel);b.band(512,1445,86,10,false);
    b.pipe({{445,772},{427,773},{415,781},{414,806}},4.5,M::Brass);b.pipe({{579,772},{597,773},{609,781},{610,806}},4.5,M::Brass);
    b.tube_x("upper-gold-bridge",455,569,771,5.,M::Brass);
    for(int side=0;side<2;++side){
        auto x=[&](double value){return side?1024.-value:value;};const double meter=x(309),bottle=x(205),pump=x(389),lower=x(333);
        b.cylinder("upper-metering-valve",meter,{{686,26},{699,42},{774,42},{794,26}},M::Steel);
        b.gold_band(meter,700,45,12,5);b.gold_band(meter,781,43,12,5);
        b.pipe({{x(345),604},{x(312),604},{x(303),614},{x(303),686}},8.0);b.band(x(303),651,25,15,false);
        b.cylinder("spherical-buffer-vessel",bottle,{{847,8},{861,52},{889,85},{939,99},{991,85},{1026,50},{1041,7}},M::Steel,false,true);
        std::vector<Vec2d> branch;for(auto q:std::vector<Vec2d>{{265,686},{354,686},{354,795},{304,841},{304,990},{267,1041},{143,1041},{106,990},{106,889},{202,847},{265,793}})branch.push_back(b.point(x(q.x),q.y));b.collider(std::move(branch));
        b.cylinder("buffer-upper-service-valve",bottle,{{802,13},{817,21},{839,27},{851,24}},M::Steel);b.gold_band(bottle,838,30,10,5);
        b.cylinder("buffer-lower-service-valve",bottle,{{1034,17},{1050,24},{1072,19}},M::Steel);b.gold_band(bottle,1052,27,11,5);
        b.gold_band(bottle,935,103,14,9);b.band(bottle,944,103,7,false);
        b.pipe({{x(216),853},{x(210),876},{x(210),1007},{x(216),1034}},2.6,M::Brass);
        b.pipe({{x(267),756},{x(216),756},{x(207),766},{x(207),801}},5.8);b.tube_x("buffer-feed-union",std::min(x(234),x(264)),std::max(x(234),x(264)),756,12,M::Brass);
        b.pipe({{x(182),805},{x(147),805},{x(140),814},{x(140),858}},2.5,M::Brass);
        b.tube_x("buffer-upper-feed-seat",std::min(x(176),x(198)),std::max(x(176),x(198)),805,7.,M::Steel);
        b.tube_x("buffer-upper-feed-nut",std::min(x(180),x(189)),std::max(x(180),x(189)),805,9.,M::Brass);
        b.pipe({{x(434),797},{x(397),797},{x(377),809},{x(328),856},{x(326),881},{x(326),1003}},22.,M::Steel);
        b.tube_x("upper-main-feed-flange",std::min(x(404),x(441)),std::max(x(404),x(441)),798,33);
        for(double by:{780.,816.})b.bolt(x(412),by,4.5,M::Brass);
        b.gold_band(x(326),936,33,14,5);b.gold_band(x(326),1003,32,12,5);
        b.pipe({{x(237),1063},{x(276),1063},{x(290),1050},{x(290),1028}},5.5);
        b.tube_x("buffer-lower-return-seat",std::min(x(220),x(244)),std::max(x(220),x(244)),1063,10.,M::Steel);
        b.tube_x("buffer-lower-return-nut",std::min(x(231),x(240)),std::max(x(231),x(240)),1063,12.,M::Brass);
        b.cylinder("front-control-canister",pump,{{1009,23},{1021,32},{1126,32},{1144,23}},M::Steel);
        b.gold_band(pump,1020,35,13,5);b.gold_band(pump,1127,35,14,5);b.band(pump,1059,34,8,false);
        b.pipe({{x(446),1064},{x(435),1064},{x(435),1130},{x(421),1149},{x(389),1150}},6.2);
        b.pipe({{x(389),1144},{x(389),1169},{x(371),1185},{x(352),1185},{x(330),1162},{x(326),1101}},7.4);
        b.cylinder("outer-low-valve",x(149),{{1115,15},{1125,24},{1156,24},{1167,17}},M::Steel);b.gold_band(x(149),1139,27,12,5);
        b.pipe({{x(149),1116},{x(149),1083},{x(166),1064},{x(193),1064}},6.8);
        b.tube_x("outer-valve-stub",std::min(x(176),x(236)),std::max(x(176),x(236)),1138,20,M::DarkSteel);b.gold_band(x(245),1138,22,9,3);
        b.cylinder("base-valve-stack",lower,{{1258,17},{1272,26},{1326,26},{1343,22},{1377,17}},M::Steel);
        for(double y:{1288.,1313.,1335.})b.gold_band(lower,y,31,12,5);
        b.pipe({{x(333),1376},{x(333),1390},{x(347),1402},{x(422),1402}},7.2);b.tube_x("base-return-port",std::min(x(419),x(448)),std::max(x(419),x(448)),1402,11);
        b.pipe({{x(333),1258},{x(333),1226},{x(350),1211},{x(387),1211}},4.8);
        b.pipe({{x(450),974},{x(450),1092},{x(477),1092},{x(498),1101},{x(498),1110}},3.,M::Brass);
        b.pipe({{x(451),896},{x(450),874},{x(377),874},{x(371),886},{x(371),969}},3.2,M::Brass);
        b.box("outer-frame-upright",std::min(x(107),x(148)),1179,std::max(x(107),x(148)),1289,M::Steel);
        b.plate("foot-gusset",{{x(63),1320},{x(79),1283},{x(164),1283},{x(166),1323}},M::DarkSteel,false,true);
        for(double bx:{94.,145.})b.bolt(x(bx),1298,7.,M::Brass);b.bolt(x(191),1375,9.,M::Brass);
    }
    b.mount(95,1385,61,60,24);b.mount(931,1385,59,60,24);
    b.collider({b.point(34,1325),b.point(990,1325),b.point(990,1445),b.point(34,1445)});
}
void large_methalox(Builder& b){
    using M=NtrMaterial;
    b.box("rear-yoke",370,861,653,1366,M::DarkSteel);b.box("base-crossmember",153,1352,866,1421,M::Steel);
    b.plate("left-slanted-support",{{131,1334},{156,1347},{355,1107},{329,1084}},M::Steel,true,true);
    b.plate("right-slanted-support",{{893,1334},{868,1347},{669,1107},{695,1084}},M::Steel,true,true);
    b.cylinder("central-combustor-body",513,{{642,168},{735,161},{877,118},{1029,95},{1219,95},{1446,84}},M::Steel,true);
    b.nozzle(513,{{623,143},{557,157},{470,183},{379,214},{286,245},{187,279},{93,310},{45,329},{20,335}},M::Steel);
    for(auto station:std::vector<Vec2d>{{43,337},{92,312},{138,298},{186,282},{236,265},{285,249},{332,232},{379,217},{426,202},{470,187},{514,174},{557,160}})b.band(513,station.x,station.y,10,false);
    b.band(513,26,337,12,false);b.gold_band(513,633,161,14,9);
    b.cylinder("upper-header",513,{{646,167},{661,171},{715,171},{735,160}},M::Steel);b.gold_band(513,651,172,12,9);b.gold_band(513,736,166,12,9);
    b.cylinder("upper-expansion-joint",513,{{746,125},{772,128},{789,154},{829,155},{850,125},{881,116}},M::Steel);
    b.gold_band(513,789,163,14,9);b.gold_band(513,847,161,14,9);
    for(double y:{939.,987.,1067.,1122.,1196.,1359.,1388.,1426.})b.gold_band(513,y,y<1010?120.:y<1260?106.:121.,y==1359?18.:12.,7);
    b.cylinder("lower-nozzle-mount",513,{{1421,91},{1436,87},{1446,84}},M::Steel);
    for(int side=0;side<2;++side){
        auto x=[&](double value){return side?1026.-value:value;};const double valve=x(276),pump=x(257),post=x(120);
        b.pipe({{x(352),686},{x(300),686},{x(277),665},{x(263),666},{x(251),682},{x(251),754}},17.5);
        b.tube_x("upper-header-port",std::min(x(306),x(351)),std::max(x(306),x(351)),686,24);
        b.band(x(251),736,33,15,false);b.band(x(251),772,32,12,false);
        b.cylinder("side-upper-valve",valve,{{782,29},{794,37},{829,37},{844,27}},M::Steel);b.gold_band(valve,790,39,10,5);b.gold_band(valve,836,39,10,5);
        b.tube_x("upper-valve-port",std::min(x(305),x(369)),std::max(x(305),x(369)),812,19);b.bolt(x(323),812,10,M::Brass);
        b.pipe({{x(279),851},{x(282),883},{x(273),916},{x(257),946}},15.5);b.band(x(280),875,24,10,false);
        b.cylinder("lower-feed-pump",pump,{{944,36},{960,41},{1025,41},{1049,62},{1080,78},{1129,77},{1168,56},{1193,22}},M::Steel,false,true);
        b.gold_band(pump,958,46,12,5);b.gold_band(pump,1049,83,15,7);b.gold_band(pump,1091,88,23,7);b.gold_band(pump,1181,36,11,5);
        std::vector<Vec2d> branch;for(auto q:std::vector<Vec2d>{{231,652},{286,652},{312,711},{315,845},{298,927},{338,1085},{330,1151},{282,1195},{226,1195},{170,1151},{170,1060},{228,1002}})branch.push_back(b.point(x(q.x),q.y));b.collider(std::move(branch));
        b.cylinder("outer-support-post",post,{{1018,17},{1044,21},{1124,21},{1140,15},{1311,14},{1343,22}},M::Steel);
        b.gold_band(post,1068,33,12,5);b.gold_band(post,1123,32,11,5);b.gold_band(post,1309,27,10,5);
        b.cylinder("outer-service-cap",post,{{994,12},{1002,20},{1017,19},{1026,13}},M::Steel);b.band(post,998,22,7,false,M::Brass);
        b.pipe({{x(353),610},{x(283),610},{x(264),621},{x(263),650}},2.8,M::Brass);b.gold_band(x(349),616,10,13,3);b.cylinder("upper-service-stem",x(350),{{595,5},{610,9},{651,5}},M::Steel);
        b.pipe({{x(316),908},{x(343),908},{x(350),925},{x(377),925}},5.1,M::Brass);
        b.tube_x("pump-cross-feed",std::min(x(304),x(397)),std::max(x(304),x(397)),923,21);b.band(x(348),923,26,10,false);
        b.pipe({{x(406),1061},{x(344),1061},{x(322),1080},{x(320),1169},{x(338),1202},{x(346),1242}},8.7);
        b.band(x(320),1161,18,10,false);b.cylinder("lower-return-valve",x(350),{{1197,16},{1220,24},{1277,24},{1294,15}},M::DarkSteel);b.gold_band(x(350),1226,28,12,5);
        b.pipe({{x(349),1296},{x(350),1329},{x(367),1342},{x(392),1342}},6.4);b.tube_x("base-return-fitting",std::min(x(387),x(418)),std::max(x(387),x(418)),1342,10,M::Brass);
        b.pipe({{x(445),1128},{x(422),1128},{x(409),1143},{x(409),1191},{x(439),1196}},3.6,M::Brass);
        b.pipe({{x(450),939},{x(450),959},{x(463),970}},2.5,M::Brass);b.tube_x("bottle-stub",std::min(x(123),x(170)),std::max(x(123),x(170)),1090,19);b.bolt(x(180),1090,9,M::Brass);
        b.pipe({{x(299),840},{x(308),855},{x(308),899},{x(329),911}},2.4,M::Brass);
        b.pipe({{x(344),1091},{x(370),1091},{x(390),1108},{x(405),1108}},2.8,M::Brass);
        b.pipe({{x(435),1304},{x(435),1320},{x(411),1320},{x(399),1330},{x(399),1342}},2.4,M::Brass);
        b.pipe({{x(319),1049},{x(326),1029},{x(349),1029},{x(368),1007},{x(393),1007}},2.8,M::Steel);
        b.plate("foot-gusset",{{x(85),1342},{x(103),1308},{x(150),1309},{x(173),1343}},M::Steel,false,true);b.bolt(x(173),1381,11,M::Brass);b.bolt(x(352),1382,10,M::Brass);
    }
    // Foreground right-hand return line is deliberately not mirrored: its
    // flange, elbow and long stem are distinct in the supplied methalox render.
    b.pipe({{610,912},{637,927},{653,953},{657,1010},{666,1056},{668,1138},{673,1216},{673,1317}},24.,M::Steel);
    for(auto station:std::vector<Vec2d>{{646,956},{663,1111},{671,1321}}){b.gold_band(station.x,station.y,40,17,5);}
    b.pipe({{671,1334},{671,1354},{651,1370},{637,1370}},7.2);b.tube_x("lower-return-union",616,645,1370,11);
    b.mount(103,1378,51,54,21);b.mount(919,1378,52,54,21);
    b.collider({b.point(52,1324),b.point(971,1324),b.point(971,1432),b.point(52,1432)});
}
void side_units(Builder& b,const Json& d){
    const int count=rcs_direction_count(d);const auto base=b.g.nozzles.front();RcsSurface model;for(const auto& s:b.g.surfaces)if(s.role=="nozzle"){model=s;break;}
    const double h=b.g.single_height,w=b.g.single_width;
    for(int i=1;i<count;++i){const double sign=i==1?1.:-1.;Vec2d axis{sign,0},normal{0,1};const Vec2d port{sign*(w/2-h*.02),-h*.025},throat=port+axis*(h*.095);
        const Vec2d chamber{0,-h*.055};b.g.pipes.push_back({{chamber,{port.x*.72,chamber.y},port},h*.007,NtrMaterial::Steel,true});
        RcsSurface valve{"side-valve",port,sign>0?0.:PI,{{0,h*.036},{h*.012,h*.043},{h*.060,h*.043},{h*.080,h*.026},{h*.095,model.profile.front().y}},NtrMaterial::Steel};b.g.surfaces.push_back(valve);
        auto nozzle=model;nozzle.origin=throat;nozzle.angle=sign>0?0.:PI;b.g.surfaces.push_back(nozzle);std::vector<Vec2d> collision;
        for(const auto& s:{valve,nozzle})for(auto q:s.profile){collision.push_back(s.origin+rotate({q.x,-q.y},s.angle));collision.push_back(s.origin+rotate(q,s.angle));}b.collider(std::move(collision));
        b.g.nozzles.push_back({throat,throat+axis*model.profile.back().x,base.outlet_radius,i==1?PI:0});
        for(double at:{.018,.057,.085}){RcsSurface ring{"side-union",port+axis*(h*at),sign>0?0.:PI,{{-h*.008,h*.047},{h*.008,h*.047}},NtrMaterial::PolishedSteel};b.g.surfaces.push_back(std::move(ring));}
        for(double side:{-1.,1.})for(double at:{.018,.057})b.g.fasteners.push_back({port+axis*(h*at)+normal*(h*.032*side),h*.006,NtrMaterial::PolishedSteel});
    }
}
RcsGeometry build(const Json& d){const auto variant=text(d,"rcsVariant");const auto ref=reference(variant);const double height=number(d,"rcsSingleHeightM",ref.height*4),width=number(d,"rcsSingleWidthM",height*(ref.x1-ref.x0)/(ref.y1-ref.y0));Builder b(ref,height,width);if(variant=="hydrazine")hydrazine(b);else if(variant=="hall-xenon")hall(b);else if(variant=="cold-nitrogen")cold(b);else if(variant=="af-m315e")green(b);else if(variant=="mmh-nto")hypergolic(b);else if(variant=="large-hydrogen")large_hydrogen(b);else large_methalox(b);side_units(b,d);
    // Mounting remains on the rear/manifold body; adding side mouths never
    // turns empty space between a pipe and the hull into a welded interface.
    const double w=b.g.single_width,h=b.g.single_height;if(ref.source_up)b.g.mount_interface={{-w/2,-h/2},{w/2,-h/2},{w/2,-h*.41},{-w/2,-h*.41}};else b.g.mount_interface={{-w*.36,-h*.42},{w*.36,-h*.42},{w*.36,h*.12},{-w*.36,h*.12}};
    Vec2d low{1e30,1e30},high{-1e30,-1e30};auto include=[&](Vec2d p,double radius=0){low.x=std::min(low.x,p.x-radius);low.y=std::min(low.y,p.y-radius);high.x=std::max(high.x,p.x+radius);high.y=std::max(high.y,p.y+radius);};
    for(const auto& s:b.g.surfaces)for(auto q:s.profile)for(double side:{-1.,1.})include(s.origin+rotate({q.x,q.y*side},s.angle));for(const auto& p:b.g.pipes)for(auto q:p.points)include(q,p.radius);for(const auto& p:b.g.plates)for(auto q:p.points)include(q);for(const auto& p:b.g.mount_holes){include(p.center-p.half_size);include(p.center+p.half_size);}b.g.bounds_min=low;b.g.bounds_max=high;return std::move(b.g);
}
}
bool is_rcs_definition(const Json& d){return d.contains("rcsVariant");}
const RcsGeometry& rcs_geometry(const Json& d){
    if(!is_rcs_definition(d))throw std::invalid_argument("Not a current RCS definition");
    const auto variant=text(d,"rcsVariant");const auto ref=reference(variant);const int directions=rcs_direction_count(d);
    const double height=number(d,"rcsSingleHeightM",ref.height*4),width=number(d,"rcsSingleWidthM",height*(ref.x1-ref.x0)/(ref.y1-ref.y0));
    // JSON's round-trip decimal key represents these same IEEE values. Keep
    // signed zero distinct and its non-finite/null equivalence, without
    // constructing JSON numbers and decimal strings on every nozzle query.
    auto bits=[](double value){uint64_t result=UINT64_MAX;if(std::isfinite(value))std::memcpy(&result,&value,sizeof(result));return result;};
    const auto key=std::make_tuple(variant,directions,bits(height),bits(width));
    static std::map<std::tuple<std::string,int,uint64_t,uint64_t>,RcsGeometry> cache;static std::mutex mutex;std::lock_guard<std::mutex> lock(mutex);
    auto found=cache.find(key);if(found==cache.end()){if(cache.size()>=128)throw std::invalid_argument("Too many distinct RCS hardware templates");found=cache.emplace(key,build(d)).first;}return found->second;
}
std::vector<RcsNozzle> rcs_nozzles(const Json& d){return rcs_geometry(d).nozzles;}
std::vector<Vec2d> rcs_mount_interface(const Json& d){return rcs_geometry(d).mount_interface;}
}
