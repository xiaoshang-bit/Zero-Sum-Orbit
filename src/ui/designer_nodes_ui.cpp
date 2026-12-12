#include "lunar_palette.hpp"
#include "ui/designer_nodes_ui.hpp"
#include "ui/designer_material_scope.hpp"
#include "ui/designer_labels.hpp"
#include <godot_cpp/classes/input.hpp>
#include <godot_cpp/classes/item_list.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/popup_panel.hpp>
#include <godot_cpp/classes/v_box_container.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <map>
#include <set>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
String ds(const std::string& s){return String::utf8(s.c_str());}
std::string ss(String s){return s.utf8().get_data();}
String meta(MoonFlightApp* app,const char* key,String fallback=String()){return app->get_meta(key,fallback);}
bool flag_meta(MoonFlightApp* app,const char* key){return bool(app->get_meta(key,false));}
Vector2 pan(MoonFlightApp* app){return app->get_meta("designer_graph_pan",Vector2(14,26));}
double scale(MoonFlightApp* app){return std::clamp(double(app->get_meta("designer_graph_scale",.5)),.2,1.5);}
std::string key_code(Key key){if(key>=KEY_A&&key<=KEY_Z)return "Key"+std::string(1,char(key));if(key>=KEY_0&&key<=KEY_9)return "Digit"+std::string(1,char(key));if(key>=KEY_F1&&key<=KEY_F12)return "F"+std::to_string(int(key)-int(KEY_F1)+1);switch(key){case KEY_SPACE:return "Space";case KEY_DELETE:return "Delete";case KEY_BACKSPACE:return "Backspace";case KEY_LEFT:return "ArrowLeft";case KEY_RIGHT:return "ArrowRight";case KEY_UP:return "ArrowUp";case KEY_DOWN:return "ArrowDown";default:return "";}}

Json* material(MoonFlightApp* app){auto id=ss(meta(app,"designer_material",ds(text(app->designer->project,"materialId"))));for(auto& m:app->designer->project["materials"])if(text(m,"id")==id)return &m;return nullptr;}
Json* node(MoonFlightApp* app,const std::string& id){auto* m=material(app);if(m)for(auto& n:(*m)["graph"]["nodes"])if(text(n,"id")==id)return &n;return nullptr;}
double height(const Json& n){const auto& defs=designer_display_node_types();return std::max(86.,double(defs.at(text(n,"type"))["inputs"].size())*24+53);}
Rect2 rect(const Json& n,MoonFlightApp* app){double s=scale(app);return {pan(app)+Vector2(float(number(n,"x")*s),float(number(n,"y")*s)),Vector2(float(190*s),float(height(n)*s))};}
Vector2 output(const Json& n,MoonFlightApp* app){return rect(n,app).position+Vector2(float(190*scale(app)),float(21*scale(app)));}
Vector2 input(const Json& n,int index,MoonFlightApp* app){return rect(n,app).position+Vector2(0,float((57+24*index)*scale(app)));}
struct State {
    std::string binding,active;
    std::set<std::string> selected,before_selected;
    std::string before_active;
    Json origins=Json::object(),clipboard=Json::object();
    Vector2 press,current;
    bool candidate=false,moving=false,modal=false,session=false,panning=false;
    bool box_armed=false,box_drag=false,box_additive=false,right_box_candidate=false;
};
std::map<uint64_t,State> states;
State& state(MoonFlightApp* app){auto& s=states[app->get_instance_id()];auto binding=designer_material_binding_scope(app)+"|"+ss(meta(app,"designer_material"));auto active=ss(meta(app,"designer_node"));if(s.binding!=binding){s.selected.clear();s.binding=binding;s.active=active;if(node(app,active))s.selected.insert(active);}else if(!s.moving&&!s.candidate&&active!=s.active){s.selected.clear();s.active=active;if(node(app,active))s.selected.insert(active);}for(auto i=s.selected.begin();i!=s.selected.end();)if(!node(app,*i))i=s.selected.erase(i);else ++i;return s;}
void selection_meta(MoonFlightApp* app,State& s,const std::string& active=""){if(!active.empty()&&s.selected.count(active))s.active=active;else if(!s.selected.count(s.active))s.active=s.selected.empty()?"":*s.selected.begin();s.binding=designer_material_binding_scope(app)+"|"+ss(meta(app,"designer_material"));app->set_meta("designer_node",ds(s.active));Json ids=Json::array();for(const auto& id:s.selected)ids.push_back(id);app->set_meta("designer_nodes_selection",ds(ids.dump()));}
void refresh(MoonFlightApp* app,bool dirty=true){if(dirty)app->set_meta("designer_pending_draft",true);app->set_meta("designer_selection_dirty",false);if(app->canvas)app->canvas->queue_redraw();if(!flag_meta(app,"designer_refresh_queued")){app->set_meta("designer_refresh_queued",true);app->call_deferred("rebuild");}}
std::string unique(MoonFlightApp* app,const Json& nodes,const char* prefix="n-copy-"){int serial=int(app->get_meta("designer_serial",0));for(;;){auto id=std::string(prefix)+std::to_string(++serial);bool found=false;for(const auto& n:nodes)found=found||text(n,"id")==id;if(!found){app->set_meta("designer_serial",serial);return id;}}}
void clear_pointer(MoonFlightApp* app,State& s){s.candidate=s.moving=s.modal=s.panning=s.box_armed=s.box_drag=s.right_box_candidate=false;s.origins=Json::object();for(const auto* key:{"designer_dragging","designer_drag_moved","designer_panning","designer_box_select","designer_nodes_session"})app->set_meta(key,false);app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);}
void start_move(MoonFlightApp* app,State& s,bool modal){if(s.selected.empty())throw std::runtime_error("请先选择要移动的节点");auto error=designer_material_edit_error(app);if(!error.empty())throw std::runtime_error(error);if(!s.session){s.before_selected=s.selected;s.before_active=s.active;app->set_meta("designer_drag_project",ds(app->designer->project.dump()));app->designer->begin_edit();s.session=true;}s.origins=Json::object();for(const auto& id:s.selected)if(auto* n=node(app,id))s.origins[id]={{"x",(*n)["x"]},{"y",(*n)["y"]}};s.moving=true;s.modal=modal;s.candidate=false;s.press=s.current;app->set_meta("designer_drag_start",s.press);app->set_meta("designer_dragging",true);app->set_meta("designer_nodes_session",true);}
void preview_move(MoonFlightApp* app,State& s){auto delta=(s.current-s.press)/float(scale(app));double low_x=-1e99,high_x=1e99,low_y=-1e99,high_y=1e99;for(const auto& item:s.origins.items()){low_x=std::max(low_x,-2000-number(item.value(),"x"));high_x=std::min(high_x,2000-number(item.value(),"x"));low_y=std::max(low_y,-2000-number(item.value(),"y"));high_y=std::min(high_y,2000-number(item.value(),"y"));}delta={float(std::clamp(double(delta.x),low_x,high_x)),float(std::clamp(double(delta.y),low_y,high_y))};for(const auto& item:s.origins.items())if(auto* n=node(app,item.key())){(*n)["x"]=number(item.value(),"x")+delta.x;(*n)["y"]=number(item.value(),"y")+delta.y;}app->set_meta("designer_drag_moved",delta.length()>.0001f);}
void finish_move(MoonFlightApp* app,State& s){if(!s.moving)return;Json changes=Json::array();for(const auto& item:s.origins.items())if(auto* n=node(app,item.key())){changes.push_back({{"id",item.key()},{"x",(*n)["x"]},{"y",(*n)["y"]}});(*n)["x"]=item.value()["x"];(*n)["y"]=item.value()["y"];}for(const auto& change:changes)designer_material_execute(app,"node_set",{{"id",change["id"]},{"values",{{"x",change["x"]},{"y",change["y"]}}}});app->designer->end_edit();s.session=false;clear_pointer(app,s);selection_meta(app,s);refresh(app);}
void fit(MoonFlightApp* app,bool only_selected){auto* m=material(app);if(!m||!app->canvas)return;auto& s=state(app);double left=1e99,top=1e99,right=-1e99,bottom=-1e99;for(const auto& n:(*m)["graph"]["nodes"]){if(only_selected&&!s.selected.count(text(n,"id")))continue;left=std::min(left,number(n,"x"));top=std::min(top,number(n,"y"));right=std::max(right,number(n,"x")+190);bottom=std::max(bottom,number(n,"y")+height(n));}if(left>right)return;auto size=app->canvas->get_size();double next=std::clamp(std::min((size.x-60)/std::max(1.,right-left),(size.y-60)/std::max(1.,bottom-top)),.2,1.5);app->set_meta("designer_graph_scale",next);app->set_meta("designer_graph_pan",size*.5-Vector2(float((left+right)*next/2),float((top+bottom)*next/2)));app->canvas->queue_redraw();}
void copy(MoonFlightApp* app,State& s){auto* m=material(app);if(!m)return;s.clipboard={{"nodes",Json::array()},{"links",Json::array()},{"assets",Json::object()}};std::set<std::string> ids;for(const auto& n:(*m)["graph"]["nodes"])if(s.selected.count(text(n,"id"))&&text(n,"type")!="output"){s.clipboard["nodes"].push_back(n);ids.insert(text(n,"id"));if(text(n,"type")=="image"){auto asset=text(n.value("params",Json::object()),"assetId");if(!asset.empty()&&(*m)["graph"].contains("assets")&&(*m)["graph"]["assets"].contains(asset))s.clipboard["assets"][asset]=(*m)["graph"]["assets"][asset];}}for(const auto& link:(*m)["graph"]["links"])if(ids.count(text(link,"from"))&&ids.count(text(link,"to")))s.clipboard["links"].push_back(link);if(ids.empty())throw std::runtime_error("请选择可复制的节点；材质输出节点保留为唯一输出");app->show_message(ds("已复制 "+std::to_string(ids.size())+" 个节点及内部连线"));}
void paste(MoonFlightApp* app,State& s,bool duplicate){auto before_selected=s.selected;auto before_active=s.active;if(duplicate)copy(app,s);if(!s.clipboard.contains("nodes")||s.clipboard["nodes"].empty())throw std::runtime_error("节点剪贴板为空，请先用 Ctrl+C 复制");auto* m=material(app);if(!m)return;auto graph=(*m)["graph"];if(graph["nodes"].size()+s.clipboard["nodes"].size()>64)throw std::runtime_error("节点总数不能超过 64，请先删除不用的节点");std::map<std::string,std::string> ids,assets;for(const auto& entry:s.clipboard["assets"].items()){auto id=entry.key();if(graph.contains("assets")&&graph["assets"].contains(id)&&graph["assets"][id]!=entry.value()){do{id="asset-copy-"+std::to_string(int(app->get_meta("designer_serial",0))+1);app->set_meta("designer_serial",int(app->get_meta("designer_serial",0))+1);}while(graph["assets"].contains(id));}graph["assets"][id]=entry.value();assets[entry.key()]=id;}
    s.selected.clear();for(const auto& source:s.clipboard["nodes"]){auto n=source;auto id=unique(app,graph["nodes"]);ids[text(n,"id")]=id;n["id"]=id;if(!duplicate){n["x"]=number(n,"x")+40;n["y"]=number(n,"y")+40;}if(text(n,"type")=="image"){auto asset=text(n["params"],"assetId");if(assets.count(asset))n["params"]["assetId"]=assets[asset];}graph["nodes"].push_back(n);s.selected.insert(id);}for(auto link:s.clipboard["links"]){link["from"]=ids.at(text(link,"from"));link["to"]=ids.at(text(link,"to"));graph["links"].push_back(link);}
    if(duplicate){s.before_selected=before_selected;s.before_active=before_active;app->set_meta("designer_drag_project",ds(app->designer->project.dump()));app->designer->begin_edit();s.session=true;}try{designer_material_execute(app,"set_graph",{{"graph",graph}});}catch(...){s.selected=before_selected;s.active=before_active;selection_meta(app,s);throw;}selection_meta(app,s);if(duplicate)start_move(app,s,true);else refresh(app);
}
void remove(MoonFlightApp* app,State& s,bool disconnect){auto* m=material(app);if(!m)return;auto graph=(*m)["graph"];std::set<std::string> targets;for(const auto& n:graph["nodes"])if(s.selected.count(text(n,"id"))&&(disconnect||text(n,"type")!="output"))targets.insert(text(n,"id"));if(targets.empty())throw std::runtime_error(disconnect?"请先选择节点":"材质输出节点不能删除，请选择其他节点");Json nodes=Json::array(),links=Json::array();for(const auto& n:graph["nodes"])if(disconnect||!targets.count(text(n,"id")))nodes.push_back(n);for(const auto& l:graph["links"])if(!targets.count(text(l,"to"))&&(disconnect||!targets.count(text(l,"from"))))links.push_back(l);graph["nodes"]=nodes;graph["links"]=links;if(!disconnect&&graph.contains("assets")){std::set<std::string> used;for(const auto& n:nodes)if(text(n,"type")=="image")used.insert(text(n.value("params",Json::object()),"assetId"));Json kept=Json::object();for(const auto& asset:graph["assets"].items())if(used.count(asset.key()))kept[asset.key()]=asset.value();if(kept.empty())graph.erase("assets");else graph["assets"]=std::move(kept);}designer_material_execute(app,"set_graph",{{"graph",graph}});if(!disconnect){for(const auto& id:targets)s.selected.erase(id);selection_meta(app,s);}refresh(app);}
void add(MoonFlightApp* app,const std::string& type,Vector2 position){const auto& defs=designer_insert_node_types();if(!defs.contains(type))throw std::runtime_error("未知节点类型");if(type=="output")throw std::runtime_error("已有材质输出节点，每个材质保留一个输出");auto* m=material(app);if(!m)return;auto at=(position-pan(app))/float(scale(app));auto id=unique(app,(*m)["graph"]["nodes"],"n-ui-");auto result=designer_material_execute(app,"node_add",{{"node",{{"id",id},{"type",type},{"x",at.x},{"y",at.y},{"params",defs[type]["params"]}}}});auto& s=state(app);s.selected={id};selection_meta(app,s,id);refresh(app);}
std::pair<std::string,std::string> hit_input(MoonFlightApp* app,Vector2 at){auto* m=material(app);if(!m)return {};const auto& defs=designer_display_node_types();for(auto it=(*m)["graph"]["nodes"].rbegin();it!=(*m)["graph"]["nodes"].rend();++it){int index=0;for(const auto& key:defs[text(*it,"type")]["inputs"])if(input(*it,index++,app).distance_to(at)<=10)return {text(*it,"id"),key.get<std::string>()};}return {};}
bool link_to(MoonFlightApp* app,Vector2 at){auto from=ss(meta(app,"designer_link_from"));if(from.empty())return false;auto target=hit_input(app,at);if(target.first.empty())return false;designer_material_execute(app,"node_link",{{"from",from},{"to",target.first},{"input",target.second}});app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);refresh(app);return true;}
void filter_search(String query,ItemList* list){list->clear();query=query.to_lower();const auto& defs=designer_insert_node_types();for(const auto& entry:defs.items()){if(entry.key()=="output")continue;auto caption=ds(designer_node_title(entry.key()));if(!query.is_empty()&&!caption.to_lower().contains(query)&&!ds(entry.key()).contains(query))continue;int index=list->add_item(caption);list->set_item_metadata(index,ds(entry.key()));}if(list->get_item_count())list->select(0);}
void search_choose(int index,ItemList* list,PopupPanel* popup,MoonFlightApp* app,Vector2 position){if(index<0||index>=list->get_item_count())return;auto type=ss(list->get_item_metadata(index));popup->hide();try{add(app,type,position);}catch(const std::exception& e){app->show_message(ds(e.what()));}}
void search_enter(String,ItemList* list,PopupPanel* popup,MoonFlightApp* app,Vector2 position){auto selected=list->get_selected_items();if(!selected.is_empty())search_choose(selected[0],list,popup,app,position);}
void free_popup(PopupPanel* popup){if(popup)popup->queue_free();}
void search(MoonFlightApp* app,Vector2 position){auto error=designer_material_edit_error(app);if(!error.empty())throw std::runtime_error(error);auto* popup=memnew(PopupPanel);popup->set_name("DevNodeSearchPopup");app->add_child(popup);auto* col=memnew(VBoxContainer);popup->add_child(col);col->set_custom_minimum_size({270,320});auto* line=memnew(LineEdit);col->add_child(line);line->set_name("DevNodeSearchText");line->set_placeholder(ds("搜索节点名称…"));auto* list=memnew(ItemList);col->add_child(list);list->set_name("DevNodeSearchResults");list->set_custom_minimum_size({270,280});list->set_v_size_flags(Control::SIZE_EXPAND_FILL);filter_search(String(),list);line->connect("text_changed",callable_mp_static(&filter_search).bind(list));line->connect("text_submitted",callable_mp_static(&search_enter).bind(list,popup,app,position));list->connect("item_activated",callable_mp_static(&search_choose).bind(list,popup,app,position));popup->connect("popup_hide",callable_mp_static(&free_popup).bind(popup));Vector2 global=app->canvas?app->canvas->get_global_position()+position:app->get_global_mouse_position();popup->popup(Rect2i(Vector2i(global),Vector2i(286,340)));line->grab_focus();}
}

bool designer_nodes_selected(MoonFlightApp* app,const std::string& id){return app&&app->designer&&state(app).selected.count(id);}
std::set<std::string> designer_nodes_selection(MoonFlightApp* app){return app&&app->designer?state(app).selected:std::set<std::string>();}
void designer_nodes_cancel(MoonFlightApp* app){if(!app)return;auto found=states.find(app->get_instance_id());if(found==states.end())return;auto& s=found->second;bool owns=s.session||s.moving||s.candidate||s.panning||s.box_armed||s.box_drag||s.right_box_candidate||(!meta(app,"designer_link_from").is_empty()&&meta(app,"designer_tab")=="nodes");if(!owns)return;if(s.session&&app->designer&&app->designer->editing()){app->designer->end_edit(true);designer_sync_material_selection(app);s.selected=s.before_selected;s.active=s.before_active;selection_meta(app,s);}s.session=false;clear_pointer(app,s);}
bool designer_nodes_command(MoonFlightApp* app,const std::string& command){if(!app||!app->designer)return false;bool known=command=="node_add"||command=="node_remove"||command=="node_disconnect"||command=="duplicate"||command=="node_duplicate"||command=="node_copy"||command=="node_paste"||command=="fit"||command=="node_fit_selected"||command=="node_search"||command=="node_move"||command=="node_box_select";if(!known)return false;try{auto& s=state(app);if(command=="fit")fit(app,false);else if(command=="node_fit_selected")fit(app,true);else if(command=="node_copy")copy(app,s);else if(command=="node_paste")paste(app,s,false);else if(command=="duplicate"||command=="node_duplicate")paste(app,s,true);else if(command=="node_remove")remove(app,s,false);else if(command=="node_disconnect")remove(app,s,true);else if(command=="node_add")add(app,ss(meta(app,"designer_new_node_type",String("noise"))),s.current);else if(command=="node_search")search(app,s.current);else if(command=="node_move")start_move(app,s,true);else if(command=="node_box_select"){s.box_armed=true;s.box_drag=false;app->set_meta("designer_box_select",true);}if(app->canvas)app->canvas->queue_redraw();}catch(const std::exception& e){designer_nodes_cancel(app);app->show_message(ds(e.what()));refresh(app,false);}return true;}

bool nodes_input_impl(MoonFlightApp* app,MoonFlightCanvas* view,const Ref<InputEvent>& event){if(!app||!app->designer||!view)return false;try{auto& s=state(app);Ref<InputEventKey> key=event;if(key.is_valid()){
        if(!key->is_pressed()||key->is_echo())return true;auto code=key->get_physical_keycode();if(code==KEY_NONE)code=key->get_keycode();bool ctrl=key->is_ctrl_pressed()||key->is_meta_pressed(),alt=key->is_alt_pressed(),shift=key->is_shift_pressed();
        if(!meta(app,"designer_shortcut_capture").is_empty())return false;
        if(code==KEY_ESCAPE){designer_nodes_cancel(app);view->queue_redraw();refresh(app,false);return true;}
        std::string action;auto shortcuts=app->designer->project.value("shortcuts",default_shortcuts());auto physical=key_code(code);if(!physical.empty()){auto binding=shortcut_key(physical,ctrl,alt,shift);for(const auto& entry:shortcuts.items())if(entry.value()==binding){action=entry.key();break;}}
        // Shared project bindings retain their configured keys. Geometry tools
        // never fall through to the shape editor while the graph has focus.
        if(action=="save"||action=="export"||action=="undo"||action=="redo"){if(s.moving||s.session)designer_nodes_cancel(app);return false;}
        if(s.box_armed||s.right_box_candidate)return true;
        if(s.moving){if(code==KEY_ENTER||code==KEY_KP_ENTER)finish_move(app,s);return true;}
        if(action=="duplicate")designer_nodes_command(app,"node_duplicate");
        else if(action=="remove")designer_nodes_command(app,"node_remove");
        else if(action=="fit")fit(app,true);
        else if(ctrl&&!alt&&code==KEY_A){s.selected.clear();if(auto* m=material(app))for(const auto& n:(*m)["graph"]["nodes"])s.selected.insert(text(n,"id"));selection_meta(app,s);refresh(app,false);}
        else if(ctrl&&!alt&&code==KEY_C)designer_nodes_command(app,"node_copy");
        else if(ctrl&&!alt&&code==KEY_V)designer_nodes_command(app,"node_paste");
        else if(!ctrl&&!alt&&shift&&code==KEY_D)designer_nodes_command(app,"node_duplicate");
        else if(!ctrl&&!alt&&shift&&code==KEY_A)designer_nodes_command(app,"node_search");
        else if(!ctrl&&!alt&&(code==KEY_DELETE||code==KEY_BACKSPACE))designer_nodes_command(app,"node_remove");
        else if(!ctrl&&!alt&&!shift&&code==KEY_G)designer_nodes_command(app,"node_move");
        else if(!ctrl&&!alt&&!shift&&code==KEY_B)designer_nodes_command(app,"node_box_select");
        else if(!ctrl&&!alt&&code==KEY_HOME)fit(app,false);
        else if(!ctrl&&!alt&&(code==KEY_F||code==KEY_KP_PERIOD))fit(app,true);
        else if(action=="group"||action=="ungroup")app->show_message(ds("节点画布不修改外形组合；请用 Shift 多选或 B 框选节点后移动"));
        view->queue_redraw();return true;
    }
    Ref<InputEventMouseButton> button=event;if(button.is_valid()){
        s.current=button->get_position();app->set_meta("designer_pointer",s.current);auto index=button->get_button_index();bool pressed=button->is_pressed();
        if(index==MOUSE_BUTTON_WHEEL_UP||index==MOUSE_BUTTON_WHEEL_DOWN){if(pressed&&!s.moving&&!s.box_armed&&!s.right_box_candidate){double old=scale(app),next=std::clamp(old*(index==MOUSE_BUTTON_WHEEL_UP?1.12:1/1.12),.2,1.5);app->set_meta("designer_graph_pan",s.current-(s.current-pan(app))*float(next/old));app->set_meta("designer_graph_scale",next);view->queue_redraw();}return true;}
        if(index==MOUSE_BUTTON_MIDDLE){if(s.right_box_candidate||s.box_armed)return true;s.panning=pressed;app->set_meta("designer_panning",pressed);view->grab_focus();return true;}
        if(index==MOUSE_BUTTON_RIGHT){
            if(pressed){
                if(s.moving||s.session||s.box_armed){designer_nodes_cancel(app);refresh(app,false);}
                else{s.right_box_candidate=true;s.box_drag=false;s.press=s.current;s.box_additive=button->is_shift_pressed()||button->is_ctrl_pressed();s.candidate=s.panning=false;app->set_meta("designer_dragging",false);app->set_meta("designer_panning",false);app->set_meta("designer_box_select",true);app->set_meta("designer_drag_start",s.press);view->grab_focus();}
            }else if(s.right_box_candidate){
                // Defer a socket click until release: a right drag beginning on
                // an input must select nodes without deleting its connection.
                bool dragged=s.box_drag||s.current.distance_to(s.press)>=4;
                s.right_box_candidate=s.box_armed=s.box_drag=false;app->set_meta("designer_box_select",false);
                if(dragged){Rect2 box(s.press,s.current-s.press);box=box.abs();if(!s.box_additive&&!button->is_shift_pressed()&&!button->is_ctrl_pressed())s.selected.clear();if(auto* m=material(app))for(const auto& n:(*m)["graph"]["nodes"])if(box.intersects(rect(n,app)))s.selected.insert(text(n,"id"));app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);selection_meta(app,s);refresh(app,false);}
                else{auto target=hit_input(app,s.press);if(!target.first.empty()){designer_material_execute(app,"node_unlink",{{"to",target.first},{"input",target.second}});refresh(app);}else{app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);}}
            }
            view->queue_redraw();return true;
        }
        if(index!=MOUSE_BUTTON_LEFT||s.right_box_candidate)return true;view->grab_focus();
        if(s.moving&&s.modal){if(pressed)finish_move(app,s);return true;}
        if(s.box_armed){if(pressed){s.box_drag=true;s.press=s.current;s.box_additive=button->is_shift_pressed()||button->is_ctrl_pressed();}else if(s.box_drag){Rect2 box(s.press,s.current-s.press);box=box.abs();if(!s.box_additive)s.selected.clear();if(auto* m=material(app))for(const auto& n:(*m)["graph"]["nodes"])if(box.intersects(rect(n,app)))s.selected.insert(text(n,"id"));s.box_armed=s.box_drag=false;app->set_meta("designer_box_select",false);selection_meta(app,s);refresh(app,false);}view->queue_redraw();return true;}
        if(pressed&&Input::get_singleton()->is_key_pressed(KEY_SPACE)){s.panning=true;s.candidate=false;app->set_meta("designer_panning",true);app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);return true;}
        if(pressed){if(link_to(app,s.current))return true;app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);auto* m=material(app);if(!m)return true;const auto& defs=designer_display_node_types();for(auto it=(*m)["graph"]["nodes"].rbegin();it!=(*m)["graph"]["nodes"].rend();++it){if(defs[text(*it,"type")]["output"].is_string()&&output(*it,app).distance_to(s.current)<10){app->set_meta("designer_link_from",ds(text(*it,"id")));app->set_meta("designer_drag_start",s.current);s.press=s.current;return true;}if(rect(*it,app).has_point(s.current)){auto id=text(*it,"id");if(button->is_shift_pressed()){if(s.selected.count(id))s.selected.erase(id);else s.selected.insert(id);}else if(!s.selected.count(id))s.selected={id};selection_meta(app,s,id);s.candidate=s.selected.count(id);app->set_meta("designer_dragging",s.candidate);s.press=s.current;app->set_meta("designer_selection_dirty",true);view->queue_redraw();return true;}}if(!button->is_shift_pressed())s.selected.clear();selection_meta(app,s);s.panning=true;app->set_meta("designer_panning",true);app->set_meta("designer_selection_dirty",true);view->queue_redraw();return true;
        }
        if(s.moving){finish_move(app,s);return true;}s.candidate=false;s.panning=false;app->set_meta("designer_dragging",false);app->set_meta("designer_panning",false);if(link_to(app,s.current))return true;if(flag_meta(app,"designer_link_dragged")){app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);}if(flag_meta(app,"designer_selection_dirty"))refresh(app,false);view->queue_redraw();return true;
    }
    Ref<InputEventMouseMotion> motion=event;if(motion.is_valid()){
        s.current=motion->get_position();app->set_meta("designer_pointer",s.current);
        const auto buttons=motion->get_button_mask();bool left=buttons.has_flag(MOUSE_BUTTON_MASK_LEFT),middle=buttons.has_flag(MOUSE_BUTTON_MASK_MIDDLE),right=buttons.has_flag(MOUSE_BUTTON_MASK_RIGHT);
        // Native hover/coalesced events can arrive after a lost or delayed
        // release. Only an actual held button may turn a click into a drag.
        // Modal G / Shift+D intentionally follow an unpressed pointer.
        if(s.candidate&&!left){s.candidate=false;app->set_meta("designer_dragging",false);if(flag_meta(app,"designer_selection_dirty"))refresh(app,false);view->queue_redraw();return true;}
        if(s.moving&&!s.modal&&!left){designer_nodes_cancel(app);refresh(app,false);view->queue_redraw();return true;}
        if(s.right_box_candidate&&!right){designer_nodes_cancel(app);view->queue_redraw();return true;}
        if(s.box_drag&&!s.right_box_candidate&&!left){designer_nodes_cancel(app);view->queue_redraw();return true;}
        if(s.panning&&!left&&!middle){s.panning=false;app->set_meta("designer_panning",false);if(flag_meta(app,"designer_selection_dirty"))refresh(app,false);view->queue_redraw();return true;}
        if(s.right_box_candidate){if(s.current.distance_to(s.press)>=4){s.box_armed=s.box_drag=true;app->set_meta("designer_link_from",String());app->set_meta("designer_link_dragged",false);}}
        else if(s.panning)app->set_meta("designer_graph_pan",pan(app)+motion->get_relative());
        else if(s.moving)preview_move(app,s);
        else if(s.candidate&&left&&s.current.distance_to(s.press)>=4){auto press=s.press;start_move(app,s,false);s.press=press;preview_move(app,s);}
        if(!meta(app,"designer_link_from").is_empty()&&s.current.distance_to(s.press)>=4)app->set_meta("designer_link_dragged",true);
        view->queue_redraw();return true;
    }
    return true;
}catch(const std::exception& e){designer_nodes_cancel(app);refresh(app,false);app->show_message(ds(e.what()));return true;}}

bool designer_nodes_input(MoonFlightApp* app,MoonFlightCanvas* view,const Ref<InputEvent>& event){bool consumed=nodes_input_impl(app,view,event);if(consumed&&view)view->accept_event();return consumed;}

void designer_nodes_overlay(MoonFlightApp* app,MoonFlightCanvas* view){if(!app||!view)return;auto& s=state(app);if(s.box_drag){Rect2 box(s.press,s.current-s.press);box=box.abs();view->draw_rect(box,Color(.90,.88,.83,.13));view->draw_rect(box,Color(.90,.88,.83,.9),false,1);}else if(s.box_armed){auto size=view->get_size();view->draw_line({s.current.x,0},{s.current.x,size.y},Color(.90,.88,.83,.65));view->draw_line({0,s.current.y},{size.x,s.current.y},Color(.90,.88,.83,.65));}if(s.moving&&app->ui_font.is_valid())view->draw_string(app->ui_font,{12,22},ds("移动节点 · 左键 / Enter 确认 · 右键 / Esc 取消"),HORIZONTAL_ALIGNMENT_LEFT,-1,12,Color::html(lunar_palette::cream));}
}
