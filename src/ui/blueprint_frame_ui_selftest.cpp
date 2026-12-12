#include "blueprint_frame_ui_selftest.hpp"
#include "assembly_gesture_test.hpp"
#include "armor_frame_ui.hpp"
#include "part_view.hpp"
#include "core/armor_frame.hpp"
#include <godot_cpp/classes/check_box.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <stdexcept>
using namespace moonflight;
namespace godot {
Json run_blueprint_frame_ui_selftest(MoonFlightApp* app){
    int checks=0;auto require=[&](bool yes,const std::string& why){++checks;if(!yes)throw std::runtime_error("Blueprint direct workflow: "+why);};
    app->set_size({1600,900});auto tank=app->catalog->default_part("tank-small","p-direct-tank");tank["angle"]=.35;tank["mirrored"]=true;
    app->editor->set_blueprint({{"rootId",tank["id"]},{"parts",Json::array({tank})}});app->page="assembly";app->set_meta("assembly_category",String("components"));app->set_meta("assembly_external_view",false);app->set_meta("assembly_fit_pending",false);app->set_meta("assembly_grid_lock",true);app->set_meta("assembly_surface_snap",true);app->rebuild();
    auto named=[&](const char* name){return app->screen->find_child(name,true,false);};
    require(!named("AssemblyCreateArmorFrame")&&!named("AssemblyFrameHost")&&!named("AssemblyFrameDiameter")&&!named("AssemblyFrameFit"),"cylindrical inspector has no retired create/fit/profile controls");
    auto* grid=Object::cast_to<CheckBox>(named("AssemblyGridLock"));auto* surface=Object::cast_to<CheckBox>(named("AssemblySurfaceSnap"));require(grid&&surface,"top toolbar has actual independent grid and edge checkboxes");
    grid->set_pressed_no_signal(false);grid->emit_signal("toggled",false);require(!bool(app->get_meta("assembly_grid_lock",true))&&bool(app->get_meta("assembly_surface_snap",false)),"grid toggles without disabling surface snapping");
    surface->set_pressed_no_signal(false);surface->emit_signal("toggled",false);require(!bool(app->get_meta("assembly_grid_lock",true))&&!bool(app->get_meta("assembly_surface_snap",true)),"free placement is the state of two unchecked options");
    grid->set_pressed_no_signal(true);grid->emit_signal("toggled",true);surface->set_pressed_no_signal(true);surface->emit_signal("toggled",true);require(bool(app->get_meta("assembly_grid_lock",false))&&bool(app->get_meta("assembly_surface_snap",false)),"both placement constraints can stay enabled");
    require(!named("assembly_free_placement")&&!named("assembly_grid_toggle")&&!named("assembly_surface_toggle"),"bottom placement mode buttons are absent");auto* step=Object::cast_to<SpinBox>(named("AssemblyGridStep"));require(step,"step input remains exposed next to the grid checkbox");step->set_value(.5);require(std::abs(double(app->get_meta("assembly_grid_step",0.))-.5)<1e-8,"native step input changes the actual grid step");
    auto* outside=Object::cast_to<Button>(named("AssemblyExternalView"));require(outside,"external view replaces toolbar return action");outside->emit_signal("pressed");require(bool(app->get_meta("assembly_external_view",false)),"external view action updates the real projection policy");app->action("assembly_external_view");require(!bool(app->get_meta("assembly_external_view",true)),"the same action returns to editing view");
    const auto bare=app->editor->blueprint;std::string id=drag_frame_from_palette_for_test(app,"p-direct-tank");auto frame=[&]()->Json{for(const auto& p:app->editor->blueprint["parts"])if(text(p,"id")==id)return p;return nullptr;};
    require(app->editor->blueprint["parts"].size()==2&&is_armor_frame(frame()),"real component tile drag creates one independent frame");require(armor_frame_anchor(*app->catalog,frame(),app->editor->blueprint["parts"])=="p-direct-tank","drop accurately fits rotated mirrored cylinder base endpoints");
    auto fitted=app->editor->blueprint;app->editor->undo();require(app->editor->blueprint==bare,"one undo removes the entire create-and-fit drop");app->editor->redo();require(app->editor->blueprint==fitted,"redo restores exact fitted orientation and profile");app->editor->select(id);app->rebuild();require(!named("AssemblyFrameNode")&&!named("AssemblyFrameDiameter")&&!named("AssemblyFrameExtrudeLength")&&!named("AssemblyFrameHost"),"selected frame exposes no right-side contour adjustment UI");
    require(named("AssemblyArmorAdd"),"actual frame still exposes independent armor layers");Object::cast_to<Button>(named("AssemblyArmorAdd"))->emit_signal("pressed");require(frame().value("armor",Json::array()).size()==1,"native layer control changes the fitted frame armor");app->editor->undo();
    auto pose=[&](Vec2d at){auto f=frame();if(flag(f,"mirrored"))at.y=-at.y;at=rotate(at,number(f,"angle"))+Vec2d{number(f,"x"),number(f,"y")};return app->canvas->get_size()*.5+Vector2(float(app->design_pan.x+at.x*app->design_scale),float(app->design_pan.y-at.y*app->design_scale));};
    auto click=[&](Vector2 point,MouseButton button,bool down){Ref<InputEventMouseButton> e;e.instantiate();e->set_button_index(button);e->set_pressed(down);e->set_position(point);app->canvas_input(app->canvas,"assembly",e);};
    auto motion=[&](Vector2 point,bool held=true){Ref<InputEventMouseMotion> e;e.instantiate();e->set_position(point);e->set_button_mask(BitField<MouseButtonMask>(held?MOUSE_BUTTON_MASK_LEFT:0));app->canvas_input(app->canvas,"assembly",e);};
    app->design_scale=100;app->design_pan={};app->canvas->set_size({800,500});double end=number(frame()["frameNodes"].back(),"x"),radius=number(frame()["frameNodes"].back(),"r");
    const auto before=app->editor->blueprint;auto plus=pose({end+.24,0});click(plus,MOUSE_BUTTON_LEFT,true);require(frame()["frameNodes"].size()==3&&bool(app->get_meta("frame_node_drag",false)),"pressing the outer plus begins one live extrusion gesture");auto target=pose({end+1.3,radius+.25});motion(target);click(target,MOUSE_BUTTON_LEFT,false);auto edited=app->editor->blueprint;require(frame()["frameNodes"].size()==3&&std::abs(number(frame()["frameNodes"].back(),"x")-end-1.3)<1e-6&&std::abs(number(frame()["frameNodes"].back(),"r")-radius-.25)<1e-6,"one canvas drag changes both axial length and radial width through rotation/reflection");require(armor_frame_anchor(*app->catalog,frame(),app->editor->blueprint["parts"])=="p-direct-tank","free outer editing preserves the two structural mounting bases");app->editor->undo();require(app->editor->blueprint==before,"extrusion and all live endpoint previews have one undo");app->editor->redo();require(app->editor->blueprint==edited,"redo restores the complete canvas extrusion");
    auto endpoint=pose({number(frame()["frameNodes"].back(),"x"),number(frame()["frameNodes"].back(),"r")});click(endpoint,MOUSE_BUTTON_LEFT,true);motion(pose({end+2,radius+.4}));Ref<InputEventKey> escape;escape.instantiate();escape->set_physical_keycode(KEY_ESCAPE);escape->set_pressed(true);app->_unhandled_input(escape);require(app->editor->blueprint==edited&&!bool(app->get_meta("frame_node_drag",true)),"Escape cancels a live endpoint gesture without damaging history");
    click(endpoint,MOUSE_BUTTON_LEFT,true);motion(pose({end+1.6,radius+.35}));motion(pose({end+1.8,radius+.4}),false);require(app->editor->blueprint==edited&&!bool(app->get_meta("frame_node_drag",true)),"lost left button cancels a live endpoint gesture");
    click(pose({number(frame()["frameNodes"][0],"x"),number(frame()["frameNodes"][0],"r")}),MOUSE_BUTTON_RIGHT,true);require(app->editor->blueprint==edited,"right click cannot remove a protected base");
    click(endpoint,MOUSE_BUTTON_RIGHT,true);require(frame()["frameNodes"].size()==2,"right click removes the outer extrusion");app->editor->undo();require(app->editor->blueprint==edited,"outer deletion can be undone without losing its layer stack");
    return {{"passed",true},{"assertions",checks},{"scope","actual palette and native canvas event routes; independent toolbar signals, fitted drag, direct two-axis extrude, undo/redo, cancellation and protected bases"}};
}
bool apply_blueprint_frame_ui_fixture(MoonFlightApp& app,String command){
    const std::string key=command.utf8().get_data(),prefix="fixture:dev17-preset-";
    if(key.rfind(prefix,0)==0){
        const auto suffix=key.substr(prefix.size());if(suffix.empty()||suffix[0]<'0'||suffix[0]>'5'||(suffix.size()>1&&suffix.substr(1)!="-external"))return false;
        const size_t index=size_t(suffix[0]-'0');if(index>=app.catalog->presets.size())throw std::runtime_error("Missing redesigned preset fixture");
        app.editor->set_blueprint(app.catalog->presets[index]);app.page="assembly";app.set_meta("assembly_category",String("components"));app.set_meta("assembly_external_view",suffix.size()>1);app.set_meta("assembly_fit_pending",true);app.rebuild();return true;
    }
    if(key=="fixture:dev17-ruler-km"){
        app.editor->set_blueprint(app.catalog->presets.at(0));app.page="assembly";app.set_meta("assembly_category",String("components"));app.set_meta("assembly_external_view",false);app.set_meta("assembly_fit_pending",false);app.design_scale=.05;app.design_pan={};app.rebuild();if(app.canvas)app.canvas->queue_redraw();return true;
    }
    if(key!="fixture:dev17-frame-hosts")return false;
    auto tank=app.catalog->default_part("tank-medium","p-green-tank",-2.5,0),crew=app.catalog->default_part("crew-cabin","p-green-crew",2.5,0);crew["angle"]=.25;
    app.editor->set_blueprint({{"name","框架拖放 · 绿色圆柱贴合目标"},{"rootId",tank["id"]},{"parts",Json::array({tank,crew})}});app.page="assembly";app.set_meta("assembly_category",String("components"));app.set_meta("assembly_external_view",false);app.set_meta("assembly_fit_pending",false);app.design_scale=70;app.design_pan={};app.rebuild();
    auto* tile=frame_palette_test_tile(app.screen);if(!tile||!app.canvas)throw std::runtime_error("Green-host fixture requires actual armor-frame palette tile and canvas");
    const Vector2 target=app.canvas->get_global_position()+app.canvas->get_size()*.5+Vector2(float(number(tank,"x")*app.design_scale),float(-number(tank,"y")*app.design_scale));
    Vector2 start=tile->get_global_position()+Vector2(8,8);if(start.distance_to(target)<10)start-=Vector2(30,0);
    Ref<InputEventMouseButton> press;press.instantiate();press->set_button_index(MOUSE_BUTTON_LEFT);press->set_pressed(true);press->set_position({8,8});press->set_global_position(start);tile->emit_signal("gui_input",press);
    Ref<InputEventMouseMotion> motion;motion.instantiate();motion->set_button_mask(BitField<MouseButtonMask>(MOUSE_BUTTON_MASK_LEFT));motion->set_global_position(target);motion->set_position(target-tile->get_global_position());tile->emit_signal("gui_input",motion);app._input(motion);
    app.set_meta("fixture_verification",String::utf8(Json{{"case",key},{"realPaletteGesture",true},{"awaitingRelease",true},{"dropTargetId","p-green-tank"},{"eligibleHostCount",2},{"authoredPartCount",app.editor->blueprint["parts"].size()}}.dump().c_str()));
    app.canvas->queue_redraw();if(app.has_meta("assembly_drag_canvas"))if(auto* ghost=Object::cast_to<Control>(app.get_meta("assembly_drag_canvas").get_validated_object()))ghost->queue_redraw();return true;
}

}
