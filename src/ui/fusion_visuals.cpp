#include "fusion_visuals.hpp"

namespace godot {
namespace {
using namespace moonflight;
using V=NtrVisualVertex;
using P=Vec2d;

// Shared analytic hardware tags. Disk XY and projected distance to a facet
// seam travel through the same channels used for cylindrical engine normals.
enum Finish {
    Porcelain=70, AlloyTank, CopperTank, BrontoChamber, TitanChamber, FeedTank,
    Silver, Gunmetal, Blackened, Bronze, WhiteMetal, Foil, Throat, Nickel
};

struct Direction {
    double x,y,z;
    Direction midpoint(Direction b) const {
        double u=x+b.x,v=y+b.y,w=z+b.z,r=std::sqrt(u*u+v*v+w*w);
        return {u/r,v/r,w/r};
    }
    double dot(Direction b) const {return x*b.x+y*b.y+z*b.z;}
};

struct Builder {
    // y increases from the attachment towards the exhaust. Conversion is
    // done once, before caching. No canvas pixels enter the material model.
    double centre,top,bottom,sx,sy,half_span;
    bool detail;
    std::vector<NtrVisualTriangle> mesh;
    Builder(const Json& def,bool fine,double left,double right,double first,double last)
        :centre((left+right)*.5),top(first),bottom(last),sx(number(def,"height")/(right-left)),
         sy(number(def,"width")/(last-first)),half_span((right-left)*.5),detail(fine){mesh.reserve(fine?2048:384);}
    V at(P p,int m,double u,double v,double seam=1) const {
        V out{{((top+bottom)*.5-p.y)*sy,(centre-p.x)*sx},u,v,seam,m};
        if(m==Throat){out.nozzle_u=std::clamp(v,0.,1.);out.nozzle_weight_mean=.85;}
        return out;
    }
    void quad(V a,V b,V c,V d){
        mesh.push_back({a,b,c});mesh.push_back({a,c,d});
    }
    void taper(double x,double y,double end,double r,double r2,int m){
        quad(at({x-r,y},m,-1,0),at({x+r,y},m,1,0),at({x+r2,end},m,1,1),at({x-r2,end},m,-1,1));
    }
    void collar(double x,double y,double r,double h,int m){
        taper(x,y-h*.5,y+h*.5,r,r,m);
    }
    void rod(P a,P b,double width,int m){
        const P d=b-a;const double span=d.length();
        if(span<1e-8)return;
        // Below 112 px, retain a legible spine instead of dropping whole
        // longitudinal rails between samples. The full mesh keeps true widths.
        if(!detail)width=std::max(width,std::max(bottom-top,2.*half_span)*.009);
        const P n=P{-d.y,d.x}*(.5*width/span);
        // A rod has a narrow transverse axis. A thin annular collar does not.
        auto endpoint=[&](P p,double u,double v){
            p.x=std::clamp(p.x,centre-half_span,centre+half_span);
            p.y=std::clamp(p.y,top,bottom);
            return at(p,m,u,v,2);
        };
        quad(endpoint(a-n,-1,0),endpoint(a+n,1,0),endpoint(b+n,1,1),endpoint(b-n,-1,1));
    }
    // A projected spherical cap. Restricting the polar angle leaves a flat
    // throat rim at the cut plane, without clipping the whole mesh at runtime.
    void cap(P c,double r,int m,double half_angle=PI){
        const int count=detail?144:36;
        auto point=[&](double a){P p{std::sin(a),-std::cos(a)};return at(c+p*r,m,p.x,p.y);};
        double v=-std::cos(half_angle);
        const auto pivot=at(c+P{0,std::min(0.,v)*r},m,0,std::min(0.,v));
        V previous=point(-half_angle);
        for(int i=1;i<=count;i++){
            auto next=point(half_angle*(2.*i/count-1.));
            mesh.push_back({pivot,previous,next});previous=next;
        }
    }
    // Recursive great-circle midpoints retain the pentagonal meeting points
    // of a geodesic shell. Interpolate a physical joint distance from each
    // edge to its face centre so the lines filter smoothly at any zoom.
    void facet(P c,double r,int m,Direction a,Direction b,Direction d,int level){
        if(std::max({a.z,b.z,d.z})<=0)return;
        if(level){
            const auto ab=a.midpoint(b),bd=b.midpoint(d),da=d.midpoint(a);
            facet(c,r,m,a,ab,da,level-1);facet(c,r,m,b,bd,ab,level-1);
            facet(c,r,m,d,da,bd,level-1);facet(c,r,m,ab,bd,da,level-1);
            return;
        }
        P pts[]={{a.x,a.y},{b.x,b.y},{d.x,d.y}};
        const P mid=(pts[0]+pts[1]+pts[2])/3.;
        auto vertex=[&](P p,double gap){return at(c+p*r,m,p.x,p.y,gap);};
        for(int i=0;i<3;i++){
            P u=pts[i],v=pts[(i+1)%3],edge=v-u;
            double gap=std::abs(edge.x*(mid.y-u.y)-edge.y*(mid.x-u.x))/std::max(edge.length(),1e-9);
            if(gap>1e-8)mesh.push_back({vertex(u,0),vertex(v,0),vertex(mid,gap)});
        }
    }
    void sphere(P c,double r,int m){
        cap(c,r,m);
        if(!detail||(m!=AlloyTank&&m!=CopperTank))return;
        constexpr double a=.525731112119134,b=.850650808352040;
        const Direction ico[]={{0,a,b},{0,-a,b},{0,a,-b},{0,-a,-b},
            {a,b,0},{a,-b,0},{-a,b,0},{-a,-b,0},{b,0,a},{-b,0,a},{b,0,-a},{-b,0,-a}};
        for(int i=0;i<12;i++)for(int j=i+1;j<12;j++)for(int k=j+1;k<12;k++)
            if(ico[i].dot(ico[j])>.44&&ico[i].dot(ico[k])>.44&&ico[j].dot(ico[k])>.44)
                facet(c,r,m,ico[i],ico[j],ico[k],3);
    }
    void tank(int m){
        const P c{0,0};
        if(m==Porcelain){
            collar(0,-.975,.19,.05,Silver);
            sphere(c,.98,m);
            collar(0,-.055,1,.137,Gunmetal);
        }else if(m==AlloyTank){
            collar(0,-.983,.077,.034,Silver);
            sphere(c,.989,m);
            for(int i=-1;i<=1;i++)collar(0,i*.017,1,.017,Nickel);
            for(double side:{-1.,1.}){
                int count=detail?72:20;
                for(int i=0;i<count;i++){
                    auto point=[&](double a){return P{side*.716*std::cos(a),.987*std::sin(a)};};
                    double angle=PI*(double(i)/count-.5);
                    rod(point(angle),point(angle+PI/count),.039,Nickel);
                }
                collar(side*.716,0,.029,.095,Nickel);
            }
        }else{
            sphere(c,.996,m);
            for(double side:{-1.,1.})collar(side*.989,0,.011,.148,Foil);
        }
    }

    // Segmented nozzle ring. The projected axial widths collapse towards
    // the two tangents, with inset shoes and individual captive fasteners.
    void nozzle(double x,double y,double r,double depth,int count){
        taper(x,y,y+depth,r,r*.96,Blackened);
        collar(x,y+depth*.07,r*.99,depth*.095,Silver);
        collar(x,y+depth*.4,r,depth*.55,Throat);
        if(!detail)return;
        for(int i=0;i<count;i++){
            auto offset=[&](double n){return r*std::sin(PI*(n/count-.5));};
            double a=offset(i),b=offset(i+1),mid=x+(a+b)*.5,w=(b-a)*.5;
            collar(mid,y+depth*.41,w*.97,depth*.54,Bronze);
            collar(mid,y+depth*.41,w*.89,depth*.42,Nickel);
            collar(mid,y+depth*.41,w*.54,depth*.25,Gunmetal);
            collar(mid,y+depth*.41,w*.19,depth*.14,Silver);
            double foot=x+(mid-x)*.978;
            taper(foot,y+depth*.74,y+depth*.97,w*.43,w*.34,Throat);
            if(i%2==0)collar(mid,y+depth*.025,w*.1,depth*.075,Blackened);
        }
    }
    void bronto(){
        const double x=380;
        // Reflector, annular neck, supports and three pressure spheres.
        taper(x,153,191,324,78,Gunmetal);
        taper(x,191,204,78,53,Nickel);
        collar(x,154,324,1.55,Silver);
        taper(x,209,273,60,46,Nickel);
        collar(x,206,70,9,Gunmetal);
        for(double y:{218.,246.,268.})collar(x,y,57-(y-218)*.14,3.4,Silver);
        for(double s:{-1.,1.}){
            rod({x+s*53,211},{x+s*28,288},3,Silver);
            rod({x+s*57,218},{x+s*151,303},4,WhiteMetal);
            rod({x+s*151,303},{x+s*191,403},4,Nickel);
            rod({x+s*130,302},{x+s*187,401},3,Blackened);
            if(detail){
                rod({x+s*6,218},{x+s*50,271},2,WhiteMetal);
                rod({x+s*50,211},{x+s*22,267},2,Nickel);
            }
        }
        cap({x,589},267,BrontoChamber,PI*.5);
        for(double y:{336.,363.,453.,546.}){
            double r=std::sqrt(267*267-(589-y)*(589-y));
            collar(x,y,r,1.8,Blackened);
            if(detail)collar(x,y+1.3,r,.75,Silver);
        }
        for(double s:{-1.,1.}){
            sphere({x+s*84,296},40.4,FeedTank);
            collar(x+s*82,295,2.7,81,Gunmetal);
            rod({x+s*52,213},{x+s*70,303},3,Nickel);
            rod({x+s*72,304},{x+s*188,402},3,Silver);
            rod({x+s*189,402},{x+s*129,500},3,Nickel);
            rod({x+s*129,500},{x+s*232,586},3,Nickel);
            rod({x+s*258,499},{x+s*256,585},3,Silver);
            if(detail)rod({x+s*193,402},{x+s*258,499},1.8,Silver);
        }
        sphere({x,296},40.5,FeedTank);
        for(double y:{304.,402.,500.})collar(x,y,y<310?156:y<450?225:260,y==402?10:7.5,Gunmetal);
        for(double s:{-1.,1.}){
            rod({x+s*79,303},{x,402},3,Nickel);
            rod({x,402},{x+s*129,500},3,Silver);
            rod({x+s*129,500},{x,589},3,Nickel);
            collar(x+s*79,303,8,18,Gunmetal);
            collar(x+s*129,500,8,18,Gunmetal);
            collar(x+s*193,402,5,16,Blackened);
        }
        collar(x,402,9,18,Silver);
        collar(x,584,9,8,Silver);
        nozzle(x,587,280,45,32);
    }
    void titan(){
        const double x=380;
        for(double s:{-1.,1.}){
            rod({x+s*38,164.7},{x+s*82,239},1.5,Nickel);
            rod({x+s*14,164.7},{x+s*65,254},1.4,Gunmetal);
            rod({x+s*14,164.7},{x+s*34,251},1.4,Gunmetal);
            rod({x+s*67,411},{x+s*22,316},1.7,Silver);
            rod({x+s*67,411},{x-s*8,359},1.6,Gunmetal);
            collar(x+s*67,317,296,2.6,Blackened);
            taper(x+s*346,308,312,17,9,WhiteMetal);
            collar(x+s*346,317,2.5,7,Bronze);
        }
        collar(x,164.7,38,1.4,Gunmetal);collar(x,239,82,1.5,Nickel);
        collar(x,411,67,1.8,Gunmetal);
        taper(x,416,424,223,54,Blackened);
        collar(x,424,53,9,Silver);
        taper(x,429,446,35,9,Blackened);
        taper(x,437,470,11,2,Bronze);
        collar(x,448,58,3,Gunmetal);
        for(double s:{-1.,1.})for(double dx:{14.,38.,53.})
            rod({x+s*dx,424},{x+s*dx,476},1.6,Nickel);
        collar(x,476,56,10,Gunmetal);
        collar(x,477,3,23,WhiteMetal);
        cap({x,589},101,TitanChamber,std::acos(19./101.));
        for(double s:{-1.,1.}){
            for(double dx:{25.,51.}){
                rod({x+s*dx,481},{x+s*89,517},1.7,Gunmetal);
                rod({x+s*dx,481},{x+s*62,517},1.5,Nickel);
            }
            for(double dx:{15.,45.,86.}){
                rod({x+s*dx,517},{x+s*(dx+18),570},1.3,Blackened);
                if(detail)rod({x+s*dx,517},{x+s*(dx-31),570},1.35,Silver);
            }
            collar(x+s*88,517,3.5,10,Silver);
        }
        collar(x,516,92,5,Gunmetal);
        nozzle(x,568,114,21,32);
        sphere({238,317},97.5,CopperTank);
        sphere({522,317},97.5,CopperTank);
        sphere({380,317},97.5,CopperTank);
        for(double s:{-1.,1.}){
            rod({x+s*59,317},{x+s*152,415},2,Nickel);
            rod({x+s*211,317},{x+s*152,415},2,Nickel);
            collar(x+s*59,317,9,5,Bronze);
            collar(x+s*152,413,4,5,Gunmetal);
        }
    }
    void z_pinch(){
        const double x=380.5;
        collar(x,25,42,2,WhiteMetal);
        collar(x,50.5,43,2,Silver);
        for(double s:{-1.,1.}){
            for(double dx:{30.,42.})rod({x+s*dx,24},{x+s*dx,79},1.8,WhiteMetal);
            for(double y:{42.,66.}){
                collar(x+s*19,y,9,21,Gunmetal);
                if(detail){
                    collar(x+s*19,y-9,9.4,2,Blackened);
                    collar(x+s*19,y+8,9.4,2,Silver);
                    rod({x+s*36,y},{x+s*31,y+6},2,Silver);
                    rod({x+s*36,y},{x+s*31,y-6},2,Silver);
                }
            }
        }
        collar(x,51,7,51,Silver);
        for(double y:{36.,49.,66.})collar(x,y,9,8,WhiteMetal);
        taper(x,77,81,44,44,Silver);
        taper(x,81,121,44,28,WhiteMetal);
        collar(x,140.5,26,41,Gunmetal);
        collar(x,140,8,20,Silver);
        for(double s:{-1.,1.})collar(x+25*s,140,.9,21,WhiteMetal);
        collar(x,165,25,9,Blackened);
        // Preserve the open bays of the magnetic spine even at palette scale.
        for(double dx:{-23.,-15.,0.,15.,23.}){
            if(!detail&&std::abs(dx)==15.)continue;
            rod({x+dx,161},{x+dx,566},dx==0?4.5:2.6,dx==0?Blackened:WhiteMetal);
        }
        for(int i=0;i<15;i++){
            double y=181+i*25.5;
            collar(x,y,23,3,Nickel);
            if(!detail)continue;
            collar(x,y,19,1.1,Bronze);
            for(double s:{-1.,1.}){
                rod({x+s*14,y},{x+s*23,y-8},1.6,Silver);
                rod({x+s*14,y},{x+s*23,y+8},1.6,Silver);
                collar(x+s*21,y,2,8,Gunmetal);
                collar(x+s*21,y,1.7,3.5,Silver);
            }
            collar(x,y,2,4,WhiteMetal);
        }
        for(double s:{-1.,1.}){
            collar(x+s*23,551,2,18,Gunmetal);
            if(detail)for(int i=0;i<7;i++)collar(x+s*23,544+i*2.3,2,1.2,Silver);
        }
        taper(x,560,572,25.5,22,Silver);
        collar(x,580,21,17,WhiteMetal);
        taper(x,588,599,20,18,Nickel);
        for(double dx:{-17.,-12.,0.,12.,17.}){
            if(!detail&&std::abs(dx)==12.)continue;
            collar(x+dx,566,2.2,11,Gunmetal);
            rod({x+dx,594},{x+dx*2.61,731.65},dx==0?1.9:2.1,dx==0?Blackened:WhiteMetal);
        }
        for(int i=0;i<4;i++){
            double y=623+i*35.5,r=22.5+i*7.1;
            collar(x,y,r,2.4,Throat);
            if(detail)collar(x,y,r,.8,Silver);
        }
    }
};
} // namespace

std::vector<NtrVisualTriangle> fusion_visual_triangles(const moonflight::Json& def,bool detail){
    const auto variant=moonflight::text(def,"fusionVariant");
    if(variant=="bronto"){
        Builder b(def,detail,56,704,153,632);b.bronto();return std::move(b.mesh);
    }
    if(variant=="titan"){
        Builder b(def,detail,17,743,164,589);b.titan();return std::move(b.mesh);
    }
    if(variant=="z-pinch"){
        Builder b(def,detail,335,426,24,732);b.z_pinch();return std::move(b.mesh);
    }
    const auto sphere=moonflight::text(def,"sphereVariant");
    Builder b(def,detail,-1,1,-1,1);
    if(sphere=="small")b.tank(Porcelain);
    if(sphere=="medium")b.tank(AlloyTank);
    if(sphere=="large")b.tank(CopperTank);
    return std::move(b.mesh);
}

// Disk coordinates are dimensionless. All spatial frequencies, including
// copper tangs, spherical ribs and geodesic panel seams, filter with zoom.
const char* fusion_material_shader_source(){
    return R"FUSION(
float mf_fusion_stripe(float d,float width,float px) {
    return 1.0-smoothstep(width-.55*px,width+.55*px,abs(d));
}
vec3 mf_fusion_finish(int kind,vec2 p,float seam,float pixel) {
    float px=max(.000001,pixel);
    float x=clamp(p.x,-1.0,1.0);
    if(kind>=76) {
        // Perpendicular rod distance, or a taper's transverse profile.
        float mid=exp(-11.0*x*x);
        float line=exp(-65.0*x*x);
        float edge=exp(-360.0*(abs(x)-.954)*(abs(x)-.954));
        float bevel=mix(.78,1.0,smoothstep(0.0,.092,min(p.y,1.0-p.y)));
        vec3 metal=vec3(.36+.37*mid+.22*line+.17*edge);
        if(kind==77)metal=vec3(.12+.48*mid+.38*line+.13*edge);
        if(kind==78)metal=vec3(.036+.11*mid+.12*line+.06*edge);
        if(kind==79)metal=vec3(.28,.16,.096)+vec3(.51,.37,.29)*mid+vec3(.26)*line;
        if(kind==80)metal=vec3(.61+.21*mid+.12*line+.16*edge);
        if(kind==81)metal=vec3(.99,.73,.63)+.12*line;
        if(kind==82)metal=vec3(.13,.089,.068)+vec3(.52,.43,.37)*mid+vec3(.24)*line;
        if(kind==83)metal=vec3(.36+.18*mid+.21*line+.13*edge);
        // A moving one-pixel truss cannot resolve a specular stripe. Blend
        // towards the integrated transverse finish before it starts to shimmer.
        if(seam>1.5){
            float mean=kind==80 ? .74 : (kind==78 ? .095 : (kind==77 ? .34 : .53));
            metal=mix(metal,vec3(mean),smoothstep(.18,.79,px));
        }
        return metal*bevel;
    }
    float r2=dot(p,p);
    float z=sqrt(max(.0,1.0-r2));
    float spec=exp(-49.0*r2);
    float front=exp(-6.0*r2);
    float noise=ntr_detail(p,156.0,872,px).x-.5;
    float micro=ntr_detail(p,444.0,873,px).x-.5;
    float rim=mf_fusion_stripe(z,.113,px*6.0);
    if(kind==73||kind==74){
        float arc=sqrt(max(.0,1.0-p.y*p.y));
        float rib=mf_fusion_stripe(abs(x)-arc*.709,.0036,px);
        float pipe=mf_fusion_stripe(abs(x)-arc*.974,.0031,px);
        if(kind==74){
            vec3 ceramic=vec3(.22,.184,.17)+vec3(.17,.14,.13)*z+vec3(.16)*front;
            return ceramic+vec3(noise*.17+micro*.18+.06*rib+.08*pipe);
        }
        float gloss=.21+.21*z+.32*front+.17*exp(-4.7*x*x);
        return vec3(gloss+noise*.047+micro*.04+.29*rib+.21*pipe+.16*rim);
    }
    if(kind==70||kind==75){
        float value=.29+.47*pow(z,.34)+.06*z+.035*front+.17*spec;
        if(kind==75)value+=.078*rim+.049;
        return vec3(value+noise*.012+micro*.011);
    }
    float joint=mf_fusion_stripe(seam,.00145,px)*(1.0-smoothstep(.018,.060,px));
    if(kind==71){
        float plate=.30+.38*pow(z,.65)+.11*z+.13*front+.048*spec;
        return vec3(plate-.32*joint+noise*.059+micro*.036);
    }
    // White shell with a copper equatorial clamp and an orthogonal bus.
    vec3 white=vec3(.48+.347*pow(z,.45)+.046*z+.026*front);
    white+=vec3(joint*(.17-.25*z)+.019*noise+.014*micro);
    white=mix(white,vec3(1.0,.786,.704),mf_fusion_stripe(z,.205,px*4.0));
    white=mix(white,vec3(.98),mf_fusion_stripe(z,.109,px*7.0));
    float upright=mf_fusion_stripe(x,.0145,px);
    float belt=mf_fusion_stripe(p.y,.071,px);
    float core=mf_fusion_stripe(p.y,.015,px);
    float lat=.52+.47*exp(-5.5*x*x);
    vec3 copper=vec3(lat,.18*lat,.032)+vec3(.15,.58,.55)*exp(-10.0*x*x);
    float phase=asin(x)*125.0;
    float resolved=1.0-smoothstep(.004,.019,px/max(.12,z));
    float contacts=mix(.5,smoothstep(-.7,.2,cos(phase)),resolved);
    copper+=core*(vec3(.21)*contacts-vec3(.116))+.044*noise;
    vec3 rail=vec3(.48,.134,.026)+vec3(.59,.47,.383)*exp(-3.7*p.y*p.y);
    rail+=vec3(.24)*mf_fusion_stripe(x,.0045,px);
    white=mix(white,rail,upright);
    return mix(white,copper,belt*(1.0-.81*upright));
}
)FUSION";
}
} // namespace godot
