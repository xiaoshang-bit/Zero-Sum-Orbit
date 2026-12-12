#include "armor_audio.hpp"
#include "ui_audio.hpp"
#include "armor_audio_model.hpp"
#include "godot/app.hpp"
#include "core/armor_frame.hpp"
#include <godot_cpp/classes/audio_stream_mp3.hpp>
#include <godot_cpp/classes/audio_stream_playback.hpp>
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <algorithm>
#include <map>
#include <stdexcept>

using namespace moonflight;
namespace godot {
namespace {
constexpr size_t voice_limit=8;
const std::array<const char*,5> files={{"armor_hit.mp3","armor_heavy.mp3","armor_batch.mp3","armor_penetration.mp3","armor_vibration.mp3"}};
// Actual Godot MP3 decoding audit: compressed sources can overshoot 0 dBFS.
const std::array<double,5> decoded_peaks={{.674,1.078,1.115,1.112,1.006}};
const std::array<double,5> audible_ends={{.95,2.,1.99,1.9,2.2}};
struct Voice {AudioStreamPlayer2D* node=nullptr;double level=-40,expires=0;uint64_t serial=0,object_id=0;int priority=0;bool reserved=false;};
struct Deferred {ArmorSoundCue cue;double due=0;};
struct AudioState {
    ArmorAudioModel model;std::array<Ref<AudioStreamMP3>,5> clips;std::array<Voice,voice_limit> voices;
    std::vector<Deferred> pending;double clock=0,sample_elapsed=0;uint64_t serial=0;bool loaded=false,attempted=false,active=false;
    std::string context,source="none";double source_time=0;bool muted=true;
    uint64_t accepted_cues=0,voice_starts=0;std::array<uint64_t,5> starts_by_clip{};
};
std::map<uint64_t,AudioState> states;
String s(const std::string& value){return String::utf8(value.c_str());}
bool load(MoonFlightApp* app,AudioState& state){
    if(state.attempted)return state.loaded;state.attempted=true;
    for(size_t i=0;i<files.size();++i){state.clips[i]=ResourceLoader::get_singleton()->load(s(std::string("res://assets/audio/")+files[i]),"AudioStreamMP3");if(state.clips[i].is_null()||state.clips[i]->get_length()<=0)return false;state.clips[i]->set_loop(false);}
    for(size_t i=0;i<voice_limit;++i){auto* node=memnew(AudioStreamPlayer2D);node->set_name(s("ArmorImpactVoice"+std::to_string(i)));node->set_max_polyphony(1);node->set_max_distance(2000);node->set_attenuation(0);node->set_panning_strength(.65);app->add_child(node);state.voices[i].node=node;state.voices[i].object_id=node->get_instance_id();}
    state.loaded=true;return true;
}
double pool_gain(double volume,size_t count){return 20*std::log10(std::max(.0001,volume))-20*std::log10(double(std::max<size_t>(1,count)));}
void mix_pool(AudioState& state,double volume){size_t count=0;for(const auto& voice:state.voices)if(voice.reserved)++count;const double adjustment=pool_gain(volume,count);for(auto& voice:state.voices)if(voice.reserved)voice.node->set_volume_db(voice.level+adjustment);}
void silence(AudioState& state){state.pending.clear();for(auto& voice:state.voices){if(voice.node&&(voice.reserved||voice.node->is_playing()))voice.node->stop();voice.reserved=false;}}
void release(AudioState& state){state.pending.clear();for(auto& voice:state.voices){if(auto* node=Object::cast_to<AudioStreamPlayer2D>(ObjectDB::get_instance(voice.object_id))){node->stop();if(node->get_parent())node->get_parent()->remove_child(node);memdelete(node);}voice.node=nullptr;voice.object_id=0;}}
void emit(MoonFlightApp* app,AudioState& state,const ArmorSoundCue& cue,double volume){
    Voice* chosen=nullptr;const int priority=cue.sound==ArmorSound::penetration?3:cue.sound==ArmorSound::vibration?1:2;
    for(auto& voice:state.voices)if(!voice.reserved&&!voice.node->is_playing()){chosen=&voice;break;}
    if(!chosen){for(auto& voice:state.voices)if(voice.priority<priority&&voice.node->get_playback_position()>.15&&(!chosen||voice.serial<chosen->serial))chosen=&voice;}
    // Never create more nodes or restart every voice in a dense fragment storm.
    if(!chosen)return;const size_t clip=size_t(cue.sound);auto* player=chosen->node;player->stop();chosen->level=std::min(-12.,cue.volume_db+12.)+20*std::log10(std::min(1.,.95/decoded_peaks[clip]));chosen->priority=priority;chosen->serial=++state.serial;
    player->set_stream(state.clips[size_t(cue.sound)]);player->set_pitch_scale(std::clamp(cue.pitch,.9,1.1));
    // Reserve before play: AudioStreamPlayer2D may submit its start later.
    // Relevel every old voice and the new one for N+1 before it can mix.
    chosen->reserved=true;mix_pool(state,volume);
    const double start=cue.sound==ArmorSound::heavy?.035:0;chosen->expires=state.clock+(audible_ends[clip]-start)/cue.pitch;
    const auto screen=app->get_viewport_rect().size;player->set_global_position(screen*.5+Vector2(float(std::clamp(cue.local_x_m*12.,-240.,240.)),0));player->play(start);++state.voice_starts;++state.starts_by_clip[clip];
}
struct AudioInput {const Json* parts=nullptr;double time=0;bool laboratory=false,running=false;std::string context,source="none";};
AudioInput input_for(MoonFlightApp* app){
    AudioInput input;
    if(app->page=="lab"){
        input.source="laboratory";input.laboratory=true;const auto report=app->lab_parameters.find("lastReport");
        if(app->lab_session&&report!=app->lab_parameters.end()&&report->is_object()&&flag(*report,"live")&&report->contains("parts")&&(*report)["parts"].is_array()){
            input.parts=&(*report)["parts"];input.time=number(*report,"time");input.running=app->lab_running;
            input.context="lab:"+std::to_string(reinterpret_cast<uintptr_t>(app->lab_session.get()))+":"+std::to_string(int64_t(app->get_meta("laboratory_audio_generation",int64_t(0))));
        }
    }else if(app->sim)if(const auto* ship=app->sim->player()){
        input.parts=&ship->parts;input.time=app->sim->time;input.running=app->started&&app->page=="flight"&&!app->sim->paused;input.source="flight";
        input.context="flight:"+ship->id+":"+std::to_string(reinterpret_cast<uintptr_t>(app->sim.get()));
    }
    return input;
}
bool protected_part(MoonFlightApp* app,const Json& p){return (p.contains("armor")&&p["armor"].is_array()&&!p["armor"].empty())||number(app->catalog->definition(p),"tankProtectionMm")>0;}
}
void update_armor_audio(MoonFlightApp* app,double real_dt){
    if(!app||!app->catalog)return;const auto input=input_for(app);if(!input.parts){reset_armor_audio_context(app);auto it=states.find(app->get_instance_id());if(it!=states.end())it->second.source=input.source;return;}
    auto& state=states[app->get_instance_id()];const double dt=std::isfinite(real_dt)?std::clamp(real_dt,0.,.25):0.;state.clock+=dt;state.sample_elapsed+=dt;
    const double volume=effects_volume(app->preferences);
    const bool active=input.running&&app->window_focused&&volume>0;
    const std::string& context=input.context;
    const bool transition=active!=state.active||context!=state.context;
    if((!active&&state.active)||context!=state.context)silence(state);if(context!=state.context){state.accepted_cues=state.voice_starts=0;state.starts_by_clip.fill(0);}state.active=active;state.context=context;state.source=input.source;state.source_time=input.time;state.muted=!active;
    if(!transition&&state.sample_elapsed<.045)return;
    auto armored=[&](const Json& p){return protected_part(app,p);};
    const auto cues=state.model.sample(*input.parts,input.time,state.sample_elapsed,context,active,armored,input.laboratory);state.sample_elapsed=0;state.accepted_cues+=cues.count;
    if(!active)return;if(!load(app,state))return;
    for(auto& voice:state.voices)if(voice.reserved&&state.clock>=voice.expires){voice.node->stop();voice.reserved=false;}mix_pool(state,volume);
    for(size_t i=0;i<cues.count;++i){if(cues.cues[i].delay_s>0){if(state.pending.size()<2)state.pending.push_back({cues.cues[i],state.clock+cues.cues[i].delay_s});}else emit(app,state,cues.cues[i],volume);}
    for(auto it=state.pending.begin();it!=state.pending.end();)if(it->due<=state.clock){emit(app,state,it->cue,volume);it=state.pending.erase(it);}else ++it;
}
void prewarm_armor_audio(MoonFlightApp* app){
    if(!app)return;
    auto& state=states[app->get_instance_id()];
    load(app,state);
}
void clear_armor_audio(MoonFlightApp* app){if(!app)return;auto it=states.find(app->get_instance_id());if(it!=states.end()){release(it->second);states.erase(it);}}
void reset_armor_audio_context(MoonFlightApp* app){if(!app)return;auto it=states.find(app->get_instance_id());if(it==states.end())return;auto& state=it->second;silence(state);state.model=ArmorAudioModel();state.active=false;state.muted=true;state.context.clear();state.source_time=0;state.sample_elapsed=0;state.accepted_cues=state.voice_starts=0;state.starts_by_clip.fill(0);}
void prime_laboratory_audio(MoonFlightApp* app){
    if(!app||!app->catalog)return;reset_armor_audio_context(app);app->set_meta("laboratory_audio_generation",int64_t(app->get_meta("laboratory_audio_generation",int64_t(0)))+1);const auto input=input_for(app);if(!input.parts)return;
    auto& state=states[app->get_instance_id()];state.context=input.context;state.source=input.source;state.source_time=input.time;state.active=false;state.muted=true;
    state.model.sample(*input.parts,input.time,0,input.context,false,[&](const Json& p){return protected_part(app,p);},true);
}
Json armor_audio_diagnostics(MoonFlightApp* app){
    Json report={{"source","none"},{"acceptedCueCount",0},{"playedVoiceStarts",0},{"muted",true},{"activeVoiceCount",0},{"voiceLimit",voice_limit}};if(!app)return report;auto it=states.find(app->get_instance_id());if(it==states.end())return report;const auto& state=it->second;size_t active=0;for(const auto& voice:state.voices)if(voice.reserved)++active;
    report.update({{"source",state.source},{"context",state.context},{"sourceTimeS",state.source_time},{"acceptedCueCount",state.accepted_cues},{"playedVoiceStarts",state.voice_starts},{"muted",state.muted},{"active",state.active},{"activeVoiceCount",active},{"volume",number(app->preferences,"armorSoundVolume",.75)}});report["startsByClip"]=Json::object();for(size_t i=0;i<files.size();++i)report["startsByClip"][files[i]]=state.starts_by_clip[i];return report;
}

Json armor_audio_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool pass,const char* message){++checks;if(!pass)throw std::runtime_error(std::string("Armor audio: ")+message);};AudioState assets;
    try{
        require(load(app,assets),"all five supplied MP3 resources decode in the actual exported build");Json clips=Json::array();
        for(size_t i=0;i<files.size();++i){auto playback=assets.clips[i]->instantiate_playback();require(playback.is_valid(),"MP3 has a native decoder");playback->start();double peak=0;
            for(int block=0;block<20;++block){auto samples=playback->mix_audio(1,4096);for(int j=0;j<samples.size();++j)peak=std::max({peak,std::abs(double(samples[j].x)),std::abs(double(samples[j].y))});}
            playback->stop();require(peak>1e-5&&std::isfinite(peak)&&peak<=decoded_peaks[i],"asset produces finite PCM inside its measured normalization bound without speaker playback");clips.push_back({{"file",files[i]},{"durationS",assets.clips[i]->get_length()},{"decodedPeak",peak},{"normalizationDb",20*std::log10(std::min(1.,.95/decoded_peaks[i]))},{"audibleEndS",audible_ends[i]}});
        }
        for(const auto& voice:assets.voices)require(voice.node&&voice.node->get_max_polyphony()==1&&!voice.node->is_playing(),"fixed eight-voice pool starts silent with no hidden polyphony");
        for(size_t n=1;n<=voice_limit;++n){const double coherent=n*.95*std::pow(10.,(-12.+pool_gain(1.,n))/20);require(coherent<.24&&std::abs(coherent-.95*std::pow(10.,-12./20))<1e-12,"N=1..8 coherent normalized peak remains below -12 dBFS after whole-pool division");}
        require(std::abs(pool_gain(1.,1))<1e-12&&std::abs(pool_gain(.75,1)-20*std::log10(.75))<1e-12,"single-voice loudness keeps the full 12 dB boost and master volume");
        release(assets);return {{"passed",true},{"assertions",checks},{"clips",clips},{"voiceLimit",voice_limit},{"primaryIntervalS",.115},{"peakVoiceDb",-12},{"playbackBoostDb",12},{"poolAttenuation","20log10(activeVoiceCount)"},{"scope","Supplied MP3 resources, actual native silent PCM decoding, fixed bounded pool and N1..8 coherent-peak bound. Impact routing/aggregation tested independently; no hardware listening claim."}};
    }catch(...){release(assets);throw;}
}
}
