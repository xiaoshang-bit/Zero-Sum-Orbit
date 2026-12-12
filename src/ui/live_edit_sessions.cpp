#include "live_edit_sessions.hpp"
#include "godot/app.hpp"
#include "core/editing.hpp"
#include "core/packages.hpp"
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <functional>
namespace godot {
void begin_live_model_edit(MoonFlightApp* app){
    if(!app||app->refreshing)return;
    try{if(app->page=="designer"&&app->designer)app->designer->begin_edit();
    else if(app->page=="assembly"&&app->editor)app->editor->begin_edit();}catch(const std::exception& e){app->show_message(String::utf8(e.what()));}
}
void end_live_model_edit(MoonFlightApp* app){
    if(!app)return;bool ended_designer=false;
    try{if(app->designer&&app->designer->editing()&&!bool(app->get_meta("designer_nodes_session",false))){app->designer->end_edit();ended_designer=true;}
    if(app->editor&&app->editor->editing())app->editor->end_edit();}catch(const std::exception& e){app->show_message(String::utf8(e.what()));}
    if(ended_designer&&app->screen&&app->page=="designer"&&app->designer){auto summary=app->designer->summary();
        std::function<void(Node*)> redraw=[&](Node* node){if(auto* canvas=Object::cast_to<MoonFlightCanvas>(node))canvas->queue_redraw();for(int i=0;i<node->get_child_count();++i)redraw(node->get_child(i));};redraw(app->screen);
        if(auto* undo=Object::cast_to<Button>(app->screen->find_child("Dev_undo",true,false)))undo->set_disabled(!moonflight::flag(summary,"canUndo"));
        if(auto* redo=Object::cast_to<Button>(app->screen->find_child("Dev_redo",true,false)))redo->set_disabled(!moonflight::flag(summary,"canRedo"));
    }
    bool rebuild=false;
    for(const char* key:{"assembly_rebuild_after_edit","designer_rebuild_after_edit"})
        if(bool(app->get_meta(key,false))){app->remove_meta(key);rebuild=true;}
    if(rebuild&&!app->refreshing)app->call_deferred("rebuild");
}
}
