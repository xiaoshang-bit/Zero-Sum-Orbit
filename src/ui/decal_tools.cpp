#include "decal_tools.hpp"
#include <array>
#include <godot_cpp/classes/window.hpp>
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/input_event_key.hpp>
#include "decal_assets.hpp"
#include "decal_palette.hpp"
#include "decal_render.hpp"
#include "assembly_draw_cache.hpp"
#include "core/decal_catalog.hpp"
#include "core/decals.hpp"
#include <godot_cpp/classes/input_event_mouse_button.hpp>
#include <godot_cpp/classes/input_event_mouse_motion.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

using namespace moonflight;
namespace godot {
namespace {
bool on(MoonFlightApp* app,const char* key){return bool(app->get_meta(key,false));}
std::string value(MoonFlightApp* app,const char* key){return String(app->get_meta(key,String())).utf8().get_data();}
bool idle_palette(MoonFlightApp* app){
    return !on(app,"decal_select")&&!on(app,"decal_erase")&&String(app->get_meta("decal_id",String())).is_empty();
}
bool cutaway(MoonFlightApp* app){return !on(app,"assembly_external_view");}
Json& parts(MoonFlightApp* app){return app->editor->blueprint["parts"];}
Vec2d world(MoonFlightApp* app,MoonFlightCanvas* view,Vector2 pixel){
    return {(pixel.x-view->get_size().x*.5-app->design_pan.x)/app->design_scale,
            (view->get_size().y*.5+app->design_pan.y-pixel.y)/app->design_scale};
}
Vector2 screen(Vec2d origin,double scale,Vec2d p){
    return {float(origin.x+p.x*scale),float(origin.y-p.y*scale)};
}
DecalHit selected(MoonFlightApp* app){
    const int index=int(app->get_meta("decal_selected_index",-1));
    if(index<0)return {};
    const auto id=value(app,"decal_selected_part");
    const auto& ps=parts(app);
    for(size_t i=0;i<ps.size();++i)if(text(ps[i],"id")==id){
        const auto it=ps[i].find("decals");
        if(it!=ps[i].end()&&it->is_array()&&size_t(index)<it->size())return {int(i),index};
        break;
    }
    return {};
}
const Json& entry(MoonFlightApp* app,DecalHit hit){
    return parts(app).at(hit.part).at("decals").at(hit.decal);
}
void choose(MoonFlightApp* app,DecalHit hit){
    const auto& part=parts(app).at(hit.part);
    const auto& mark=entry(app,hit);
    const double a=number(part,"angle")+(flag(part,"mirrored")?-1.:1.)*number(mark,"angle");
    app->set_meta("decal_selected_part",String::utf8(text(part,"id").c_str()));
    app->set_meta("decal_selected_index",hit.decal);
    const auto category=text(app->catalog->definition(part),"category");
    app->set_meta("decal_surface_name",String::utf8(category=="tank"?"油箱":category=="crew"?"乘员舱":"装甲"));
    app->set_meta("decal_id",String::utf8(text(mark,"id").c_str()));
    app->set_meta("decal_width",number(mark,"width",1));
    app->set_meta("decal_angle",wrap_angle(a)*180./PI);
    app->set_meta("decal_opacity",number(mark,"opacity",1));
}
Json stamp(MoonFlightApp* app,const Json& part,Vec2d p){
    const auto id=value(app,"decal_id");
    const auto* entry=decal_info(id);
    if(!entry)return Json();
    const double width=std::clamp(double(app->get_meta("decal_width",1.)),.05,100.);
    return make_decal(part,id,p,width,width*entry->ratio(),
        double(app->get_meta("decal_angle",0.))*PI/180.,double(app->get_meta("decal_opacity",1.)));
}
void redraw(MoonFlightApp* app){
    if(app->canvas){
        clear_assembly_mesh_cache(app->canvas);
        app->canvas->queue_redraw();
    }
}
void finish_drag(MoonFlightApp* app,bool cancel=false){
    if(!on(app,"decal_drag"))return;
    app->remove_meta("decal_drag");
    app->remove_meta("decal_grab");
    if(app->editor->editing())app->editor->end_edit(cancel);
    redraw(app);
}
void finish_adjust(MoonFlightApp* app,bool cancel=false){
    if(!on(app,"decal_adjust"))return;
    if(app->has_meta("decal_mouse_mode")){
        // Restore the OS cursor at the original local point before accepting
        // any new absolute pointer input. Captured events are relative only.
        auto* input=Input::get_singleton();
        input->set_mouse_mode(Input::MouseMode(int(app->get_meta("decal_mouse_mode"))));
        app->remove_meta("decal_mouse_mode");
        if(app->canvas&&app->canvas->is_inside_tree()&&app->get_window()->has_focus())
            app->canvas->warp_mouse(app->get_meta("decal_pointer"));
    }
    app->remove_meta("decal_adjust");
    if(on(app,"decal_adjust_edit")&&app->editor->editing())app->editor->end_edit(cancel);
    if(cancel){
        app->set_meta("decal_angle",app->get_meta("decal_initial_angle"));
        app->set_meta("decal_width",app->get_meta("decal_initial_width"));
    }
    app->remove_meta("decal_adjust_edit");
    app->remove_meta("decal_initial_angle");
    app->remove_meta("decal_initial_width");
    app->remove_meta("decal_scale_value");
    redraw(app);
}
void begin_adjust(MoonFlightApp* app,Vector2 point){
    const bool edit=selected(app).decal>=0;
    if(edit&&!app->editor->editing())app->editor->begin_edit();
    app->set_meta("decal_adjust",true);
    app->set_meta("decal_adjust_edit",edit);
    app->set_meta("decal_pointer",point);
    auto* input=Input::get_singleton();
    if(app->get_window()->has_focus()&&input->is_mouse_button_pressed(MOUSE_BUTTON_RIGHT)){
        app->set_meta("decal_mouse_mode",int(input->get_mouse_mode()));
        input->set_mouse_mode(Input::MOUSE_MODE_CAPTURED);
    }
    app->set_meta("decal_initial_angle",app->get_meta("decal_angle",0.));
    app->set_meta("decal_initial_width",app->get_meta("decal_width",1.));
    app->set_meta("decal_scale_value",app->get_meta("decal_width",1.));
}
void adjust_pointer(MoonFlightApp* app,const Ref<InputEventMouseMotion>& motion){
    // Shift can change on every motion packet. Never reuse displacement
    // from one adjustment for the other when changing modes.
    const auto delta=motion->get_relative();
    if(motion->is_shift_pressed()){
        const double width=std::clamp(double(app->get_meta("decal_scale_value"))*
            std::exp((delta.x-delta.y)/160.),.05,100.);
        app->set_meta("decal_scale_value",width);
        app->set_meta("decal_width",std::round(width*100.)/100.);
    }else{
        const double angle=double(app->get_meta("decal_angle",0.))-(delta.x-delta.y)*.5;
        app->set_meta("decal_angle",std::remainder(angle,360.));
    }
    if(on(app,"decal_adjust_edit"))update_selected_decal(app);
    refresh_decal_widgets(app);
    if(app->canvas)app->canvas->queue_redraw();
}
void ghost(MoonFlightApp* app,MoonFlightCanvas* view,Vector2 point){
    const auto id=value(app,"decal_id");
    const auto* entry=decal_info(id);
    if(!entry)return;
    const double width=double(app->get_meta("decal_width",1.))*app->design_scale;
    const Vector2 extent(float(width),float(width*entry->ratio()));
    auto texture=decal_texture(app,id,std::max(extent.x,extent.y));
    if(texture.is_null())return;
    const double a=double(app->get_meta("decal_angle",0.))*PI/180.;
    view->draw_set_transform(point,float(-a));
    view->draw_texture_rect(texture,Rect2(extent*-.5f,extent),false,
        Color(1,1,1,float(.38*double(app->get_meta("decal_opacity",1.)))));
    view->draw_set_transform(Vector2(),0);
}
void remove_mark(MoonFlightApp* app,DecalHit hit){
    finish_drag(app);
    if(hit.decal>=0&&erase_decal(*app->editor,hit.part,hit.decal)){
        reset_decal_selection(app);
        app->update_properties();
    }
}
void begin_drag(MoonFlightApp* app,DecalHit hit,Vec2d p){
    const auto& part=parts(app)[hit.part];
    const auto& mark=entry(app,hit);
    const auto offset=decal_world(part,{number(mark,"x"),number(mark,"y")})-p;
    app->set_meta("decal_grab",Vector2(float(offset.x),float(offset.y)));
    app->set_meta("decal_drag",true);
    if(!app->editor->editing())app->editor->begin_edit();
}
void move_mark(MoonFlightApp* app,Vec2d p){
    const auto hit=selected(app);
    if(hit.decal<0)return;
    const Vector2 grab=app->get_meta("decal_grab",Vector2());
    p=p+Vec2d{grab.x,grab.y};
    if(pick_decal_host(*app->catalog,parts(app),p,cutaway(app))!=hit.part)return;
    auto d=entry(app,hit);
    const auto local=decal_local(parts(app)[hit.part],p);
    d["x"]=local.x; d["y"]=local.y;
    if(set_decal(*app->editor,hit.part,hit.decal,d))redraw(app);
}
void outline(MoonFlightApp* app,MoonFlightCanvas* view,const Json& part,const Json& decal,Vec2d origin,double scale,Color color){
    const auto x=number(decal,"width")*.5,y=number(decal,"height")*.5;
    const Vec2d center{number(decal,"x"),number(decal,"y")};
    const std::array<Vec2d,5> corners{{{-x,-y},{x,-y},{x,y},{-x,y},{-x,-y}}};
    const auto radius=decal_radius(*app->catalog,part);
    const double arc=decal_arc(center.y,radius),angle=number(decal,"angle");
    const int count=radius>0?16:1;
    PackedVector2Array loop;
    for(int i=0;i<4;++i){
        for(int k=0;k<count;++k){
            const auto offset=corners[i]+(corners[i+1]-corners[i])*(double(k)/count);
            auto p=center+rotate(offset,angle);
            p.y=decal_project(arc+p.y-center.y,radius);
            loop.push_back(screen(origin,scale,decal_world(part,p)));
        }
    }
    loop.push_back(loop[0]);
    view->draw_polyline(loop,color,1.25f,true);
    for(int i=0;i<4;++i)view->draw_circle(loop[i*count],2.5f,color);
}
}

void reset_decal_selection(MoonFlightApp* app){
    finish_adjust(app);
    finish_drag(app);
    app->set_meta("decal_selected_part",String());
    app->set_meta("decal_selected_index",-1);
    if(app->has_meta("decal_surface_name"))app->remove_meta("decal_surface_name");
    app->remove_meta("decal_pointer");
    redraw(app);
}

void clear_decal_pointer(MoonFlightApp* app){
    if(app&&!app->refreshing&&!on(app,"decal_adjust")&&app->has_meta("decal_pointer")){
        app->remove_meta("decal_pointer");
        if(app->canvas)app->canvas->queue_redraw();
    }
}

void update_selected_decal(MoonFlightApp* app){
    const auto hit=selected(app);
    if(hit.decal<0){if(app->canvas)app->canvas->queue_redraw();return;}
    const auto& part=parts(app)[hit.part];
    const auto& mark=entry(app,hit);
    auto updated=stamp(app,part,decal_world(part,{number(mark,"x"),number(mark,"y")}));
    if(!updated.is_object())return;
    updated["x"]=mark["x"];updated["y"]=mark["y"];
    updated["mirrored"]=flag(mark,"mirrored");
    if(set_decal(*app->editor,hit.part,hit.decal,updated))redraw(app);
}

bool decal_shortcut(MoonFlightApp* app,const String& command){
    if(app->page!="assembly"||!on(app,"decal_mode"))return false;
    if(command=="undo"||command=="redo"||command=="assembly_external_view"){
        reset_decal_selection(app);
        if(command=="assembly_external_view"&&!on(app,"decal_erase")){
            // Switching surfaces preserves a pending preview. Leaving edit
            // mode to stamp another copy starts a new transform instead.
            if(on(app,"decal_select"))reset_decal_transform(app);
            app->set_meta("decal_select",false);
        }
        return false;
    }
    if(command=="delete"){finish_adjust(app);remove_mark(app,selected(app));return true;}
    if(command=="assembly_rotate_left"||command=="assembly_rotate_right"){
        if(value(app,"decal_id").empty())return true;
        const double a=double(app->get_meta("decal_angle",0.))+(command=="assembly_rotate_left"?90.:-90.);
        app->set_meta("decal_angle",std::remainder(a,360.));
        update_selected_decal(app);
        app->update_properties();
        return true;
    }
    if(command=="decal_cancel"){
        if(idle_palette(app)){
            app->action("assembly_decal_toggle");
            return true;
        }
        finish_adjust(app,true);
        finish_drag(app,true);
        clear_decal_tool(app);
        if(app->canvas)app->canvas->grab_focus();
        app->update_properties();
        return true;
    }
    return command=="duplicate"||command=="assembly_clear"||command.begins_with("assembly_flip_");
}

void stop_decal_gestures(MoonFlightApp* app){
    if(!app||!app->editor||!on(app,"decal_mode"))return;
    finish_adjust(app);
    finish_drag(app);
    clear_decal_pointer(app);
}

bool handle_decal_adjustment(MoonFlightApp* app,const Ref<InputEvent>& event){
    if(app->page!="assembly"||!on(app,"decal_adjust"))return false;
    // Process before Godot hit testing: the OS mouse is captured at the
    // window centre, which might be outside the assembly control.
    Ref<InputEventMouseMotion> motion=event;
    if(motion.is_valid()){
        adjust_pointer(app,motion);
        return true;
    }
    Ref<InputEventMouseButton> mouse=event;
    if(mouse.is_valid()){
        if(mouse->get_button_index()==MOUSE_BUTTON_RIGHT&&!mouse->is_pressed()){
            finish_adjust(app);
            app->update_properties();
            return false; // let Control also release its pressed-button state
        }
        return true;
    }
    Ref<InputEventKey> key=event;
    if(key.is_valid()){
        if(key->is_pressed()&&!key->is_echo()&&
            (key->get_keycode()==KEY_ESCAPE||key->get_physical_keycode()==KEY_ESCAPE))
            decal_shortcut(app,"decal_cancel");
        return true;
    }
    return false;
}

bool decal_canvas_input(MoonFlightApp* app,MoonFlightCanvas* view,const Ref<InputEvent>& event){
    if(!on(app,"decal_mode"))return false;
    Ref<InputEventMouseMotion> motion=event;
    if(motion.is_valid()){
        if(idle_palette(app))return !app->pan_drag;
        if(on(app,"decal_adjust")){
            adjust_pointer(app,motion);
            return true;
        }
        app->set_meta("decal_pointer",motion->get_position());
        if(on(app,"decal_drag"))move_mark(app,world(app,view,motion->get_position()));
        return !app->pan_drag;
    }
    Ref<InputEventMouseButton> mouse=event;
    if(mouse.is_null())return false;
    const auto key=mouse->get_button_index();
    if(key!=MOUSE_BUTTON_LEFT&&key!=MOUSE_BUTTON_RIGHT)return on(app,"decal_adjust");
    view->accept_event();
    if(idle_palette(app))return true;
    auto at=mouse->get_position();
    if(key==MOUSE_BUTTON_RIGHT){
        if(mouse->is_pressed()&&!on(app,"decal_drag")&&!on(app,"decal_erase")){
            view->grab_focus();
            if(on(app,"decal_select")){
                const auto hit=pick_decal(*app->catalog,parts(app),world(app,view,at),cutaway(app));
                if(hit.decal>=0)choose(app,hit);
                if(selected(app).decal<0)return true;
            }
            begin_adjust(app,at);
            refresh_decal_widgets(app);
        }else if(!mouse->is_pressed()&&on(app,"decal_adjust")){
            finish_adjust(app);
            app->update_properties();
        }
        return true;
    }
    if(!mouse->is_pressed()){
        if(on(app,"decal_drag")){
            finish_drag(app);
            app->update_properties();
        }
        return true;
    }
    if(on(app,"decal_adjust"))return true;
    view->grab_focus();
    finish_drag(app);
    app->set_meta("decal_pointer",at);
    const auto p=world(app,view,at);
    if(on(app,"decal_erase")||on(app,"decal_select")){
        const auto hit=pick_decal(*app->catalog,parts(app),p,cutaway(app));
        if(on(app,"decal_erase"))remove_mark(app,hit);
        else if(hit.decal>=0){
            choose(app,hit);
            begin_drag(app,hit,p);
        }else reset_decal_selection(app);
    }else{
        const int host=pick_decal_host(*app->catalog,parts(app),p,cutaway(app));
        if(host<0)return true;
        auto d=stamp(app,parts(app)[host],p);
        if(!d.is_object())return true;
        const int index=add_decal(*app->editor,host,d);
        if(index<0){
            app->show_message(String::utf8("零件涂鸦已满或图案无效"));
            return true;
        }
        // A stamp is committed on click. Subsequent edits target the new mark.
        choose(app,{host,index});
        app->set_meta("decal_select",true);
        redraw(app);
    }
    app->update_properties();
    return true;
}

static void draw_decal_overlay(MoonFlightApp* app,MoonFlightCanvas* view,Vec2d origin){
    if(!on(app,"decal_mode")||idle_palette(app))return;
    const double scale=app->design_scale;
    const auto sel=selected(app);
    if(sel.decal>=0)outline(app,view,parts(app)[sel.part],entry(app,sel),origin,scale,Color(.47f,.89f,1,.94f));
    if(on(app,"decal_drag")||app->pan_drag||!app->has_meta("decal_pointer"))return;
    const Vector2 pointer=app->get_meta("decal_pointer");
    const auto p=world(app,view,pointer);
    if(on(app,"decal_erase")||on(app,"decal_select")){
        const auto hit=pick_decal(*app->catalog,parts(app),p,cutaway(app));
        if(hit.decal>=0&&(on(app,"decal_erase")||hit.decal!=sel.decal||hit.part!=sel.part))
            outline(app,view,parts(app)[hit.part],entry(app,hit),origin,scale,
                on(app,"decal_erase")?Color(1,.38f,.29f):Color(1,1,1,.66f));
        return;
    }
    const int host=pick_decal_host(*app->catalog,parts(app),p,cutaway(app));
    if(host>=0){
        const auto& part=parts(app)[host];
        auto mark=stamp(app,part,p);
        if(mark.is_object()&&draw_part_decal_preview(app,view,part,mark,origin,scale))return;
    }
    ghost(app,view,pointer);
}

void draw_decal_tools(MoonFlightApp* app,MoonFlightCanvas* view,Vec2d origin){
    draw_decal_overlay(app,view,origin);
    if(!on(app,"decal_adjust"))return;
    const Vector2 at=app->get_meta("decal_pointer");
    view->draw_arc(at,5.f,0.f,float(2*PI),24,Color(0,0,0,.75f),3.f,true);
    view->draw_arc(at,5.f,0.f,float(2*PI),24,Color(1,1,1,.95f),1.5f,true);
    view->draw_circle(at,1.4f,Color(1,1,1));
}
}
