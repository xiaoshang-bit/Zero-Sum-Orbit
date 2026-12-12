#include "impact_ejecta_fixtures.hpp"
#include "godot/app.hpp"
#include "core/systems.hpp"
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
Json point(Vec2d value){return {{"x",value.x},{"y",value.y}};}
Vec2d point(const Json& value){return {number(value,"x"),number(value,"y")};}
std::string canonical_case(const std::string& kind){
    if(kind=="impact-ejecta-normal"||kind=="ejecta-normal")return "normal";
    if(kind=="impact-ejecta-flash"||kind=="ejecta-flash")return "flash";
    if(kind=="impact-ejecta-grazing"||kind=="ejecta-grazing")return "grazing";
    if(kind=="impact-ejecta-penetration"||kind=="ejecta-penetration")return "penetration";
    if(kind=="impact-ejecta-breakup"||kind=="ejecta-breakup")return "breakup";
    if(kind=="impact-ejecta-breakup-flash")return "breakup-flash";
    return {};
}
const Json* first_contact(const Json& report){
    for(const auto& event:report["events"])if(event.contains("energyJ")&&event.contains("contactNormal"))return &event;
    return nullptr;
}
Json audit(const Json& report,const std::string& kind,const Json& contact,double initial_target_mass){
    const auto& parameters=report["parameters"];
    int impact_sites=0,open_sites=0,destroyed_parts=0,physical_fragments=0;
    double visual_energy=0,effective_ejecta_mass=0,fragment_mass=0,fragment_energy=0;
    double maximum_fragment_speed=0,maximum_fragment_spin=0,kinetic=0,angular=0;
    Vec2d momentum;
    Json site_evidence=Json::array(),fragment_evidence=Json::array();
    auto add_body=[&](const Json& state,double mass,double inertia){
        if(!(mass>0))return;
        auto velocity=Vec2d{number(state,"vx")*1000,number(state,"vy")*1000};
        auto position=Vec2d{number(state,"x")*1000,(number(state,"y")-1e9)*1000};
        momentum=momentum+velocity*mass;
        kinetic+=.5*mass*velocity.dot(velocity)+.5*inertia*std::pow(number(state,"omega"),2);
        angular+=mass*(position.x*velocity.y-position.y*velocity.x)+inertia*number(state,"omega");
    };
    for(const auto& body:report["bodies"]){
        const auto& mass=body["mass"];
        add_body(body["state"],number(mass,"massKg"),number(mass,"inertiaKgM2",number(mass,"inertia")));
        for(const auto& part:body["parts"]){
            if(flag(part,"destroyed"))++destroyed_parts;
            for(const auto& site:part.value("cppImpactSites",Json::array())){
                ++impact_sites;if(flag(site,"penetrated"))++open_sites;
                visual_energy+=number(site,"visualEjectaEnergyJ");
                effective_ejecta_mass+=number(site,"effectiveEjectaMassKg");
                Json entry={{"partId",text(part,"id")},{"face",text(site,"face")},{"timeS",number(site,"timeS")},{"energyJ",number(site,"energyJ")},{"penetrated",flag(site,"penetrated")}};
                for(auto field:{"normalLocal","relativeVelocityLocalMS","birthState","incidentJ","residualJ","visualEjectaEnergyJ","effectiveEjectaMassKg"})if(site.contains(field))entry[field]=site[field];
                site_evidence.push_back(std::move(entry));
            }
        }
    }
    for(const auto& shot:report["projectiles"]){
        double mass=number(shot,"massKg"),radius=number(shot,"radiusM");
        // This is the real shot's translational/angular state, not a rendered trail.
        add_body(shot["state"],mass,.4*mass*radius*radius);
    }
    for(const auto& fragment:report["debris"])if(flag(fragment,"cppFragment")&&!flag(fragment,"destroyed")){
        ++physical_fragments;double mass=number(fragment,"fragmentMassKg");fragment_mass+=mass;
        auto state=fragment.value("s",fragment);double speed=std::hypot(number(state,"vx"),number(state,"vy"))*1000;
        fragment_energy+=.5*mass*speed*speed+.5*number(fragment,"fragmentInertiaKgM2")*std::pow(number(state,"omega"),2);
        maximum_fragment_speed=std::max(maximum_fragment_speed,speed);maximum_fragment_spin=std::max(maximum_fragment_spin,std::abs(number(state,"omega")));
        add_body(state,mass,number(fragment,"fragmentInertiaKgM2"));
        Json entry={{"id",text(fragment,"id")},{"sourcePartId",text(fragment,"sourcePartId")},{"sourceTypeId",text(fragment,"sourceTypeId")},{"massKg",mass},{"state",state},{"polygonVertices",fragment.value("fragmentPolygon",Json::array()).size()}};
        for(auto field:{"bornTimeS","breakupEnergyBudgetJ","breakupEnergyJ","sourceInertiaKgM2","sourceOmega"})if(fragment.contains(field))entry[field]=fragment[field];
        fragment_evidence.push_back(std::move(entry));
    }
    double angle=number(contact,"angleDeg"),age=number(report,"time")-number(contact,"time");
    const bool early=kind=="flash"||kind=="breakup-flash";
    if(age<(early?.001:.025)||age>(early?.04:.125))throw std::runtime_error("Impact ejecta fixture did not capture the physical contact's short aftermath");
    if(impact_sites==0)throw std::runtime_error("Impact ejecta fixture has no recorded physical surface contact");
    if(kind=="grazing"&&angle<45)throw std::runtime_error("Grazing ejecta fixture contacted at a non-grazing surface angle");
    if(kind=="penetration"&&(!flag(contact,"penetrated")||open_sites==0))throw std::runtime_error("Penetration ejecta fixture did not open a real hull puncture");
    if((kind=="breakup"||kind=="breakup-flash")&&(destroyed_parts==0||physical_fragments<3))throw std::runtime_error("Breakup ejecta fixture did not produce independent physical shards (destroyed="+std::to_string(destroyed_parts)+", fragments="+std::to_string(physical_fragments)+", firstTargetPart="+text(contact,"partId",text(contact,"targetPartId"))+")");
    if((kind=="normal"||kind=="flash"||kind=="grazing")&&destroyed_parts!=0)throw std::runtime_error("Surface ejecta fixture unexpectedly destroyed its target");
    auto direction=rotate(Vec2d{0,-1},number(parameters,"angleDeg")*PI/180);
    auto initial_momentum=direction*(number(parameters,"massKg")*number(parameters,"speedMS"));
    double normal_speed=std::abs(point(contact["contactNormal"]).dot(direction))*number(parameters,"speedMS");
    return {{"case","impact-ejecta-"+kind},{"realPhysics",true},{"captureTime",number(report,"time")},{"contactTime",number(contact,"time")},{"captureAgeS",age},{"contact",contact},{"actualContactAngleDeg",angle},{"incidentNormalSpeedMS",normal_speed},{"impactSiteCount",impact_sites},{"openPunctureCount",open_sites},{"destroyedPartCount",destroyed_parts},{"physicalFragmentCount",physical_fragments},{"physicalFragmentMassKg",fragment_mass},{"physicalFragmentKineticJ",fragment_energy},{"maxPhysicalFragmentSpeedMS",maximum_fragment_speed},{"maxPhysicalFragmentSpinRadS",maximum_fragment_spin},{"visualEjectaEnergyJ",visual_energy},{"effectiveEjectaMassKg",effective_ejecta_mass},{"sourceEnergyJ",number(report,"sourceEnergyJ")},{"initialTargetMassKg",initial_target_mass},{"totalKineticJ",kinetic},{"totalMomentumNs",point(momentum)},{"initialMomentumNs",point(initial_momentum)},{"linearMomentumErrorNs",(momentum-initial_momentum).length()},{"totalAngularMomentumKgM2S",angular},{"initialAngularMomentumKgM2S",number(parameters,"offsetM")*number(parameters,"massKg")*number(parameters,"speedMS")},{"impactSites",site_evidence},{"physicalFragments",fragment_evidence}};
}
}

bool apply_impact_ejecta_fixture(MoonFlightApp& app,const std::string& requested){
    const auto kind=canonical_case(requested);if(kind.empty())return false;
    app.cancel_laboratory();app.lab_running=false;
    const bool grazing=kind=="grazing",penetration=kind=="penetration",breakup=kind=="breakup"||kind=="breakup-flash",early=kind=="flash"||kind=="breakup-flash";
    auto target=app.catalog->default_part(breakup?"structural-side-plate":"tank-medium","p-ejecta-target");
    if(breakup){
        // A current standalone material coupon avoids the retired integral
        // tank-frame migration path. The 40 MJ impact alone must fracture it.
        target["size"]={{"width",4.},{"height",2.}};target["plateMaterialId"]="M-14";target["armor"]=Json::array();
    }else{
        target["fuelKg"]=0.;
        target["tankFrame"]=true;target["armor"]=Json::array({{{"id","a-ejecta-target"},{"materialId","M-14"},{"thicknessMm",penetration?.1:5.},{"gapMm",0.}}});
    }
    Json blueprint={{"name","原生撞击喷溅验证"},{"rootId","p-ejecta-target"},{"parts",Json::array({target})}};
    app.lab_parameters={{"blueprint",blueprint},{"sourceBlueprint",blueprint},{"targetPartId","p-ejecta-target"},{"mode","impact"},{"kind",breakup?"block":"sphere"},{"massKg",breakup?20.:penetration?.5:.05},{"speedMS",breakup?2000.:200.},{"widthM",penetration?.01:.08},{"heightM",penetration?.01:.08},{"materialId","M-14"},{"face","top"},{"angleDeg",grazing?70.:0.},{"offsetM",grazing?-1.2:0.},{"restitution",.2},{"recordTimeline",true}};
    auto mass=app.catalog->mass_properties(blueprint["parts"]);
    app.lab_session=std::make_shared<LaboratorySession>(*app.catalog,app.lab_parameters);
    Json contact;
    // Stop on a contact made by the real collision solver, rather than assuming
    // a hit time or manufacturing an effect event for a screenshot.
    for(int step=0;step<200;++step){
        app.lab_session->advance(.01,0);
        const auto report=app.lab_session->report(false);
        if(const auto* event=first_contact(report)){contact=*event;break;}
    }
    if(contact.empty())throw std::runtime_error("Impact ejecta fixture projectile missed its physical target");
    // The explicit flash case alone captures the first few milliseconds.
    app.lab_session->advance(early?.004:breakup?.08:grazing?.045:.06,0);
    auto report=app.lab_session->report();
    auto proof=audit(report,kind,contact,number(mass,"massKg"));if(early)proof["earlyContactCapture"]=true;
    app.lab_elapsed=number(report,"time");report["live"]=true;
    app.lab_parameters["lastReport"]=std::move(report);
    app.page="lab";app.started=true;app.map_view=false;app.flight_drawer="";app.camera={};
    app.sim->paused=true;app.paused_before_menu=true;
    app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;app.preferences["showShadows"]=true;
    app.set_meta("lab_source",String("plate"));app.set_meta("lab_weapon_family",String("impact"));
    app.set_meta("lab_particles",true);app.set_meta("lab_boxes",false);app.set_meta("lab_cutaway",false);
    app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",breakup?42.:penetration?45.:60.);app.set_meta("lab_view_pan",Vector2());
    app.set_meta("fixture_verification",String::utf8(proof.dump().c_str()));
    app.set_meta("performance_fixture",String::utf8(("fixture:"+requested).c_str()));
    app.rebuild();return true;
}
}
