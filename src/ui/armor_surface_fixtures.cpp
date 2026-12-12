#include "armor_surface_fixtures.hpp"
#include "armor_surface_materials.hpp"
#include "godot/app.hpp"
#include "core/damage_effects.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_armor_surface_fixture(MoonFlightApp& app,const std::string& kind){
    const bool copper=kind=="effects-copper-open",all=kind=="armor-materials",carbon=kind=="armor-carbon-cylinder"||kind=="dev35-armor-details",families=kind=="armor-surface-families";
    if(!copper&&!all&&!carbon&&!families)return false;
    app.cancel_laboratory();app.lab_running=false;Json parts=Json::array(),inventory=Json::array();
    const auto options=armor_surface_materials(*app.catalog);
    if(copper){for(int i=0;i<3;++i){auto part=app.catalog->default_part("radiator-panel","p-copper-"+std::to_string(i),(i-1)*3.6,0);part["size"]={{"width",3.4},{"height",3.8}};part["panelFrameMaterialId"]="none";part["radiatorMaterialId"]="graphite-copper";parts.push_back(part);}}
    else if(carbon){for(int i=0;i<2;++i){auto part=app.catalog->default_part("tank-medium","p-carbon-"+std::to_string(i),0,i==0?1.65:-1.65);part["size"]={{"width",6.0},{"height",2.4}};part["tankFrame"]=true;part["fuelKg"]=0;part["armor"]=Json::array({{{"id","a-carbon-"+std::to_string(i)},{"materialId",i==0?"M-10":"MAT-049"},{"thicknessMm",50.0},{"gapMm",0.0}}});parts.push_back(part);}}
    else {
        const std::vector<std::string> selected={"M-01","MAT-029","MAT-066","MAT-056","MAT-037","M-10","MAT-049","MAT-051","MAT-088","MAT-060","MAT-050","MAT-062"};
        std::vector<ArmorSurfaceMaterial> shown;if(all)shown=options;else for(const auto& id:selected)for(const auto& item:options)if(item.id==id){shown.push_back(item);break;}
        const int columns=all?11:4;for(size_t i=0;i<shown.size();++i){const auto& item=shown[i];auto part=app.catalog->default_part("structural-side-plate","p-armor-"+std::to_string(i),(int(i)%columns-(columns-1)*.5)*(all?1.18:2.1),((all?8:2)*.5-int(i)/columns)*(all?.8:1.55));
            // Side-plate size axes are its physical catalog convention.
            part["size"]={{"width",all?.58:1.1},{"height",all?1.02:1.8}};part["plateMaterialId"]=item.id;parts.push_back(part);
        }
    }
    // The 99-swatch gallery is an explicitly frozen render benchmark. Keep
    // the editor/reset blueprint within the ordinary 60-part gameplay limit.
    Json editor_parts=parts;if(all&&editor_parts.size()>60)editor_parts.erase(editor_parts.begin()+60,editor_parts.end());
    app.editor->set_blueprint({{"name",copper?"石墨纤维铜复合散热板：冷态 / 1000 K / 1450 K":carbon?"圆柱装甲：碳纤维编织 / PICA 碳纤维毡":all?"全部 99 种装甲程序材质":"装甲表面家族对照"},{"rootId",parts[0]["id"]},{"parts",editor_parts}});
    app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=all?parts:app.editor->blueprint["parts"];
    for(size_t i=0;i<ship->parts.size();++i){auto& part=ship->parts[i];part["attached"]=true;part["destroyed"]=false;double t=copper?(i==0?285:i==1?1000:1450):285;part["temperatureK"]=t;
        auto def=app.catalog->definition(part);part["health"]=number(def,"hp");auto emission=thermal_emission(t,number(def,"emissivity",.8));
        std::string id=part.contains("armor")&&!part["armor"].empty()?text(part["armor"].back(),"materialId"):text(part,"plateMaterialId");ArmorSurfaceMaterial optical;if(!id.empty())optical=armor_surface_material(*app.catalog,id);
        inventory.push_back({{"id",text(part,"id")},{"materialId",id},{"family",optical.family},{"kind",optical.kind},{"temperatureK",t},{"thermalVisible",emission.visible},{"physicalMassKg",number(def,"dryMassKg")},{"opticsOnly",true}});
    }
    ship->stats=app.catalog->mass_properties(ship->parts);ship->state=circular_state("earth",400,0);ship->state.theta=0;app.sim->settings["localVacuum"]=true;app.sim->paused=true;app.paused_before_menu=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=copper?112:carbon?(kind=="dev35-armor-details"?140:100):all?89:105;auto com=ship->stats["com"];app.camera={-number(com,"x"),-number(com,"y")};app.flight_drawer="";app.flight_part_id.clear();
    app.preferences["showEffects"]=true;app.preferences["showParticles"]=true;app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="ultra";
    if(all&&inventory.size()!=99)throw std::runtime_error("Armor material fixture requires every one of the 99 live materials");
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"materialCount",options.size()},{"appearanceParameters","temporary game appearance choices, not measured optical constants"},{"physicsUnchanged",true},{"structuralDetailRevision",35},{"extraSurfaceMeshVertices",0},{"hardwareDetailUsesDerivativeLOD",true},{"frozen",true},{"renderOnlyGallery",all},{"editorBlueprintPartCount",editor_parts.size()},{"gameBlueprintPartLimit",60},{"sharedCarbonImplementation","tk_finish(5)"},{"copperMaskSharedColdAndHot",copper}}.dump().c_str()));app.rebuild();return true;
}
}

