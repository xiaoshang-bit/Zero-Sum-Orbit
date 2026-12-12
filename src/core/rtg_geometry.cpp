#include "rtg_geometry.hpp"
#include <stdexcept>
namespace moonflight {
namespace {
using M=RtgMaterial;
constexpr double metres_per_pixel=.65/285.;
struct Reference {
    const char* variant;
    double xmin,ymin,xmax,ymax;
    double core_left,core_right,core_top,core_bottom;
    double cap_left,cap_right,cap_top,cap_bottom;
    double head_left,head_right,head_top,head_bottom;
    double foot_left,foot_right,foot_top,foot_bottom;
    double fin_top,fin_bottom;
    std::vector<double> left_edges,right_edges,clamp_rows,rail_bolt_rows;
};
const Reference& reference(const Json& d){
    static const Reference small{"050",20,270,240,555,101,155,299,543,88,168,282,300,115,140,270,282,66,192,543,555,299,528,{20,44,88,101},{155,169,213,240},{310,417,507},{331,415,500}};
    static const Reference medium{"150",309,186,561,555,409,464,218,541,388,485,198,218,425,447,186,198,363,510,541,555,219,514,{309,340,385,409},{464,486,534,561},{234,346,495},{248,361,475}};
    static const Reference large{"500",606,17,932,555,738,801,54,540,713,824,30,54,753,786,17,30,680,858,540,555,54,516,{606,628,671,710,738},{801,831,870,912,932},{76,188,307,425,495},{86,178,289,401,484}};
    const auto v=text(d,"rtgVariant");if(v=="050")return small;if(v=="150")return medium;if(v=="500")return large;
    throw std::invalid_argument("Unknown reference RTG variant: "+v);
}
struct Dimensions {double width,height,sx,sy,cx,cy;};
Dimensions dimensions(const Json& d,const Reference& r){
    const double w=number(d,"width",(r.xmax-r.xmin)*metres_per_pixel),h=number(d,"height",(r.ymax-r.ymin)*metres_per_pixel);
    if(!std::isfinite(w)||!std::isfinite(h)||w<=0||h<=0||w>200||h>200)throw std::invalid_argument("Invalid reference RTG dimensions");
    return {w,h,w/(r.xmax-r.xmin),h/(r.ymax-r.ymin),(r.xmin+r.xmax)/2,(r.ymin+r.ymax)/2};
}
double cross(Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;}
std::vector<Vec2d> clip_polygon(std::vector<Vec2d> points,const std::vector<Vec2d>& outline){
    for(size_t i=0;i<outline.size()&&!points.empty();++i){
        const auto a=outline[i],edge=outline[(i+1)%outline.size()]-a;std::vector<Vec2d> kept;
        for(size_t j=0;j<points.size();++j){const auto p=points[j],q=points[(j+1)%points.size()];const double dp=cross(edge,p-a),dq=cross(edge,q-a);const bool ip=dp>=-1e-9,iq=dq>=-1e-9;if(ip)kept.push_back(p);if(ip!=iq)kept.push_back(p+(q-p)*(dp/(dp-dq)));}
        points=std::move(kept);
    }return points;
}
struct Builder {
    const Reference& ref;Dimensions dims;bool detail;RtgVisualGeometry geometry;
    Vec2d at(Vec2d p)const{return {(p.x-dims.cx)*dims.sx,(dims.cy-p.y)*dims.sy};}
    RtgVisualVertex vertex(Vec2d p,M m,double nx=0,double ny=0,double nz=1)const{auto q=at(p);return {q,q,nx,ny,nz,m};}
    void triangle(RtgVisualVertex a,RtgVisualVertex b,RtgVisualVertex c){if(std::abs(cross(b.point-a.point,c.point-a.point))>1e-16)geometry.triangles.push_back({a,b,c});}
    void quad(Vec2d a,Vec2d b,Vec2d c,Vec2d d,M material,double nx=0,double ny=0,double nz=1){auto v=[&](Vec2d p){return vertex(p,material,nx,ny,nz);};triangle(v(a),v(b),v(c));triangle(v(a),v(c),v(d));}
    void polygon(const std::vector<Vec2d>& p,M material,double nx=0,double ny=0,double nz=1){
        if(p.size()<3)return;std::vector<Vec2d> points=p;double area=0;for(size_t i=0;i<points.size();++i)area+=cross(points[i],points[(i+1)%points.size()]);if(area<0)std::reverse(points.begin(),points.end());
        auto inside=[](Vec2d p,Vec2d a,Vec2d b,Vec2d c){return cross(b-a,p-a)>=-1e-9&&cross(c-b,p-b)>=-1e-9&&cross(a-c,p-c)>=-1e-9;};
        auto v=[&](Vec2d q){return vertex(q,material,nx,ny,nz);};
        for(size_t guard=0;points.size()>3&&guard<128;++guard){bool cut=false;for(size_t i=0;i<points.size();++i){size_t a=(i+points.size()-1)%points.size(),c=(i+1)%points.size();if(cross(points[i]-points[a],points[c]-points[i])<=1e-9)continue;bool blocked=false;for(size_t j=0;j<points.size();++j)if(j!=a&&j!=i&&j!=c&&inside(points[j],points[a],points[i],points[c])){blocked=true;break;}if(blocked)continue;triangle(v(points[a]),v(points[i]),v(points[c]));points.erase(points.begin()+i);cut=true;break;}if(!cut)throw std::runtime_error("Invalid reference RTG contour");}
        if(points.size()==3)triangle(v(points[0]),v(points[1]),v(points[2]));
    }
    void rect(double x,double y,double w,double h,M material,double bevel=0){
        if(w<=0||h<=0)return;quad({x,y},{x+w,y},{x+w,y+h},{x,y+h},material);
        bevel=std::min({bevel,w*.2,h*.2});if(bevel<=0)return;
        quad({x,y},{x+w,y},{x+w-bevel,y+bevel},{x+bevel,y+bevel},M::PolishedMetal,0,.60,.8);
        quad({x,y},{x+bevel,y+bevel},{x+bevel,y+h-bevel},{x,y+h},M::PolishedMetal,-.64,0,.7683749);
        quad({x,y+h},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+bevel,y+h-bevel},M::BrushedMetal,0,-.6,.8);
        quad({x+w,y},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+w-bevel,y+bevel},M::BrushedMetal,.64,0,.7683749);
    }
    void clipped_rect(double x,double y,double w,double h,M material,double bevel,const std::vector<Vec2d>& outline){
        auto face=[&](std::vector<Vec2d> points,M finish,double nx=0,double ny=0,double nz=1){polygon(clip_polygon(std::move(points),outline),finish,nx,ny,nz);};
        face({{x,y},{x+w,y},{x+w,y+h},{x,y+h}},material);
        bevel=std::min({bevel,w*.2,h*.2});if(bevel<=0)return;
        face({{x,y},{x+w,y},{x+w-bevel,y+bevel},{x+bevel,y+bevel}},M::PolishedMetal,0,.60,.8);
        face({{x,y},{x+bevel,y+bevel},{x+bevel,y+h-bevel},{x,y+h}},M::PolishedMetal,-.64,0,.7683749);
        face({{x,y+h},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+bevel,y+h-bevel}},M::BrushedMetal,0,-.6,.8);
        face({{x+w,y},{x+w,y+h},{x+w-bevel,y+h-bevel},{x+w-bevel,y+bevel}},M::BrushedMetal,.64,0,.7683749);
    }
    void cylinder(double left,double right,double top,double bottom,M material,int count=0){
        const double center=(left+right)/2,radius=(right-left)/2;const int n=count?count:detail?32:12;
        for(int i=0;i<n;++i){double a=-PI/2+PI*i/n,b=-PI/2+PI*(i+1)/n;auto v=[&](double angle,double y){return vertex({center+radius*std::sin(angle),y},material,std::sin(angle),0,std::cos(angle));};triangle(v(a,top),v(b,top),v(b,bottom));triangle(v(a,top),v(b,bottom),v(a,bottom));}
    }
    void disc(Vec2d center,double radius,M material,int count=12,double nx=0,double ny=0,double nz=1){for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;triangle(vertex(center,material,nx,ny,nz),vertex(center+Vec2d{std::cos(a),std::sin(a)}*radius,material,nx,ny,nz),vertex(center+Vec2d{std::cos(b),std::sin(b)}*radius,material,nx,ny,nz));}}
    void ring(Vec2d center,double inner,double outer,M material,int count=12){for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;auto v=[&](double angle,double r){return vertex(center+Vec2d{std::cos(angle),std::sin(angle)}*r,material,std::cos(angle)*.55,-std::sin(angle)*.55,.8351647);};triangle(v(a,inner),v(a,outer),v(b,outer));triangle(v(a,inner),v(b,outer),v(b,inner));}}
    void screw(double x,double y,double radius){
        Vec2d p{x,y};const int n=detail?12:6;disc(p,radius*1.16,M::Recess,n);ring(p,radius*.54,radius,M::Fastener,n);disc(p,radius*.53,M::Recess,6);
        if(detail){ring(p,radius*.15,radius*.34,M::PolishedMetal,6);disc(p,radius*.15,M::Recess,6);}
        ++geometry.fasteners;
    }
    void fins(){
        const bool large=std::string_view(ref.variant)=="500";const double chamfer=large?14:0;
        auto side=[&](const std::vector<double>& edges,bool left){
            std::vector<std::vector<Vec2d>> faces;
            for(size_t i=0;i+1<edges.size();++i){const double x0=edges[i],x1=edges[i+1],gap=0;double normal=left?(i%2?-.36:.20):(i%2?.36:-.20);std::vector<Vec2d> p{{x0+gap,ref.fin_top},{x1,ref.fin_top},{x1,ref.fin_bottom},{x0+gap,ref.fin_bottom}};
                if(large&&((left&&i==0)||(!left&&i+2==edges.size()))){if(left)p={{x0,ref.fin_top+chamfer},{x0+chamfer,ref.fin_top},{x1,ref.fin_top},{x1,ref.fin_bottom},{x0+chamfer,ref.fin_bottom},{x0,ref.fin_bottom-chamfer}};else p={{x0+gap,ref.fin_top},{x1-chamfer,ref.fin_top},{x1,ref.fin_top+chamfer},{x1,ref.fin_bottom-chamfer},{x1-chamfer,ref.fin_bottom},{x0+gap,ref.fin_bottom}};}
                polygon(p,M::DarkFin,normal,0,std::sqrt(1-normal*normal));faces.push_back(p);++geometry.fin_panels;
            }
            // The front projection has several radial fins overlapping. Their
            // narrow exposed edges are real strips, not a repeated texture.
            for(size_t i=1;i<edges.size();++i){const double x=edges[i]-(i+1==edges.size()?1.9:2.6),w=i+1==edges.size()?1.9:4.2;
                if(large&&!left&&i+1==edges.size())clipped_rect(x,ref.fin_top,w,ref.fin_bottom-ref.fin_top,M::FinEdge,detail?.65:0,faces.back());
                else rect(x,ref.fin_top,w,ref.fin_bottom-ref.fin_top,M::FinEdge,detail?.65:0);
                ++geometry.edge_rails;
                bool bolt_rail=large?(left?(i==1||i==2):(i==2||i==3)):(left?i==1:i+2==edges.size());
                if(bolt_rail)for(double y:ref.rail_bolt_rows)screw(x+w*.5,y,large?2.35:2.15);
            }
            // Hairline crown/end seams belong to each continuous fin and stay
            // straight in the 2D orthographic view.
            if(detail)for(size_t i=0;i+1<edges.size();++i){
                const double x0=edges[i]+2,x1=edges[i+1]-2,y0=ref.fin_top+.3,y1=y0+.55;
                // Crown seams belong only to the metal beneath them. The
                // outermost RTG-500 fins have real 14 px cut-off corners.
                polygon(clip_polygon({{x0,y0},{x1,y0},{x1,y1},{x0,y1}},faces[i]),M::FinEdge);
            }
        };side(ref.left_edges,true);side(ref.right_edges,false);
    }
    void braces(){
        const double left=ref.core_left,right=ref.core_right,top=ref.fin_bottom,bottom=ref.foot_top;
        polygon({{left-9,top-1},{left-2,top-1},{left+1,bottom},{left-17,bottom}},M::BrushedMetal,-.36,0,.9329523);++geometry.base_braces;
        polygon({{right+2,top-1},{right+9,top-1},{right+18,bottom},{right-1,bottom}},M::BrushedMetal,.36,0,.9329523);++geometry.base_braces;
        if(detail){polygon({{left-9,top+1},{left-6,top+1},{left-12,bottom},{left-16,bottom}},M::PolishedMetal,-.52,0,.8541663);polygon({{right+6,top+1},{right+9,top+1},{right+16,bottom},{right+12,bottom}},M::PolishedMetal,.52,0,.8541663);}
    }
    void clamps(){
        const double radius=std::string_view(ref.variant)=="500"?2.1:1.85;
        const double half_width=4.4,half_height=12.0;
        for(double y:ref.clamp_rows)for(double x:{ref.core_left+2.,ref.core_right-2.}){
            rect(x-half_width,y-half_height,half_width*2,half_height*2,M::Recess,.6);
            rect(x-half_width+.9,y-half_height+.8,half_width*2-1.8,half_height*2-1.6,M::BrushedMetal,detail?.9:.4);
            // Two independent bolts and the folded metal bridge connect the
            // inner fin edge to the thermoelectric-generator casing.
            rect(x-1.5,y-2.0,3.0,4.0,M::PolishedMetal,.4);
            screw(x,y-6.5,radius);screw(x,y+6.5,radius);++geometry.clamp_brackets;
        }
    }
    void build(){
        fins();
        // Rear support ring is partly occluded by the upright canister.
        braces();
        cylinder(ref.core_left,ref.core_right,ref.core_top,ref.core_bottom,M::BrushedMetal);
        cylinder(ref.cap_left,ref.cap_right,ref.cap_top,ref.cap_bottom,M::BrushedMetal,detail?24:10);
        rect(ref.cap_left+.3,ref.cap_top,ref.cap_right-ref.cap_left-.6,1.0,M::PolishedMetal);
        rect(ref.cap_left+.3,ref.cap_bottom-1,ref.cap_right-ref.cap_left-.6,.7,M::Recess);
        cylinder(ref.head_left,ref.head_right,ref.head_top,ref.head_bottom,M::PolishedMetal,detail?16:8);
        rect(ref.head_left,ref.head_top,ref.head_right-ref.head_left,.9,M::PolishedMetal);
        rect(ref.head_left,ref.head_top+3,ref.head_right-ref.head_left,.7,M::Recess);
        if(detail)rect(ref.head_left+.5,ref.head_bottom-2,ref.head_right-ref.head_left-1,.55,M::PolishedMetal);
        // The large source shows one horizontal shell joint. It is kept local
        // to that design rather than pasted repeatedly on every canister.
        if(std::string_view(ref.variant)=="500"){rect(ref.core_left+1,355,ref.core_right-ref.core_left-2,.8,M::Recess);if(detail)rect(ref.core_left+1,356.1,ref.core_right-ref.core_left-2,.55,M::PolishedMetal);}
        clamps();
        const double port_x=(ref.core_left+ref.core_right)/2,port_y=ref.foot_top-8;
        rect(port_x-5,port_y-3,10,7,M::PolishedMetal,1);rect(port_x-3,port_y-1.5,6,5.5,M::Recess,.2);
        if(detail){rect(port_x-1.5,port_y+2,3,.8,M::Fastener);rect(ref.core_left+1,ref.foot_top-2,ref.core_right-ref.core_left-2,.7,M::Recess);}
        // The mounting flange is a flat front-view band; no open elliptical
        // cap or fake perspective disc is introduced.
        cylinder(ref.foot_left,ref.foot_right,ref.foot_top,ref.foot_bottom,M::BrushedMetal,detail?32:12);
        rect(ref.foot_left+1,ref.foot_top,ref.foot_right-ref.foot_left-2,1.1,M::PolishedMetal);
        rect(ref.foot_left+1,ref.foot_bottom-1.0,ref.foot_right-ref.foot_left-2,.6,M::Recess);
    }
};
std::vector<Vec2d> convex_hull(std::vector<Vec2d> points){
    std::sort(points.begin(),points.end(),[](Vec2d a,Vec2d b){return a.x<b.x||(a.x==b.x&&a.y<b.y);});std::vector<Vec2d> out;
    for(auto p:points){while(out.size()>1&&cross(out.back()-out[out.size()-2],p-out.back())<=0)out.pop_back();out.push_back(p);}const size_t lower=out.size();for(size_t i=points.size()-1;i-- >0;){auto p=points[i];while(out.size()>lower&&cross(out.back()-out[out.size()-2],p-out.back())<=0)out.pop_back();out.push_back(p);}out.pop_back();return out;
}
}
bool is_rtg_definition(const Json& d){const auto v=text(d,"rtgVariant");return text(d,"generatorKind")=="rtg"&&(v=="050"||v=="150"||v=="500");}
RtgVisualGeometry rtg_visual_geometry(const Json& d,bool detail){const auto& r=reference(d);Builder builder{r,dimensions(d,r),detail,{}};builder.build();return std::move(builder.geometry);}
std::vector<std::vector<Vec2d>> rtg_collision_geometry(const Json& d){
    const auto& r=reference(d);Builder b{r,dimensions(d,r),false,{}};std::vector<std::vector<Vec2d>> rings;
    auto poly=[&](std::vector<Vec2d> p){for(auto& q:p)q=b.at(q);rings.push_back(std::move(p));};
    poly({{r.core_left,r.core_top},{r.core_right,r.core_top},{r.core_right,r.core_bottom},{r.core_left,r.core_bottom}});
    poly(convex_hull({{r.cap_left,r.cap_top},{r.head_left,r.head_top},{r.head_right,r.head_top},{r.cap_right,r.cap_top},{r.cap_right,r.cap_bottom},{r.cap_left,r.cap_bottom}}));
    const bool chamfer=std::string_view(r.variant)=="500";
    if(chamfer){poly({{r.xmin,r.fin_top+14},{r.xmin+14,r.fin_top},{r.core_left,r.fin_top},{r.core_left,r.fin_bottom},{r.xmin+14,r.fin_bottom},{r.xmin,r.fin_bottom-14}});poly({{r.core_right,r.fin_top},{r.xmax-14,r.fin_top},{r.xmax,r.fin_top+14},{r.xmax,r.fin_bottom-14},{r.xmax-14,r.fin_bottom},{r.core_right,r.fin_bottom}});}
    else{poly({{r.xmin,r.fin_top},{r.core_left,r.fin_top},{r.core_left,r.fin_bottom},{r.xmin,r.fin_bottom}});poly({{r.core_right,r.fin_top},{r.xmax,r.fin_top},{r.xmax,r.fin_bottom},{r.core_right,r.fin_bottom}});}
    poly({{r.foot_left,r.foot_top},{r.foot_right,r.foot_top},{r.foot_right,r.foot_bottom},{r.foot_left,r.foot_bottom}});
    poly({{r.core_left-9,r.fin_bottom-1},{r.core_left-2,r.fin_bottom-1},{r.core_left+1,r.foot_top},{r.core_left-17,r.foot_top}});
    poly({{r.core_right+2,r.fin_bottom-1},{r.core_right+9,r.fin_bottom-1},{r.core_right+18,r.foot_top},{r.core_right-1,r.foot_top}});
    return rings;
}
Vec2d rtg_mount_point(const Json& d){const auto& r=reference(d);return {0,-dimensions(d,r).height/2};}
}
