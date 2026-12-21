#include "truss_loading.hpp"
#include "truss_connectivity.hpp"

namespace moonflight {
namespace {
// Nominal M-06 steel. The database has no measured dynamic failure law
// or wall profiles for these parts. Use the same uniform gauge as truss_mass.
struct Contact {
    size_t index=0;
    double t=0., width=0., length=0., section=0., gauge=0.;
};
Contact locate(const Json& p,const Json& d,Vec2d point,double tolerance){
    const double w=number(d,"width"),h=number(d,"height");
    const auto beams=intact_truss_beams(p,w,h);
    double projected=0.,best=INFINITY;
    for(const auto& b:beams)projected+=(b.b-b.a).length()*b.width;
    const double density=number(d,"trussDensity",7900.);
    const double gauge=number(d,"trussStockMassKg",number(d,"dryMassKg"))/std::max(1.e-9,projected*density);
    Contact result;
    for(const auto& span:truss_active_spans(p,w,h)){
        const auto& b=beams[span.beam];
        const Vec2d axis=b.b-b.a;
        const double length=axis.length();
        if(length<=0.||span.to-span.from<1.e-5)continue;
        const Vec2d u=axis/length;
        const double x=(point-b.a).dot(u),y=std::abs((point-b.a).dot({-u.y,u.x}));
        const double t=std::clamp(x/length,span.from,span.to);
        const double gap=std::hypot(x-t*length,std::max(0.,y-.5*b.width));
        const double score=gap*1.e4+y;
        if(gap<=tolerance+1.e-8&&score<=best){
            result={span.beam,t,b.width,length,gauge*b.width,gauge};best=score;
        }
    }
    return result;
}
double flow_stress(const Json& d){return .5e6*(number(d,"trussYieldMPa",205.)+number(d,"trussTensileMPa",515.));}
double plastic_work(const Json& d,const Contact& c){
    return flow_stress(d)*number(d,"trussFailureStrain",.02)*c.section*c.width;
}
}

double truss_contact_work(const Json& p,const Json& d,const Json& hit){
    const auto kind=truss_kind(p);
    const double fallback=number(d,"hp",100)*15.;
    if((kind!=TrussKind::Giant&&kind!=TrussKind::Adapter)||!hit.contains("positionLocalM"))return fallback;
    const auto& pt=hit.at("positionLocalM");
    const double w=number(d,"width"),h=number(d,"height");
    const double diameter=std::clamp(number(hit,"diameterM"),0.,.1*std::min(w,h));
    const auto c=locate(p,d,{std::clamp(number(pt,"x"),-.5*w,.5*w),std::clamp(number(pt,"y"),-.5*h,.5*h)},diameter*.5);
    if(c.width<=0.)return fallback;
    // Plastic work over a local crush zone. Small holes can pass through
    // without parting the entire section. This same work is deducted from
    // the outgoing projectile, not counted again at the next member.
    const double zone=std::min(c.width,diameter+2.*c.gauge);
    return std::max(1.e-6,flow_stress(d)*PI*.25*zone*zone*c.gauge);
}

double truss_member_load(Json& p,const Json& d,const Json& hit,Vec2d point,double tolerance,double fallback){
    if(!hit.contains("depositedEnergyJ"))return fallback;
    const double energy=number(hit,"depositedEnergyJ");
    if(!(energy>0.)||!std::isfinite(energy))return 0.;
    const auto c=locate(p,d,point,tolerance);
    if(c.width<=0.)return 0.;
    const double now=number(hit,"timeS");
    const bool laser=text(hit,"kind")=="laser";
    // Separate persistent plastic deformation and transient enthalpy. A
    // focussed laser can bore a hole long before it melts a complete web.
    const double strip=std::clamp(number(hit,"diameterM"),c.gauge,c.width);
    const double to_melt=number(d,"trussDensity",7900.)*c.section*strip*
        (500.*std::max(0.,1671.-number(p,"temperatureK",285.))+270000.);
    const double to_tear=plastic_work(d,c);
    if(!(to_melt>0.&&to_tear>0.))return 0.;
    auto& sites=p["cppTrussWear"];
    if(!sites.is_array())sites=Json::array();
    Json* site=nullptr;
    double nearest=.5*c.width;
    for(auto& s:sites){
        if(number(s,"beam",-1)!=c.index)continue;
        const double dx=std::abs(number(s,"at")-c.t)*c.length;
        if(dx<=nearest){site=&s;nearest=dx;}
    }
    if(!site){
        if(sites.size()>=128)sites.erase(sites.begin());
        sites.push_back({{"beam",c.index},{"at",c.t}});
        site=&sites.back();
    }
    const double age=std::max(0.,now-number(*site,"timeS",now));
    const double diffusion=std::clamp(c.gauge*c.gauge/4.e-6,.1,120.);
    const double thermal=number(*site,"thermal")*std::exp(-age/diffusion)+(laser?energy/to_melt:0.);
    const double strain=number(*site,"strain")+(laser?0.:energy/to_tear);
    const double ratio=thermal+strain;
    (*site)["thermal"]=thermal;(*site)["strain"]=strain;(*site)["timeS"]=now;
    p["cppTrussContact"]={{"beam",c.index},{"kind",text(hit,"kind")},{"timeS",now},{"at",c.t},
        {"widthM",c.width},{"sectionM2",c.section},{"absorbedJ",energy},
        {"workJ",laser?to_melt:to_tear},{"ratio",ratio},{"material","M-06"},{"severed",false}};
    if(ratio<1.-1.e-8)return 0.;
    // Geometry API accepts a dimensionless severity for gap width only.
    (*site)["thermal"]=0.;(*site)["strain"]=0.;
    return std::clamp(.002+.01*(ratio-1.),.002,.3);
}
}
