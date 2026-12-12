#include "structures_fixtures.hpp"
#include "godot/app.hpp"
#include "core/armor_frame.hpp"
using namespace moonflight;
namespace godot {
bool apply_structures_fixture(MoonFlightApp& app,const std::string& command){
    const bool blueprint=command=="fixture:structures-frame-editor";
    const bool selected=command=="fixture:structures-frames-selected";
    if(!blueprint&&!selected&&command!="fixture:structures-frames")return false;
    Json parts=Json::array(),inventory=Json::array();std::string chosen;
    for(int i=0;i<3;++i){auto tank=app.catalog->default_part("tank-small","p-structure-core-"+std::to_string(i),(i-1)*4.,0);auto frame=app.catalog->default_part("armor-frame","p-structure-frame-"+std::to_string(i));fit_armor_frame(*app.catalog,frame,tank);parts.push_back(tank);
        edit_armor_frame(*app.catalog,frame,parts,"extrude",{{"side",-1},{"lengthM",.65},{"diameterM",i==0?0:1.}});
        edit_armor_frame(*app.catalog,frame,parts,"extrude",{{"side",1},{"lengthM",.65},{"diameterM",i==0?0:1.}});
        if(i>0)frame["armor"]=Json::array({{{"id","a1"},{"materialId","M-14"},{"thicknessMm",10},{"gapMm",0}},{{"id","a2"},{"materialId","M-02"},{"thicknessMm",5},{"gapMm",30}},{{"id","a3"},{"materialId","M-14"},{"thicknessMm",5},{"gapMm",30}}});
        if(i==2){armor_frame_damage(frame,{-.35,.5},.22,.7);armor_frame_damage(frame,{.35,-.5},.25,1.1);frame["frameTornRight"]=true;}
        inventory.push_back(frame);parts.push_back(frame);if(i==1)chosen=text(frame,"id");
    }
    app.editor->set_blueprint({{"name","独立框架 · 完整蒙皮 · 分层破口"},{"rootId","p-structure-core-1"},{"parts",parts}});
    app.sim->reset(app.editor->blueprint,false);auto reference=app.sim->player()->stats["com"];auto bench=circular_state("earth",400,0);bench.theta=bench.omega=0;for(auto& ship:app.sim->ships){ship.state=bench;ship.state.x+=(number(ship.stats["com"],"x")-number(reference,"x"))/1000;ship.state.y+=(number(ship.stats["com"],"y")-number(reference,"y"))/1000;}app.sim->paused=true;app.started=true;app.map_view=false;app.ship_scale=76;app.camera={};app.flight_drawer="";app.flight_part_id.clear();
    app.page=blueprint?"assembly":"flight";app.editor->select(chosen);app.design_scale=100;app.design_pan={};app.set_meta("assembly_fit_pending",false);app.preferences["showEffects"]=true;app.preferences["showShadows"]=false;
    if(selected){app.flight_part_id="p-structure-core-1";app.flight_drawer="parts";}
    app.set_meta("fixture_verification",String::utf8(Json{{"case",command},{"frames",inventory},{"runtimeShips",app.sim->ships.size()},{"imposedLocalDamage",true}}.dump().c_str()));app.rebuild();return true;
}
}
