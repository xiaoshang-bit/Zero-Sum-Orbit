#include "battery_geometry.hpp"
#include <stdexcept>
namespace moonflight {
namespace {
using M=BatteryMaterial;
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
struct Builder {
    BatteryVisualGeometry geometry;double width,height;bool detail;
    Vec2d at(Vec2d p) const{return {(p.x-608.)/1160.*width,(616.-p.y)/856.*height};}
    BatteryVisualVertex vertex(Vec2d p,M m,double nx=0,double ny=0,double nz=1) const{auto q=at(p);return {q,q,nx,ny,nz,m};}
    void triangle(BatteryVisualVertex a,BatteryVisualVertex b,BatteryVisualVertex c){if(std::abs(cross(b.point-a.point,c.point-a.point))>1e-14)geometry.triangles.push_back({a,b,c});}
    void quad(Vec2d a,Vec2d b,Vec2d c,Vec2d d,M m,double nx=0,double ny=0,double nz=1){auto v=[&](Vec2d p){return vertex(p,m,nx,ny,nz);};triangle(v(a),v(b),v(c));triangle(v(a),v(c),v(d));}
    void polygon(std::vector<Vec2d> points,M m){
        if(points.size()<3)return;double area=0;for(size_t i=0;i<points.size();++i)area+=cross(points[i],points[(i+1)%points.size()]);if(area<0)std::reverse(points.begin(),points.end());
        auto inside=[](Vec2d p,Vec2d a,Vec2d b,Vec2d c){return cross(b-a,p-a)>=-1e-9&&cross(c-b,p-b)>=-1e-9&&cross(a-c,p-c)>=-1e-9;};
        for(size_t guard=0;points.size()>3&&guard<512;++guard){bool cut=false;for(size_t i=0;i<points.size();++i){size_t before=(i+points.size()-1)%points.size(),after=(i+1)%points.size();auto a=points[before],b=points[i],c=points[after];if(cross(b-a,c-b)<=1e-9)continue;bool blocked=false;for(size_t j=0;j<points.size();++j)if(j!=before&&j!=i&&j!=after&&inside(points[j],a,b,c)){blocked=true;break;}if(blocked)continue;triangle(vertex(a,m),vertex(b,m),vertex(c,m));points.erase(points.begin()+i);cut=true;break;}if(!cut)throw std::runtime_error("Invalid battery cover contour");}
        if(points.size()==3)triangle(vertex(points[0],m),vertex(points[1],m),vertex(points[2],m));
    }
    std::vector<Vec2d> rounded(double x,double y,double w,double h,double radius,int count=3) const{
        std::vector<Vec2d> points;radius=std::min({radius,w*.49,h*.49});for(int corner=0;corner<4;++corner){Vec2d c{corner==0||corner==3?x+radius:x+w-radius,corner<2?y+radius:y+h-radius};double begin=-PI+corner*PI/2;for(int i=0;i<=count;++i){double a=begin+PI*.5*i/count;points.push_back(c+Vec2d{std::cos(a),std::sin(a)}*radius);}}return points;
    }
    void plate(double x,double y,double w,double h,double radius,M surface,double bevel=3){
        auto outer=rounded(x,y,w,h,radius),inner=rounded(x+bevel,y+bevel,w-2*bevel,h-2*bevel,std::max(.1,radius-bevel));
        for(size_t i=0;i<outer.size();++i){size_t j=(i+1)%outer.size();Vec2d n=(outer[i]+outer[j])*.5-Vec2d{x+w/2,y+h/2};double length=n.length();n=length>1e-9?n/length:Vec2d{0,1};quad(outer[i],outer[j],inner[j],inner[i],M::PolishedAluminum,n.x*.58,-n.y*.58,.82);}
        polygon(inner,surface);
    }
    void disc(Vec2d c,double r,M m,int count=16){for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;triangle(vertex(c,m),vertex(c+Vec2d{std::cos(a),std::sin(a)}*r,m),vertex(c+Vec2d{std::cos(b),std::sin(b)}*r,m));}}
    void annulus(Vec2d c,double inner,double outer,M m,int count=20){
        for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;Vec2d na{std::cos(a),std::sin(a)},nb{std::cos(b),std::sin(b)};auto v=[&](Vec2d n,double r){return vertex(c+n*r,m,n.x*.55,-n.y*.55,.84);};triangle(v(na,inner),v(na,outer),v(nb,outer));triangle(v(na,inner),v(nb,outer),v(nb,inner));}
    }
    void screw(double x,double y,double radius=10){
        Vec2d c{x,y};int segments=detail?16:8;annulus(c,radius*.72,radius,M::Socket,segments);annulus(c,radius*.45,radius*.84,M::Fastener,segments);disc(c,radius*.46,M::Socket,6);if(detail){annulus(c,radius*.16,radius*.30,M::Fastener,6);disc(c,radius*.16,M::Socket,6);}++geometry.fasteners;
    }
    void lug(Vec2d c,double half_w,double half_h){
        const int count=detail?32:16;const double bore=19;
        auto outer=[&](double a){Vec2d n{std::cos(a),std::sin(a)};double r=std::min(half_w/std::max(1e-12,std::abs(n.x)),half_h/std::max(1e-12,std::abs(n.y)));r=std::min(r,(half_w+half_h-10)/std::max(1e-12,std::abs(n.x)+std::abs(n.y)));return c+n*r;};
        for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;Vec2d na{std::cos(a),std::sin(a)},nb{std::cos(b),std::sin(b)};quad(c+na*(bore+3),outer(a),outer(b),c+nb*(bore+3),M::Aluminum);}
        annulus(c,bore,bore+5,M::PolishedAluminum,count);++geometry.mounting_holes;
    }
    void cable(const std::vector<Vec2d>& path,double radius,M material,int bands=5){
        if(path.size()<2)return;std::vector<Vec2d> normals;for(size_t i=0;i<path.size();++i){auto tangent=i==0?path[1]-path[0]:i+1==path.size()?path[i]-path[i-1]:path[i+1]-path[i-1];double length=tangent.length();normals.push_back(length>1e-9?Vec2d{-tangent.y/length,tangent.x/length}:Vec2d{0,1});}
        for(size_t i=1;i<path.size();++i)for(int band=0;band<bands;++band){double f0=-std::cos(PI*band/bands),f1=-std::cos(PI*(band+1)/bands);auto v=[&](size_t j,double f){auto n=normals[j];return vertex(path[j]+n*(radius*f),material,n.x*f*.85,-n.y*f*.85,std::sqrt(std::max(.02,1-f*f*.72)));};triangle(v(i-1,f0),v(i,f0),v(i,f1));triangle(v(i-1,f0),v(i,f1),v(i-1,f1));}
    }
    void strap(double x,double y,double w,double h){plate(x,y,w,h,3,M::Aluminum,3.5);for(double a:{x+8,x+w-8})for(double b:{y+5,y+h-5})if(detail)screw(a,b,2.5);++geometry.metal_straps;}
};
}
bool is_battery_definition(const Json& d){return text(d,"batteryVariant")=="orbital-5kwh";}
BatteryVisualGeometry battery_visual_geometry(const Json& d,bool detail){
    const double width=number(d,"width",1.845),height=number(d,"height",1.410);if(width<=0||height<=0||!std::isfinite(width)||!std::isfinite(height))throw std::invalid_argument("Invalid battery dimensions");Builder b{{},width,height,detail};
    // Photo registration is against the hardware bounds, never the white PNG
    // background. All cover contours, screws and harnesses are real triangles.
    for(double x:{100.,1152.})for(double y:{224.,1007.})b.lug({x,y},35,y<600?36:37);
    b.polygon({{74,255},{130,254},{158,285},{1110,285},{1139,253},{1182,257},{1166,309},{1166,918},{1182,973},{1136,978},{1108,944},{156,944},{127,978},{73,974},{92,917},{92,311}},M::Aluminum);
    b.plate(91,279,1081,670,22,M::Aluminum,7);
    b.plate(113,295,1028,638,19,M::Insulator,3);
    b.plate(125,300,1010,628,17,M::Aluminum,4);
    for(double y:{249.,963.}){
        const double sign=y<600?1:-1;
        b.cable({{221,y-5*sign},{271,y-9*sign},{330,y-2*sign},{420,y-5*sign},{505,y-8*sign},{605,y-5*sign},{705,y-4*sign},{806,y-7*sign},{912,y-2*sign},{1036,y-5*sign}},18,M::Kapton,detail?6:3);
        for(int strand=0;strand<3;++strand)b.cable({{216,y+strand*5.-5},{392,y+strand*5.-4},{563,y+strand*5.-5},{753,y+strand*5.-3},{1038,y+strand*5.-4}},5.4,M::Cable,detail?4:2);
        for(double x:{331.,545.,797.,1029.})b.cable({{x-8,y-17},{x-7,y+17}},7,M::Kapton,3);
        for(double x:{349.,490.,717.,842.})b.strap(x,y-30,63,58);
        b.strap(150,y-28,62,55);b.strap(1040,y-27,63,54);++b.geometry.cable_bundles;
    }
    // Three dark covers and three machined-metal covers, registered to their
    // unequal real widths and notches rather than a generic six-cell grid.
    b.plate(133,302,334,326,23,M::Aluminum,4);b.plate(149,328,312,266,11,M::BlackCoating,3);++b.geometry.panel_covers;
    b.plate(469,301,337,327,23,M::Aluminum,4);b.plate(477,328,304,266,11,M::BlackCoating,3);++b.geometry.panel_covers;
    b.plate(807,303,306,331,22,M::Aluminum,4);b.plate(817,325,284,306,12,M::Aluminum,3);++b.geometry.panel_covers;
    b.plate(144,637,361,287,22,M::Aluminum,4);b.plate(178,668,306,222,12,M::BlackCoating,3);++b.geometry.panel_covers;
    b.plate(509,638,302,286,23,M::Aluminum,4);
    b.polygon({{548,654},{778,654},{791,668},{791,754},{728,754},{714,768},{714,852},{731,867},{791,867},{791,888},{777,904},{547,904},{529,888},{529,672}},M::Insulator);
    b.polygon({{550,658},{775,658},{787,670},{787,750},{727,750},{710,768},{710,853},{729,871},{787,871},{787,887},{775,900},{549,900},{534,886},{534,674}},M::Aluminum);++b.geometry.panel_covers;
    b.plate(814,639,298,284,22,M::Aluminum,4);b.plate(823,654,276,247,13,M::Aluminum,3);++b.geometry.panel_covers;
    // Kapton continuity tape down the cover seam, with separate folded tabs.
    b.polygon({{450,308},{469,300},{481,307},{479,337},{474,365},{477,402},{472,443},{478,487},{472,526},{476,565},{472,601},{478,625},{466,642},{451,628},{454,589},{451,551},{456,511},{452,470},{456,431},{451,394},{455,357}},M::Kapton);
    b.cable({{462,313},{460,364},{464,420},{459,475},{464,529},{461,581},{464,628}},3.2,M::Kapton,4);
    for(auto tab:std::vector<std::array<double,4>>{{205,304,26,44},{205,578,26,37},{683,326,33,23},{684,577,29,39},{400,638,34,46}})b.plate(tab[0],tab[1],tab[2],tab[3],1,M::Kapton,.6);
    // Recessed gold connector islands and two real circular receptacles each.
    for(auto c:std::vector<Vec2d>{{1076,519},{750,815}}){b.plate(c.x-24,c.y-52,48,108,7,M::Aluminum,3);b.plate(c.x-21,c.y-39,42,78,3,M::Kapton,1);for(double y:{c.y-15,c.y+15}){b.annulus({c.x,y},7,12,M::Fastener,detail?20:10);b.disc({c.x,y},7,M::Socket,detail?20:10);if(detail){b.annulus({c.x,y},3.5,5,M::GoldContact,12);b.disc({c.x,y},3.5,M::Socket,12);}}for(double x:{c.x-16,c.x+16})b.screw(x,c.y-46,5);}
    // Left-side connector stack: a large ribbed power connector and two smaller
    // sockets. No arbitrary status LED or white dots are added to the reference.
    b.plate(29,637,63,91,15,M::Cable,3);for(double x:{39.,49.,60.,72.,83.})b.cable({{x,646},{x,719}},2.2,M::Socket,3);
    for(double y:{762.,830.}){b.plate(46,y,46,53,9,M::Socket,2);b.plate(48,y+10,37,33,5,M::Cable,1.2);for(double x:{54.,64.,75.})b.cable({{x,y+13},{x,y+40}},1,M::GoldContact,2);}
    for(double x:{83.,1170.})for(double y:{352.,605.,849.}){b.plate(x-8,y-19,17,38,3,M::Aluminum,2);b.cable({{x-10,y},{x+9,y}},8,M::Fastener,5);}
    const std::vector<Vec2d> screws={{118,290},{118,351},{118,485},{120,609},{121,702},{121,849},{118,914},{1138,290},{1133,354},{1132,486},{1132,609},{1131,707},{1130,850},{1132,915},{166,311},{285,309},{428,309},{497,307},{556,308},{695,310},{804,289},{842,308},{1081,310},{147,619},{167,635},{284,637},{358,647},{494,635},{555,638},{697,636},{832,650},{1071,650},{166,914},{286,917},{422,916},{494,916},{554,916},{695,917},{803,916},{842,913},{1070,911},{797,343},{797,482},{797,611},{192,263},{1058,263},{192,966},{1058,966},{104,288},{1151,288},{104,911},{1151,911}};
    for(size_t i=0;i<screws.size();++i)if(detail||i%2==0)b.screw(screws[i].x,screws[i].y,i>=48?13:10);
    if(detail){for(auto p:std::vector<Vec2d>{{140,334},{141,565},{393,312},{407,312},{633,614},{647,614},{1034,311},{1046,311},{161,747},{817,783},{1094,741}})b.disc(p,2,M::Socket,6);for(double y:{338.,475.,611.,708.,846.}){b.cable({{96,y-23},{96,y+23}},1.6,M::Insulator,2);b.cable({{1158,y-23},{1158,y+23}},1.6,M::Insulator,2);}}
    return std::move(b.geometry);
}
std::vector<std::vector<Vec2d>> battery_collision_geometry(const Json& d){
    const double w=number(d,"width",1.845),h=number(d,"height",1.410);auto map=[&](double x,double y){return Vec2d{(x-608.)/1160.*w,(616.-y)/856.*h};};std::vector<std::vector<Vec2d>> out;
    auto polygon=[&](std::initializer_list<Vec2d> pixels){std::vector<Vec2d> ring;for(auto q:pixels)ring.push_back(map(q.x,q.y));out.push_back(std::move(ring));};
    polygon({{109,279},{1150,279},{1172,303},{1172,925},{1148,949},{111,949},{91,925},{91,303}});
    polygon({{145,216},{1105,216},{1105,282},{145,282}});polygon({{145,930},{1105,930},{1105,994},{145,994}});
    for(double x:{100.,1152.})for(double y:{224.,1007.}){const double r=y<600?36:37;polygon({{x-25,y-r},{x+25,y-r},{x+35,y-27},{x+35,y+27},{x+25,y+r},{x-35,y+r},{x-35,y-27}});}
    // Separate convex proxies retain the gap underneath the large connector;
    // a single L-shaped ring is invalid for SAT and a convex hull fills it.
    polygon({{29,646},{90,637},{90,730},{47,730},{29,722}});
    polygon({{47,730},{90,730},{90,883},{47,883}});return out;
}
}
