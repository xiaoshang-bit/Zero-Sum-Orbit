#include "lunar_motion.hpp"
#include "ui_audio.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/base_button.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/slider.hpp>
#include <godot_cpp/classes/text_edit.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <algorithm>
#include <cmath>

namespace godot {
namespace {
Control* control_for(uint64_t id) {
    return Object::cast_to<Control>(ObjectDB::get_instance(id));
}
float approach(float value,float target,float step) {
    return value<target?std::min(value+step,target):std::max(value-step,target);
}
}
void LunarMotion::_ready() {
    set_process(false);
    get_tree()->connect("node_added",callable_mp(this,&LunarMotion::attach));
}
void LunarMotion::attach(Node* node) {
    auto* control=Object::cast_to<Control>(node);
    if(!control || !get_parent()->is_ancestor_of(node)) return;
    auto* button=Object::cast_to<BaseButton>(node);
    if(!button && !Object::cast_to<Slider>(node) && !Object::cast_to<LineEdit>(node) && !Object::cast_to<TextEdit>(node)) return;
    const int64_t id=control->get_instance_id();
    auto cue=callable_mp(this,&LunarMotion::signal_cue);
    if(control->is_connected("mouse_entered",cue.bind(id,int(Enter)))) return;
    control->connect("mouse_entered",cue.bind(id,int(Enter)));
    control->connect("mouse_exited",cue.bind(id,int(Exit)));
    control->connect("focus_entered",cue.bind(id,int(Focus)));
    control->connect("focus_exited",cue.bind(id,int(Blur)));
    if(button) {
        button->connect("button_down",cue.bind(id,int(Down)));
        button->connect("button_up",cue.bind(id,int(Up)));
    }
    control->connect("tree_exiting",callable_mp(this,&LunarMotion::forget).bind(id));
}
void LunarMotion::forget(int64_t id) {
    feedback.erase(id);
}
void LunarMotion::play_click(bool toggle) {
    auto* app=Object::cast_to<MoonFlightApp>(get_parent());
    if(!app)return;
    const double level=moonflight::effects_volume(app->preferences);
    if(level<=0)return;
    auto* click_player=Object::cast_to<AudioStreamPlayer2D>(get_node_or_null("InterfaceClickVoice"));
    if(!click_player){
        // Short, softly damped switch contact. Generate once, in the same PCM
        // format on every platform. The fixed envelope reaches zero at both ends.
        constexpr int rate=24000,samples=1080;
        PackedByteArray pcm;pcm.resize(2*samples);auto* out=pcm.ptrw();
        for(int i=0;i<samples;++i){
            const double t=double(i)/rate;
            const double envelope=std::min(1.,t/.0015)*std::exp(-t/.008)
                *std::min(1.,(samples-1-i)/(rate*.004));
            const double wave=std::sin(6.28318530718*790*t)+.3*std::sin(6.28318530718*1460*t);
            const auto sample=static_cast<uint16_t>(int16_t(std::lround(7800*wave*envelope)));
            out[2*i]=uint8_t(sample);out[2*i+1]=uint8_t(sample>>8);
        }
        Ref<AudioStream> click_sound=ClassDBSingleton::get_singleton()->instantiate("AudioStreamWAV");
        if(click_sound.is_null())return;
        click_sound->set("format",1); // AudioStreamWAV.FORMAT_16_BITS.
        click_sound->set("mix_rate",rate);click_sound->set("stereo",false);click_sound->set("data",pcm);
        click_player=memnew(AudioStreamPlayer2D);click_player->set_name("InterfaceClickVoice");
        click_player->set_attenuation(0);click_player->set_panning_strength(0);click_player->set_max_distance(100000);
        add_child(click_player);click_player->set_stream(click_sound);
    }
    click_player->set_volume_db(20*std::log10(level));
    click_player->set_pitch_scale(toggle?.90f:1.f);
    click_player->play();
}
void LunarMotion::signal_cue(int64_t id,int64_t cue) {
    auto* control=control_for(id);
    if(!control) return;
    auto* button=Object::cast_to<BaseButton>(control);
    if(button && button->is_disabled() && (cue==Enter || cue==Down)) return;
    auto draw=callable_mp(this,&LunarMotion::draw_accent).bind(id);
    if(!control->is_connected("draw",draw)) control->connect("draw",draw);
    auto& state=feedback[id];
    switch(cue) {
        case Enter: state.hover=true; break;
        case Exit: state.hover=false; break;
        case Focus: state.focus=true; break;
        case Blur: state.focus=false; break;
        case Down: state.down=true; state.pressure=1; play_click(button&&button->is_toggle_mode()); break;
        case Up: state.down=false; break;
    }
    set_process(true);
}
void LunarMotion::draw_accent(int64_t id) {
    const auto found=feedback.find(id);
    if(found==feedback.end()) return;
    auto* control=control_for(id);
    if(!control||String(control->get_name()).begins_with("Menu_")) return;
    if(auto* button=Object::cast_to<BaseButton>(control);button && button->is_disabled()) return;
    const auto size=control->get_size();
    if(size.x<16 || size.y<10) return;
    const auto& state=found->second;
    const float amount=std::max(state.light,state.pressure);
    if(amount<=0) return;
    const float span=std::min(46.f,(size.x-12)*.66f)*amount*(1-.24f*state.pressure);
    const Vector2 center(size.x*.5f,size.y-2.5f);
    auto color=Color(1.f,.69f,.31f,.88f).lerp(Color(1.f,.94f,.81f,1),state.pressure);
    color.a*=amount;
    control->draw_line(center-Vector2(span*.5f,0),center+Vector2(span*.5f,0),color,1.4f,true);
}
bool LunarMotion::verify_button(Control* button) {
    const auto id=button->get_instance_id();
    const auto bounds=button->get_rect();
    button->emit_signal("mouse_entered");
    _process(.04);
    if(feedback.count(id)==0 || feedback.at(id).light<=0 || feedback.at(id).light>=1) return false;
    button->emit_signal("button_down");
    button->emit_signal("button_up");
    _process(.035);
    if(feedback.at(id).pressure<=0 || feedback.at(id).pressure>=1) return false;
    button->emit_signal("mouse_exited");
    _process(.25);
    return feedback.count(id)==0 && button->get_rect()==bounds;
}
void LunarMotion::present(Control* screen,const String& page,const String& section) {
    if(last_page==page && last_section==section) return;
    for(const auto& item:entering) if(auto* c=control_for(item.id)) c->set_modulate(item.original);
    entering.clear();
    last_page=page; last_section=section; elapsed=0;
    // Fade chrome only. A live ship, blueprint or material preview has its own lighting.
    for(int i=0;i<screen->get_child_count();++i) {
        auto* c=Object::cast_to<Control>(screen->get_child(i));
        if(!c || !c->is_visible() || c->is_class("MoonFlightCanvas")) continue;
        if((page=="flight" || page=="assembly" || page=="designer" || page=="lab") &&
           !(c->is_class("Panel") || c->is_class("PanelContainer"))) continue;
        const Color original=c->get_modulate();
        entering.push_back({c->get_instance_id(),original});
        Color start=original; start.a*=.72f; c->set_modulate(start);
    }
    if(!entering.empty()) set_process(true);
}
void LunarMotion::_process(double delta) {
    const float dt=std::max(0.f,float(delta));
    bool active=false;
    for(auto it=feedback.begin();it!=feedback.end();) {
        auto* c=control_for(it->first);
        if(!c || !c->is_inside_tree()) {it=feedback.erase(it);continue;}
        auto& state=it->second;
        const float target=state.hover || state.focus?1.f:0.f;
        const float pressure=state.down?1.f:0.f;
        state.light=approach(state.light,target,dt*7.5f);
        state.pressure=approach(state.pressure,pressure,dt*6.f);
        c->queue_redraw();
        active|=state.light!=target || state.pressure!=pressure;
        if(state.light==0 && state.pressure==0) it=feedback.erase(it);
        else ++it;
    }
    if(!entering.empty()) {
        elapsed+=dt;
        const float t=std::min(1.f,elapsed/.18f);
        const float alpha=1-.28f*(1-t)*(1-t);
        for(const auto& item:entering) if(auto* c=control_for(item.id)) {
            Color color=item.original; color.a*=alpha; c->set_modulate(color);
        }
        if(t==1) entering.clear(); else active=true;
    }
    if(!active) set_process(false);
}
}
