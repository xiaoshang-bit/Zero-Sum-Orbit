#include "armor_audio.hpp"
#include "godot/app.hpp"
#include "core/armor_frame.hpp"
#include "core/systems.hpp"
#include <godot_cpp/classes/button.hpp>
#include <chrono>
#include <stdexcept>

using namespace moonflight;
namespace godot {
Json laboratory_audio_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool pass,const char* why){++checks;if(!pass)throw std::runtime_error(std::string("Laboratory audio UI: ")+why);};
    require(app&&app->catalog&&app->sim,"native application models exist");
    auto old_session=std::move(app->lab_session);auto old_job=std::move(app->lab_job);auto old_cancel=std::move(app->lab_cancel);
    const auto old_parameters=app->lab_parameters,old_preferences=app->preferences;const String old_page=app->page,old_message=app->message;
    const auto old_size=app->get_size();const bool old_started=app->started,old_focus=app->window_focused,old_running=app->lab_running;const double old_elapsed=app->lab_elapsed;const auto old_player=app->sim->player_id;
    Dictionary metadata;for(const auto& key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app->get_meta(key);
    bool restored=false;auto restore=[&]{if(restored)return;app->cancel_laboratory();reset_armor_audio_context(app);app->lab_session=std::move(old_session);app->lab_job=std::move(old_job);app->lab_cancel=std::move(old_cancel);app->lab_parameters=old_parameters;app->preferences=old_preferences;app->lab_running=old_running;app->lab_elapsed=old_elapsed;app->started=old_started;app->window_focused=old_focus;app->sim->player_id=old_player;app->page=old_page;app->message=old_message;app->set_size(old_size);for(const auto& key:app->get_meta_list())app->remove_meta(key);for(const auto& key:metadata.keys())app->set_meta(key,metadata[key]);restored=true;app->rebuild();};
    try{
        app->started=false;app->window_focused=true;app->preferences["armorSounds"]=true;app->preferences["armorSoundVolume"]=.0001;app->lab_running=false;app->page="lab";app->set_size({1600,900});
        Json cases=Json::array();
        auto press=[&](const char* command){auto* button=app->screen?Object::cast_to<Button>(app->screen->find_child(String("LabAction_")+command,true,false)):nullptr;require(button&&!button->is_disabled(),"real laboratory action button is present and enabled");button->emit_signal("pressed");};
        auto pump=[&](double until,bool need_audio){const auto deadline=std::chrono::steady_clock::now()+std::chrono::seconds(10);for(int i=0;i<600;++i){require(std::chrono::steady_clock::now()<deadline,"own isolated laboratory worker finishes within its bounded native test deadline");if(app->lab_job.valid())require(app->lab_job.wait_for(std::chrono::seconds(2))==std::future_status::ready,"own laboratory worker completes its incremental slice");app->update_laboratory(.05);update_armor_audio(app,.05);const auto diagnostic=armor_audio_diagnostics(app);if(app->lab_parameters.contains("lastReport")&&number(app->lab_parameters["lastReport"],"time")>=until&&(!need_audio||number(diagnostic,"playedVoiceStarts")>0))return;}throw std::runtime_error("Laboratory audio UI: real collision never reached its audio output");};
        for(const char* kind:{"block","ciws-phalanx","fragment"}){
            app->cancel_laboratory();auto host=app->catalog->default_part("tank-small","p-lab-core");host["fuelKg"]=0.;Json parts=Json::array({host});std::string target="p-lab-core";
            if(std::string(kind)!="block"){auto frame=app->catalog->default_part("armor-frame","p-lab");fit_armor_frame(*app->catalog,frame,host);frame["armor"]=Json::array({{{"id","a-lab"},{"materialId","M-14"},{"thicknessMm",3},{"gapMm",0}}});parts.push_back(frame);target="p-lab";}
            const auto blueprint=app->catalog->normalize_blueprint({{"name","Native laboratory audio workflow"},{"rootId",target},{"parts",parts}});
            Json parameters={{"mode","impact"},{"kind",kind},{"blueprint",blueprint},{"targetPartId",target},{"face","top"},{"massKg",1.},{"speedMS",200.},{"widthM",.1},{"heightM",.1},{"shotDistanceKm",.03},{"fireMode","single"},{"ammoRounds",10},{"burstDistanceM",5},{"recordTimeline",false}};
            if(std::string(kind)=="fragment"){parameters["massKg"]=40.;parameters["speedMS"]=4000.;}
            app->lab_parameters=parameters;app->lab_elapsed=0;app->lab_running=false;app->rebuild();app->sim->player_id="__laboratory_audio_no_main_ship__";
            require(!app->started&&!app->sim->player(),"laboratory audio is exercised without starting flight or a main-world player ship");
            press("run");require(bool(app->lab_session),"native run control creates the independent live laboratory world");pump(std::string(kind)=="block"?.25:.05,true);
            const auto report=app->lab_parameters["lastReport"],diagnostic=armor_audio_diagnostics(app);
            require(number(report["ballistics"],"contacts")>0,"shared-physics laboratory made an actual collision");require(text(diagnostic,"source")=="laboratory","audio source is the live laboratory rather than the main world");require(number(diagnostic,"acceptedCueCount")>0&&number(diagnostic,"playedVoiceStarts")>0,"actual collision reached both cue selection and a native voice start");require(number(diagnostic,"activeVoiceCount")<=8&&number(diagnostic,"voiceLimit")==8,"real playback retains the bounded eight-voice pool");
            cases.push_back({{"kind",kind},{"contacts",report["ballistics"]["contacts"]},{"timeS",number(report,"time")},{"diagnostics",diagnostic},{"mainFlightStarted",app->started},{"mainPlayerExists",bool(app->sim->player())}});
            press("pause");update_armor_audio(app,.05);const auto paused=armor_audio_diagnostics(app);require(!app->lab_running&&number(paused,"activeVoiceCount")==0,"actual pause stops voices and pending vibration tails");
            const double old_starts=number(paused,"playedVoiceStarts");press("pause");for(int i=0;i<4;++i)update_armor_audio(app,.05);require(app->lab_running&&number(armor_audio_diagnostics(app),"playedVoiceStarts")==old_starts,"resuming an unchanged completed snapshot cannot replay prior collisions");
            app->preferences["armorSounds"]=false;update_armor_audio(app,.05);require(flag(armor_audio_diagnostics(app),"muted")&&number(armor_audio_diagnostics(app),"activeVoiceCount")==0,"laboratory honors the existing sound switch");app->preferences["armorSounds"]=true;update_armor_audio(app,.05);require(number(armor_audio_diagnostics(app),"playedVoiceStarts")==old_starts,"reenabling sound does not replay the consumed snapshot");
            press("reset");app->lab_parameters["lastReport"]=report;app->lab_running=true;for(int i=0;i<3;++i)update_armor_audio(app,.05);require(!app->lab_session&&number(armor_audio_diagnostics(app),"playedVoiceStarts")==0&&number(armor_audio_diagnostics(app),"activeVoiceCount")==0,"reset or imported historical reports without a live session stay silent");
            app->lab_parameters=parameters;app->lab_running=false;press("run");pump(std::string(kind)=="block"?.25:.05,true);const auto repeated=armor_audio_diagnostics(app);require(text(repeated,"context")!=text(diagnostic,"context")&&number(repeated,"playedVoiceStarts")>0,"rerunning creates a fresh audio generation and genuinely sounds again");
        }
        restore();return {{"passed",true},{"assertions",checks},{"cases",cases},{"testVolume",.0001},{"scope","Real laboratory button signals, independent async physics worlds and native bounded voice starts; bare body collision, armored CIWS round and fragment burst. Pause, resume, mute, reset/history and rerun tested without a main-world player. Existing laboratory state and original worker future are restored."}};
    }catch(...){restore();throw;}
}
}
