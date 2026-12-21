#include "fusion_damage.hpp"
#include "fusion_geometry.hpp"
#include "fusion_structure.hpp"
#include "pressure_opening.hpp"
#include "rcs_spec.hpp"
#include "simulation.hpp"
#include <array>
#include <utility>

namespace moonflight {
namespace {
constexpr size_t max_sites=32;
constexpr double isolation_time_s=30.;
constexpr double branch_share=.025;

// Game tuning, expressed as fractions of total rated HP. Local failures
// should appear well before a large engine loses all of its structure.
double section_limit(std::string_view name){
    if(name=="tank")return .10;
    if(name=="vessel")return .08;
    if(name=="mount"||name=="frame")return .22;
    if(name=="coil")return .055;
    if(name=="feed")return .09;
    return .16;
}

// Gameplay model for the three concept engines. The nominal brace span
// follows the geometry stations in fusion_geometry.cpp. Keep it independent
// of the number of convex cells, current fragment mass and camera scale.
struct FusionLoad {
    double work_j=0.,cut_radius_m=0.;
};
FusionLoad contact_load(const Json& spec,std::string_view section,double diameter,bool thermal){
    const auto variant=text(spec,"fusionVariant");
    const double span=std::max(.01,std::min(number(spec,"width"),number(spec,"height")));
    const double brace=std::max(.01,number(spec,"height")*
        (variant=="titan"?2./726.:variant=="bronto"?3./648.:2.6/91.));
    const double d=std::clamp(diameter,.004,.3*span);
    const double scale=d/brace;
    const double strength=section=="frame"?.55:section=="vessel"?.7:section=="coil"?.85:
                          section=="feed"?1.2:section=="core"?1.8:section=="mount"?1.45:1.;
    // Rate a brace-sized strike against the same HP work scale as other
    // parts. Larger footprints cost more. Heat must build up over the spot
    // and cannot produce the lateral tearing of a mechanical contact.
    const double base=std::max(1.,number(spec,"hp",100.))*15.*strength;
    const double cost=base*scale*(thermal?96.+32.*scale:1.+.35*scale);
    const double radius=thermal?.55*d:std::hypot(.65*d,.52*std::sqrt(d*brace));
    return {std::max(1.e-6,cost),std::min(radius,.08*span)};
}

unsigned lost_vessels(const Json& part){
    return unsigned(std::clamp(number(part,"cppFusionLostVessels"),0.,7.));
}

bool same_section(const Json& a,const Json& b){
    return text(a,"section")==text(b,"section")&&number(a,"index")==number(b,"index");
}

// Cuts belong to the frame, so they must stay put even if the skin tears
// further or several old shell marks are folded into one save record.
void add_frame_cut(Json& mark,Vec2d q,double radius,double limit){
    auto& cuts=mark["frameCuts"];
    if(!cuts.is_array())cuts=Json::array();
    for(auto& cut:cuts){
        const double r=number(cut,"radiusM");
        const double d=std::hypot(number(cut,"x")-q.x,number(cut,"y")-q.y);
        if(d>.45*std::max(r,radius))continue;
        cut["radiusM"]=std::max(r,std::min(limit,std::hypot(r,radius)));
        return;
    }
    if(cuts.size()<pressure_cut_limit)
        cuts.push_back({{"x",q.x},{"y",q.y},{"radiusM",radius}});
}

// A heavily peppered part must still accept a hit in a previously intact
// section. Compact two marks of the same section, keeping the buffer owner.
void compact_sites(Json& sites){
    size_t from=0,to=0;
    double nearest=1.e100;
    for(size_t i=0;i<sites.size();++i){
        const auto& a=sites[i];
        if(a.contains("bufferKg"))continue;
        for(size_t j=0;j<sites.size();++j){
            const auto& b=sites[j];
            if(i==j||!same_section(a,b))continue;
            const double delta=std::hypot(number(a,"x")-number(b,"x"),number(a,"y")-number(b,"y"));
            if(delta<nearest){from=i;to=j;nearest=delta;}
        }
    }
    if(from==to)return;
    const auto& a=sites[from];
    auto& b=sites[to];
    b["damage"]=std::min(1.,number(a,"damage")+number(b,"damage"));
    b["penetrated"]=flag(a,"penetrated")||flag(b,"penetrated");
    b["radiusM"]=std::max(number(a,"radiusM"),number(b,"radiusM"));
    if(number(a,"openingRadiusM")>number(b,"openingRadiusM")){
        b["openingRadiusM"]=number(a,"openingRadiusM");
        b["openingKind"]=text(a,"openingKind","open");
        b["openedAtS"]=number(a,"openedAtS",number(a,"timeS"));
        b.erase("lastMeltS");
        if(a.contains("lastMeltS"))b["lastMeltS"]=a.at("lastMeltS");
    }
    if(a.contains("frameCuts"))for(const auto& cut:a.at("frameCuts")){
        const auto radius=number(cut,"radiusM");
        add_frame_cut(b,{number(cut,"x"),number(cut,"y")},radius,radius);
    }
    b["lostKg"]=number(a,"lostKg")+number(b,"lostKg");
    sites.erase(sites.begin()+from);
}

struct Branch {
    std::vector<Json*> holes;
    double requested=0.;
    double severity=0.;
};
}

double fusion_contact_work(const Json& spec,const Json& hit){
    const auto pos=hit.find("positionLocalM");
    if(pos==hit.end()||!pos->is_object())return number(spec,"hp",100.)*15.;
    const auto section=propulsion_section_at(spec,{number(*pos,"x"),number(*pos,"y")});
    return contact_load(spec,section.name,number(hit,"diameterM"),text(hit,"kind")=="laser").work_j;
}

bool damage_propulsion_section(Catalog& c,Json& part,Vec2d q,double fraction,bool penetrated,double radius,double now,std::string_view cause,const Json* hit_budget){
    if(!(fraction>0.)||!std::isfinite(fraction)||!std::isfinite(q.x)||!std::isfinite(q.y))return false;
    const auto& spec=c.definition(part);
    const auto section=propulsion_section_at(spec,q);
    if(!*section.name)return false;
    auto& sites=part["cppSectionDamage"];
    if(!sites.is_array())sites=Json::array();
    radius=std::isfinite(radius)?std::max(.001,radius):.001;
    // Keep distinct small contacts even on a very large tank. Only merge a
    // repeat inside the smaller footprint, not a fraction of the vessel radius.
    const double patch_radius=.001;
    Json *hit=nullptr,*exposed=nullptr;
    double best=1.e100,closest=.94;
    Vec2d contact{};
    const bool spherical=section.radii.x>0.&&section.radii.y>0.;
    for(auto& mark:sites){
        if(text(mark,"section")!=section.name||number(mark,"index")!=section.index)continue;
        const Vec2d original{number(mark,"x"),number(mark,"y")};
        const double distance=(q-original).length();
        // Test the old opening only. A contact that first breaks the skin
        // cannot also erase the newly visible ribs. At the silhouette,
        // translate a repeated rim contact into the projected opening.
        if(spherical&&flag(mark,"penetrated")){
            const auto opening=pressure_opening(mark);
            const Vec2d aligned=opening.at(0.,0.)+(q-original);
            const auto d=opening.distance(q),edge=opening.distance(aligned);
            if(std::min(d,edge)<closest){
                closest=std::min(d,edge);
                exposed=&mark;
                contact=d<edge?q:aligned;
            }
        }
        if(distance<best&&distance<=std::max(patch_radius,.5*std::min(radius,number(mark,"radiusM")))){
            best=distance;
            hit=&mark;
        }
    }
    if(exposed){
        const auto opening=pressure_opening(*exposed);
        const double section_r=std::min(section.radii.x,section.radii.y);
        const double strength=std::clamp(fraction/section_limit(section.name),0.,1.);
        const double limit=section_r*opening.depth*(.92-.70*closest);
        const double gap=std::min(limit,std::hypot(radius,section_r*.129*std::sqrt(strength)));
        if(gap>1.e-6)add_frame_cut(*exposed,contact,gap,limit);
        if(!hit)hit=exposed;
    }
    if(!hit){
        if(sites.size()>=max_sites)compact_sites(sites);
        if(sites.size()>=max_sites)return false;
        sites.push_back({{"section",section.name},{"index",section.index},{"x",q.x},{"y",q.y},
                         {"cx",section.center.x},{"cy",section.center.y},{"rx",section.radii.x},{"ry",section.radii.y},
                         {"lostKg",0.},{"leakKgS",0.}});
        hit=&sites.back();
    }
    auto& mark=*hit;
    const bool was_open=flag(mark,"penetrated");
    mark["damage"]=std::clamp(number(mark,"damage")+fraction/section_limit(section.name),0.,1.);
    // Old blueprints, visual fixtures and standalone tanks have no local
    // contact budget. Their existing section and venting paths stay intact.
    const bool structural=hit_budget&&spec.contains("fusionVariant");
    double cut_radius=0.;
    if(structural){
        const auto load=contact_load(spec,section.name,2.*radius,cause=="laser");
        const double required=std::max(1.e-6,number(*hit_budget,"fusionContactWorkJ",load.work_j));
        const double ratio=number(*hit_budget,"depositedEnergyJ")/required;
        const double wear=std::clamp(number(mark,"breachWear")+ratio,0.,1.);
        mark["breachWear"]=wear;
        mark["penetrated"]=was_open||wear>=1.-1.e-8;
        // A puncture and a failed module are separate events. All strikes
        // on this module share one damage accumulator, including small hits.
        cut_radius=load.cut_radius_m;
        if(wear_fusion_module(part,spec,q,cut_radius,ratio,cause=="laser")){
            mark["breachWear"]=0.;
            mark["penetrated"]=true;
        }
    }else mark["penetrated"]=was_open||penetrated||number(mark,"damage")>=.6-1.e-12;
    mark["radiusM"]=std::max(number(mark,"radiusM"),radius);
    mark["timeS"]=now;
    if(flag(mark,"penetrated")){
        if(!was_open)mark["openedAtS"]=now;
        const double wear=number(mark,"damage");
        const bool shell=section.radii.x>0.&&section.radii.y>0.;
        const double span=shell?std::min(section.radii.x,section.radii.y):
            .036*std::min(number(spec,"width"),number(spec,"height"));
        // The affected material area grows with local work / section capacity.
        // A torn sphere shares this nominal aperture with tank venting.
        // The projected shape and exposed frame never set the flow area.
        const double footprint=std::min(number(mark,"radiusM"),span);
        const bool thermal=cause=="laser";
        const bool tear=!thermal&&(cause=="collision"||wear>=.60);
        // A localized puncture or melt in the skin follows the local mark,
        // not the diameter of the entire storage vessel. Keep the broad
        // tearing treatment for peeled panels. Tint never changes the hole.
        const double spread=tear?.29:thermal?.127:.087;
        const double extent=(shell&&!tear)?footprint*(thermal?.42:.28):span*spread;
        const double half_width=structural?(shell?std::min(cut_radius,span*.40):cut_radius):
            std::min(span*.40,std::hypot(footprint,extent*std::sqrt(wear)));
        if(half_width>number(mark,"openingRadiusM")||!mark.contains("openingKind")){
            mark["openingRadiusM"]=half_width;
            mark["openingKind"]=thermal?"melt":tear?"open":"pierce";
        }
        if(shell&&thermal&&text(mark,"openingKind")=="melt")mark["lastMeltS"]=now;
    }else{
        mark["openingKind"]="surface";
        mark["openingRadiusM"]=0.;
    }
    return flag(mark,"penetrated");
}

double propulsion_section_factor(const Json& part){
    if(flag(part,"cppFusionInert")||flag(part,"cppFusionDetached"))return 0.;
    const unsigned lost=lost_vessels(part);
    const auto it=part.find("cppSectionDamage");
    std::array<double,3> branches{};
    for(size_t i=0;i<branches.size();++i)if(lost&(1u<<i))branches[i]=1.;
    std::array<double,15> coils{};
    double core=0.,feed=0.,mount=0.,frame=0.,nozzle=0.;
    if(it!=part.end()&&it->is_array())for(const auto& site:*it){
        const double damage=std::clamp(number(site,"damage"),0.,1.);
        const std::string name=text(site,"section");
        const auto i=number(site,"index");
        if(name=="vessel"&&i>=0&&i<branches.size())branches[size_t(i)]+=damage;
        else if(name=="coil"&&i>=0&&i<coils.size())coils[size_t(i)]+=damage;
        else if(name=="core")core+=damage;
        else if(name=="feed")feed+=damage;
        else if(name=="mount")mount+=damage;
        else if(name=="frame")frame+=damage;
        else if(name=="nozzle")nozzle+=damage;
    }
    // The three feed branches work in parallel. The common feed, core,
    // nozzle and attachment are in series and each can disable the engine.
    double supply=0.,field=1.;
    for(double severity:branches)supply+=std::max(0.,1.-severity)/3.;
    for(double severity:coils)field-=.25*std::min(1.,severity);
    return supply*std::max(0.,field)*std::max(0.,1.-std::max({core,feed,mount,nozzle}))
           *(1.-.35*std::min(1.,frame));
}

bool propulsion_leak_pending(const Json& part){
    if(flag(part,"cppFusionDetached"))return false;
    const auto sites=part.find("cppSectionDamage");
    if(sites==part.end()||!sites->is_array())return false;
    // Multiple holes in a vessel share the first hole's shut-off timer.
    // An isolated or dry engine should not rescan all the ship's tanks.
    unsigned breached=0,closed=lost_vessels(part);
    for(const auto& mark:*sites){
        if(!flag(mark,"penetrated")||text(mark,"section")!="vessel")continue;
        if(number(mark,"leakKgS")>0.)return true; // clear last tick's jet
        const double i=number(mark,"index");
        if(!(i>=0.&&i<3.))continue;
        const unsigned mask=1u<<unsigned(i);
        breached|=mask;
        if(mark.contains("bufferKg")&&(number(mark,"bufferKg")<=0.||number(mark,"bufferSeconds")<=0.))closed|=mask;
    }
    return (breached&~closed)!=0;
}

double advance_propulsion_leaks(const Catalog& c,Ship& ship,double dt,bool infinite_fuel){
    if(!(dt>0.))return 0.;
    size_t engines=0;
    for(const auto& part:ship.parts){
        if(flag(part,"destroyed")||!flag(part,"attached",true)||flag(part,"cppFusionDetached"))continue;
        const auto spec=c.parts.find(text(part,"typeId"));
        if(spec==c.parts.end()||!spec->contains("fusionVariant"))continue;
        const auto family=text(*spec,"fusionVariant");
        if(family=="bronto"||family=="titan")++engines;
    }
    if(!engines)return 0.;
    // The three built-in vessels are feed buffers, not three additional
    // full tanks. Their quotas share the existing physical D / He-3 mass.
    // A pierced branch can only drain its original allocation, never refill.
    const double stock=std::max(0.,std::min(propellant_inventory_kg(ship.parts,"liquid-deuterium")/.4,
                                            propellant_inventory_kg(ship.parts,"liquid-helium3")/.6));
    std::vector<Branch> active;
    double requested=0.;
    for(auto& part:ship.parts){
        auto marks=part.find("cppSectionDamage");
        if(marks==part.end()||!marks->is_array()||flag(part,"destroyed")||!flag(part,"attached",true)||flag(part,"cppFusionDetached"))continue;
        // Isolation capacity belongs to the original feed hardware, even
        // when the live engine has already lost its nozzle and thrust.
        const auto& d=c.parts.at(text(part,"typeId"));
        const auto family=text(d,"fusionVariant");
        if(family!="bronto"&&family!="titan")continue; // Separate tanks use tank_venting exclusively.
        std::array<Branch,3> branches;
        const unsigned lost=lost_vessels(part);
        for(auto& mark:*marks){
            if(text(mark,"section")!="vessel"||!flag(mark,"penetrated"))continue;
            mark["leakKgS"]=0.;
            const double i=number(mark,"index");
            if(!(i>=0&&i<3)||(lost&(1u<<unsigned(i))))continue;
            auto& branch=branches[size_t(i)];
            branch.holes.push_back(&mark);
            if(mark.contains("bufferKg"))std::swap(branch.holes.front(),branch.holes.back());
            branch.severity+=std::clamp(number(mark,"damage"),.01,1.);
        }
        for(auto& branch:branches){
            if(branch.holes.empty())continue;
            auto& owner=*branch.holes.front();
            if(!owner.contains("bufferKg")){
                const double flow=number(d,"thrustN")/(G0*std::max(1.,number(d,"ispSeconds")));
                const double limit=std::min(stock*branch_share/engines,flow*isolation_time_s);
                owner["initialBufferKg"]=limit;
                owner["bufferKg"]=limit;
                owner["bufferSeconds"]=isolation_time_s;
            }
            const double time=std::clamp(number(owner,"bufferSeconds"),0.,isolation_time_s);
            const double buffer=std::min(stock,std::max(0.,number(owner,"bufferKg")));
            if(buffer<=0.||time<=0.){owner["bufferKg"]=0.;continue;}
            const double rate=number(owner,"initialBufferKg")*(.2+std::min(1.,branch.severity))/isolation_time_s;
            branch.requested=std::min(buffer,rate*std::min(dt,time));
            owner["bufferSeconds"]=std::max(0.,time-dt);
            requested+=branch.requested;
            active.push_back(std::move(branch));
        }
    }
    const double ratio=infinite_fuel||requested<=0.?0.:std::min(1.,stock/requested);
    for(auto& branch:active){
        auto& owner=*branch.holes.front();
        const double loss=branch.requested*ratio;
        owner["bufferKg"]=number(owner,"bufferSeconds")>0.?std::max(0.,number(owner,"bufferKg")-loss):0.;
        for(auto* mark:branch.holes){
            const double lost=loss*std::clamp(number(*mark,"damage"),.01,1.)/branch.severity;
            (*mark)["lostKg"]=number(*mark,"lostKg")+lost;
            (*mark)["leakKgS"]=lost/dt;
        }
    }
    return requested*ratio;
}
}
