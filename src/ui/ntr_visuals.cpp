#include "ntr_visuals.hpp"
#include "engine_thermal_visuals.hpp"
#include <stdexcept>
namespace godot {
using namespace moonflight;
namespace {
struct Builder {
    std::vector<NtrVisualTriangle> triangles;
    // Cylindrical lighting is reconstructed per pixel from (across,radius).
    // Within a straight axial strip these attributes are affine in x/y;
    // subdividing that strip across its width adds no shape or shading detail.
    // Retain the old subdivision only as an independent interpolation oracle.
    bool reference_bands=false;
    int straight_bands(int requested) const {return reference_bands?requested:1;}
    void triangle(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c){auto ab=b.point-a.point,ac=c.point-a.point;if(std::abs(ab.x*ac.y-ab.y*ac.x)>1e-14)triangles.push_back({a,b,c});}
    void quad(NtrVisualVertex a,NtrVisualVertex b,NtrVisualVertex c,NtrVisualVertex d){triangle(a,b,c);triangle(a,c,d);}
    void lathe(const NtrSurface& s,int bands,const Json* definition=nullptr){
        bands=straight_bands(bands);
        auto profile=ntr_surface_render_profile(s,48);
        const auto variant=definition?text(*definition,"ntrVariant"):std::string();
        if(s.role=="bell"&&definition){
            for(double t:variant=="h2-heavy-7m"?std::vector<double>{.44}:variant=="n2-3p6m"?std::vector<double>{.55}:variant=="ch4-small-3p5m"?std::vector<double>{.945}:std::vector<double>{}){
                double x=(.5-t)*number(*definition,"width");if(x<s.profile.front().x&&x>s.profile.back().x)profile.push_back({x,ntr_surface_radius(s,x)});
            }
            std::sort(profile.begin(),profile.end(),[](auto a,auto b){return a.x>b.x;});
        }
        const double nozzle_mean=s.role=="bell"?engine_nozzle_heat_mean(profile):0.;
        for(size_t i=1;i<profile.size();++i){auto a=profile[i-1],b=profile[i];if(std::abs(a.x-b.x)<1e-10)continue;NtrMaterial material=s.material;
            if(s.role=="bell"&&definition){double t=.5-(a.x+b.x)*.5/number(*definition,"width");if((variant=="h2-heavy-7m"&&t<.44)||(variant=="n2-3p6m"&&t<.55))material=NtrMaterial::Steel;if(variant=="ch4-small-3p5m"&&t>=.945)material=NtrMaterial::Graphite;}
            for(int k=0;k<bands;++k){double y0=-std::cos(PI*k/bands),y1=-std::cos(PI*(k+1)/bands);auto at=[&](Vec2d q,double f,bool last){double x=q.x;return NtrVisualVertex{{x,s.center_y+q.y*f},x,q.y*f,q.y,int(material),ntr_surface_slope(s,x),nozzle_mean>0?engine_nozzle_heat_u(profile,x):-1.,nozzle_mean};};quad(at(a,y0,false),at(b,y0,false),at(b,y1,false),at(a,y1,false));}
        }
    }
    void pipe(Vec2d a,Vec2d b,double radius,NtrMaterial material,int bands=8){bands=straight_bands(bands);auto delta=b-a;double len=delta.length();if(len<1e-10)return;Vec2d n{-delta.y/len,delta.x/len};for(int k=0;k<bands;++k){double r0=-std::cos(PI*k/bands)*radius,r1=-std::cos(PI*(k+1)/bands)*radius;auto at=[&](Vec2d q,double along,double r){return NtrVisualVertex{q+n*r,along,r,radius,int(material)};};quad(at(a,0,r0),at(b,len,r0),at(b,len,r1),at(a,0,r1));}}
    void tube(const std::vector<Vec2d>& path,double radius,NtrMaterial material,int bands){
        if(path.size()<2)return;std::vector<Vec2d> p{path.front()};
        for(size_t i=1;i+1<path.size();++i){auto a=path[i]-path[i-1],b=path[i+1]-path[i];double la=a.length(),lb=b.length();if(la<1e-9||lb<1e-9)continue;double trim=std::min({la*.30,lb*.30,radius*4.0});auto from=path[i]-a*(trim/la),to=path[i]+b*(trim/lb);p.push_back(from);for(int k=1;k<=8;++k){double t=k/8.;p.push_back(from*((1-t)*(1-t))+path[i]*(2*(1-t)*t)+to*(t*t));}}
        p.push_back(path.back());std::vector<Vec2d> n;std::vector<double> length(p.size(),0.);for(size_t i=0;i<p.size();++i){auto direction=i==0?p[1]-p[0]:i+1==p.size()?p[i]-p[i-1]:p[i+1]-p[i-1];double l=direction.length();n.push_back(l>1e-10?Vec2d{-direction.y/l,direction.x/l}:Vec2d{0,1});if(i)length[i]=length[i-1]+(p[i]-p[i-1]).length();}
        for(size_t i=1;i<p.size();++i)for(int k=0;k<bands;++k){double r0=-std::cos(PI*k/bands)*radius,r1=-std::cos(PI*(k+1)/bands)*radius;auto at=[&](size_t j,double r){return NtrVisualVertex{p[j]+n[j]*r,length[j],r,radius,int(material)};};quad(at(i-1,r0),at(i,r0),at(i,r1),at(i-1,r1));}
        // Real small compression sleeves, never a solid white disc on the end.
        for(size_t end:{size_t(0),path.size()-1}){size_t adjacent=end==0?1:end-1;auto d=path[adjacent]-path[end];double len=d.length();if(len<1e-9)continue;d=d/len;double sleeve=std::min(radius*2.0,len*.25);auto a=path[end]+d*(sleeve*.3),b=path[end]+d*sleeve;pipe(a,b,radius*1.12,material,bands);pipe(a+d*(sleeve*.12),a+d*(sleeve*.20),radius*1.16,NtrMaterial::Seam,6);}
    }
    void disc(Vec2d c,double radius,NtrMaterial m,int count=8){for(int i=0;i<count;++i){double a=2*PI*i/count,b=2*PI*(i+1)/count;auto v=[&](Vec2d q){return NtrVisualVertex{q,q.x,q.y-c.y,-1.,int(m)};};triangles.push_back({v(c),v(c+Vec2d{std::cos(a),std::sin(a)}*radius),v(c+Vec2d{std::cos(b),std::sin(b)}*radius)});}}
    void polygon(const std::vector<Vec2d>& p,NtrMaterial material){for(size_t i=1;i+1<p.size();++i){auto at=[&](Vec2d q){return NtrVisualVertex{q,q.x,q.y,-1.,int(material)};};triangles.push_back({at(p[0]),at(p[i]),at(p[i+1])});}}
    void ribbon(const NtrSurface& s,double fraction,double width,NtrMaterial material){
        if(material==NtrMaterial::Steel&&(s.role=="bell"||s.role=="disc"))material=NtrMaterial::PolishedSteel;
        auto profile=ntr_surface_render_profile(s,48);double max_radius=0;for(auto q:s.profile)max_radius=std::max(max_radius,q.y);double lift=std::min(width*.10,max_radius*.004);
        const double cross[5]={-.5,-.30,0,.30,.5},height[5]={0,1,1.05,1,0};
        // A raised strip has a broad machined top and two sloping metal sides.
        // Its normals follow that section instead of painting a white rectangle
        // with black hairlines onto the unchanged bell normal.
        for(size_t i=1;i<profile.size();++i)for(int face=0;face<4;++face){double gradient=lift*(height[face+1]-height[face])/(width*(cross[face+1]-cross[face]));NtrMaterial finish=(face==0||face==3)&&material==NtrMaterial::PolishedSteel?NtrMaterial::Steel:material;
            auto v=[&](Vec2d p,int edge){double r=p.y+lift*height[edge],y=r*fraction+cross[edge]*width,phi=std::asin(std::clamp(y/std::max(r,1e-9),-.99999,.99999))-std::atan(gradient);return NtrVisualVertex{{p.x,s.center_y+y},p.x,r*std::sin(std::clamp(phi,-1.56,1.56)),r,int(finish),ntr_surface_slope(s,p.x)};};quad(v(profile[i-1],face),v(profile[i],face),v(profile[i],face+1),v(profile[i-1],face+1));
        }
    }
    void hoop(const NtrSurface& s,double x,double width,double lift,NtrMaterial material){
        const int bands=straight_bands(36);
        if(material==NtrMaterial::Steel)material=NtrMaterial::PolishedSteel;
        const double cross[5]={-.5,-.30,0,.30,.5},height[5]={0,1,1.03,1,0};
        // Strict 2D side elevation: the physical annular band has a bevelled
        // section, but no fake-perspective ellipse is drawn across the nozzle.
        for(int face=0;face<4;++face){double gradient=lift*(height[face+1]-height[face])/(width*(cross[face+1]-cross[face]));NtrMaterial finish=(face==0||face==3)&&material==NtrMaterial::PolishedSteel?NtrMaterial::Steel:material;
            for(int k=0;k<bands;++k){double y0=-std::cos(PI*k/bands),y1=-std::cos(PI*(k+1)/bands);auto v=[&](double f,int edge){double ax=x+cross[edge]*width,r=ntr_surface_radius(s,ax)+lift*height[edge];return NtrVisualVertex{{ax,s.center_y+r*f},ax,r*f,r,int(finish),ntr_surface_slope(s,ax)+gradient};};quad(v(y0,face),v(y1,face),v(y1,face+1),v(y0,face+1));}
        }
    }
    void bolt(Vec2d at,double radius){disc(at,radius*1.14,NtrMaterial::Seam,6);disc(at,radius,NtrMaterial::Steel,6);polygon({{at.x-radius*.43,at.y-radius*.10},{at.x+radius*.43,at.y-radius*.10},{at.x+radius*.43,at.y+radius*.10},{at.x-radius*.43,at.y+radius*.10}},NtrMaterial::Seam);}

};
struct BellDetails{std::vector<double> hoops,ribs;double rib_width=0;};
BellDetails bell_details(const std::string& v){
    if(v=="h2-standard-5m")return {{.545,.665,.785},{},.0015};
    if(v=="ch4-heavy-5m")return {{.665,.785,.94},{},.0015};
    if(v=="h2-big-nozzle-6m")return {{.61,.755},{-.80,-.47,0.,.47,.80},.004};
    if(v=="h2-heavy-7m")return {{.65,.86},{-.86,-.60,-.30,0.,.30,.60,.86},.0045};
    if(v=="h2-hot-radiator-9m")return {{.765,.85,.975},{0.},.002};
    if(v=="decane-4m")return {{.52,.585,.67,.745,.82,.89,.965},{-.66,0.,.66},.008};
    if(v=="ch4-standard-4p5m")return {{.755,.83},{0.},.0025};
    if(v=="ch4-disc-4m")return {{.77,.96},{0.},.0018};
    if(v=="water-3m")return {{.615,.72,.825,.955},{-.80,-.40,0.,.40,.80},.006};
    if(v=="ch4-small-3p5m")return {{.765,.91,.945},{-.62,0.,.62},.0025};
    return {{.64,.73,.82,.91},{0.},.003};
}
}
std::vector<NtrVisualTriangle> ntr_visual_triangles(const Json& def,bool detail){
    auto g=ntr_geometry(def);Builder b;if(g.surfaces.empty())return {};double w=number(def,"width"),h=number(def,"height");auto variant=text(def,"ntrVariant");int bands=detail?24:14;
    for(const auto& panel:g.panels){b.polygon(panel.points,panel.material);for(size_t i=0;i<4;++i)b.pipe(panel.points[i],panel.points[(i+1)%4],h*.003,NtrMaterial::Steel,6);for(int j=1;j<4;++j){double f=j/4.;b.pipe(panel.points[0]*(1-f)+panel.points[1]*f,panel.points[3]*(1-f)+panel.points[2]*f,h*.0010,NtrMaterial::Steel,6);}for(int k=0;k<4;++k){double a=k/4.,z=(k+1)/4.;auto inner=[&](double t){return panel.points[0]*(1-t)+panel.points[3]*t;};auto outer=[&](double t){return panel.points[1]*(1-t)+panel.points[2]*t;};b.pipe(inner(a),outer(a),h*.0012,NtrMaterial::Steel,6);b.pipe(k%2?outer(a):inner(a),k%2?inner(z):outer(z),h*.0015,NtrMaterial::Steel,6);}}
    for(const auto& s:g.surfaces){
        if(s.role=="flange"){
            if(s.profile.front().x<g.outlet.x+w*.025)continue;
            double width=s.profile.front().x-s.profile.back().x;
            b.hoop(s,(s.profile.front().x+s.profile.back().x)*.5,width,h*.0015,s.material);continue;
        }
        b.lathe(s,bands,&def);if(s.role=="mount")continue;double begin=s.profile.front().x,end=s.profile.back().x,length=begin-end;
        if(s.role=="bell"){
            auto details=bell_details(variant);for(double t:details.hoops)if((.5-t)*w>g.outlet.x)b.hoop(s,(.5-t)*w,w*.004,h*.002,NtrMaterial::Steel);
            if(detail){for(double f:details.ribs){double width=details.rib_width;if(variant=="decane-4m")width=std::abs(f)<.01?.032:.016;if(variant=="h2-big-nozzle-6m"||variant=="h2-heavy-7m")width=.008;if(variant=="water-3m")width=std::abs(f)<.01?.022:.009;b.ribbon(s,f,h*width,variant=="h2-heavy-7m"||variant=="decane-4m"||variant=="h2-big-nozzle-6m"||variant=="water-3m"||variant=="ch4-small-3p5m"?NtrMaterial::Steel:NtrMaterial::Seam);}for(double t:details.hoops){double x=(.5-t)*w;if(x<g.outlet.x)continue;double r=ntr_surface_radius(s,x);for(double f:{-.82,-.55,0.,.55,.82})b.bolt({x,s.center_y+r*f},h*.0028);}if(variant=="h2-big-nozzle-6m"||variant=="h2-heavy-7m"||variant=="decane-4m")for(double t:{.52,.60,.68,.76,.84,.92}){double x=(.5-t)*w;if(x>begin||x<g.outlet.x)continue;double r=ntr_surface_radius(s,x);for(double f:details.ribs)b.bolt({x,s.center_y+r*f},h*(variant=="h2-big-nozzle-6m"?.0034:.0028));}}
        }else if(detail&&s.role!="disc"){
            if(length>w*.06)for(double f:{.10,.85}){double x=begin-length*f,r=ntr_surface_radius(s,x);for(double z:{-.75,0.,.75})b.bolt({x,s.center_y+r*z},h*.0025);}
            if(variant=="ch4-small-3p5m"&&length>w*.30){
                for(double t:{.10,.20,.30,.48})b.hoop(s,(.5-t)*w,w*.006,h*.003,NtrMaterial::Steel);
                for(auto interval:std::vector<Vec2d>{{.10,.20},{.20,.30},{.30,.39},{.39,.48}}){double x0=(.5-interval.x)*w,x1=(.5-interval.y)*w,r0=ntr_surface_radius(s,x0),r1=ntr_surface_radius(s,x1);for(int column=0;column<4;++column){double f0=-.90+column*.45,f1=f0+.45;b.pipe({x0,r0*f0},{x1,r1*f1},h*.0045,NtrMaterial::Brass,8);b.pipe({x0,r0*f1},{x1,r1*f0},h*.0045,NtrMaterial::Brass,8);}}
                for(double z:{-.92,-.45,0.,.45,.92})b.ribbon(s,z,h*.009,NtrMaterial::Steel);
                for(double t:{.10,.20,.30,.39,.48})for(double z:{-.90,-.45,0.,.45,.90}){double x=(.5-t)*w,y=ntr_surface_radius(s,x)*z;b.polygon({{x-w*.006,y-h*.012},{x+w*.006,y-h*.012},{x+w*.006,y+h*.012},{x-w*.006,y+h*.012}},NtrMaterial::Steel);b.bolt({x,y},h*.0030);}
            }
            if(std::abs(s.center_y)>h*.19&&length>w*.04){for(double f:{.13,.85})b.hoop(s,begin-length*f,w*.004,h*.002,NtrMaterial::Steel);}
            if(variant=="h2-hot-radiator-9m"&&std::abs(s.center_y)>h*.04&&length>w*.25)for(double t:{.185,.33,.47})b.hoop(s,(.5-t)*w,w*.004,h*.002,NtrMaterial::Steel);
            if(variant=="h2-big-nozzle-6m"&&std::abs(s.center_y)<h*.01&&length>w*.20)b.ribbon(s,0.,h*.024,NtrMaterial::Steel);

        }
    }
    // Inspection covers and external ribs sit above the equatorial flange.
    if(detail&&variant=="ch4-disc-4m")for(const auto& s:g.surfaces)if(s.role=="disc"){for(double f:{-.92,-.72,-.45,-.17,.17,.45,.72,.92})b.ribbon(s,f,h*.0035,NtrMaterial::Steel);for(double f:{-.68,-.36,.36,.68}){double x=w*.19,y=f*h*.5;b.polygon({{x-w*.022,y-h*.027},{x+w*.022,y-h*.027},{x+w*.022,y+h*.027},{x-w*.022,y+h*.027}},NtrMaterial::Graphite);b.polygon({{x-w*.0202,y-h*.0252},{x+w*.0202,y-h*.0252},{x+w*.0202,y+h*.0252},{x-w*.0202,y+h*.0252}},NtrMaterial::PolishedSteel);b.polygon({{x-w*.0184,y-h*.0234},{x+w*.0184,y-h*.0234},{x+w*.0184,y+h*.0234},{x-w*.0184,y+h*.0234}},NtrMaterial::DarkSteel);}for(double f:{-.065,.065}){b.disc({w*.19,h*f},h*.015,NtrMaterial::Steel,16);b.disc({w*.19,h*f},h*.0115,NtrMaterial::Recess,16);}}
    for(const auto& pipe:g.pipes){if(pipe.structural){for(size_t i=1;i<pipe.points.size();++i)b.pipe(pipe.points[i-1],pipe.points[i],pipe.radius,pipe.material,8);}else b.tube(pipe.points,pipe.radius,pipe.material,detail?10:6);}
    if(detail){auto port=[&](double t,double radius,NtrMaterial rim=NtrMaterial::Steel){Vec2d at{(.5-t)*w,0};b.disc(at,h*radius*1.22,NtrMaterial::Seam,20);b.disc(at,h*radius*1.12,rim,20);b.disc(at,h*radius*.68,NtrMaterial::Recess,20);for(int k=0;k<4;++k){double angle=k*PI/2;b.bolt(at+Vec2d{std::cos(angle),std::sin(angle)}*(h*radius*.91),h*.0018);}};if(variant=="n2-3p6m")port(.14,.038);if(variant=="water-3m"){port(.235,.034);double x0=(.5-.16)*w,x1=(.5-.21)*w;b.pipe({x0,0},{x1,0},h*.018,NtrMaterial::Steel,8);b.polygon({{x0,-h*.010},{x1,-h*.010},{x1,h*.010},{x0,h*.010}},NtrMaterial::Recess);}if(variant=="h2-big-nozzle-6m")for(double t:{.12,.16,.26}){double x=(.5-t)*w;b.polygon({{x-w*.009,-h*.026},{x+w*.009,-h*.026},{x+w*.009,h*.026},{x-w*.009,h*.026}},NtrMaterial::Brass);b.polygon({{x-w*.007,-h*.024},{x+w*.007,-h*.024},{x+w*.007,h*.024},{x-w*.007,h*.024}},NtrMaterial::Steel);port(t,.018,NtrMaterial::Brass);}if(variant=="ch4-heavy-5m")for(double t:{.205,.295})port(t,.018);}
    return b.triangles;
}
Json ntr_interpolation_self_test(){
    int checks=0;Json rows=Json::array();
    auto check=[&](bool okay,const char* why){++checks;if(!okay)throw std::runtime_error(why);};
    // Compare the shader's actual interpolants against the old subdivided
    // primitives, including a sloping Hermite wall and all four hoop bevels.
    // Curved tube strips are deliberately NOT simplified by this change.
    NtrSurface surface{"bell",NtrMaterial::Steel,.23,{{2.,.35},{1.,.45},{0.,.8},{-1.,1.5}}};
    for(int shape=0;shape<3;++shape){Builder local,reference;reference.reference_bands=true;
        for(auto* b:{&local,&reference}){
            if(shape==0)b->lathe(surface,24);
            else if(shape==1)b->pipe({-.7,.4},{1.3,-.8},.09,NtrMaterial::Copper,10);
            else b->hoop(surface,.35,.18,.025,NtrMaterial::Steel);
        }
        check(!local.triangles.empty()&&local.triangles.size()<reference.triangles.size(),"NTR affine strips remove redundant triangles");
        auto values=[](const NtrVisualTriangle& t,const std::array<double,3>& w){std::array<double,4> result{};for(int i=0;i<3;++i){result[0]+=t[i].axial*w[i];result[1]+=t[i].across*w[i];result[2]+=t[i].radius*w[i];result[3]+=std::atan(t[i].slope)*w[i];}return result;};
        for(size_t i=0;i<reference.triangles.size();i+=std::max(size_t(1),reference.triangles.size()/97)){
            const auto& tri=reference.triangles[i];const std::array<double,3> weight{.23,.31,.46};
            auto point=tri[0].point*weight[0]+tri[1].point*weight[1]+tri[2].point*weight[2];auto expected=values(tri,weight);bool found=false;
            for(const auto& t:local.triangles){if(t[0].material!=tri[0].material)continue;auto a=t[0].point,b=t[1].point,c=t[2].point;auto cross=[](Vec2d x,Vec2d y){return x.x*y.y-x.y*y.x;};double denominator=cross(b-a,c-a);if(std::abs(denominator)<1e-15)continue;
                std::array<double,3> w{cross(b-point,c-point)/denominator,cross(c-point,a-point)/denominator,cross(a-point,b-point)/denominator};
                if(*std::min_element(w.begin(),w.end())<-1e-9)continue;auto actual=values(t,w);bool same=true;for(int k=0;k<4;++k)same=same&&std::abs(actual[k]-expected[k])<1e-8;if(same){found=true;break;}
            }
            check(found,"NTR reduced mesh preserves covered points, material, axial/across/radius and encoded normal interpolation");
        }
        rows.push_back({{"primitive",shape==0?"lathe":shape==1?"straight pipe":"four-face hoop"},{"previousTriangles",reference.triangles.size()},{"triangles",local.triangles.size()}});
    }
    return {{"passed",true},{"assertions",checks},{"primitives",rows},{"scope","Exact affine shader interpolants and silhouette coverage; curved tube subdivisions and all axial/bevel stations retained"}};
}
Json ntr_visual_self_test(){int checks=0;auto check=[&](bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);};Json rows=Json::array();for(const auto& variant:std::vector<std::string>{"h2-standard-5m","ch4-heavy-5m","h2-big-nozzle-6m","h2-heavy-7m","h2-hot-radiator-9m","decane-4m","ch4-standard-4p5m","ch4-disc-4m","water-3m","ch4-small-3p5m","n2-3p6m"}){Json def={{"ntrVariant",variant},{"width",5.},{"height",2.}};auto g=ntr_geometry(def);size_t last=0;for(bool detail:{false,true}){auto triangles=ntr_visual_triangles(def,detail);check(!triangles.empty()&&triangles.size()*3<65535,"NTR complete mesh stays within cache surface budget");check(std::none_of(triangles.begin(),triangles.end(),[&](const auto& t){return std::any_of(t.begin(),t.end(),[&](const auto& v){return v.point.x<g.outlet.x+.03*number(def,"width")&&v.material==int(NtrMaterial::Recess);});}),"strict 2D nozzle has no black elliptical end-face mesh");check(triangles.size()>=last,"NTR detail adds hardware without changing envelope");last=triangles.size();double left=1e30,right=-1e30;for(const auto& t:triangles)for(auto p:t){check(std::isfinite(p.point.x)&&std::isfinite(p.point.y)&&std::isfinite(p.across)&&std::isfinite(p.radius)&&std::isfinite(p.slope),"NTR mesh and continuous cylinder coordinates finite");float tag=float(500+p.material*2+std::atan(p.slope)*.125);check(int(std::lround((tag-500)*.5))==p.material,"continuous normal encoding cannot cross a material tag");left=std::min(left,p.point.x);right=std::max(right,p.point.x);}check(left<=g.outlet.x+1e-6&&right>=g.mount.x-1e-6,"NTR mesh reaches shared mount and nozzle lip");size_t end_station=0;double end_low=1e30,end_high=-1e30;for(const auto& t:triangles)for(const auto& v:t)if(std::abs(v.point.x-g.outlet.x)<1e-9){++end_station;end_low=std::min(end_low,v.point.y);end_high=std::max(end_high,v.point.y);}check(end_station>=2&&end_low<=-g.outlet_radius+1e-8&&end_high>=g.outlet_radius-1e-8,"2D bell lip retains both full-radius ends without a projected end-cap rim");}check(g.outlet.x<g.mount.x&&g.outlet_radius>0,"NTR thrust port lies at negative-X end");if(variant=="h2-hot-radiator-9m")check(g.panels.size()==2,"NTR radiator variant retains two actual transparent-separated wings");if(variant=="ch4-standard-4p5m")check(std::count_if(g.surfaces.begin(),g.surfaces.end(),[](const auto& s){return s.role=="chamber";})>=7,"methane reference retains six upper canisters and throat");rows.push_back({{"variant",variant},{"highVertices",last*3},{"collisionPieces",g.collision.size()}});}return {{"passed",true},{"checks",checks},{"variants",rows}};}
}
