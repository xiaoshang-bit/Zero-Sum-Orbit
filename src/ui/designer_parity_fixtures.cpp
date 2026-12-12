#include "ui/designer_parity_fixtures.hpp"
#include "godot/app.hpp"
#include "core/packages.hpp"
#include <stdexcept>
using namespace moonflight;
namespace godot {
bool apply_designer_parity_fixture(MoonFlightApp& app,const std::string& kind){
    if(kind!="designer-limits"&&kind!="designer-radar-limits"&&kind!="designer-plume-gas"&&kind!="designer-plume-noise"&&kind!="designer-material-selection")return false;
    bool radar=kind=="designer-radar-limits",limits=kind=="designer-limits"||radar,material=kind=="designer-material-selection";
    auto project=make_part_project(limits?(radar?"radar":"gun"):"engine");project["metadata"]["name"]=limits?"角度限制与旋转预览":material?"分组材质与选区独立编辑":"原版气流与密度噪声";
    auto body=default_shape("rectangle","shape-fixture-body");body["w"]=2.;body["h"]=1.;body["x"]=.2;project["shapes"].push_back(body);
    auto nozzle=default_shape("ellipse","shape-fixture-nozzle");nozzle["x"]=-.95;nozzle["w"]=.35;nozzle["h"]=.9;project["shapes"].push_back(nozzle);
    project["properties"]["width"]=2.4;project["properties"]["height"]=1.2;
    if(limits){auto& props=project["properties"];if(radar){props["detectionHeadingDeg"]=25;props["detectionMinDeg"]=-65;props["detectionMaxDeg"]=80;project["mounts"].push_back({{"id","mount-fixture-radar"},{"name","雷达发射点"},{"kind","radar"},{"x",-.3},{"y",.15},{"angle",20}});}else{props["pivotX"]=-.4;props["pivotY"]=.1;props["restAngleDeg"]=30;props["gimbalMinDeg"]=-50;props["gimbalMaxDeg"]=75;app.set_meta("designer_rotation",45.);}}
    auto check=validate_part_project(project);if(!flag(check,"valid"))throw std::runtime_error(check["errors"].dump());
    app.designer->set_project(project);app.designer->execute("select",{{"ids",Json::array({"shape-fixture-body","shape-fixture-nozzle"})}});
    if(material){app.designer->execute("group");app.designer->execute("duplicate",{{"dx",3.},{"dy",0.}});app.designer->execute("set_graph",{{"scope","group:"+text(app.designer->project["shapes"].back(),"groupId")},{"materialId","mat-main"},{"graph",default_material_graph("wave")}});app.set_meta("designer_material",String::utf8(text(app.designer->project["shapes"].back(),"materialId").c_str()));}
    else app.set_meta("designer_material",String::utf8(text(project,"materialId").c_str()));
    app.set_meta("designer_initialized",true);app.set_meta("designer_gate",false);app.set_meta("designer_show_rig",true);app.set_meta("designer_playing",false);app.set_meta("designer_preview_time",.43);app.set_meta("designer_background",1);app.set_meta("designer_layer",0);app.set_meta("designer_node",String("n-principled"));app.set_meta("designer_tab",material?String("nodes"):limits?String("geometry"):String("animation"));app.page="designer";app.rebuild();
    Json evidence={{"case",kind},{"fixture",kind},{"valid",true},{"source","native developer editor and original plume model"},{"rigs",project_rig_sectors(app.designer->project)},{"materials",app.designer->project["materials"].size()},{"selection",app.designer->selection}};
    if(!limits&&!material){app.designer_action("plume_preset:reference");if(kind=="designer-plume-noise"){app.designer_numeric(.95,"noise/strength");app.designer_numeric(.12,"noise/sizeM");app.designer_numeric(.4,"noise/lengthM");}auto frame=plume_frame(app.designer->project["effects"]["plume"],.43,32);evidence["gasQuads"]=frame.value("gasQuads",0);evidence["gasQuadBudget"]=frame.value("gasQuadBudget",0);evidence["loopExact"]=plume_frame(app.designer->project["effects"]["plume"],0,16)==plume_frame(app.designer->project["effects"]["plume"],2,16);}
    app.rebuild();app.designer_action("fit");app.set_meta("fixture_verification",String::utf8(evidence.dump().c_str()));return true;
}
}
