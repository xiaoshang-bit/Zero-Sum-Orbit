#include "lab_audio_probe.hpp"
#include "armor_audio.hpp"
#include "godot/app.hpp"
#include "core/armor_frame.hpp"
#include <godot_cpp/classes/audio_effect_capture.hpp>
#include <godot_cpp/classes/audio_server.hpp>
#include <godot_cpp/classes/audio_stream_player2d.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <map>
#include <memory>

using namespace moonflight;
namespace godot {
namespace {
double now(){return Time::get_singleton()->get_ticks_usec()/1e6;}
String gs(const std::string& text){return String::utf8(text.c_str());}
struct Samples {
    uint64_t frames=0;double squares=0,peak=0;bool finite=true;
    void add(const PackedVector2Array& data){frames+=data.size();for(int i=0;i<data.size();++i){double a=data[i].x,b=data[i].y;finite=finite&&std::isfinite(a)&&std::isfinite(b);peak=std::max({peak,std::abs(a),std::abs(b)});squares+=a*a+b*b;}}
    Json json()const{return {{"frames",frames},{"peak",peak},{"rms",frames?std::sqrt(squares/(2*frames)):0},{"finite",finite}};}
};
struct Probe {
    std::string name,phase="primary";double started=0,phase_started=0,mix_rate=0;
    bool muted=false,finished=false,focus_valid=true,initialized=false;Ref<AudioEffectCapture> capture;
    Samples primary,pause,reset;Json baseline,heard,paused,reset_baseline,physical,failures=Json::array();
};
std::map<uint64_t,std::unique_ptr<Probe>> probes;
void remove_capture(Probe& p){
    auto* audio=AudioServer::get_singleton();if(audio&&p.capture.is_valid())for(int i=audio->get_bus_effect_count(0)-1;i>=0;--i){auto effect=audio->get_bus_effect(0,i);if(effect.is_valid()&&effect->get_instance_id()==p.capture->get_instance_id())audio->remove_bus_effect(0,i);}
    p.capture.unref();
}
Json physical_report(MoonFlightApp& app){
    const auto& report=app.lab_parameters.value("lastReport",Json::object());Json parts=Json::array();
    for(const auto& p:report.value("parts",Json::array()))parts.push_back({{"id",text(p,"id")},{"typeId",text(p,"typeId")},{"damageSerial",number(p,"cppDamageSerial")},{"destroyed",flag(p,"destroyed")},{"impactSites",p.value("cppImpactSites",Json::array())}});
    return {{"time",number(report,"time")},{"live",flag(report,"live")},{"totalSteps",number(report,"totalSteps")},{"contacts",number(report.value("ballistics",Json::object()),"contacts")},{"events",report.value("events",Json::array())},{"parts",parts}};
}
Json player_report(MoonFlightApp& app){
    Json players=Json::array();for(int i=0;i<app.get_child_count();++i)if(auto* player=Object::cast_to<AudioStreamPlayer2D>(app.get_child(i)))players.push_back({{"name",std::string(String(player->get_name()).utf8().get_data())},{"playing",player->is_playing()},{"positionS",player->get_playback_position()},{"bus",std::string(String(player->get_bus()).utf8().get_data())},{"volumeDb",player->get_volume_db()}});return players;
}
void initialize_probe(MoonFlightApp& app,Probe& p){
    const auto& name=p.name;app.cancel_laboratory();app.started=false;if(app.sim)app.sim->paused=true;app.navigate("lab");app.laboratory_action("source_plate");
        app.preferences["armorSounds"]=!p.muted;app.preferences["armorSoundVolume"]=.75;
        if(name=="fixture:lab-audio-collision"){
            auto target=app.catalog->default_part("tank-small","p-lab-audio-bare");target["fuelKg"]=0.;target["armor"]=Json::array();target["tankMaterial"]="aluminum-foil";
            auto bp=app.catalog->normalize_blueprint({{"name","Bare metal laboratory audio probe"},{"rootId","p-lab-audio-bare"},{"parts",Json::array({target})}});
            app.lab_parameters["blueprint"]=bp;app.lab_parameters["sourceBlueprint"]=bp;app.lab_parameters["targetPartId"]="p-lab-audio-bare";app.set_meta("lab_source",String("imported"));
        }
        app.lab_parameters["mode"]="impact";app.lab_parameters["face"]="top";app.lab_parameters["angleDeg"]=0.;app.lab_parameters["offsetM"]=0.;app.lab_parameters["massKg"]=.02;app.lab_parameters["speedMS"]=200.;app.lab_parameters["widthM"]=.05;app.lab_parameters["heightM"]=.05;app.lab_parameters["restitution"]=.2;
        app.lab_parameters["kind"]=name=="fixture:lab-audio-collision"?"block":"ciws-phalanx";
        if(name!="fixture:lab-audio-collision"){app.lab_parameters["gunId"]="ciws-phalanx";app.lab_parameters["fireMode"]="continuous";app.lab_parameters["fireDurationS"]=.08;app.lab_parameters["ammoRounds"]=3;app.lab_parameters["shotDistanceKm"]=.03;}else app.lab_parameters.erase("gunId");
        auto* audio=AudioServer::get_singleton();if(!audio||audio->get_bus_count()<1)throw std::runtime_error("AudioServer has no Master bus");p.mix_rate=audio->get_mix_rate();p.capture.instantiate();p.capture->set_buffer_length(.5);audio->add_bus_effect(0,p.capture,-1);
        app.laboratory_action("run");p.baseline=armor_audio_diagnostics(&app);
}
void finish(MoonFlightApp& app,Probe& p,const char* error=nullptr){
    if(p.finished)return;p.finished=true;if(error)p.failures.push_back(error);if(!p.focus_valid||!app.window_focused)p.failures.push_back("Owned probe window lost focus; silent controls would be ambiguous");
    const auto final=armor_audio_diagnostics(&app);const auto players=player_report(app);
    const uint64_t pushed=p.capture.is_valid()?p.capture->get_pushed_frames():0,discarded=p.capture.is_valid()?p.capture->get_discarded_frames():0;
    Json out={{"format","moonflight-laboratory-game-bus-audio-probe"},{"passed",p.failures.empty()},{"case",p.name},{"mutedCase",p.muted},{"failures",p.failures},{"wallSeconds",now()-p.started},{"initializedAfterStartup",p.initialized},{"mixRateHz",p.mix_rate},{"capturePushedFrames",pushed},{"captureDiscardedFrames",discarded},{"primaryPCM",p.primary.json()},{"pausedPCM",p.pause.json()},{"resetPCM",p.reset.json()},{"baselineDiagnostics",p.baseline},{"heardDiagnostics",p.heard},{"pausedDiagnostics",p.paused},{"finalDiagnostics",final},{"physicalReport",p.physical},{"players",players},{"windowFocused",app.window_focused},{"rootAudioListener2D",app.get_viewport()->is_audio_listener_2d()},{"applicationStarted",app.started},{"mainSimulationPaused",app.sim?app.sim->paused:true},{"scope","Actual UI laboratory run/async committed physics reports, live Player2D playback and app Master bus PCM; no system loopback or hardware speaker recording"}};
    remove_capture(p);out["captureEffectRemoved"]=true;
    auto file=FileAccess::open("user://lab_audio_probe.json",FileAccess::WRITE);if(file.is_valid()){file->store_string(gs(out.dump(2)));file->flush();}else out["passed"]=false;
    UtilityFunctions::print("MOONFLIGHT_LAB_AUDIO_PROBE ",gs(out.dump()));app.get_tree()->quit(flag(out,"passed")?0:2);
}
}
bool apply_lab_audio_probe(MoonFlightApp& app,const String& command){
    const std::string name=command.utf8().get_data();if(name!="fixture:lab-audio-collision"&&name!="fixture:lab-audio-armored"&&name!="fixture:lab-audio-mute")return false;
    // _ready may still be followed by lengthy startup material prewarming.
    // Store intent only; real setup, capture and its deadline start in _process.
    clear_lab_audio_probe(&app);auto p=std::make_unique<Probe>();p->name=name;p->muted=name=="fixture:lab-audio-mute";probes[app.get_instance_id()]=std::move(p);return true;
}

void tick_lab_audio_probe(MoonFlightApp* app,double){
    if(!app)return;auto found=probes.find(app->get_instance_id());if(found==probes.end()||found->second->finished)return;auto& p=*found->second;
    try{
        if(!p.initialized){p.started=p.phase_started=now();initialize_probe(*app,p);p.initialized=true;return;}
        const double t=now();if(t-p.started>30){p.heard=armor_audio_diagnostics(app);p.physical=physical_report(*app);finish(*app,p,"Timed out awaiting real laboratory physics and game-bus PCM");return;}
        PackedVector2Array samples;if(p.capture.is_valid()){const int count=p.capture->get_frames_available();if(count>0)samples=p.capture->get_buffer(count);}
        const auto diagnostics=armor_audio_diagnostics(app);const auto physical=physical_report(*app);
        if(p.phase!="primary"&&!app->window_focused)p.focus_valid=false;
        if(p.phase=="primary"){
            p.primary.add(samples);const bool contact=number(physical,"contacts")>0&&number(physical,"time")>=.25;
            const bool started=number(diagnostics,"playedVoiceStarts")>number(p.baseline,"playedVoiceStarts");
            const bool enough=p.primary.frames>uint64_t(p.mix_rate*.25)&&t-p.started>=1.;
            if(!contact||!enough||(!p.muted&&(!started||p.primary.peak<=1e-5)))return;
            p.heard=diagnostics;p.physical=physical;
            if(text(diagnostics,"source")!="laboratory")p.failures.push_back("Actual playback did not use laboratory reports");
            if(!p.primary.finite)p.failures.push_back("Non-finite PCM");
            if(p.muted&&(p.primary.peak>1e-10||started))p.failures.push_back("Muted actual impact produced audible PCM or a new voice");
            if(!p.muted&&(!started||p.primary.peak<=1e-5||p.primary.frames==0))p.failures.push_back("Real impact did not reach actual game Master bus");
            if(!app->lab_running)p.failures.push_back("Physical trial was not running");
            if(!app->window_focused)p.failures.push_back("Owned probe window is not focused at the real collision");
            app->laboratory_action("pause");p.paused=armor_audio_diagnostics(app);p.phase="pause-drain";p.phase_started=t;
        }else if(p.phase=="pause-drain"){
            if(t-p.phase_started<.25)return;p.capture->clear_buffer();p.phase="pause-silent";p.phase_started=t;
        }else if(p.phase=="pause-silent"){
            p.pause.add(samples);if(t-p.phase_started<.25||p.pause.frames<uint64_t(p.mix_rate*.05))return;
            if(app->lab_running||p.pause.peak>1e-10||number(diagnostics,"playedVoiceStarts")>number(p.paused,"playedVoiceStarts"))p.failures.push_back("Pause replayed old impact or left sound playing");
            app->laboratory_action("reset");p.reset_baseline=armor_audio_diagnostics(app);p.phase="reset-drain";p.phase_started=t;
        }else if(p.phase=="reset-drain"){
            if(t-p.phase_started<.25)return;p.capture->clear_buffer();p.phase="reset-silent";p.phase_started=t;
        }else if(p.phase=="reset-silent"){
            p.reset.add(samples);if(t-p.phase_started<.25||p.reset.frames<uint64_t(p.mix_rate*.05))return;
            if(p.reset.peak>1e-10||number(diagnostics,"playedVoiceStarts")>number(p.reset_baseline,"playedVoiceStarts")||number(diagnostics,"activeVoiceCount")>0)p.failures.push_back("Reset replayed an old impact or retained a voice");
            if(p.primary.frames==0||p.pause.frames==0||p.reset.frames==0)p.failures.push_back("Capture did not receive real mixer frames in every phase");
            finish(*app,p);
        }
    }catch(const std::exception& e){finish(*app,p,e.what());}
}
void clear_lab_audio_probe(MoonFlightApp* app){if(!app)return;auto found=probes.find(app->get_instance_id());if(found!=probes.end()){remove_capture(*found->second);probes.erase(found);}}
}
