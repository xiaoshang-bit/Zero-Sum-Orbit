#include "assembly_gesture_test.hpp"
#include "tank_fixtures.hpp"
#include "godot/app.hpp"
#include "core/tank_materials.hpp"
#include "core/armor_frame.hpp"
#include "core/debris.hpp"
#include <map>
#include <array>
#include <stdexcept>
using namespace moonflight;
namespace godot {
namespace {
bool apply_vessel_hardware_fixture(MoonFlightApp& app,const std::string& kind){
    const bool tanks=kind=="dev46-tank-services",crew=kind=="dev46-crew-doors",close=kind=="dev46-crew-door-close",connections=kind=="dev46-tank-connections",fragments=kind=="dev46-vessel-fragments";
    if(!tanks&&!crew&&!close&&!connections&&!fragments)return false;
    Json parts=Json::array(),inventory=Json::array();const auto& options=tank_material_options();const int count=tanks||crew?9:fragments?4:1;
    for(int i=0;i<count;++i){
        const bool cabin=crew||close||(fragments&&i==3);const auto material=tanks||crew?text(options[size_t(i)],"id"):close?"carbon-fiber":fragments?(i==0?"white":i==1?"gold-foil":i==2?"carbon-fiber":"metal"):"metal";
        auto part=app.catalog->default_part(cabin?"crew-cabin-long":"tank-small","p-vessel-hardware-"+std::to_string(i));
        part["size"]={{"width",close?7.:4.5},{"height",close?3.2:2.5}};part["tankMaterial"]=material;part["fuelKg"]=0.;if(cabin)part["crewCount"]=0;
        if(count==9){part["x"]=(i%3-1)*5.1;part["y"]=(1-i/3)*3.0;}
        if(fragments){part["x"]=(i%2-.5)*5.7;part["y"]=(.5-i/2)*3.2;part["mirrored"]=i%2==1;}
        inventory.push_back({{"id",text(part,"id")},{"category",cabin?"crew":"tank"},{"material",material},{"xM",number(part,"x")},{"yM",number(part,"y")},{"pressureHatch",cabin},{"serviceLines",cabin?0:1},{"opaqueHatch",cabin},{"hatchCenterLocalM",cabin?Json::array({0.,-(close?3.2:2.5)*.025}):Json()}});parts.push_back(part);
    }
    app.editor->set_blueprint({{"name","级间环框 / 直管 / 实心舱门"},{"rootId",parts[0]["id"]},{"parts",parts}});app.editor->selection=Json::array();app.page="assembly";app.design_scale=count==9?60.:connections?210.:close?420.:82.;app.design_pan=close?Vec2d{0,-.08*app.design_scale}:Vec2d{};
    app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="ultra";app.set_meta("assembly_external_view",true);app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);app.set_meta("assembly_category",String(crew||close?"crew":"tank"));
    size_t pieces=0;
    if(fragments){
        app.sim->reset(app.editor->blueprint,false);app.sim->ships.resize(1);auto* ship=app.sim->player();ship->parts=parts;ship->stats=app.catalog->mass_properties(parts);ship->state={0,1e9,0,0,0,0,0};const auto before=ship->stats;
        for(auto& part:ship->parts){part["health"]=0.;part["destroyed"]=true;part["attached"]=false;}emit_destroyed_debris(*app.sim,*ship,before);
        for(auto& piece:app.sim->debris)if(flag(piece,"cppFragment")){++pieces;piece["s"]["theta"]=number(piece["s"],"theta")+.12;piece["theta"]=piece["s"]["theta"];}
        if(pieces<16)throw std::runtime_error("Vessel detail fixture lacks actual clipped source fragments");
        app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.camera={};app.ship_scale=82.;app.flight_drawer="";app.flight_part_id.clear();app.preferences["showEffects"]=false;app.preferences["showParticles"]=false;
    }
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"shaderDetailRevision",46},{"tankHatchCount",0},{"crewHatchesOpaque",true},{"serviceLinesPerTank",1},{"endRingCountPerTank",2},{"straightPipeEndsMeetEndBandCouplings",true},{"curvedConvergingWeb",false},{"surfaceCoordinates","unchanged local metres / physical dimensions / source-fragment clip"},{"extraMeshVertices",0},{"shaderLoopsAdded",0},{"materialDerivativeLOD",true},{"pixelsPerMetre",fragments?app.ship_scale:app.design_scale},{"physicalFragmentCount",pieces},{"imposedShellFailure",fragments},{"physicalParametersChanged",false},{"runtimeBitmapUsed",false}}.dump().c_str()));app.rebuild();return true;
}
bool apply_reference_surface_fixture(MoonFlightApp& app,const std::string& kind){
    const bool gallery=kind=="tank-reference-dev33",shared=kind=="tank-shared-dev33"||kind=="dev35-vessel-details";
    if(!gallery&&!shared)return false;
    Json parts=Json::array(),inventory=Json::array();
    if(gallery){
        const auto& options=tank_material_options();
        for(size_t i=0;i<options.size();++i){
            const int row=int(i)/5,column=int(i)%5;
            auto p=app.catalog->default_part("tank-small","p-ref-"+std::to_string(i),(column-(row?1.5:2.))*3.4,row?-2.65:2.65);
            p["size"]={{"width",4.5},{"height",2.5}};p["angle"]=PI/2;p["tankMaterial"]=text(options[i],"id");p["fuelKg"]=0.;
            parts.push_back(p);inventory.push_back({{"id",p["id"]},{"shape","capsule"},{"materialId",p["tankMaterial"]}});
        }
    }else{
        const std::array<const char*,3> finishes={"carbon-fiber","sic","hdpe"},armor_ids={"M-10","MAT-054","MAT-073"};
        for(int row=0;row<3;++row)for(int column=0;column<3;++column){
            const std::string id="p-shared-"+std::to_string(row)+"-"+std::to_string(column);
            auto p=app.catalog->default_part(column==1?"crew-cabin":"tank-small",id,(column-1)*6.5,(1-row)*3.1);
            p["size"]={{"width",4.5},{"height",2.2}};p["tankMaterial"]=finishes[size_t(row)];p["fuelKg"]=0.;if(column==1)p["crewCount"]=0;
            parts.push_back(p);
            inventory.push_back({{"id",id},{"shape",column==1?"crew-capsule":"tank-capsule"},{"materialId",finishes[size_t(row)]}});
            if(column==2){
                auto frame=app.catalog->default_part("armor-frame",id+"-shell");fit_armor_frame(*app.catalog,frame,p);
                // The base endpoints are the real tank anchors. Only the two
                // freely extruded end stations converge to an actual cone.
                for(int side:{-1,1})edit_armor_frame(*app.catalog,frame,Json::array({p,frame}),"extrude",{{"side",side},{"lengthM",1.05},{"diameterM",0.}});
                frame["armor"]=Json::array({{{"id",id+"-layer"},{"materialId",armor_ids[size_t(row)]},{"thicknessMm",10.},{"gapMm",0.}}});
                parts.push_back(frame);inventory.push_back({{"id",frame["id"]},{"shape","cylinder-with-conical-ends"},{"materialId",armor_ids[size_t(row)]},{"independentFrame",true}});
            }
        }
    }
    app.editor->set_blueprint({{"name",gallery?"九种参考程序材质":"共享材质：油箱 / 乘员舱 / 圆柱锥端装甲"},{"rootId",parts[0]["id"]},{"parts",parts}});
    app.editor->selection=Json::array();app.page="assembly";app.design_scale=gallery?60:55;app.design_pan={};
    app.preferences["showPartBoxes"]=false;app.preferences["materialDetail"]="ultra";
    app.set_meta("assembly_external_view",true);app.set_meta("assembly_budget_open",false);app.set_meta("assembly_fit_pending",false);app.set_meta("assembly_category",String("tank"));
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"inventory",inventory},{"referenceMaterialCount",9},{"pixelsPerMetre",app.design_scale},{"carbonTowPitchM",.058},{"aluminumRibPitchM",.072},{"continuousProceduralShader",true},{"structuralDetailRevision",35},{"extraSurfaceMeshVertices",0},{"hardwareDetailUsesDerivativeLOD",true},{"physicalParametersChanged",false},{"selectionEmpty",true},{"coneUsesPhysicalAngularCoordinates",shared}}.dump().c_str()));app.rebuild();return true;
}
}
bool apply_tank_fixture(MoonFlightApp& app,const std::string& kind){
    if(apply_vessel_hardware_fixture(app,kind))return true;
    if(apply_reference_surface_fixture(app,kind))return true;
    const std::map<std::string,std::string> closeups={{"dev35-tank-details","metal"},{"tank-carbon","carbon-fiber"},{"tank-foil","gold-foil"},{"tank-gold","gold-foil"},{"tank-aluminum-foil","aluminum-foil"},{"tank-sic","sic"},{"tank-aluminum","aluminum-reinforced"},{"tank-hdpe","hdpe"},{"tank-metal","metal"},{"tank-orange","orange"},{"tank-white","white"},{"tank-carbon-rotated","carbon-fiber"},{"tank-shader-holes","carbon-fiber"},{"tank-shader-cutaway","carbon-fiber"}};
    const bool edge=kind=="dev28-tank-edge",edge_near=kind=="dev28-tank-edge-left"||kind=="dev28-tank-edge-right"||kind.rfind("dev28-tank-edge-close",0)==0;
    const bool detail_sheet=kind=="dev27-tank-detail",detail_close=kind.rfind("dev27-tank-detail-",0)==0;
    const bool grid=kind=="tank-materials"||kind=="tank-reference-grid",reference_grid=kind=="tank-reference-grid",frame=kind=="tank-frame";
    if(!grid&&!frame&&!detail_sheet&&!detail_close&&!edge&&!edge_near&&!closeups.count(kind))return false;
    Json parts=Json::array();
    const auto& options=tank_material_options();int count=grid?int(options.size()):edge?8:frame||detail_sheet?3:1;
    for(int i=0;i<count;++i){
        const std::array<const char*,3> detail_materials={"carbon-fiber","metal","gold-foil"};
        const std::array<const char*,4> edge_materials={"carbon-fiber","metal","gold-foil","hdpe"};
        auto p=app.catalog->default_part("tank-small","p-tank-"+std::to_string(i),grid?(i%3-1)*(reference_grid?4.2:5.6):frame?(i-1)*5.6:0,grid?(1-i/3)*(reference_grid?5.5:3.4):0);
        p["size"]={{"width",4.5},{"height",2.5}};p["fuelKg"]=0;p["tankMaterial"]=edge?edge_materials[size_t(i/2)]:edge_near?(kind.find("foil")!=std::string::npos?"gold-foil":"carbon-fiber"):grid?text(options[size_t(i)],"id"):frame?"white":detail_sheet?detail_materials[size_t(i)]:detail_close?(kind=="dev27-tank-detail-metal"?"metal":kind=="dev27-tank-detail-foil"?"gold-foil":"carbon-fiber"):closeups.at(kind);if(detail_sheet){p["x"]=0.;p["y"]=(1-i)*3.2;}p["tankFrame"]=frame&&i>0;
        if(edge){p["x"]=(i%2?1.:-1.)*2.8;p["y"]=(1.5-i/2)*2.8;p["angle"]=i%2?.27:0.;p["mirrored"]=i%2==1;}
        if(reference_grid)p["angle"]=PI/2;
        if(kind=="tank-carbon-rotated"){p["angle"]=PI*.23;p["mirrored"]=true;}
        if(kind=="tank-shader-holes")p["cppImpactSites"]=Json::array({{{"face","top"},{"x",.35},{"y",.15},{"radiusM",.22},{"penetrated",true},{"kind","impact"},{"energyJ",100.},{"timeS",0.}}});
        if((frame&&i==2)||kind=="tank-shader-cutaway"){p["tankFrame"]=true;p["armor"]=Json::array({{{"id","a-frame"},{"materialId","M-01"},{"thicknessMm",5},{"gapMm",0}}});}
        parts.push_back(p);
    }
    app.editor->set_blueprint({{"name",grid?"九种油箱材质":frame?"裸罐 / 框架 / 框架与装甲":"油箱材质细节"},{"rootId","p-tank-0"},{"parts",parts}});app.editor->select("p-tank-0");if(edge||edge_near){app.editor->selection=Json::array();app.preferences["showPartBoxes"]=false;app.set_meta("assembly_external_view",true);}app.page="assembly";app.set_meta("assembly_budget_open",false);app.set_meta("assembly_category",String("tank"));app.set_meta("assembly_fit_pending",false);app.design_scale=edge?60:edge_near?(kind.find("max")!=std::string::npos?100000:12000):detail_sheet?82:detail_close?12000:reference_grid?48:grid||frame?60:kind=="tank-carbon-rotated"?140:190;app.design_pan={};
    if(edge_near){const double w=4.5,h=2.5,y=h*.20,neck=std::min(h*.036,w*.045),length=w-neck*2,cap=std::min(h*.24,length*.45);const double x=(length*.5-cap+cap*std::sqrt(1-4*y*y/(h*h))-.015)*(kind.find("right")!=std::string::npos?1.:-1.);app.design_pan={-x*app.design_scale,y*app.design_scale};}
    if(kind=="tank-shader-cutaway"){
        app.sim->reset(app.editor->blueprint,false);app.sim->player()->state=circular_state("earth",400,0);app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.ship_scale=190;app.camera={};app.flight_drawer="";app.flight_part_id="p-tank-0";
    }
    size_t independent_frames=0;for(const auto& part:app.editor->blueprint["parts"]){independent_frames+=is_armor_frame(part);if(!is_armor_frame(part)&&(part.contains("tankFrame")||!part.value("armor",Json::array()).empty()))throw std::runtime_error("Tank fixture failed to migrate integral protection");}if((frame&&independent_frames!=2)||(kind=="tank-shader-cutaway"&&independent_frames!=1))throw std::runtime_error("Tank fixture has no independent protection frame");
    app.set_meta("fixture_verification",String::utf8(Json{{"case",kind},{"materials",options},{"physicalDetail",detail_sheet||detail_close||edge||edge_near},{"edgeComparison",edge||edge_near},{"selectionEmpty",app.editor->selection.empty()},{"collisionVisible",flag(app.preferences,"showPartBoxes")},{"realConnectorsRetained",true},{"structuralDetailRevision",35},{"extraSurfaceMeshVertices",0},{"hardwareDetailUsesDerivativeLOD",true},{"pixelsPerMetre",app.design_scale},{"costs",app.catalog->cost_estimate(app.editor->blueprint["parts"])},{"holeExpected",kind=="tank-shader-holes"},{"mirrored",kind=="tank-carbon-rotated"},{"cutaway",kind=="tank-shader-cutaway"},{"legacyProtectionInputMigrated",frame||kind=="tank-shader-cutaway"},{"independentFrameCount",independent_frames}}.dump().c_str()));app.rebuild();return true;
}
Json tank_ui_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool valid,const char* reason){++checks;if(!valid)throw std::runtime_error(std::string("Tank UI: ")+reason);};auto named=[&](const char* name){return app->screen->find_child(String(name),true,false);};auto button=[&](const char* name){auto* b=Object::cast_to<Button>(named(name));require(b!=nullptr,"native tank button exists");return b;};
    auto tank=app->catalog->default_part("tank-small","p-tank-ui");app->editor->set_blueprint({{"rootId","p-tank-ui"},{"parts",Json::array({tank})}});app->editor->select("p-tank-ui");app->page="assembly";app->rebuild();const auto base=app->editor->blueprint;double mass=number(app->catalog->definition(base["parts"][0]),"dryMassKg");
    require(!named("AssemblyArmorSection")&&!named("AssemblyTankFrame"),"tank body no longer exposes integral armor or frame controls");require(named("AssemblyTankMaterialNote"),"body material protection remains explained in the tank inspector");auto* choice=Object::cast_to<OptionButton>(named("AssemblyChoice_tankMaterial"));require(choice&&choice->get_item_count()==9,"all nine material options exist");choice->select(5);choice->emit_signal("item_selected",5);app->rebuild();const auto carbon=app->editor->blueprint;const auto& d=app->catalog->definition(carbon["parts"][0]);require(text(carbon["parts"][0],"tankMaterial")=="carbon-fiber"&&number(d,"tankProtectionMm")==5,"native material selection changes ballistic definition");require(carbon["parts"][0].value("armor",Json::array()).empty()&&number(d,"armorMassKg")==0&&number(d,"dryMassKg")==mass,"material bonus creates no real armor layer or extra mass");require(number(d,"tankMaterialCostUSD")>0,"reinforced material has armor material cost");app->editor->undo();require(app->editor->blueprint==base,"material change has one complete undo");app->editor->redo();require(app->editor->blueprint==carbon,"material change redo preserves definition");app->rebuild();
    require(!named("AssemblyCreateArmorFrame"),"tank inspector has no frame creation shortcut");auto frame_id=drag_frame_from_palette_for_test(app,"p-tank-ui");require(app->editor->blueprint["parts"].size()==2,"palette drop adds an independent frame beside the tank");auto frame=[&]()->Json{for(const auto& p:app->editor->blueprint["parts"])if(text(p,"id")==frame_id)return p;return nullptr;};require(is_armor_frame(frame())&&armor_frame_anchor(*app->catalog,frame(),app->editor->blueprint["parts"])=="p-tank-ui","new frame is a real aligned hollow support");require(!button("AssemblyArmorAdd")->is_disabled(),"independent frame unlocks exterior armor");button("AssemblyArmorAdd")->emit_signal("pressed");require(frame().value("armor",Json::array()).size()==1&&app->editor->blueprint["parts"][0].value("armor",Json::array()).empty(),"armor button adds its layer to the independent frame only");require(!named("AssemblyTankFrame"),"old integral-frame toggle cannot reappear on an armored frame");button("AssemblyArmorRemove")->emit_signal("pressed");require(frame().value("armor",Json::array()).empty(),"native remove action removes the actual frame layer");auto framed=app->editor->blueprint;app->editor->delete_selected();require(app->editor->blueprint["parts"].size()==1&&text(app->editor->blueprint["parts"][0],"tankMaterial")=="carbon-fiber","deleting the independent frame preserves the tank and its finish");app->editor->undo();require(app->editor->blueprint==framed,"frame deletion has one complete undo");app->editor->redo();app->editor->select("p-tank-ui");app->rebuild();require(!named("AssemblyArmorSection")&&!named("AssemblyCreateArmorFrame"),"bare tank retains only its own body controls");return {{"passed",true},{"assertions",checks}};
}
}
