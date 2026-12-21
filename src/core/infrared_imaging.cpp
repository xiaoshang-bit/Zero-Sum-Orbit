#include "infrared_imaging.hpp"
#include "collision.hpp"
#include "panels.hpp"
#include "weapon_thermal.hpp"
#include "ciws_geometry.hpp"
#include "laser_geometry.hpp"
#include <array>
#include <limits>
#include <cstring>
namespace moonflight {
namespace {
constexpr double planck_h=6.62607015e-34,light_c=299792458.,boltzmann_k=1.380649e-23;
// Radiance convention: NIST SP250-43, equations 3–6. Aperture/FWHM and
// rectangular response are a reduced instrument model, not a calibrated camera.
double smooth(double a,double b,double x){if(a==b)return x>=b;double v=std::clamp((x-a)/(b-a),0.,1.);return v*v*(3-2*v);}
double rectangle(Vec2d p,double x0,double y0,double x1,double y1){return p.x>=x0&&p.x<=x1&&p.y>=y0&&p.y<=y1?1.:0.;}
bool panel(const Json& d){return text(d,"category")=="thermal"||number(d,"peakPowerW")>0;}
struct Projection {
    int w,h;double ppm,sigma,distance,solid_angle,target_span;Vec2d center;double cosine,sine;
    Vec2d image(Vec2d p)const{p=p-center;return {w*.5+(p.x*cosine-p.y*sine)*ppm,h*.5-(p.x*sine+p.y*cosine)*ppm};}
    Vec2d ship(double x,double y)const{double qx=(x-w*.5)/ppm,qy=(h*.5-y)/ppm;return Vec2d{qx*cosine+qy*sine,-qx*sine+qy*cosine}+center;}
};
Projection projection(const InfraredImagingOptions& o,Vec2d center,double radius,double heading){
    // Airy FWHM≈1.028 λ/D, represented by a normalized Gaussian. Optical
    // aperture and detector NETD are explicit game assumptions when unspecified.
    double distance=std::max(1.,o.distance_km*1000),lambda=(o.band.minimum_um+o.band.maximum_um)*.5e-6;
    double sigma_angle=1.028*lambda/std::max(.001,o.aperture_m)/2.354820045;
    double fov=2*std::max(.001,radius)/(.74*distance)+sigma_angle*8,pixel_angle=fov/std::max(1,std::min(o.width,o.height));
    return {o.width,o.height,1/(distance*pixel_angle),std::hypot(sigma_angle/pixel_angle,1/std::sqrt(12.)),distance,pixel_angle*pixel_angle,2*radius/(distance*pixel_angle),center,std::cos(heading),std::sin(heading)};
}
std::vector<Vec2d> clip(std::vector<Vec2d> p,int axis,double edge,bool greater){std::vector<Vec2d> result;if(p.empty())return result;auto value=[&](Vec2d q){return (axis?q.y:q.x)-edge;};for(size_t i=0;i<p.size();++i){auto a=p[i],b=p[(i+1)%p.size()];double x=value(a),y=value(b);bool ina=greater?x>=0:x<=0,inb=greater?y>=0:y<=0;if(ina)result.push_back(a);if(ina!=inb)result.push_back(a+(b-a)*(x/(x-y)));}return result;}
double clipped_area(const std::vector<Vec2d>& p,int x,int y){auto q=clip(clip(clip(clip(p,0,x,true),0,x+1,false),1,y,true),1,y+1,false);double a=0;for(size_t i=0;i<q.size();++i)a+=q[i].x*q[(i+1)%q.size()].y-q[i].y*q[(i+1)%q.size()].x;return std::abs(a)*.5;}
double union_pixel_area(const std::vector<std::vector<Vec2d>>& rings,int x,int y){
    if(rings.size()==1)return clipped_area(rings[0],x,y);
    std::vector<std::vector<Vec2d>> polygons;std::vector<double> heights{double(y),double(y+1)};std::vector<std::pair<Vec2d,Vec2d>> edges;
    for(const auto& ring:rings){auto q=clip(clip(clip(clip(ring,0,x,true),0,x+1,false),1,y,true),1,y+1,false);if(q.size()<3)continue;for(size_t i=0;i<q.size();++i){heights.push_back(q[i].y);edges.push_back({q[i],q[(i+1)%q.size()]});}polygons.push_back(std::move(q));}
    // Between every vertex and edge intersection, the polygon-union span is
    // piecewise linear in y, so its midpoint integral is exact. This sparse
    // path is only used when a compound shape occupies fewer than four pixels.
    auto cross=[](Vec2d a,Vec2d b){return a.x*b.y-a.y*b.x;};
    for(size_t i=0;i<edges.size();++i)for(size_t j=i+1;j<edges.size();++j){auto a=edges[i].first,u=edges[i].second-a,b=edges[j].first,v=edges[j].second-b;double denominator=cross(u,v);if(std::abs(denominator)<1e-20)continue;double t=cross(b-a,v)/denominator,k=cross(b-a,u)/denominator;if(t>0&&t<1&&k>0&&k<1)heights.push_back(a.y+t*u.y);}
    std::sort(heights.begin(),heights.end());heights.erase(std::unique(heights.begin(),heights.end(),[](double a,double b){return std::abs(a-b)<1e-13;}),heights.end());double area=0;std::vector<std::pair<double,double>> spans;std::vector<double> crossings;
    for(size_t h=0;h+1<heights.size();++h){double dy=heights[h+1]-heights[h];if(dy<=0)continue;double scan=(heights[h]+heights[h+1])*.5;spans.clear();for(const auto& polygon:polygons){crossings.clear();for(size_t i=0,j=polygon.size()-1;i<polygon.size();j=i++){auto a=polygon[j],b=polygon[i];if((a.y>scan)!=(b.y>scan))crossings.push_back(a.x+(b.x-a.x)*(scan-a.y)/(b.y-a.y));}std::sort(crossings.begin(),crossings.end());for(size_t i=0;i+1<crossings.size();i+=2)spans.push_back({crossings[i],crossings[i+1]});}std::sort(spans.begin(),spans.end());double width=0;for(size_t i=0;i<spans.size();++i){double lo=spans[i].first,hi=spans[i].second;while(i+1<spans.size()&&spans[i+1].first<=hi)hi=std::max(hi,spans[++i].second);width+=std::max(0.,hi-lo);}area+=width*dy;}
    return std::clamp(area,0.,1.);
}
struct Coverage {int x0=0,y0=0,w=0,h=0;std::vector<float> value;double at(int x,int y)const{return x<x0||y<y0||x>=x0+w||y>=y0+h?0:value[size_t(y-y0)*w+x-x0];}};
Coverage coverage(const std::vector<std::vector<Vec2d>>& rings,int width,int height){
    double lo_x=width,lo_y=height,hi_x=0,hi_y=0;for(const auto& p:rings)for(auto q:p){lo_x=std::min(lo_x,q.x);lo_y=std::min(lo_y,q.y);hi_x=std::max(hi_x,q.x);hi_y=std::max(hi_y,q.y);}Coverage out;out.x0=std::max(0,int(std::floor(lo_x)));out.y0=std::max(0,int(std::floor(lo_y)));out.w=std::max(0,std::min(width,int(std::ceil(hi_x)))-out.x0);out.h=std::max(0,std::min(height,int(std::ceil(hi_y)))-out.y0);out.value.resize(size_t(out.w)*out.h);
    if(rings.size()==1&&rings[0].size()==4&&std::all_of(rings[0].begin(),rings[0].end(),[&](Vec2d p){return (std::abs(p.x-lo_x)<1e-9||std::abs(p.x-hi_x)<1e-9)&&(std::abs(p.y-lo_y)<1e-9||std::abs(p.y-hi_y)<1e-9);})){for(int y=0;y<out.h;++y){double vertical=std::max(0.,std::min(hi_y,out.y0+y+1.)-std::max(lo_y,double(out.y0+y)));for(int x=0;x<out.w;++x)out.value[size_t(y)*out.w+x]=float(vertical*std::max(0.,std::min(hi_x,out.x0+x+1.)-std::max(lo_x,double(out.x0+x))));}return out;}
    if(out.w<4||out.h<4){for(int y=0;y<out.h;++y)for(int x=0;x<out.w;++x)out.value[size_t(y)*out.w+x]=float(union_pixel_area(rings,out.x0+x,out.y0+y));return out;}
    std::vector<std::pair<double,double>> spans;std::vector<double> crosses;
    for(int y=0;y<out.h;++y)for(int sample=0;sample<4;++sample){double scan=out.y0+y+(sample+.5)/4.;spans.clear();for(const auto& ring:rings){crosses.clear();for(size_t i=0,j=ring.size()-1;i<ring.size();j=i++){auto a=ring[j],b=ring[i];if((a.y>scan)!=(b.y>scan))crosses.push_back(a.x+(b.x-a.x)*(scan-a.y)/(b.y-a.y));}std::sort(crosses.begin(),crosses.end());for(size_t i=0;i+1<crosses.size();i+=2)spans.push_back({crosses[i],crosses[i+1]});}std::sort(spans.begin(),spans.end());for(size_t i=0;i<spans.size();++i){double lo=spans[i].first,hi=spans[i].second;while(i+1<spans.size()&&spans[i+1].first<=hi){hi=std::max(hi,spans[++i].second);}for(int x=std::max(out.x0,int(std::floor(lo)));x<std::min(out.x0+out.w,int(std::ceil(hi)));++x)out.value[size_t(y)*out.w+x-out.x0]+=float(std::max(0.,std::min(hi,x+1.)-std::max(lo,double(x)))*.25);}}
    return out;
}
// Fractional-edge box filter, separable in detector coordinates. Maintain
// every column sum together so a vertical pass also reads contiguous rows.
// Each pixel keeps the original order of double additions, subtractions
// and float rounding. Only one scratch image is needed for all six passes.
void optical_psf(std::vector<float>& pixels,int w,int h,double sigma){
    if(w<=0||h<=0)return;
    const double variance=sigma*sigma/3;
    const int radius=std::max(0,int(std::floor((std::sqrt(12*variance+1)-1)/2)));
    const double sum_squares=radius*(radius+1.)*(2*radius+1.)/3;
    const double fraction=std::clamp((variance*(2*radius+1)-sum_squares)/(2*((radius+1.)*(radius+1.)-variance)),0.,1.);
    const double divisor=2*radius+1.+2*fraction;
    std::vector<float> temp(pixels.size());
    std::vector<double> sums(w);
    const std::vector<float> zeros(w,0.f);
    for(int pass=0;pass<3;++pass){
        for(int y=0;y<h;++y){
            const auto* in=pixels.data()+size_t(y)*w;
            auto* out=temp.data()+size_t(y)*w;
            double total=0.;
            for(int x=0;x<=std::min(radius,w-1);++x)total+=in[x];
            for(int x=0;x<w;++x){
                const double next=x+radius+1<w?in[x+radius+1]:0.;
                const double prev=x>radius?in[x-radius-1]:0.;
                out[x]=float((total+fraction*(prev+next))/divisor);
                if(x>=radius)total-=in[x-radius];
                total+=next;
            }
        }
        std::fill(sums.begin(),sums.end(),0.);
        auto row=[&](int y)->const float*{return y>=0&&y<h?temp.data()+size_t(y)*w:zeros.data();};
        for(int y=0;y<=std::min(radius,h-1);++y){
            const auto* in=row(y);
            for(int x=0;x<w;++x)sums[x]+=in[x];
        }
        for(int y=0;y<h;++y){
            const auto* prev=row(y-radius-1);
            const auto* next=row(y+radius+1);
            const auto* drop=row(y-radius);
            auto* out=pixels.data()+size_t(y)*w;
            for(int x=0;x<w;++x){
                const double fringe=double(prev[x])+next[x];
                out[x]=float((sums[x]+fraction*fringe)/divisor);
                sums[x]-=drop[x];
                sums[x]+=next[x];
            }
        }
    }
}

struct PanelMask {
    int count;double w,h,cy,pitch,fh,reference,rim,fw,face_h;bool frame,graphite;
    PanelMask(const Json& p,const Json& d):count(std::clamp(int(number(d,"panelCount",1)),1,32)),w(number(d,"designWidth",number(d,"width"))*.88),h(number(d,"height")),cy(number(d,"centerOffsetY")),pitch(h/count),fh(pitch*(count>1?.97:1)),reference(std::min(w,fh)),rim(text(p,"panelFrameMaterialId","aluminum")!="none"?reference*50/2048:0),fw(w-2*rim),face_h(fh-2*rim*23/50),frame(text(p,"panelFrameMaterialId","aluminum")!="none"),graphite(text(p,"radiatorMaterialId")=="graphite-copper"&&text(d,"category")=="thermal"){}
    double evaluate(Vec2d at,double footprint)const{int leaf=int(std::floor((at.y-cy+h/2)/pitch));if(leaf<0||leaf>=count)return 0;double y=cy-h/2+(leaf+.5)*pitch;Vec2d q{at.x,at.y-y};if(std::abs(q.x)>w/2||std::abs(q.y)>fh/2)return 0;
    if(frame){double beam=reference*(47./2048),inset=reference*(3./2048);if(rectangle(q,-w/2+inset,-fh/2,-w/2+inset+beam,fh/2)||rectangle(q,w/2-reference/2048-beam,-fh/2,w/2-reference/2048,fh/2))return 1;double sw=reference*133/2048,sh=reference*23/2048;for(double side:{-1.,1.})for(double end:{-1.,1.}){double x=w*(side<0?-.24560546875:.246337890625),s=y+end*(fh/2-sh/2);if(rectangle(at,x-sw/2,s-sh/2,x+sw/2,s+sh/2))return 1;}}
    if(std::abs(q.x)>fw/2||std::abs(q.y)>face_h/2)return 0;if(!graphite)return 1;double r=std::min(fw,face_h),margin=r*89/2048,coverage=0;if(std::abs(q.x)<=fw/2-margin){double period=1/30.,v=(face_h/2-q.y)/r,distance=std::abs(v-period*std::round(v/period)),aa=footprint/r*.5;coverage=aa>=period*.5?1-.0022/period:smooth(.0011-aa,.0011+aa,distance);}
    double spacing=r/12,rx=r*73/2048,ry=r*60/2048;for(double side:{-1.,1.}){double x=side*(fw/2-margin);if((q.x-x)*side<0||(q.x-x)*side>rx)continue;int row=int(std::lround((q.y+face_h/2)/spacing-(side>0?.5:0)));if(row<0)continue;double center=-face_h/2+spacing*(row+(side>0?.5:0)),elliptic=std::hypot((q.x-x)/rx,(q.y-center)/ry),aa=footprint/std::min(rx,ry)*.5;coverage=std::max(coverage,smooth(.48-aa,.48+aa,elliptic)*(1-smooth(.98-aa,.98+aa,elliptic)));}return coverage;
    }
};
double mask_average(const PanelMask& mask){double sum=0,leaf_center=mask.cy-mask.h/2+mask.pitch*.5;for(int y=0;y<64;++y)for(int x=0;x<64;++x)sum+=mask.evaluate({mask.w*((x+.5)/64.-.5),leaf_center+mask.fh*((y+.5)/64.-.5)},std::min(mask.w,mask.fh)/64);return sum/4096;}

std::vector<std::vector<Vec2d>> surface(const Catalog& c,const Json& p,const Json& d){
    if(!panel(d))return part_surface_geometry(c,p,true);std::vector<std::vector<Vec2d>> out;int leaves=std::clamp(int(number(d,"panelCount",1)),1,32);double w=number(d,"designWidth",number(d,"width"))*.88,pitch=number(d,"height")/leaves,fh=pitch*(leaves>1?.97:1),cy=number(d,"centerOffsetY");for(int leaf=0;leaf<leaves;++leaf){double y=cy-number(d,"height")/2+(leaf+.5)*pitch;std::vector<Vec2d> ring={{-w/2,y-fh/2},{w/2,y-fh/2},{w/2,y+fh/2},{-w/2,y+fh/2}};for(auto& q:ring){if(flag(p,"mirrored"))q.y=-q.y;q=rotate(q,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")};}out.push_back(std::move(ring));}return out;
}
struct Hotspot {Vec2d local;double radius=0,temperature=0,radiance=0;};
std::vector<Hotspot> hotspots(const Json& p,double temperature,double emissivity,InfraredBand band){
    // The existing thermal model has one stored laser surface reservoir per
    // part. Place it at the most recent recorded contact, never at an invented
    // centre and never multiply it over every old scar.
    std::vector<Hotspot> out;double hottest=number(p,"laserSurfaceTemperatureK");if(hottest<=temperature)return out;const Json* latest=nullptr;auto sites=p.find("cppImpactSites");if(sites!=p.end()&&sites->is_array())for(const auto& s:*sites)if(text(s,"kind")=="laser"&&(!latest||number(s,"timeS")>number(*latest,"timeS")))latest=&s;if(latest)out.push_back({{number(*latest,"x"),number(*latest,"y")},std::max(.002,number(*latest,"radiusM",.015)),hottest,infrared_band_radiance(hottest,emissivity,band)});return out;
}
std::vector<Vec2d> circle_polygon(const Hotspot& spot){std::vector<Vec2d> ring;for(int i=0;i<48;++i){double angle=i*2*PI/48;ring.push_back(spot.local+Vec2d{std::cos(angle)*spot.radius,std::sin(angle)*spot.radius});}return ring;}
std::vector<Vec2d> convex_intersection(std::vector<Vec2d> subject,const std::vector<Vec2d>& boundary){double orientation=0;for(size_t i=0;i<boundary.size();++i)orientation+=boundary[i].x*boundary[(i+1)%boundary.size()].y-boundary[i].y*boundary[(i+1)%boundary.size()].x;double sign=orientation<0?-1.:1.;for(size_t edge=0;edge<boundary.size()&&!subject.empty();++edge){auto a=boundary[edge],b=boundary[(edge+1)%boundary.size()],v=b-a;std::vector<Vec2d> clipped;auto side=[&](Vec2d p){return sign*(v.x*(p.y-a.y)-v.y*(p.x-a.x));};for(size_t i=0;i<subject.size();++i){auto p=subject[i],q=subject[(i+1)%subject.size()];double x=side(p),y=side(q);if(x>=0)clipped.push_back(p);if((x>=0)!=(y>=0))clipped.push_back(p+(q-p)*(x/(x-y)));}subject.swap(clipped);}return subject;}
Coverage projected_masks(const std::vector<std::vector<Vec2d>>& masks,const std::vector<std::vector<Vec2d>>& parent,Vec2d origin,double cosine,double sine,bool mirrored,const Projection& transform){
    std::vector<std::vector<Vec2d>> geometry;for(auto local:masks){for(auto& q:local){if(mirrored)q.y=-q.y;q=Vec2d{q.x*cosine-q.y*sine,q.x*sine+q.y*cosine}+origin;}for(const auto& ring:parent){auto clipped=convex_intersection(local,ring);if(clipped.size()<3)continue;for(auto& q:clipped)q=transform.image(q);geometry.push_back(std::move(clipped));}}return coverage(geometry,transform.w,transform.h);
}
Coverage round_coverage(const std::vector<Hotspot>& spots,const std::vector<std::vector<Vec2d>>& parent,Vec2d origin,double cosine,double sine,bool mirrored,const Projection& transform){std::vector<std::vector<Vec2d>> masks;for(const auto& spot:spots)masks.push_back(circle_polygon(spot));return projected_masks(masks,parent,origin,cosine,sine,mirrored,transform);}
Coverage hotspot_holes(const std::vector<Hotspot>& hot,const std::vector<Hotspot>& openings,const std::vector<std::vector<Vec2d>>& parent,Vec2d origin,double cosine,double sine,bool mirrored,const Projection& transform){
    std::vector<std::vector<Vec2d>> masks;for(const auto& spot:hot)for(const auto& hole:openings)if((spot.local-hole.local).length()<spot.radius+hole.radius){auto ring=convex_intersection(circle_polygon(spot),circle_polygon(hole));if(ring.size()>=3)masks.push_back(std::move(ring));}return projected_masks(masks,parent,origin,cosine,sine,mirrored,transform);
}
struct WeaponThermalMask {std::vector<std::vector<Vec2d>> surfaces,covers;};
std::vector<Vec2d> disc_mask(Vec2d center,double radius){std::vector<Vec2d> out;for(int k=0;k<24;++k){double a=2*PI*k/24;out.push_back(center+Vec2d{std::cos(a),std::sin(a)}*radius);}return out;}
WeaponThermalMask weapon_thermal_mask(const Json& p,const Json& d){
    WeaponThermalMask result;
    if(is_ciws_definition(d)){
        const auto& g=ciws_geometry(d);const auto axis=g.muzzle-g.pivot;const double reach=axis.length(),aim=number(p,"gunAimAngle");if(reach<=1e-9)return result;const auto direction=axis/reach;
        auto pose=[&](std::vector<Vec2d> ring,CiwsLayer layer){for(auto& q:ring)q=ciws_layer_point(d,layer,q,aim);return ring;};
        // The same long metal tubes that visibly incandesce. Painted casing,
        // radar domes and the below-deck magazine retain the body temperature.
        for(const auto& tube:g.tubes){if(tube.layer!=CiwsLayer::Elevating||tube.detail||(tube.material!=CiwsMaterial::Gunmetal&&tube.material!=CiwsMaterial::Steel)||tube.points.size()<2)continue;
            const auto span=tube.points.back()-tube.points.front(),middle=(tube.points.front()+tube.points.back())*.5;
            if(std::abs(span.dot(direction))<reach*.20||(middle-g.pivot).dot(direction)<reach*.10)continue;
            for(size_t i=1;i<tube.points.size();++i){auto a=tube.points[i-1],b=tube.points[i],v=b-a;double length=v.length();if(length<=1e-12)continue;Vec2d n{-v.y/length*tube.radius,v.x/length*tube.radius};result.surfaces.push_back(pose({a+n,b+n,b-n,a-n},tube.layer));}
        }
        for(const auto& patch:g.patches)if(patch.layer==CiwsLayer::BaseFront||(patch.layer==CiwsLayer::Elevating&&patch.material!=CiwsMaterial::Gunmetal&&patch.material!=CiwsMaterial::Steel))result.covers.push_back(pose(collision_convex_hull(patch.points),patch.layer));
        for(const auto& disc:g.discs)if(disc.layer==CiwsLayer::BaseFront)result.covers.push_back(disc_mask(disc.center,disc.radius));
    }else if(is_laser_definition(d)){
        const auto& g=laser_geometry(d);const double aim=number(p,"laserAimAngle",number(d,"laserRestAngleDeg")*PI/180);
        for(auto ring:g.moving_collision){for(auto& q:ring)q=laser_layer_point(d,LaserLayer::Head,q,aim);result.surfaces.push_back(std::move(ring));}
        // Stationary front bearings/yokes occlude the moving optical assembly.
        for(const auto& patch:g.patches)if(patch.layer==LaserLayer::BaseFront)result.covers.push_back(collision_convex_hull(patch.points));
        for(const auto& disc:g.discs)if(disc.layer==LaserLayer::BaseFront)result.covers.push_back(disc_mask(disc.center,disc.radius));
    }else if(d.contains("gunId")){
        const double w=number(d,"width"),h=number(d,"height"),aim=number(p,"gunAimAngle");std::vector<Vec2d> barrel={{w*.07,-h*.065},{w*.55,-h*.065},{w*.55,h*.065},{w*.07,h*.065}};for(auto& q:barrel)q=rotate(q,aim);result.surfaces.push_back(std::move(barrel));
    }
    return result;
}
std::vector<std::vector<Vec2d>> mask_intersections(const std::vector<std::vector<Vec2d>>& surfaces,const std::vector<std::vector<Vec2d>>& covers){std::vector<std::vector<Vec2d>> out;for(const auto& source:surfaces)for(const auto& cover:covers){auto clipped=convex_intersection(source,cover);if(clipped.size()>=3)out.push_back(std::move(clipped));}return out;}
void finish(InfraredFrame& frame,const InfraredImagingOptions& o,const Projection& projection,double minimum,double source_peak,Json spots){
    optical_psf(frame.radiance,frame.width,frame.height,projection.sigma);double peak=0,sum=0;for(auto value:frame.radiance){peak=std::max(peak,double(value));sum+=value;}
    double noise=(infrared_band_radiance(300.05,1,o.band)-infrared_band_radiance(299.95,1,o.band))/0.1*o.netd_k/std::sqrt(std::max(.001,o.signal_quality));
    double low=std::max(noise*2,std::isfinite(minimum)?minimum*.45:0.),high=std::max(peak,low*2);double denominator=std::max(1e-15,std::log(std::max(1.00001,high/std::max(low,1e-20))));frame.rgba.resize(frame.radiance.size()*4);
    for(size_t i=0;i<frame.radiance.size();++i){uint32_t random=uint32_t(i)^uint32_t(std::floor(o.time_s*10))*0x9e3779b9;random^=random>>16;random*=0x7feb352d;random^=random>>15;double jitter=(double(random&65535)/65535-.5)*std::sqrt(12.)*noise,measured=std::max(0.,double(frame.radiance[i])+jitter);double value=measured<=low?0:std::clamp(std::log(measured/std::max(1e-20,low))/denominator,0.,1.);auto gray=uint8_t(std::lround(value*255));frame.rgba[i*4]=frame.rgba[i*4+1]=frame.rgba[i*4+2]=gray;frame.rgba[i*4+3]=255;}
    frame.diagnostics={{"model","vacuum grey-body band radiance; Gaussian optical PSF; automatic white-hot gain"},{"parameterSource","unspecified aperture/NETD are game assumptions"},{"bandMinUm",o.band.minimum_um},{"bandMaxUm",o.band.maximum_um},{"distanceKm",o.distance_km},{"psfSigmaPixels",projection.sigma},{"pixelsPerMeter",projection.ppm},{"peakRadiance",peak},{"sourcePeakRadiance",source_peak},{"integratedIrradianceWM2",sum*projection.solid_angle},{"pixelSolidAngleSr",projection.solid_angle},{"noiseEquivalentRadiance",noise},{"gainLowRadiance",low},{"gainHighRadiance",high},{"brightnessLowK",infrared_brightness_temperature(low,o.band)},{"brightnessMidK",infrared_brightness_temperature(std::sqrt(low*high),o.band)},{"brightnessHighK",infrared_brightness_temperature(high,o.band)},{"effectiveSamples",projection.target_span/std::max(1.,2.354820045*projection.sigma)},{"hotspots",spots}};
}
}
double infrared_spectral_radiance(double temperature,double wavelength){if(!std::isfinite(temperature)||!std::isfinite(wavelength)||temperature<=0||wavelength<=0)return 0;double lambda=wavelength*1e-6,exponent=planck_h*light_c/(lambda*boltzmann_k*temperature);if(exponent>700)return 0;return 2*planck_h*light_c*light_c/(std::pow(lambda,5)*std::expm1(exponent))*1e-6;}
double infrared_band_radiance(double temperature,double emissivity,InfraredBand band){
    if(!std::isfinite(emissivity)||!(band.maximum_um>band.minimum_um)||band.minimum_um<=0)return 0;
    // Exact-input memoization only. Identical surface temperatures and the
    // repeated bisection nodes share the original 65-point Planck integral.
    // No temperature bins, spectral resampling or approximate radiance table.
    struct Entry {std::array<uint64_t,3> key{};double sum=0;bool valid=false;};
    static thread_local std::array<Entry,4096> cache;
    std::array<uint64_t,3> key;const std::array<double,3> inputs{temperature,band.minimum_um,band.maximum_um};std::memcpy(key.data(),inputs.data(),sizeof(key));
    uint64_t hash=1469598103934665603ull;for(auto bits:key){hash^=bits;hash*=1099511628211ull;hash^=hash>>32;}
    auto& entry=cache[hash&(cache.size()-1)];
    if(!entry.valid||entry.key!=key){
        constexpr int intervals=64;double step=(band.maximum_um-band.minimum_um)/intervals,sum=0;
        for(int i=0;i<=intervals;++i)sum+=(i==0||i==intervals?1:i%2?4:2)*infrared_spectral_radiance(temperature,band.minimum_um+i*step);
        // Store the unscaled sum, preserving the original arithmetic order.
        // Emissivity is applied before step/3 to preserve floating-point order.
        entry={key,sum,true};
    }
    const double step=(band.maximum_um-band.minimum_um)/64;
    return std::clamp(emissivity,0.,1.)*entry.sum*step/3;
}
double infrared_brightness_temperature(double radiance,InfraredBand band){if(!(radiance>0))return 3;double low=3,high=20000;for(int i=0;i<42;++i){double mid=(low+high)*.5;if(infrared_band_radiance(mid,1,band)<radiance)low=mid;else high=mid;}return (low+high)*.5;}
InfraredImagingOptions infrared_imaging_options(const Json& detector,double distance,int width,int height,double time){InfraredImagingOptions o;o.width=std::clamp(width,3,1024);o.height=std::clamp(height,3,1024);o.distance_km=std::max(0.,distance);o.time_s=time;o.band.minimum_um=std::clamp(number(detector,"irBandMinUm",8),.1,99.);o.band.maximum_um=std::clamp(number(detector,"irBandMaxUm",14),o.band.minimum_um+.01,100.);o.aperture_m=std::clamp(number(detector,"irApertureDiameterM",.25),.001,100.);o.netd_k=std::clamp(number(detector,"irNetdK",.12),0.,100.);return o;}
double infrared_panel_coverage(const Json& p,const Json& d,Vec2d at,double footprint){return PanelMask(p,d).evaluate(at,footprint);}

InfraredFrame infrared_ship_frame(const Catalog& c,const Json& parts,const Json& stats,double heading,const InfraredImagingOptions& o){
    InfraredFrame frame;frame.width=o.width;frame.height=o.height;frame.radiance.resize(size_t(o.width)*o.height);auto cm=stats.value("com",Json::object());auto transform=projection(o,{number(cm,"x"),number(cm,"y")},std::max(.001,number(stats,"radius",1)),heading);double minimum=INFINITY,source_peak=0;Json spots=Json::array();
    Json surfaces=Json::array();for(const auto& p:parts){if(flag(p,"destroyed")||!flag(p,"attached",true))continue;const auto& d=c.definition(p);double temperature=std::clamp(weapon_body_temperature(p,d),3.,20000.),emissivity=std::clamp(number(d,"infraredEmissivity",number(d,"emissivity",.8)),0.,1.),base=infrared_band_radiance(temperature,emissivity,o.band);surfaces.push_back({{"partId",text(p,"id")},{"temperatureK",temperature},{"emissivity",emissivity},{"bandRadiance",base}});if(base>0)minimum=std::min(minimum,base);source_peak=std::max(source_peak,base);auto hot=hotspots(p,temperature,emissivity,o.band);for(auto& s:hot){source_peak=std::max(source_peak,s.radiance);auto local=s.local;if(flag(p,"mirrored"))local.y=-local.y;auto image=transform.image(rotate(local,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")});spots.push_back({{"partId",text(p,"id")},{"xPixels",image.x},{"yPixels",image.y},{"radiusPixels",s.radius*transform.ppm},{"temperatureK",s.temperature}});}
        auto parent_geometry=surface(c,p,d),geometry=parent_geometry;for(auto& ring:geometry)for(auto& q:ring)q=transform.image(q);auto alpha=coverage(geometry,o.width,o.height);
        bool is_panel=panel(d),mirrored=flag(p,"mirrored");PanelMask optical(p,d);Vec2d origin{number(p,"x"),number(p,"y")};std::vector<Hotspot> openings;if(p.contains("cppImpactSites"))for(const auto& hit:p["cppImpactSites"])if(flag(hit,"penetrated")&&openings.size()<12)openings.push_back({{number(hit,"x"),number(hit,"y")},std::max(.00001,number(hit,"radiusM")),0,0});
        double average=is_panel&&std::min(number(d,"width"),number(d,"height"))*transform.ppm<4?mask_average(optical):-1,angle=number(p,"angle"),cosine=std::cos(angle),sine=std::sin(angle);auto cut=round_coverage(openings,parent_geometry,origin,cosine,sine,mirrored,transform),heated=round_coverage(hot,parent_geometry,origin,cosine,sine,mirrored,transform),hot_cut=hotspot_holes(hot,openings,parent_geometry,origin,cosine,sine,mirrored,transform);double extra=hot.empty()?0:std::max(0.,hot[0].radiance-base);
        Coverage weapon_surface,weapon_cover,weapon_hot,weapon_hot_cover;double weapon_delta=0;
        if(weapon_thermal_active(d)){
            const double local_temperature=std::clamp(weapon_local_temperature(p,d),3.,20000.),local_radiance=infrared_band_radiance(local_temperature,emissivity,o.band);weapon_delta=local_radiance-base;
            surfaces.back()["meanTemperatureK"]=number(p,"temperatureK",285);surfaces.back()["bodyTemperatureK"]=temperature;surfaces.back()["localTemperatureK"]=local_temperature;
            if(std::abs(weapon_delta)>1e-15){auto masks=weapon_thermal_mask(p,d);for(const auto& hole:openings)masks.covers.push_back(circle_polygon(hole));auto blocked=mask_intersections(masks.surfaces,masks.covers);weapon_surface=projected_masks(masks.surfaces,parent_geometry,origin,cosine,sine,mirrored,transform);weapon_cover=projected_masks(blocked,parent_geometry,origin,cosine,sine,mirrored,transform);
                std::vector<std::vector<Vec2d>> hot_masks;for(const auto& spot:hot)hot_masks.push_back(circle_polygon(spot));auto overlap=mask_intersections(masks.surfaces,hot_masks),overlap_blocked=mask_intersections(overlap,masks.covers);weapon_hot=projected_masks(overlap,parent_geometry,origin,cosine,sine,mirrored,transform);weapon_hot_cover=projected_masks(overlap_blocked,parent_geometry,origin,cosine,sine,mirrored,transform);
                surfaces.back()["localThermalMaskCount"]=masks.surfaces.size();if(!masks.surfaces.empty()){source_peak=std::max(source_peak,local_radiance);if(local_radiance>0)minimum=std::min(minimum,local_radiance);}
            }
        }
        bool spatial_panel=is_panel&&p.contains("cppPanelThermal");std::array<Coverage,PANEL_THERMAL_NODES> cell_coverage,cell_holes;std::array<double,PANEL_THERMAL_NODES> cell_radiance{};
        if(spatial_panel){const auto temperatures=panel_temperature_nodes(p);const double width=number(d,"width"),height=number(d,"height"),cy=number(d,"centerOffsetY"),sign=panel_root_sign(p);
            Json thermal_nodes=Json::array();for(int cell=0;cell<PANEL_THERMAL_NODES;++cell){double u0=double(cell)/PANEL_THERMAL_NODES,u1=double(cell+1)/PANEL_THERMAL_NODES,y0=cy+(sign<0?u0-.5:.5-u1)*height,y1=cy+(sign<0?u1-.5:.5-u0)*height;std::vector<Vec2d> strip={{-width/2,y0},{width/2,y0},{width/2,y1},{-width/2,y1}};cell_coverage[cell]=projected_masks({strip},parent_geometry,origin,cosine,sine,mirrored,transform);std::vector<std::vector<Vec2d>> holes;for(const auto& opening:openings){auto clipped=convex_intersection(circle_polygon(opening),strip);if(clipped.size()>=3)holes.push_back(std::move(clipped));}cell_holes[cell]=projected_masks(holes,parent_geometry,origin,cosine,sine,mirrored,transform);cell_radiance[cell]=infrared_band_radiance(temperatures[cell],emissivity,o.band);thermal_nodes.push_back(temperatures[cell]);if(cell_radiance[cell]>0)minimum=std::min(minimum,cell_radiance[cell]);source_peak=std::max(source_peak,cell_radiance[cell]);}surfaces.back()["temperatureNodesK"]=std::move(thermal_nodes);
            if(!hot.empty()){double u=.5+(hot[0].local.y-cy)/std::max(1e-12,height)*(sign<0?1:-1);extra=std::max(0.,hot[0].radiance-infrared_band_radiance(panel_local_temperature(p,u),emissivity,o.band));}
        }
        for(int y=0;y<alpha.h;++y)for(int x=0;x<alpha.w;++x){int px=alpha.x0+x,py=alpha.y0+y;double outer=alpha.value[size_t(y)*alpha.w+x],hole=cut.at(px,py),amount=std::max(0.,outer-hole);if(amount<=0)continue;
            double opacity=1;if(is_panel){auto point=transform.ship(px+.5,py+.5)-origin;Vec2d local{point.x*cosine+point.y*sine,-point.x*sine+point.y*cosine};if(mirrored)local.y=-local.y;opacity=average>=0?average:optical.evaluate(local,1/transform.ppm);}amount*=opacity;if(amount<=0)continue;
            // Area coverage remains linear before the PSF. A tiny hotspot or
            // perforation cannot acquire half a detector pixel from smoothing.
            double hot_amount=std::max(0.,std::min(outer,heated.at(px,py))-hot_cut.at(px,py))*opacity;auto index=size_t(py)*o.width+px;double local_emission=base*amount;if(spatial_panel){local_emission=0;for(int cell=0;cell<PANEL_THERMAL_NODES;++cell)local_emission+=cell_radiance[cell]*std::max(0.,cell_coverage[cell].at(px,py)-cell_holes[cell].at(px,py))*opacity;}double weapon_amount=std::clamp(weapon_surface.at(px,py)-weapon_cover.at(px,py),0.,amount)*opacity,weapon_hot_amount=std::clamp(weapon_hot.at(px,py)-weapon_hot_cover.at(px,py),0.,std::min(amount,hot_amount));local_emission+=weapon_delta*weapon_amount;frame.radiance[index]=float(std::max(0.,local_emission+extra*std::min(amount,hot_amount)-std::min(extra,weapon_delta)*weapon_hot_amount)+frame.radiance[index]*(1-amount));
        }

    }finish(frame,o,transform,minimum,source_peak,std::move(spots));frame.diagnostics["surfaces"]=std::move(surfaces);return frame;
}
InfraredFrame infrared_projectile_frame(const Json& p,double heading,const InfraredImagingOptions& o){
    InfraredFrame frame;frame.width=o.width;frame.height=o.height;frame.radiance.resize(size_t(o.width)*o.height);double radius=std::max(.001,number(p,"radiusM",.3)),temperature=std::clamp(number(p,"temperatureK",285),3.,20000.),radiance=infrared_band_radiance(temperature,.8,o.band);auto transform=projection(o,{},radius,heading);std::vector<Vec2d> ring;for(int i=0;i<48;++i){double a=i*2*PI/48;ring.push_back(transform.image({radius*std::cos(a),radius*std::sin(a)}));}auto alpha=coverage({ring},o.width,o.height);for(int y=0;y<alpha.h;++y)for(int x=0;x<alpha.w;++x)frame.radiance[size_t(alpha.y0+y)*o.width+alpha.x0+x]=float(radiance*alpha.value[size_t(y)*alpha.w+x]);finish(frame,o,transform,radiance,radiance,Json::array());return frame;
}
}
