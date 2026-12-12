#include "live_inputs.hpp"
#include <godot_cpp/classes/control.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/node.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/core/object.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <godot_cpp/variant/dictionary.hpp>
#include <godot_cpp/variant/typed_array.hpp>
#include <cmath>
#include <cstdlib>
#include <cerrno>
#include <string>

namespace godot {
namespace {
thread_local int dispatch_depth=0;
thread_local Control* dispatch_source=nullptr;
struct Dispatch {Control* previous;explicit Dispatch(Control* c):previous(dispatch_source){++dispatch_depth;dispatch_source=c;}~Dispatch(){--dispatch_depth;dispatch_source=previous;}};
constexpr const char* active="live_input_session";
constexpr const char* guarded="live_input_guard";
Callable callback(Control* c,const char* key){return c->get_meta(key,Callable());}
void call0(Control* c,const char* key){auto cb=callback(c,key);if(cb.is_valid()){Dispatch dispatch(c);cb.call();}}
void begin_session(Control* c){if(!bool(c->get_meta(active,false))){c->set_meta(active,true);call0(c,"live_input_begin");}}
void end_session(Control* c){if(bool(c->get_meta(active,false))){c->set_meta(active,false);call0(c,"live_input_end");}}

// A complete decimal/scientific literal only. Expression parsing during typing
// makes prefixes such as '-', '.', '1e' unexpectedly evaluate or get clamped.
bool literal(String text,double& value){
    text=text.strip_edges().replace(",",".");auto utf=text.utf8();std::string s=utf.get_data();if(s.empty())return false;
    size_t i=0;if(s[i]=='+'||s[i]=='-')++i;bool digit=false;
    while(i<s.size()&&s[i]>='0'&&s[i]<='9'){digit=true;++i;}
    if(i<s.size()&&s[i]=='.'){++i;while(i<s.size()&&s[i]>='0'&&s[i]<='9'){digit=true;++i;}}
    if(!digit)return false;
    if(i<s.size()&&(s[i]=='e'||s[i]=='E')){++i;if(i<s.size()&&(s[i]=='+'||s[i]=='-'))++i;size_t start=i;while(i<s.size()&&s[i]>='0'&&s[i]<='9')++i;if(i==start)return false;}
    if(i!=s.size())return false;char* end=nullptr;errno=0;value=std::strtod(s.c_str(),&end);return end==s.c_str()+s.size()&&errno!=ERANGE&&std::isfinite(value);
}
void spin_value(double value,SpinBox* box){
    if(!box||!std::isfinite(value))return;box->set_meta("live_input_last_value",value);
    auto cb=callback(box,"live_input_changed");if(cb.is_valid()){Dispatch dispatch(box);cb.call(value);}
}
void spin_text(String value,SpinBox* box){
    if(!box||!box->is_editable()||bool(box->get_meta(guarded,false)))return;auto* line=box->get_line_edit();if(!line||line->has_ime_text())return;
    if(line->has_focus())begin_session(box);double parsed=0;if(!literal(value,parsed)||(!box->is_lesser_allowed()&&parsed<box->get_min())||(!box->is_greater_allowed()&&parsed>box->get_max()))return;
    // apply() updates the engine's private display cache, preventing the next
    // draw from replacing raw prefixes/caret with a formatted Range value.
    const bool selected=line->has_selection();const int caret=line->get_caret_column(),from=selected?line->get_selection_from_column():0,to=selected?line->get_selection_to_column():0;box->set_meta(guarded,true);
    line->set_text(String::num(parsed,14));box->apply();line->set_text(value);line->set_caret_column(caret);if(selected)line->select(from,to);box->set_meta(guarded,false);
}
void spin_begin(SpinBox* box){if(box&&box->is_editable()){begin_session(box);box->set_meta(guarded,true);box->get_line_edit()->set_text(String::num(box->get_value(),14));box->set_meta(guarded,false);}}
void spin_finish(SpinBox* box){
    if(!box||!bool(box->get_meta(active,false)))return;auto* line=box->get_line_edit();if(!line)return;
    if(!line->has_ime_text())spin_text(line->get_text(),box);
    box->set_meta(guarded,true);line->set_text(String::num(box->get_value(),14));box->apply();box->set_meta(guarded,false);end_session(box);
}
void spin_submit(String,SpinBox* box){spin_finish(box);}
void text_changed(String value,LineEdit* line){
    if(!line||!line->is_editable()||bool(line->get_meta(guarded,false))||line->has_ime_text())return;
    if(line->has_focus())begin_session(line);if(value==String(line->get_meta("live_input_last_text",line->get_text())))return;
    line->set_meta("live_input_last_text",value);auto cb=callback(line,"live_input_changed");if(cb.is_valid()){Dispatch dispatch(line);cb.call(value);}
}
void text_begin(LineEdit* line){if(line&&line->is_editable())begin_session(line);}
void text_finish(LineEdit* line){if(!line||!bool(line->get_meta(active,false)))return;if(!line->has_ime_text())text_changed(line->get_text(),line);end_session(line);}
void text_submit(String,LineEdit* line){if(line)text_changed(line->get_text(),line);text_finish(line);}
void configure(Control* c,const Callable& changed,const Callable& begin,const Callable& end){c->set_meta("live_input_changed",changed);c->set_meta("live_input_begin",begin);c->set_meta("live_input_end",end);c->set_meta(active,false);c->set_meta(guarded,false);}

void disconnect_native_edit_handlers(LineEdit* line,SpinBox* box){
    // Replace only this SpinBox's own deferred expression/clamping callbacks;
    // preserve independent GUI listeners and normal arrows/wheel handling.
    for(const char* signal:{"text_submitted","editing_toggled"}){
        auto connections=line->get_signal_connection_list(signal);
        for(int i=0;i<connections.size();++i){Dictionary connection=connections[i];Callable cb=connection["callable"];if(cb.get_object_id()==int64_t(box->get_instance_id()))line->disconnect(signal,cb);}
    }
}
}
bool live_input_dispatching(){return dispatch_depth>0;}
Control* live_input_source(){return dispatch_source;}
bool live_input_editing(Control* c){return c&&bool(c->get_meta(active,false));}
void wire_live_spin(SpinBox* box,const Callable& changed,const Callable& begin,const Callable& end){
    if(!box)return;configure(box,changed,begin,end);box->set_meta("live_input_kind",String("spin"));box->set_meta("live_input_last_value",box->get_value());box->set_update_on_text_changed(false);auto* line=box->get_line_edit();disconnect_native_edit_handlers(line,box);line->set_keep_editing_on_text_submit(true);
    box->connect("value_changed",callable_mp_static(&spin_value).bind(box));line->connect("text_changed",callable_mp_static(&spin_text).bind(box));line->connect("focus_entered",callable_mp_static(&spin_begin).bind(box));line->connect("focus_exited",callable_mp_static(&spin_finish).bind(box));line->connect("text_submitted",callable_mp_static(&spin_submit).bind(box));box->connect("tree_exiting",callable_mp_static(&spin_finish).bind(box));
}
void wire_live_text(LineEdit* line,const Callable& changed,const Callable& begin,const Callable& end){
    if(!line)return;configure(line,changed,begin,end);line->set_meta("live_input_kind",String("text"));line->set_meta("live_input_last_text",line->get_text());line->set_keep_editing_on_text_submit(true);
    line->connect("text_changed",callable_mp_static(&text_changed).bind(line));line->connect("focus_entered",callable_mp_static(&text_begin).bind(line));line->connect("focus_exited",callable_mp_static(&text_finish).bind(line));line->connect("text_submitted",callable_mp_static(&text_submit).bind(line));line->connect("tree_exiting",callable_mp_static(&text_finish).bind(line));
}
void finish_live_inputs(Node* root){if(!root)return;if(auto* c=Object::cast_to<Control>(root)){if(live_input_editing(c)){String kind=c->get_meta("live_input_kind",String());if(kind=="spin")spin_finish(Object::cast_to<SpinBox>(c));else if(kind=="text")text_finish(Object::cast_to<LineEdit>(c));}}for(int i=0;i<root->get_child_count();++i)finish_live_inputs(root->get_child(i));}
}
