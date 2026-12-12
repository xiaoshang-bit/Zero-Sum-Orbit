#include "surface_snap_fixtures.hpp"
#include "core/armor_frame.hpp"
#include "core/assembly_placement.hpp"
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <cmath>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& text){return String::utf8(text.c_str());}
const Json& part(const MoonFlightApp& app,const char* id){
    for(const auto& p:app.editor->blueprint["parts"])if(text(p,"id")==id)return p;
    throw std::runtime_error(std::string("Missing surface-snap fixture part: ")+id);
}
double vertical_edge(const Catalog& c,const Json& p,bool upper){
    double edge=upper?-INFINITY:INFINITY;
    for(const auto& ring:c.collision_polygons(p))for(auto point:ring)edge=upper?std::max(edge,point.y):std::min(edge,point.y);
    return edge;
}
void assembly_view(MoonFlightApp& app,double scale=80){
    app.page="assembly";app.set_size({1600,900});app.set_meta("assembly_fit_pending",false);
    app.set_meta("assembly_external_view",false);app.set_meta("assembly_grid_lock",false);app.set_meta("assembly_surface_snap",true);
    app.design_pan={};app.design_scale=scale;app.rebuild();
}
void seed_follow(MoonFlightApp& app){
    app.editor->set_mirror_mode(false);
    auto& c=*app.catalog;auto host=c.default_part("crew-cabin","p-follow-host");host["size"]={{"width",8.},{"height",3.}};
    auto frame=c.default_part("armor-frame","p-follow-frame");fit_armor_frame(c,frame,host);
    frame["armor"]=Json::array({{{"id","a-follow"},{"materialId","M-14"},{"thicknessMm",10.},{"gapMm",10.}}});
    auto hardware=c.default_part("battery-5kwh","p-follow-battery");hardware["y"]=vertical_edge(c,frame,true)-vertical_edge(c,hardware,false)+.025;
    const auto pose=magnetic_assembly_placement(c,hardware,Json::array({hardware}),Json::array({host,frame,hardware}),"p-follow-host",.1);
    if(!flag(pose,"surfaceSnapped"))throw std::runtime_error("Surface-follow UI fixture needs an actual magnetic armor seat");
    for(const char* key:{"x","y","angle"})hardware[key]=pose[key];
    app.editor->set_blueprint({{"name","装甲表面随动"},{"rootId","p-follow-host"},{"parts",Json::array({host,frame,hardware})}});
    app.editor->select("p-follow-frame");assembly_view(app);
}
void armor_control(MoonFlightApp& app,const char* name,double value){
    auto* control=Object::cast_to<SpinBox>(app.screen->find_child(name,true,false));
    if(!control)throw std::runtime_error(std::string("Missing real armor control: ")+name);
    control->set_value(value);if(app.editor->editing())app.editor->end_edit(false);
}
Json rectangle(const Catalog& c,const char* id,double x,double y,double width,double height){
    auto p=c.default_part("structural-side-plate",id,x,y);
    p["size"]={{"width",height/.96},{"height",width/.92}};return p;
}
void seed_axis(MoonFlightApp& app){
    app.editor->set_mirror_mode(false);
    auto host=rectangle(*app.catalog,"p-axis-host",-1.5,0,2,2),moving=rectangle(*app.catalog,"p-axis-moving",2,.13,1,.6);
    app.editor->set_blueprint({{"name","表面与中轴联合吸附"},{"rootId","p-axis-host"},{"parts",Json::array({host,moving})}});
    app.editor->select("p-axis-moving");assembly_view(app,100);app.canvas->set_size({800,500});
}
void pointer_drag(MoonFlightApp& app,Vec2d target){
    auto screen=[&](Vec2d point){return app.canvas->get_size()*.5+Vector2(float(app.design_pan.x+point.x*app.design_scale),float(app.design_pan.y-point.y*app.design_scale));};
    auto button=[&](Vector2 point,bool down){Ref<InputEventMouseButton> e;e.instantiate();e->set_button_index(MOUSE_BUTTON_LEFT);e->set_position(point);e->set_pressed(down);app.canvas_input(app.canvas,"assembly",e);};
    button(screen(assembly_part_center(*app.catalog,part(app,"p-axis-moving"))),true);
    Ref<InputEventMouseMotion> motion;motion.instantiate();motion->set_position(screen(target));motion->set_button_mask(BitField<MouseButtonMask>(MOUSE_BUTTON_MASK_LEFT));app.canvas_input(app.canvas,"assembly",motion);
    button(screen(target),false);
}
}
Json surface_snap_ui_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool valid,const char* why){++checks;if(!valid)throw std::runtime_error(std::string("Surface snap UI: ")+why);};
    seed_follow(*app);const auto before=app->editor->blueprint;
    const double start_y=number(part(*app,"p-follow-battery"),"y");
    auto seated=[&]{return std::abs(app->catalog->separation(part(*app,"p-follow-frame"),part(*app,"p-follow-battery")))<1e-5;};
    require(seated(),"fixture is genuinely seated on the outer armor");
    armor_control(*app,"AssemblyArmorThickness",35);const auto thicker=app->editor->blueprint;
    require(number(part(*app,"p-follow-battery"),"y")>start_y+.02&&seated(),"real thickness control moves the seated battery outward without penetration");
    armor_control(*app,"AssemblyArmorGap",350);const auto expanded=app->editor->blueprint;
    require(number(part(*app,"p-follow-battery"),"y")>start_y+.3&&seated(),"real layer-gap signal preserves a physical exterior mount");
    require(app->catalog->components(expanded["parts"]).size()==1,"expanded armor still carries the actual hardware as one rigid body");
    for(const char* key:{"x","y","angle"})require(part(*app,"p-follow-host")[key]==before["parts"][0][key],"armor edits do not drag the pressure vessel");
    app->editor->undo();require(app->editor->blueprint==thicker,"one undo restores the gap and accessory together");
    app->editor->undo();require(app->editor->blueprint==before,"the preceding thickness edit has its own complete undo");
    app->editor->redo();app->editor->redo();require(app->editor->blueprint==expanded,"redo restores exact mount metadata and poses");
    seed_axis(*app);pointer_drag(*app,{.04,.13});
    auto center=assembly_part_center(*app->catalog,part(*app,"p-axis-moving"));
    require(std::abs(center.y)<1e-8&&std::abs(center.x)<1e-6,"native pointer gesture combines surface contact and world-axis centre");
    require(std::abs(app->catalog->separation(part(*app,"p-axis-host"),part(*app,"p-axis-moving")))<1e-5,"joint native snap has genuine contact with no overlap");
    auto* surface=Object::cast_to<CheckBox>(app->screen->find_child("AssemblySurfaceSnap",true,false));
    require(surface!=nullptr,"native surface checkbox exists");surface->set_pressed(false);
    require(!bool(app->get_meta("assembly_surface_snap",true)),"surface checkbox changes the real handler state");
    pointer_drag(*app,{.04,.13});center=assembly_part_center(*app->catalog,part(*app,"p-axis-moving"));
    require(std::abs(center.y)<1e-8&&std::abs(center.x-.04)<1e-6,"disabling surface attraction preserves independent centreline snapping");
    return {{"passed",true},{"assertions",checks},{"scope","real armor SpinBox signals, physical seat and component checks, exact undo/redo, native pointer drag and independent toolbar checkbox"}};
}
bool apply_surface_snap_fixture(MoonFlightApp& app,const String& command){
    const std::string key=command.utf8().get_data();
    if(key!="fixture:dev36-surface-follow-before"&&key!="fixture:dev36-surface-follow-after"&&key!="fixture:dev36-axis-snap")return false;
    Json proof{{"case",key},{"realNativeControls",true}};
    if(key=="fixture:dev36-axis-snap"){
        seed_axis(app);pointer_drag(app,{.04,.13});
        const auto centre=assembly_part_center(*app.catalog,part(app,"p-axis-moving"));
        proof["center"]={{"x",centre.x},{"y",centre.y}};
        proof["separationM"]=app.catalog->separation(part(app,"p-axis-host"),part(app,"p-axis-moving"));
        proof["surfaceEnabled"]=bool(app.get_meta("assembly_surface_snap",true));proof["gridEnabled"]=bool(app.get_meta("assembly_grid_lock",true));
    }else{
        seed_follow(app);proof["beforeParts"]=app.editor->blueprint["parts"];
        if(key=="fixture:dev36-surface-follow-after"){armor_control(app,"AssemblyArmorThickness",35);armor_control(app,"AssemblyArmorGap",350);}
        proof["afterParts"]=app.editor->blueprint["parts"];
        proof["separationM"]=app.catalog->separation(part(app,"p-follow-frame"),part(app,"p-follow-battery"));
        proof["components"]=app.catalog->components(app.editor->blueprint["parts"]).size();
    }
    app.set_meta("fixture_verification",u(proof.dump()));if(app.canvas)app.canvas->queue_redraw();return true;
}
}
