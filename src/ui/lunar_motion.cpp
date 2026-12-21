#include "lunar_motion.hpp"
#include "ui_audio.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/class_db_singleton.hpp>
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/classes/audio_stream.hpp>
#include <godot_cpp/classes/base_button.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/variant/callable_method_pointer.hpp>
#include <algorithm>
#include <cmath>

namespace godot {
namespace {
Control* control_for(uint64_t id) {
    return Object::cast_to<Control>(ObjectDB::get_instance(id));
}
}
void LunarMotion::_ready() {
    set_process(false);
    get_tree()->connect("node_added",callable_mp(this,&LunarMotion::attach));
}
void LunarMotion::attach(Node* node) {
    auto* button=Object::cast_to<BaseButton>(node);
    if(!button || !get_parent()->is_ancestor_of(node)) return;
    auto cue=callable_mp(this,&LunarMotion::button_down).bind(int64_t(button->get_instance_id()));
    if(!button->is_connected("button_down",cue)) button->connect("button_down",cue);
}
void LunarMotion::button_down(int64_t id) {
    auto* button=Object::cast_to<BaseButton>(control_for(id));
    if(button && !button->is_disabled()) play_click(button->is_toggle_mode());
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
bool LunarMotion::verify_button(Control* button) {
    const auto bounds=button->get_rect();
    const auto cue=callable_mp(this,&LunarMotion::button_down).bind(int64_t(button->get_instance_id()));
    if(!button->is_connected("button_down",cue)) return false;
    for(const char* event:{"mouse_entered","focus_entered","button_down","button_up","focus_exited","mouse_exited"}){
        button->emit_signal(event);
        if(!button->get_signal_connection_list("draw").is_empty() || button->get_rect()!=bounds) return false;
    }
    return true;
}
void LunarMotion::present(Control* screen,const String& page,const String& section) {
    if(last_page==page && last_section==section) return;
    for(const auto& item:entering) if(auto* c=control_for(item.id)) c->set_modulate(item.original);
    entering.clear();
    last_page=page; last_section=section; elapsed=0;
    // The dropdown owns the only animation on these screens. The shared
    // title and sky must stay at full opacity when navigating in place.
    if(page=="menu" || page=="start" || page=="create")return;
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
