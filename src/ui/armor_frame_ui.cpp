#include "lunar_palette.hpp"
#include "armor_frame_ui.hpp"
#include "core/armor_frame.hpp"
#include "core/assembly_placement.hpp"
#include "frame_visual_geometry.hpp"
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/text_server.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& s){return String::utf8(s.c_str());}
std::string raw(const String& s){return s.utf8().get_data();}
const Json* selected(MoonFlightApp& a){if(!a.editor||a.editor->selection.size()!=1)return nullptr;for(const auto& p:a.editor->blueprint["parts"])if(text(p,"id")==a.editor->selection[0].get<std::string>())return &p;return nullptr;}
int node_index(MoonFlightApp& a,const Json& p){if(raw(String(a.get_meta("frame_control_part",String())))!=text(p,"id")){a.set_meta("frame_control_part",u(text(p,"id")));a.set_meta("frame_control_node",0);a.set_meta("frame_node_selected",false);}return std::clamp(int(a.get_meta("frame_control_node",0)),0,int(p.at("frameNodes").size())-1);}
Vec2d world(MoonFlightApp& a,MoonFlightCanvas* v,Vector2 point){auto origin=v->get_size()*.5+Vector2(float(a.design_pan.x),float(a.design_pan.y));return {(point.x-origin.x)/a.design_scale,-(point.y-origin.y)/a.design_scale};}
Vector2 screen(MoonFlightApp& a,MoonFlightCanvas* v,const Json& p,Vec2d point){if(flag(p,"mirrored"))point.y=-point.y;point=rotate(point,number(p,"angle"))+Vec2d{number(p,"x"),number(p,"y")};return v->get_size()*.5+Vector2(float(a.design_pan.x+point.x*a.design_scale),float(a.design_pan.y-point.y*a.design_scale));}
Vector2 plus_at(MoonFlightApp& a,MoonFlightCanvas* v,const Json& p,int side){const auto& n=side<0?p.at("frameNodes").front():p.at("frameNodes").back();return screen(a,v,p,{number(n,"x")+side*24/std::max(.05,a.design_scale),0});}
int picked_node(MoonFlightApp& a,MoonFlightCanvas* v,const Json& p,Vector2 at){int chosen=-1;float best=11;for(size_t i=0;i<p.at("frameNodes").size();++i)for(double side:{-1.,1.}){const auto& n=p.at("frameNodes")[i];float d=screen(a,v,p,{number(n,"x"),side*number(n,"r")}).distance_to(at);if(d<best){best=d;chosen=int(i);}}return chosen;}
}
void build_armor_frame_controls(MoonFlightApp& a,Control* parent,const Json& p){
    if(!is_armor_frame(p))return;
    a.label(parent,u("框架类型"),12);auto* type=a.option(parent,"assembly_frame_style");type->set_name("AssemblyFrameStyle");type->add_item(u("普通 · 环肋纵梁（B）"));type->add_item(u("高强度 · 交叉斜撑（C）"));type->select(frame_visual_style(p)=="diagonal-brace"?1:0);type->set_tooltip_text(u("交叉斜撑增加结构质量、成本与承载强度；装甲层仍独立设置。"));
    auto* note=a.label(parent,u(armor_frame_anchor(*a.catalog,p,a.editor->blueprint["parts"]).empty()?"将框架拖到绿色标记的圆柱零件上贴合，之后可编辑画布端点。":"拖动端点调长、调宽，拖动＋延伸。新末端收至梁宽以内会自动合尖，装甲随之闭合。Delete 删除选中的新外端；选中基础点则删除整个框架。中间点不可删除。"),11);note->set_name("AssemblyFrameCanvasHint");note->set_autowrap_mode(TextServer::AUTOWRAP_WORD_SMART);
}
void armor_frame_clear_node_selection(MoonFlightApp& a){a.set_meta("frame_node_selected",false);}
bool armor_frame_delete_selection(MoonFlightApp& a){
    const auto* p=selected(a);if(!p||!is_armor_frame(*p)||!bool(a.get_meta("frame_node_selected",false))||raw(String(a.get_meta("frame_control_part",String())))!=text(*p,"id"))return false;
    int index=int(a.get_meta("frame_control_node",-1));const auto nodes=p->value("frameNodes",Json::array());
    if(index<0||index>=int(nodes.size())){armor_frame_clear_node_selection(a);return false;}
    if(flag(nodes[size_t(index)],"base")){armor_frame_clear_node_selection(a);a.editor->delete_selected();return true;}
    if(index!=0&&index!=int(nodes.size())-1){a.show_message(u("中间端点连接两侧框架，不能单独删除。请选择最外端的新端点。"));return true;}
    a.editor->frame_command("remove",{{"side",index==0?-1:1}});armor_frame_clear_node_selection(a);return true;
}
bool armor_frame_action(MoonFlightApp&,const String& command){if(raw(command).rfind("assembly_frame_",0)!=0)return false;throw std::invalid_argument("请从零件栏拖出框架，并直接操作画布端点。");}
bool armor_frame_numeric(MoonFlightApp&,double,const String& field){return raw(field).rfind("assembly_frame_",0)==0;}
bool armor_frame_option(MoonFlightApp& a,int64_t index,const String& field){if(field=="assembly_frame_style"){if(index<0||index>1)return true;const auto* p=selected(a);if(!p||!is_armor_frame(*p))return true;const char* style=index==1?"diagonal-brace":"ring-longeron";if(frame_visual_style(*p)!=style){a.editor->frame_command("style",{{"style",style}});a.call_deferred("rebuild");if(a.canvas)a.canvas->queue_redraw();}return true;}return raw(field).rfind("assembly_frame_",0)==0;}
bool armor_frame_canvas_input(MoonFlightApp& a,MoonFlightCanvas* view,const Ref<InputEvent>& event){
    const auto* p=selected(a);if(!p||!is_armor_frame(*p)||flag(*p,"cppFrameSection"))return false;
    Ref<InputEventMouseButton> button=event;Ref<InputEventMouseMotion> motion=event;
    if(armor_frame_anchor(*a.catalog,*p,a.editor->blueprint["parts"]).empty())return false;
    if(button.is_valid()&&button->is_pressed()&&button->get_button_index()==MOUSE_BUTTON_RIGHT){int picked=picked_node(a,view,*p,button->get_position());if(picked<0)return false;if(flag(p->at("frameNodes")[size_t(picked)],"base")||(picked!=0&&picked!=int(p->at("frameNodes").size())-1)){a.show_message(u("只能删除两端新挤出的端点；基础点与中间点保留。"));view->accept_event();return true;}a.editor->frame_command("remove",{{"side",picked==0?-1:1}});a.call_deferred("rebuild");view->queue_redraw();view->accept_event();return true;}
    if(button.is_valid()&&button->get_button_index()==MOUSE_BUTTON_LEFT){
        if(button->is_pressed()){
            int picked=picked_node(a,view,*p,button->get_position()),extrude=0;for(int side:{-1,1})if(plus_at(a,view,*p,side).distance_to(button->get_position())<12)extrude=side;
            if(picked<0&&!extrude){armor_frame_clear_node_selection(a);return false;}
            if(!extrude&&flag(p->at("frameNodes")[size_t(picked)],"base")){a.set_meta("frame_control_part",u(text(*p,"id")));a.set_meta("frame_control_node",picked);a.set_meta("frame_node_selected",true);a.show_message(u("已选中基础点。Delete 删除整个框架；拖动外侧＋延伸。"));view->grab_focus();view->queue_redraw();view->accept_event();return true;}
            a.editor->begin_edit();
            if(extrude){const auto& end=extrude<0?p->at("frameNodes").front():p->at("frameNodes").back();a.editor->frame_command("extrude",{{"side",extrude},{"lengthM",std::max(.05,24/std::max(.05,a.design_scale))},{"diameterM",number(end,"r")*2}});picked=extrude<0?0:int(selected(a)->at("frameNodes").size())-1;}
            a.set_meta("frame_control_part",u(text(*selected(a),"id")));a.set_meta("frame_control_node",picked);a.set_meta("frame_node_selected",true);a.set_meta("frame_node_drag",true);view->grab_focus();
        }else{if(!bool(a.get_meta("frame_node_drag",false)))return false;a.set_meta("frame_node_drag",false);a.editor->end_edit();a.call_deferred("rebuild");}
        view->queue_redraw();view->accept_event();return true;
    }
    if(motion.is_valid()&&bool(a.get_meta("frame_node_drag",false))){
        if(!(motion->get_button_mask()&MOUSE_BUTTON_MASK_LEFT)){a.set_meta("frame_node_drag",false);a.editor->end_edit(true);view->queue_redraw();a.call_deferred("rebuild");return true;}
        auto at=rotate(world(a,view,motion->get_position())-Vec2d{number(*p,"x"),number(*p,"y")},-number(*p,"angle"));int index=node_index(a,*p);const auto& nodes=p->at("frameNodes");double lo=index>0?number(nodes[size_t(index)-1],"x")+.002:-250,hi=index+1<int(nodes.size())?number(nodes[size_t(index)+1],"x")-.002:250;
        a.editor->frame_command("drag",{{"index",index},{"xM",std::clamp(at.x,lo,hi)},{"diameterM",std::clamp(std::abs(at.y)*2,0.,100.)}});view->queue_redraw();view->accept_event();return true;
    }return false;
}
void draw_armor_frame_handles(MoonFlightApp& a,MoonFlightCanvas* view){
    const auto* p=selected(a);bool palette=a.assembly_palette_type=="armor-frame",moving=p&&is_armor_frame(*p)&&a.dragging;
    if(palette||moving){auto point=world(a,view,a.assembly_palette_pointer-view->get_global_position());std::string hovered=palette?armor_frame_drop_host(*a.catalog,a.editor->blueprint["parts"],point):std::string();a.set_meta("assembly_frame_drop_host",u(hovered));for(const auto& host:a.editor->blueprint["parts"])if(armor_frame_host_eligible(*a.catalog,host)){const auto& d=a.catalog->definition(host);double w=number(d,"width")/2,h=number(d,"height")/2;PackedVector2Array ring;for(Vec2d q:std::vector<Vec2d>{{-w,-h},{w,-h},{w,h},{-w,h},{-w,-h}})ring.push_back(screen(a,view,host,q));Color green=text(host,"id")==hovered?Color(.35,1,.45):Color(.18,.76,.36);view->draw_polyline(ring,green,text(host,"id")==hovered?3:2,true);}}
    if(!p||!is_armor_frame(*p)||flag(*p,"cppFrameSection"))return;
    bool fitted=!armor_frame_anchor(*a.catalog,*p,a.editor->blueprint["parts"]).empty();if(!fitted)return;
    int chosen=node_index(a,*p);bool explicit_selection=bool(a.get_meta("frame_node_selected",false));const auto& nodes=p->at("frameNodes");for(size_t i=0;i<nodes.size();++i)for(double side:{-1.,1.}){auto at=screen(a,view,*p,{number(nodes[i],"x"),side*number(nodes[i],"r")});Color color=explicit_selection&&int(i)==chosen?Color::html(lunar_palette::bone):flag(nodes[i],"base")?Color::html(lunar_palette::text_bright):Color::html(lunar_palette::muted);if(lunar_palette::second_sun())color=explicit_selection&&int(i)==chosen?Color::html("#ff8b71"):flag(nodes[i],"base")?Color::html("#fffcf1"):Color::html("#83c5d5");view->draw_circle(at,5,color);view->draw_circle(at,6,Color::html(lunar_palette::second_sun()?"#0b3041":lunar_palette::background),false,1.25,true);}
    if(nodes.size()<64)for(int side:{-1,1}){auto at=plus_at(a,view,*p,side);view->draw_circle(at,9,Color(.12,.3,.2));view->draw_circle(at,9,Color(.35,.92,.55),false,1.5,true);view->draw_line(at-Vector2(4,0),at+Vector2(4,0),Color(.65,1,.7),1.5,true);view->draw_line(at-Vector2(0,4),at+Vector2(0,4),Color(.65,1,.7),1.5,true);}
}
}
