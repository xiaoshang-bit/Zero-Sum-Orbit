#include "fragment_material_fixtures.hpp"
#include "godot/app.hpp"
#include "core/catalog.hpp"
#include "core/simulation.hpp"
#include "core/debris.hpp"
#include "core/armor_frame.hpp"
#include "core/orbit.hpp"
#include "core/editing.hpp"
#include "core/damage_effects.hpp"
#include "fragment_visual_variation.hpp"
#include <set>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
bool fragment_decal_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind!="fragment-materials-decals")return false;
    app.cancel_laboratory();
    Json parts=Json::array();
    const std::vector<std::string> types={"tank-small","crew-cabin","structural-side-plate"};
    for(int i=0;i<6;++i){
        const int column=i%3;
        auto part=app.catalog->default_part(types[column],"p-paint-"+std::to_string(i),(column-1)*5.6,i<3?1.95:-1.95);
        part["size"]={{"width",4.},{"height",2.1}};
        part["fuelKg"]=0.;
        part["angle"]=column==1?-.13:.08;
        part["mirrored"]=column==1;
        if(column==2)part["plateMaterialId"]="MAT-046";
        part["decals"]=Json::array({{{"id","cn"},{"x",.2},{"y",.08},{"angle",-.07},{"width",2.7},{"height",1.8},{"opacity",1.},{"mirrored",false}}});
        parts.push_back(std::move(part));
    }
    Json blueprint={{"name","Fragment decal continuity"},{"rootId","p-paint-0"},{"parts",parts}};
    app.editor->set_blueprint(blueprint);
    app.sim->reset(blueprint,false);
    app.sim->ships.resize(1);
    auto* hull=app.sim->player();
    hull->parts=parts;
    hull->stats=app.catalog->mass_properties(parts);
    hull->state=circular_state("earth",400,0);
    hull->state.theta=0.;
    const auto mass=hull->stats;
    const auto rng=app.sim->rng_state;
    for(auto& part:hull->parts){
        part["health"]=0.;
        part["destroyed"]=true;
        part["attached"]=false;
    }
    emit_destroyed_debris(*app.sim,*hull,mass);
    std::set<std::string> sources;
    size_t fragments=0;
    for(auto& piece:app.sim->debris)if(flag(piece,"cppFragment")){
        const auto& source=piece.at("fragmentSource");
        if(!source.contains("decals")||source.at("decals")!=parts[0].at("decals"))
            throw std::runtime_error("Decal did not survive fragment source creation");
        ++fragments;
        sources.insert(text(piece,"sourcePartId"));
        // Frozen visual inspection only. The upper row shows the partition
        // in place. In the lower row pull the same paint apart at the seams.
        if(text(piece,"sourcePartId")>="p-paint-3"){
            auto& state=piece["s"];
            const auto delta=rotate({number(piece,"fragmentOriginX"),number(piece,"fragmentOriginY")},number(state,"theta"))*.00030;
            piece["x"]=state["x"]=number(state,"x")+delta.x;
            piece["y"]=state["y"]=number(state,"y")+delta.y;
        }
    }
    if(sources.size()!=parts.size())throw std::runtime_error("Missing decal fixture source");
    app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;
    app.ship_scale=75.;app.camera={-number(mass.at("com"),"x"),-number(mass.at("com"),"y")};
    app.flight_drawer="";app.flight_part_id.clear();
    app.preferences["showEffects"]=false;app.preferences["showParticles"]=false;
    app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="high";
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"sourceTypes",types},{"decalSources",sources.size()},
        {"physicalFragmentCount",fragments},{"fragmentsWithDecalSource",fragments},{"rngUnchanged",rng==app.sim->rng_state},
        {"frozen",true},{"secondRowSeparatedForDisplay",true}}.dump().c_str()));
    app.rebuild();
    return true;
}
bool fragment_variation_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind!="fragment-variation"&&kind!="fragment-variation-reference"&&kind!="fragment-variation-late")return false;
    const bool reference=kind=="fragment-variation-reference";const double age=kind=="fragment-variation-late"?.9:.12;
    app.cancel_laboratory();Json parts=Json::array();
    for(int i=0;i<9;++i){auto part=app.catalog->default_part("tank-small","p-random-fracture-"+std::to_string(i),(i%3-1)*5.,(1-i/3)*3.6);
        part["size"]={{"width",2.6},{"height",1.5}};part["fuelKg"]=0.;part["temperatureK"]=285.;part["tankMaterial"]="metal";
        // A controlled, equal contact history supplies finite breakup motion.
        // Complete failure is imposed only by this visual comparison fixture.
        record_surface_impact(*app.catalog,part,{{"face","top"},{"atM",0.},{"diameterM",.025},{"kind","impact"},{"timeS",0.},{"normalLocal",{{"x",0.},{"y",1.}}},{"relativeVelocityLocalMS",{{"x",0.},{"y",-900.}}}},20000.,0.);
        parts.push_back(std::move(part));
    }
    Json blueprint={{"name","Same material, nine independent fractures"},{"rootId","p-random-fracture-0"},{"parts",parts}};
    app.editor->set_blueprint(blueprint);app.sim->reset(blueprint,false);app.sim->ships.resize(1);auto* hull=app.sim->player();hull->parts=parts;hull->stats=app.catalog->mass_properties(parts);
    hull->state=circular_state("earth",400,0);hull->state.theta=hull->state.omega=hull->state.vx=hull->state.vy=0.;const auto mass=hull->stats;const auto rng=app.sim->rng_state;
    for(auto& part:hull->parts){part["health"]=0.;part["destroyed"]=true;part["attached"]=false;}
    emit_destroyed_debris(*app.sim,*hull,mass);app.sim->settings["localVacuum"]=true;advance_debris(*app.sim,age);app.sim->time=age;hull->state.t=age;
    Json inventory=Json::array();std::set<uint32_t> seeds;std::set<std::string> sources;
    for(const auto& piece:app.sim->debris)if(flag(piece,"cppFragment")){const auto seed=visual::fragment_variation_seed(piece);seeds.insert(seed);sources.insert(text(piece,"sourcePartId"));inventory.push_back({{"id",text(piece,"id")},{"source",text(piece,"sourcePartId")},{"seed",seed},{"physicalPolygon",piece.at("fragmentPolygon")},{"state",piece.at("s")}});}
    if(sources.size()!=9||seeds.size()!=inventory.size())throw std::runtime_error("Fragment variation fixture needs nine distinct complete source families");
    app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.camera={};app.ship_scale=55.;app.flight_drawer="";app.flight_part_id.clear();
    app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="high";app.preferences["fragmentVariation"]=!reference;
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"sameTypeId","tank-small"},{"sameMaterial","metal"},{"sourcePartCount",sources.size()},{"physicalFragments",inventory.size()},{"stableInstanceSeeds",seeds.size()},{"ageS",age},{"randomUnchanged",rng==app.sim->rng_state},{"controlledContactEnergyJEach",20000.},{"imposedCompleteFailure",true},{"visualVariationEnabled",!reference},{"referenceDiffersOnlyInRenderingPreference",true},{"frozen",true},{"inventory",inventory}}.dump().c_str()));
    app.rebuild();return true;
}
bool impact_surface_fixture(MoonFlightApp& app,const std::string& kind){
    const bool accepted=kind=="impact-surface"||kind=="impact-surface-spin"||kind=="impact-surface-lab"||kind=="impact-surface-clean"||kind=="impact-surface-spin-clean"||kind=="impact-surface-lab-clean"||kind=="impact-surface-void"||kind=="impact-surface-spin-void"||kind=="impact-surface-lab-void";
    if(!accepted)return false;
    const bool spin=kind.find("-spin")!=std::string::npos,lab=kind.find("-lab")!=std::string::npos,clean=kind.find("-clean")!=std::string::npos,void_reference=kind.find("-void")!=std::string::npos;
    app.cancel_laboratory();app.lab_running=false;
    const std::vector<std::string> types={"tank-small","tank-medium","crew-cabin","solar-panel","radiator-panel","structural-side-plate","engine-ntr-water-3m","engine-chemical-aj10-190","generator-fission"};
    constexpr double normal_energy_j=1000.,grazing_energy_j=250000.;
    const Json normal_direction={{"x",0.},{"y",1.}},normal_velocity={{"x",0.},{"y",-300.}},grazing_direction={{"x",1.},{"y",0.}},grazing_velocity={{"x",-150.},{"y",1200.}};
    Json parts=Json::array(),source_sites=Json::array();size_t impact_sites=0;
    for(size_t i=0;i<types.size();++i){
        auto part=app.catalog->default_part(types[i],"p-impact-surface-"+std::to_string(i),(int(i%3)-1)*6.,(1-int(i/3))*4.5);
        part["fuelKg"]=0.;part["temperatureK"]=285.;part["angle"]=i%2?-.22:.17;part["mirrored"]=i%2==1;
        if(i<3){part["size"]={{"width",4.},{"height",2.}};part["tankMaterial"]=i==0?"carbon-fiber":i==1?"gold-foil":"metal";}
        if(i==3||i==4){part["size"]={{"width",3.},{"height",2.5}};part["panelCount"]=1;part["panelFrameMaterialId"]="none";part["radiatorMaterialId"]="graphite-copper";}
        if(i==5){part["size"]={{"width",3.},{"height",2.5}};part["plateMaterialId"]="MAT-046";}
        const auto& definition=app.catalog->definition(part);const double width=number(definition,"width"),height=number(definition,"height"),diameter=std::min(width,height)*.6;
        // Exercise the production impact-recording boundary, including its
        // bounding-face positions. These broad nonpenetrating edge contacts
        // overlap the true silhouette, engine gaps and copper-tube openings.
        // The two controlled visual records distinguish a modest normal dent
        // from a strong grazing scrape. Complete rupture below remains imposed;
        // these records are not a simulated projectile/rupture energy budget.
        record_surface_impact(*app.catalog,part,{{"face","top"},{"atM",-width*.36},{"diameterM",diameter},{"kind","collision"},{"timeS",0.},{"normalLocal",normal_direction},{"relativeVelocityLocalMS",normal_velocity}},normal_energy_j,0.);
        record_surface_impact(*app.catalog,part,{{"face","front"},{"atM",height*.10},{"diameterM",diameter},{"kind","collision"},{"timeS",0.},{"normalLocal",grazing_direction},{"relativeVelocityLocalMS",grazing_velocity}},grazing_energy_j,0.);
        const auto& sites=part["cppImpactSites"];impact_sites+=sites.size();source_sites.push_back({{"partId",text(part,"id")},{"typeId",types[i]},{"widthM",width},{"heightM",height},{"sites",sites}});
        parts.push_back(std::move(part));
    }
    Json blueprint={{"name","Impact paint on physical material"},{"rootId","p-impact-surface-0"},{"parts",parts}};
    app.editor->set_blueprint(blueprint);app.sim->reset(blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=parts;ship->stats=app.catalog->mass_properties(parts);
    ship->state=lab?State{0,1e9,0,0,.03,.13,0}:circular_state("earth",400,0);ship->state.theta=.03;ship->state.omega=.13;
    const auto before=ship->stats;const auto rng=app.sim->rng_state;
    for(auto& part:ship->parts){part["health"]=0.;part["destroyed"]=true;part["attached"]=false;}
    emit_destroyed_debris(*app.sim,*ship,before);
    Json inventory=Json::array();size_t fragments=0,fragment_sites=0;
    for(auto& piece:app.sim->debris)if(flag(piece,"cppFragment")){
        ++fragments;auto& source=piece["fragmentSource"];const size_t count=source.value("cppImpactSites",Json::array()).size();fragment_sites+=count;
        if(spin){piece["s"]["theta"]=number(piece["s"],"theta")+.61;piece["theta"]=piece["s"]["theta"];}
        if(clean){source.erase("cppImpactSites");source.erase("shellDamageSites");}
        inventory.push_back({{"id",text(piece,"id")},{"sourceType",text(piece,"sourceTypeId")},{"mirrored",flag(source,"mirrored")},{"radiusM",number(piece,"fragmentRadiusM")},{"impactSiteCount",count},{"vertices",piece["fragmentPolygon"].size()}});
    }
    if(fragments<=32||impact_sites<types.size()||fragment_sites<fragments)throw std::runtime_error("Impact-surface fixture lacks material shards or inherited impact records");
    // Pixel-coverage reference: the same generated partition, view and failed
    // parent remain in place. Only this explicit fixture's drawable debris
    // list is hidden, so the captured background is bit-comparable.
    if(void_reference)app.sim->debris=Json::array();
    app.sim->paused=true;app.started=true;app.map_view=false;app.camera={};app.flight_drawer="";app.flight_part_id.clear();app.preferences["showEffects"]=false;app.preferences["showParticles"]=false;app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="high";app.preferences["profileShadowStages"]=true;app.sim->settings["profileCombatSystems"]=true;
    if(lab){
        Json report={{"status","Controlled surface-impact records; rupture is imposed by the visual fixture"},{"live",true},{"time",0.},{"state",state_to_json(ship->state)},{"parts",ship->parts},{"bodies",Json::array()},{"debris",app.sim->expanded_debris_records()},{"projectiles",Json::array()},{"weapons",Json::array()},{"beams",Json::array()},{"events",Json::array()},{"sourceEnergyJ",0.},{"controlledSurfaceImpactEnergyJ",types.size()*(normal_energy_j+grazing_energy_j)}};
        app.lab_parameters={{"blueprint",blueprint},{"sourceBlueprint",blueprint},{"targetPartId","p-impact-surface-0"},{"mode","impact"},{"kind","sphere"},{"massKg",.01},{"speedMS",100.},{"widthM",.08},{"heightM",.08},{"materialId","M-14"},{"face","top"},{"lastReport",std::move(report)}};
        app.lab_elapsed=0.;app.page="lab";app.set_meta("lab_source",String("blueprint"));app.set_meta("lab_weapon_family",String("impact"));app.set_meta("lab_particles",false);app.set_meta("lab_boxes",false);app.set_meta("lab_cutaway",false);app.set_meta("lab_auto_frame",false);app.set_meta("lab_view_scale",36.);app.set_meta("lab_view_pan",Vector2());
    }else {app.page="flight";app.ship_scale=36.;}
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"physicalFragmentCount",fragments},{"drawnFragmentCount",void_reference?0:fragments},{"sourceTypes",types},{"sourcePartCount",types.size()},{"impactSiteCount",impact_sites},{"fragmentImpactSiteCount",fragment_sites},{"productionImpactRecorder",true},{"physicalPartition",true},{"imposedShellFailure",true},{"controlledVisualImpactEnergiesJ",Json::array({normal_energy_j,grazing_energy_j})},{"controlledImpactDirections",Json::array({{{"face","top"},{"normalLocal",normal_direction},{"relativeVelocityLocalMS",normal_velocity}},{{"face","front"},{"normalLocal",grazing_direction},{"relativeVelocityLocalMS",grazing_velocity}}})},{"controlledVisualImpactEnergyTotalJ",types.size()*(normal_energy_j+grazing_energy_j)},{"simulatedProjectileContacts",false},{"frozen",true},{"spinPresentationOnly",spin},{"cleanReference",clean},{"voidReference",void_reference},{"displayOnlyScarSuppression",clean},{"displayOnlyDebrisSuppression",void_reference},{"laboratoryRenderer",lab},{"rngUnchanged",rng==app.sim->rng_state},{"sourceImpactSites",source_sites},{"inventory",inventory}}.dump().c_str()));
    app.rebuild();return true;
}
}
bool apply_fragment_material_fixture(MoonFlightApp& app,const std::string& kind){
    if(fragment_decal_fixture(app,kind))return true;
    if(fragment_variation_fixture(app,kind))return true;
    if(impact_surface_fixture(app,kind))return true;
    if(kind!="fragment-materials"&&kind!="fragment-materials-spin"&&kind!="fragment-materials-small")return false;
    app.cancel_laboratory();
    const std::vector<std::string> types={"tank-small","tank-medium","crew-cabin","solar-panel","radiator-panel","structural-side-plate","engine-ntr-water-3m","engine-chemical-aj10-190","generator-fission"};
    Json parts=Json::array();for(size_t i=0;i<types.size();++i){auto part=app.catalog->default_part(types[i],"p-material-"+std::to_string(i),(int(i%3)-1)*8.,(1-int(i/3))*5.);part["fuelKg"]=0.;part["angle"]=(i%2?-.22:.17);part["mirrored"]=i%2==1;
        if(i<3){part["size"]={{"width",4.},{"height",2.}};part["tankMaterial"]=i==0?"carbon-fiber":i==1?"gold-foil":"metal";}
        if(i==3||i==4){part["size"]={{"width",3.},{"height",2.5}};part["panelCount"]=1;part["panelFrameMaterialId"]="none";part["radiatorMaterialId"]="graphite-copper";part["temperatureK"]=285.;}
        if(i==5){part["size"]={{"width",3.},{"height",2.5}};part["plateMaterialId"]="MAT-046";}
        parts.push_back(std::move(part));
    }
    Json blueprint={{"name","Physical fragment material fidelity"},{"rootId","p-material-0"},{"parts",parts}};app.editor->set_blueprint(blueprint);app.sim->reset(blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=parts;ship->stats=app.catalog->mass_properties(parts);ship->state=circular_state("earth",400,0);ship->state.theta=.03;ship->state.omega=.13;auto before=ship->stats;const auto rng=app.sim->rng_state;
    for(auto& part:ship->parts){part["health"]=0.;part["destroyed"]=true;part["attached"]=false;}emit_destroyed_debris(*app.sim,*ship,before);
    Json inventory=Json::array();size_t fragments=0;for(auto& piece:app.sim->debris)if(flag(piece,"cppFragment")){++fragments;if(kind=="fragment-materials-spin"){piece["s"]["theta"]=number(piece["s"],"theta")+.61;piece["theta"]=piece["s"]["theta"];}inventory.push_back({{"id",text(piece,"id")},{"sourceType",text(piece,"sourceTypeId")},{"mirrored",flag(piece["fragmentSource"],"mirrored")},{"radiusM",number(piece,"fragmentRadiusM")},{"originX",number(piece,"fragmentOriginX")},{"originY",number(piece,"fragmentOriginY")},{"hasSourceMaterial",piece.contains("fragmentSource")},{"vertices",piece["fragmentPolygon"].size()}});}
    if(fragments<=32)throw std::runtime_error("Fragment material bench did not exceed the original detail cutoff");
    app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=kind=="fragment-materials-small"?6:36;app.camera={};app.flight_drawer="";app.flight_part_id.clear();app.preferences["showEffects"]=false;app.preferences["showParticles"]=false;app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="high";app.preferences["profileShadowStages"]=true;app.sim->settings["profileCombatSystems"]=true;
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"physicalFragmentCount",fragments},{"sourceTypes",types},{"physicalPartition",true},{"imposedShellFailure",true},{"frozen",true},{"spinPresentationOnly",kind=="fragment-materials-spin"},{"rngUnchanged",rng==app.sim->rng_state},{"inventory",inventory}}.dump().c_str()));app.rebuild();return true;
}
}
