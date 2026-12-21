#include "reference_plumes.hpp"
#include "reference_plume_model.hpp"
#include "exhaust_visual_mesh.hpp"
#include "kkv_visuals.hpp"
#include "chemical_engine_visuals.hpp"
#include "fusion_visuals.hpp"
#include "fusion_plume.hpp"
#include "core/fusion_geometry.hpp"
#include "rcs_visuals.hpp"
#include "engine_indexed_mesh.hpp"
#include "engine_thermal_visuals.hpp"
#include "tank_surface_shader.hpp"
#include "godot/app.hpp"
#include "core/presentation.hpp"
#include <godot_cpp/classes/font.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/variant/packed_float32_array.hpp>
#include "reference_plume_fixture_detail.hpp"
#include <set>
namespace godot {using namespace moonflight;
namespace {
String u(const std::string& text){return String::utf8(text.c_str());}
const std::vector<std::string> main_types={"engine-ntr-h2-standard-5m","engine-ntr-ch4-heavy-5m","engine-ntr-water-3m","engine-ntr-n2-3p6m","engine-ntr-decane-4m","engine-chemical-raptor-vacuum","engine-chemical-rd180","engine-chemical-aj10-190"};
const std::vector<std::string> rcs_types={"rcs-hydrazine-180mm","rcs-hall-xenon-200mm","rcs-cold-nitrogen-120mm","rcs-green-afm315e-220mm","rcs-mmh-nto-260mm","rcs-large-hydrogen-600mm","rcs-large-methalox-500mm"};
Json thermal_mask_self_test(){
 int checks=0,models=0;size_t mask_triangles=0;std::set<std::string> families;auto check=[&](bool yes,const char* why){++checks;if(!yes)throw std::runtime_error(std::string("Engine thermal shader: ")+why);};
 const auto parts=Json::parse(FileAccess::get_file_as_string("res://data/parts_52.json").utf8().get_data());
 for(auto definition:parts){const auto category=text(definition,"category");if(category!="engine"&&category!="rcs")continue;const bool rcs=category=="rcs",chemical=is_chemical_engine_definition(definition);if(rcs)definition["rcsDirectionCount"]=3;
  const bool fusion=definition.contains("fusionVariant");
  if(fusion){
   const Json outlet={{"x",-number(definition,"width")*.5},{"y",0.},{"angle",PI},{"radius",fusion_outlet_radius(definition)}};
   const auto look=reference_exhaust_look(text(definition,"fuelId"),true,definition);
   const auto pulse=fusion_plume_response(look,1.,0.);
   const auto trough=fusion_plume_response(look,1.,.05);
   const bool pinch=text(definition,"fusionVariant")=="z-pinch";
   check(pinch?pulse.level>trough.level:pulse.level==trough.level,"fast pulse trains average out and resolved Z-pinch has mild modulation");
   auto fast=look;fast["exposureSeconds"]=.1;
   check(fusion_plume_response(fast,.5,.05).level==.5,"accelerated time does not alias a pulse train");
   const auto column=fusion_plume_model(look,false);
   auto enhanced=look;enhanced["enhanced"]=true;
   const auto bright=fusion_plume_model(enhanced,false);
   check(column.vertices.size()==bright.vertices.size(),"both exposures sample one flow geometry");
   bool spine=false,cone=false,outflow=false,masked=true,same=true;
   double mouth=0.,outer=0.,boost=0.;
   for(size_t i=0;i<column.vertices.size();++i){
    const auto& v=column.vertices[i];const auto& b=bright.vertices[i];
    const double x=v.point.x,alpha=v.color[3];
    same&=b.point.x==x&&b.point.y==v.point.y&&b.color[3]>=alpha&&b.color[3]<=1.&&alpha>=0.;
    if(std::abs(v.point.y)>1e-6)continue;
    if(pinch){
        const double station=732.+x*708./number(look,"lengthDiameters");
        masked&=!(station>560.01&&station<598.99)&&std::abs(station-181.)>=1.49&&std::abs(station-623.)>=1.19;
        spine|=x< -5.&&alpha>.2;cone|=x> -1.4&&x<-.15&&alpha>.05;
    }
    if(x==0.){mouth=alpha;boost=b.color[3];}
    if(x>1.&&x<2.){outer=std::max(outer,alpha);outflow|=alpha>0.;}
   }
   check(same&&boost>mouth*3.&&mouth<.12,"enhancement increases exposure without changing beam geometry");
   check(outflow&&outer<mouth*.6,"the external emission fades with expansion");
   if(pinch)check(spine&&cone&&masked,"plasma fills the two cages without painting over the coupler or foreground coils");
   const auto half=fusion_plume_response(look,.5,.1);
   check(column.root.width==1.&&column.root.bounds_max.y>.5&&half.axial_scale==1.&&half.spread_scale==1.,"vacuum expansion keeps physical root diameter and nozzle direction");
   check(build_exhaust_visual_mesh({{outlet,look,0.}},.1,1.,true).is_null(),"shutdown has no lingering fusion plume");
   check(build_exhaust_visual_mesh({{outlet,look,1.}},.1,1.,false).is_valid(),"fusion runtime route emits a full-thrust plume from each physical outlet");
  }
  const auto triangles=fusion?fusion_visual_triangles(definition,true):rcs?rcs_visual_triangles(definition,true):chemical?chemical_engine_visual_triangles(definition,true):ntr_visual_triangles(definition,true);size_t hot=0,cold=0;double minimum=1,maximum=0;
  for(const auto& triangle:triangles){bool nozzle=true;for(const auto& vertex:triangle){check(std::isfinite(vertex.nozzle_u+vertex.nozzle_weight_mean),"thermal geometry metadata stays finite");if(vertex.nozzle_weight_mean>0){check(vertex.nozzle_u>=0&&vertex.nozzle_u<=1,"actual nozzle wall spans a bounded throat-to-mouth coordinate");minimum=std::min(minimum,vertex.nozzle_u);maximum=std::max(maximum,vertex.nozzle_u);}else{check(vertex.nozzle_u==-1,"pump, piping and body surfaces have no nozzle heat mask");nozzle=false;}}nozzle?++hot:++cold;}
  check(hot>0&&cold>0&&minimum<1e-8&&maximum>1-1e-8,"each real hardware model has a complete nozzle and separate cold body/piping");mask_triangles+=hot;
  const auto indexed=index_engine_triangles(triangles);check(indexed.thermal.size()==indexed.vertices.size(),"shared indexed mesh retains per-surface thermal coordinates");auto mesh=indexed.finish();Array arrays=mesh->surface_get_arrays(0);PackedFloat32Array uploaded=arrays[Mesh::ARRAY_CUSTOM0];check(uploaded.size()==indexed.vertices.size()*4,"GPU payload carries optical and thermal channels together");
  for(int64_t i=0;i<indexed.vertices.size();++i)check(uploaded[i*4+2]==indexed.thermal[i].x&&uploaded[i*4+3]==indexed.thermal[i].y,"native upload preserves the exact immutable wall heat mask");
  auto cold_def=definition,hot_def=definition;cold_def["nozzleTemperatureK"]=285.;hot_def["nozzleTemperatureK"]=1850.;check(engine_geometry_cache_key(cold_def,true)==engine_geometry_cache_key(hot_def,true),"two equal engines at different temperatures share immutable geometry without a temperature-key rebuild");++models;families.insert(fusion?"fusion":rcs?"rcs":chemical?"chemical":"ntr");
 }
 const auto cold=engine_thermal_channels(285,285),hot=engine_thermal_channels(1850,285);check(cold[0]!=hot[0]&&cold[1]==hot[1],"same-model cold and hot draws carry distinct temperatures without changing a shared material uniform");check(std::abs(hot[0]*8192.-1850.)<.01,"per-draw encoding reconstructs nozzle temperature directly");
 const auto shader=tank_surface_shader_code();check(shader.find("vertex_color.g*8192.0")!=std::string::npos&&shader.find("thermal.y")!=std::string::npos,"actual shared shader reads the independent draw temperatures and physical wall profile");check(families.size()==4&&models==31,"NTR, chemical, fusion and all RCS hardware families are covered");
 return {{"passed",true},{"assertions",checks},{"models",models},{"families",families},{"maskedNozzleTriangles",mask_triangles},{"temperatureTransport","per-draw modulation; constant shared blackbody lookup"},{"profileMeaning","Smooth visual subdivision of the core nozzle node; area-normalized T^4 radiance weight, not a CFD wall-temperature solution or exhaust-gas temperature."}};
}
}
void clear_reference_plume_visual_cache(){clear_reference_exhaust_cache();reference_fixture::clear_authored_cache();}
Json reference_plume_self_test(){
 int checks=0;auto check=[&](bool okay,const char* why){++checks;if(!okay)throw std::runtime_error(std::string("Reference exhaust: ")+why);};const auto& document=reference_exhaust_document();validate_reference_plumes(document);size_t vertices=0;Json profiles=Json::array();double gpu_color_quantization_error=0;
 const Json outlet={{"x",3.7},{"y",-2.4},{"angle",.73},{"radius",.17}};const Vec2d root{number(outlet,"x"),number(outlet,"y")};
 for(const auto& item:document["profiles"].items()){
  const auto& profile=item.value();Json frames=Json::array();double maximum_error=0,profile_gpu_color_error=0;for(double time:{.035,.17}){
   const double sample=std::floor(time*30)/30;const auto original=profile;const auto authored=reference_fixture::authored_frame(profile,sample,32);const auto actual=reference_plume_frame(profile,sample,32);check(!authored.vertices.empty()&&actual.vertices.size()==authored.vertices.size(),"complete raw editor and runtime geometry have matching topology");check(profile==original,"sampling preserves every original authoring field");check(std::abs(actual.width-authored.width)<1e-14,"connection scale uses fixed source width including its emitter scale");vertices+=actual.vertices.size();
   check((reference_plume_position({},actual,outlet)-root).length()<1e-12,"live nozzle centre is the exact source connection root");check(std::abs((reference_plume_position({0,actual.width/2},actual,outlet)-root).length()-.17)<1e-12,"one uniform fit aligns the source opening to the real nozzle mouth");const auto tip=reference_plume_position({actual.length,0},actual,outlet)-root;check(std::abs(tip.length()-actual.length*2*.17/actual.width)<1e-10,"source axial-to-mouth proportion survives the uniform root fit");
   const auto mesh=build_exhaust_visual_mesh({{outlet,{{"referenceProfileId",item.key()}},1.}},time,16.,false);check(mesh.is_valid(),"native inspection uploads every complete author program");const auto arrays=mesh->surface_get_arrays(0);const PackedVector3Array gpu_points=arrays[Mesh::ARRAY_VERTEX];const PackedColorArray gpu_colors=arrays[Mesh::ARRAY_COLOR];check(gpu_points.size()==authored.vertices.size()&&gpu_colors.size()==authored.vertices.size(),"native GPU arrays retain all source vertices and colors");
   for(size_t i=0;i<actual.vertices.size();++i){const auto& expected=authored.vertices[i];const auto& output=actual.vertices[i];const double error=(output.point-expected.point).length();maximum_error=std::max(maximum_error,error);check(error<1e-10,"every runtime local vertex matches independent raw editor geometry");const auto world=reference_fixture::placed_point(expected.point,authored.width,outlet),runtime=reference_plume_position(output.point,actual,outlet);check((world-runtime).length()<1e-10,"every source feature receives the same fixed axial and transverse scale");check(std::abs(gpu_points[i].x-world.x*16)<.001&&std::abs(gpu_points[i].y+world.y*16)<.001,"native GPU position payload matches the complete independently placed source");for(int c=0;c<4;++c){check(output.color[c]==expected.color[c],"raw editor RGBA is preserved bit exactly in the runtime model");const double color_error=std::abs(double(gpu_colors[i][c])-expected.color[c]);profile_gpu_color_error=std::max(profile_gpu_color_error,color_error);gpu_color_quantization_error=std::max(gpu_color_quantization_error,color_error);check(color_error<=1./255,"native COLOR readback differs only within Godot's standard8-bit normalized channel precision");}}
   check(build_exhaust_visual_mesh({{outlet,{{"referenceProfileId",item.key()}},1.}},time,16.,false).is_valid(),"native repeated frames reuse the exact authored sample");frames.push_back({{"timeS",time},{"sourceSampleTimeS",sample},{"vertices",actual.vertices.size()},{"rawRGBAExact",true},{"gpuRGBAWithinStandardColorPrecision",true}});
  }
  profiles.push_back({{"id",item.key()},{"sourceSHA256",profile["sourceSHA256"]},{"loopSeconds",number(profile["plume"],"loopSeconds")},{"frames",frames},{"maximumPositionError",maximum_error},{"maxGPUColorQuantizationError",profile_gpu_color_error},{"rawEditorIndependent",true},{"onlyUniformRootFit",true}});
 }
 const auto cache=reference_exhaust_cache_stats();check(number(cache,"cacheHits")>=15,"shared author samples are reused across native submissions");check(number(cache,"bytes")<=number(cache,"budgetBytes"),"authored animation CPU/GPU cache stays bounded");check(number(cache,"playbackFPS")==30&&number(cache,"fullSamples")==32&&!flag(cache,"forcedPhaseCount"),"native playback retains the editor preview clock and full source sampling");const auto thermal=thermal_mask_self_test();
 return {{"passed",true},{"assertions",checks+int(number(thermal,"assertions"))},{"profilesCount",document["profiles"].size()},{"checkedVertices",vertices},{"rawEditorIndependent",true},{"onlyUniformRootFit",true},{"rawRGBAExact",true},{"gpuRGBAWithinStandardColorPrecision",true},{"maxGPUColorQuantizationError",gpu_color_quantization_error},{"gpuColorReadbackTolerance",1./255},{"gpuColorStorage","Godot standard8-bit normalized COLOR channel"},{"profiles",profiles},{"cache",cache},{"manyNozzleDrawFixture","fixture:dev50-plumes-many"},{"engineThermals",thermal},{"scope","Independent original editor evaluator versus every runtime vertex and native GPU position/RGBA array for15 unchanged programs at two exact preview samples. CPU RGBA remains bit exact; native COLOR readback allows only the recorded standard8-bit normalization error. Actual256-nozzle shared-mesh submission is verified inside its dedicated native draw fixture."}};
}
bool apply_reference_plume_fixture(MoonFlightApp& app,const std::string& command){
 const auto kind=command.rfind("fixture:",0)==0?command.substr(8):command;const bool main=kind=="dev49-plumes-main-a"||kind=="dev49-plumes-main-b",rcs=kind=="dev49-plumes-rcs",thermal=kind=="dev49-plumes-nozzle-cold"||kind=="dev49-plumes-nozzle-hot"||kind=="dev49-plumes-nozzle-after-stop";
 const std::set<std::string> comparisons={"dev50-plumes-main-a","dev50-plumes-main-b","dev50-plumes-main2-a","dev50-plumes-main2-b","dev50-plumes-rcs-a","dev50-plumes-rcs-b","dev50-plumes-rcs2-a","dev50-plumes-rcs2-b","dev50-plumes-many"};const bool comparison=comparisons.count(kind)>0;
 if(!main&&!rcs&&!thermal&&!comparison)return false;
 app.editor->set_blueprint(app.catalog->presets.at(0));app.sim->reset(app.editor->blueprint,false);app.sim->paused=true;app.started=true;app.page="flight";app.map_view=false;app.flight_drawer="";app.flight_part_id.clear();app.camera={};app.preferences["showEffects"]=true;app.preferences["showShadows"]=false;app.preferences["simplePlumes"]=false;app.preferences["showTelemetry"]=false;
 app.set_meta("reference_plume_gallery",u(kind));app.set_meta("reference_plume_time",kind.size()>2&&kind.substr(kind.size()-2)=="-b"?.17:.035);app.set_meta("fixture_verification",u(Json{{"case",kind},{"presentationBench",true},{"scope","Actual native part/plume drawing with imposed thrust and nozzle temperatures; core heat inertia is independently verified by its real-time thermal tests."}}.dump()));app.rebuild();
 if(app.screen&&app.canvas)for(int i=0;i<app.screen->get_child_count();++i)if(auto* control=Object::cast_to<Control>(app.screen->get_child(i));control&&control!=app.canvas)control->hide();return true;
}
bool draw_reference_plume_fixture(MoonFlightApp& app,MoonFlightCanvas* view,const String& context){
 if(context!="flight"||!app.has_meta("reference_plume_gallery"))return false;const std::string kind=String(app.get_meta("reference_plume_gallery")).utf8().get_data();const bool main=kind.find("main-")!=std::string::npos,rcs=kind=="dev49-plumes-rcs",thermal=!main&&!rcs;
 // Window sizing can rebuild the flight HUD after the fixture was applied.
 // Keep only the real canvas paths visible on every gallery draw.
 int hidden_hud=0;if(app.screen)for(int i=0;i<app.screen->get_child_count();++i){auto* child=app.screen->get_child(i);const bool canvas_path=child==view||child==app.canvas||child->is_ancestor_of(view)||(app.canvas&&child->is_ancestor_of(app.canvas));if(!canvas_path)if(auto* control=Object::cast_to<Control>(child)){control->hide();++hidden_hud;}}
 if(kind.rfind("dev50-plumes-",0)==0){const double time=double(app.get_meta("reference_plume_time",.035));view->part_visual_meshes.clear();view->effect_meshes.clear();view->set_material(Ref<Material>());view->draw_rect(Rect2({},view->get_size()),Color(.025,.035,.045));auto proof=kind=="dev50-plumes-many"?reference_fixture::draw_many(app,view,kind,time):reference_fixture::draw_comparison(app,view,kind,kind.find("-main")!=std::string::npos?main_types:rcs_types,time);proof["hudControlsHiddenDuringDraw"]=hidden_hud;app.set_meta("fixture_verification",u(proof.dump()));return true;}
 const auto size=view->get_size();const double time=double(app.get_meta("reference_plume_time",.035));view->part_visual_meshes.clear();view->effect_meshes.clear();view->draw_rect(Rect2({},size),Color(.025,.035,.045));view->draw_string(app.ui_font,{18,27},u(thermal?"真实喷口局部热辐射 · 本体保持冷态":main?"参考程序尾焰 · 核热与化学发动机":"参考程序尾焰 · 七种RCS与KKV共享喷焰"),HORIZONTAL_ALIGNMENT_LEFT,-1,18,Color(.9,.94,.98));
 const bool thermal_comparison=thermal&&kind!="dev49-plumes-nozzle-cold";
 const std::vector<std::string> types=thermal?(thermal_comparison?std::vector<std::string>{"engine-ntr-h2-standard-5m","engine-ntr-h2-standard-5m","engine-chemical-rd180","rcs-large-methalox-500mm"}:std::vector<std::string>{"engine-ntr-h2-standard-5m"}):main?main_types:rcs_types;const int columns=thermal?(thermal_comparison?2:1):2,rows=thermal?(thermal_comparison?2:1):4;const double cell_w=size.x/columns,cell_h=(size.y-44)/rows;Json inventory=Json::array();view->effect_counts=Json::object();
 for(size_t index=0;index<types.size();++index){
  const double left=(index%columns)*cell_w,top=44+(index/columns)*cell_h;auto part=app.catalog->default_part(types[index],"p-reference-"+std::to_string(index));if(types[index].rfind("rcs-",0)==0)part["angle"]=PI/2;
  const double temperature=thermal?(kind.find("cold")!=std::string::npos||(thermal_comparison&&index==0)?285.:kind.find("hot")!=std::string::npos?1850.:1100.):285.;part["nozzleTemperatureK"]=temperature;part["engineBodyTemperatureK"]=285.;part["temperatureK"]=285.;const auto& definition=app.catalog->definition(part);const bool engine=text(definition,"category")=="engine";auto outlets=engine?main_engine_exhaust_outlets(*app.catalog,part):Json::array({exhaust_outlet(*app.catalog,part,0)});const auto fuel=engine?text(part,"fuelId",text(definition,"fuelId")):text(definition,"resourceId");const auto profile=reference_plume_route(reference_exhaust_document(),fuel,engine);
  double radius=0;for(const auto& outlet:outlets)radius=std::max(radius,number(outlet,"radius"));const double rotation=number(part,"angle"),display_w=std::abs(std::cos(rotation))*number(definition,"width")+std::abs(std::sin(rotation))*number(definition,"height"),display_h=std::abs(std::sin(rotation))*number(definition,"width")+std::abs(std::cos(rotation))*number(definition,"height"),margin=thermal_comparison?140.:220.;const double scale=thermal?std::min((cell_w-margin)/display_w,(cell_h-margin)/display_h):std::min((cell_w-80)/(number(definition,"width")+radius*24),(cell_h-45)/std::max(number(definition,"height"),radius*36));
  const Vector2 center(float(left+cell_w*(thermal?.50:.78)),float(top+cell_h*(thermal?(thermal_comparison?.58:.50):.56)));view->draw_rect(Rect2({float(left+8),float(top+3)},{float(cell_w-16),float(cell_h-8)}),Color(.07,.10,.12),false,1);
  Ship ship;ship.id="reference-exhaust-"+std::to_string(index);ship.parts=Json::array({part});ship.stats=app.catalog->mass_properties(ship.parts);ship.state={0,0,0,0,0,0,time};
  if(!thermal){auto input=Json{{"partId",text(part,"id")},{"level",1.},{"index",0},{"fuelId",fuel}};ship.runtime[engine?"lastEngineJets":"lastRcsJets"]=Json::array({input});}
  app.draw_ship(view,ship.parts,center,scale,0,false,&ship.state);app.draw_ship_exhaust(view,ship,center,scale);
  view->draw_string(app.ui_font,{float(left+18),float(top+24)},u(text(definition,"name")),HORIZONTAL_ALIGNMENT_LEFT,-1,14,Color(.88,.91,.95));
  view->draw_string(app.ui_font,{float(left+18),float(top+42)},u(thermal?"喷口 "+std::to_string(int(temperature))+" K · 主发动机停止":"profile: "+profile+" · t="+std::to_string(time).substr(0,5)+" s"),HORIZONTAL_ALIGNMENT_LEFT,-1,11,Color(.55,.67,.74));
  Json roots=Json::array();for(const auto& outlet:outlets){const auto point=Vec2d{number(outlet,"x"),number(outlet,"y")};roots.push_back({{"actualOutlet",outlet},{"screenRoot",{{"x",center.x+point.x*scale},{"y",center.y-point.y*scale}}}});}
  inventory.push_back({{"typeId",types[index]},{"fuelId",fuel},{"runtimeProfileId",profile},{"sourceSHA256",reference_exhaust_document()["profiles"][profile]["sourceSHA256"]},{"outlets",roots},{"scalePixelsPerM",scale},{"phase",reference_plume_phase(reference_exhaust_document()["profiles"][profile],time)},{"nozzleTemperatureK",temperature},{"bodyTemperatureK",285.},{"imposedThrust",!thermal}});
 }
 if(rcs){const double left=cell_w,top=44+3*cell_h;Json packet={{"id","gallery-kkv"},{"kkvSizeId","basic"},{"kkvWarheadId","kinetic"},{"state",state_to_json({0,0,0,0,0,0,time})},{"burning",true},{"actualThrustN",1200.},{"throttle",1.},{"rcsBurning",true},{"rcsCommandLocal",{{"x",.5},{"y",1.}}},{"rcsTurn",.2}};draw_kkv_projectile(app,view,packet,{float(left+cell_w*.72),float(top+cell_h*.55)},36);view->draw_string(app.ui_font,{float(left+18),float(top+24)},u("KKV · MMH/NTO主焰与RCS同源"),HORIZONTAL_ALIGNMENT_LEFT,-1,14,Color(.9,.92,.96));}
 auto proof=Json{{"case",kind},{"presentationBench",true},{"nativeRenderer",true},{"hudControlsHiddenDuringDraw",hidden_hud},{"animationTimeS",time},{"imposedTemperatureSnapshot",thermal},{"thermalComparisonIncludesSameModelColdAndHot",thermal_comparison},{"thermalRendering","Actual bell/nozzle surfaces; per-draw temperature channels and area-normalized continuous wall radiance profile; no lip patches"},{"imposedThrust",!thermal},{"inventory",inventory},{"cache",reference_exhaust_cache_stats()},{"drawCounts",view->effect_counts},{"scope","Actual authored program meshes, actual catalog hardware and shared physical outlet transforms. Temperature snapshots show lumped-nozzle visual subdivision only; thermal evolution is tested independently in the real core."}};app.set_meta("fixture_verification",u(proof.dump()));return true;
}
}
