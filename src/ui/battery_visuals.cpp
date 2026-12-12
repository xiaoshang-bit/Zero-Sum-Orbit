#include "battery_visuals.hpp"
#include <set>
#include <stdexcept>
namespace godot {
using namespace moonflight;
std::vector<NtrVisualTriangle> battery_visual_triangles(const Json& definition,bool detail){
    const auto shape=battery_visual_geometry(definition,detail);std::vector<NtrVisualTriangle> out;out.reserve(shape.triangles.size());
    for(const auto& triangle:shape.triangles){NtrVisualTriangle t;for(size_t i=0;i<3;++i){const auto& v=triangle[i];t[i]={v.point,v.uv.x,v.uv.y,-4.+v.ny,14+int(v.material),v.nx/std::max(.02,v.nz)};}out.push_back(t);}return out;
}
std::string battery_material_shader_source(){return R"BATTERY(
// Dedicated physical finishes for the photographed orbital battery. Coordinates
// are local metres; antialiased detail never samples the reference PNG.
vec3 mf_battery_finish(int material,float axial,vec2 optical,float slope_angle){
    vec2 p=vec2(axial,optical.x);
    float pixel=max(length(dFdx(p)),length(dFdy(p)));
    float ny=clamp(optical.y+4.0,-.97,.97);
    float tangent=tan(clamp(slope_angle,-1.55,1.55));
    float nz=sqrt(max(.0001,(1.0-ny*ny)/(1.0+tangent*tangent)));
    vec3 normal=normalize(vec3(tangent*nz,ny,nz));
    vec3 micro=ntr_detail(p,1700.0,1907,pixel);
    vec3 fine=ntr_detail(p,4800.0,1931,pixel);
    vec3 stipple=ntr_detail(p,350.0,1901,pixel);
    vec2 brush=p*vec2(.075,1.0);
    float brush_pixel=max(length(dFdx(brush)),length(dFdy(brush)));
    vec3 brushing=ntr_detail(brush,2100.0,1933,brush_pixel);
    vec3 tool_marks=ntr_detail(brush,390.0,1943,brush_pixel);
    // Inputs below are linear reflectances. The same soft display response as
    // the other metal hardware is applied once at the end; raw HDR reflection
    // must never be returned directly and clipped to flat white.
    vec3 color=vec3(.38,.405,.43);float roughness=.49,variation=.975+.08*(tool_marks.x-.5)+.025*(micro.x-.5);
    normal=normalize(normal+vec3(brushing.y*.000018+tool_marks.y*.000045,brushing.z*.000045+tool_marks.z*.00010,0.0));
    if(material==1){color=vec3(.55,.575,.61);roughness=.28;variation=.985+.025*(brushing.x-.5);}
    if(material==2){
        // The black covers are a fine stippled coating, not a flat void or a
        // repeating checker. Fine grain fades continuously below pixel size.
        color=vec3(.012,.013,.014);roughness=.80;
        variation=.82+.36*stipple.x+.10*(micro.x-.5)+.06*(fine.x-.5);
        normal=normalize(normal+vec3(stipple.y*.00035+micro.y*.000075,stipple.z*.00035+micro.z*.000075,0.0));
    }
    if(material==3){
        // Amber aluminized Kapton preserves the photographed sharp folded
        // glints without painting a repeating bitmap across the frame.
        color=vec3(.54,.245,.008);roughness=.24;
        float phase=p.x*370.0+p.y*53.0+sin(p.y*83.0)*1.4;
        float resolved=1.0-smoothstep(.6,2.8,fwidth(phase));
        float folds=sin(phase)*resolved;
        vec3 creases=ntr_detail(p*vec2(1.0,.33),240.0,1949,pixel);
        normal=normalize(normal+vec3(folds*.25,creases.y*.00035,0.0));
        variation=.73+.31*creases.x+.14*folds;
    }
    if(material==4){
        color=vec3(.005,.006,.007);roughness=.64;
        float phase=p.x*1800.0+p.y*93.0;
        float resolved=1.0-smoothstep(.5,2.4,fwidth(phase));
        variation=.94+.08*micro.x+.035*cos(phase)*resolved;
    }
    if(material==5)return ntr_display(vec3(.003,.004,.005)*(.96+.07*micro.x));
    if(material==6){color=vec3(.52,.54,.57);roughness=.29;variation=.98+.035*micro.x;}
    if(material==7){color=vec3(.43,.26,.07);roughness=.28;variation=.98+.025*micro.x;}
    if(material==8){color=vec3(.035,.043,.050);roughness=.73;variation=.97+.06*micro.x;}
    roughness=clamp(roughness*mf_roughness_scale+.025*(brushing.x-.5),.18,.90);
    vec3 reflection=ntr_reflection(normal,roughness);
    vec3 result=color*reflection*variation+vec3(.0025);
    if(material==3)result+=ntr_reflection(normal,.16)*vec3(.018,.010,.002);
    return ntr_display(result);
}
)BATTERY";}
Json battery_visual_self_test(){
    int checks=0;auto check=[&](bool yes,const char* reason){++checks;if(!yes)throw std::runtime_error(std::string("Battery visual: ")+reason);};const double width=1.845,height=1.410;Json definition={{"batteryVariant","orbital-5kwh"},{"width",width},{"height",height}};
    check(is_battery_definition(definition),"new battery variant selects authored geometry");
    auto full=battery_visual_geometry(definition,true),plain=battery_visual_geometry(definition,false);
    check(full.panel_covers==6&&full.mounting_holes==4&&full.cable_bundles==2,"reference has six real covers, four open ears and two external cable bundles");
    check(full.fasteners>=50&&full.metal_straps>=12,"machined screws and metal harness restraints are explicit geometry");check(full.triangles.size()>plain.triangles.size()&&full.triangles.size()<30000,"bounded detail levels preserve primary hardware");
    const auto triangles=battery_visual_triangles(definition,true);check(triangles.size()==full.triangles.size(),"shared-cache conversion retains every authored triangle");
    std::set<int> materials;bool finite=true,bounded=true;for(const auto& triangle:triangles)for(const auto& vertex:triangle){finite&=std::isfinite(vertex.point.x)&&std::isfinite(vertex.point.y)&&std::isfinite(vertex.axial)&&std::isfinite(vertex.across)&&std::isfinite(vertex.radius)&&std::isfinite(vertex.slope);bounded&=std::abs(vertex.point.x)<=width/2+.000001&&std::abs(vertex.point.y)<=height/2+.000001;materials.insert(vertex.material);}check(finite,"all shared procedural attributes are finite");check(bounded,"geometry is bounded by hardware dimensions rather than the PNG canvas");
    check(materials.size()==9&&*materials.begin()==14&&*materials.rbegin()==22,"battery finishes occupy their own shader namespace");
    auto hit=[](Vec2d p,const BatteryVisualTriangle& triangle){auto cross=[](Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;};double a=cross(triangle[1].point-triangle[0].point,p-triangle[0].point),b=cross(triangle[2].point-triangle[1].point,p-triangle[1].point),c=cross(triangle[0].point-triangle[2].point,p-triangle[2].point);return (a>=-1e-12&&b>=-1e-12&&c>=-1e-12)||(a<=1e-12&&b<=1e-12&&c<=1e-12);};
    for(double x:{100.,1152.})for(double y:{224.,1007.}){Vec2d center{(x-608.)/1160.*width,(616.-y)/856.*height};bool closed=false;for(const auto& triangle:full.triangles)closed|=hit(center,triangle);check(!closed,"corner mounting bore is truly open geometry");}
    auto collision=battery_collision_geometry(definition);size_t vertices=0;bool convex=true;for(const auto& ring:collision){vertices+=ring.size();double orientation=0;for(size_t i=0;i<ring.size();++i){const auto a=ring[(i+1)%ring.size()]-ring[i],b=ring[(i+2)%ring.size()]-ring[(i+1)%ring.size()];const double turn=a.x*b.y-a.y*b.x;if(std::abs(turn)<=1e-12)continue;if(orientation==0)orientation=turn;else if(turn*orientation<0)convex=false;}convex&=orientation!=0;}check(convex,"every medium-detail SAT proxy is genuinely convex rather than an L-shaped outline");check(collision.size()<=9&&vertices<=64,"physics uses a moderate proxy independent of manufacturing detail");
    const Vec2d notch{(35.-608.)/1160.*width,(616.-800.)/856.*height};bool notch_filled=false;for(const auto& ring:collision){bool positive=false,negative=false;for(size_t i=0;i<ring.size();++i){const auto a=ring[(i+1)%ring.size()]-ring[i],b=notch-ring[i];const double turn=a.x*b.y-a.y*b.x;positive|=turn>1e-12;negative|=turn< -1e-12;}notch_filled|=!(positive&&negative);}check(!notch_filled,"convex decomposition leaves the real connector notch open instead of filling it with a hull");
    auto enlarged=definition;enlarged["width"]=2*width;auto big=battery_visual_geometry(enlarged,false);check(big.triangles.size()==plain.triangles.size(),"dimensions preserve topology instead of forcing zoom-dependent rebuilding");
    bool resized=true;for(size_t i=0;i<plain.triangles.size();++i)for(size_t j=0;j<3;++j)resized&=std::abs(big.triangles[i][j].point.x-2*plain.triangles[i][j].point.x)<1e-12&&std::abs(big.triangles[i][j].point.y-plain.triangles[i][j].point.y)<1e-12;check(resized,"physical resizing transforms every cover, cable, connector and mounting ear consistently");
    return {{"passed",true},{"assertions",checks},{"detailedTriangles",full.triangles.size()},{"plainTriangles",plain.triangles.size()},{"fasteners",full.fasteners},{"mountingBores",full.mounting_holes},{"metalStraps",full.metal_straps},{"collisionPieces",collision.size()},{"collisionVertices",vertices},{"scope","native triangle geometry and real open bores; bounded medium collision proxy; exact indexed shader attributes and physical resizing; no bitmap sampling"}};
}
}
