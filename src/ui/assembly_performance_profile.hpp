#pragma once
#include "godot/app.hpp"
#include <godot_cpp/classes/time.hpp>

namespace godot {
// The benchmark uses the same editor handlers as pointer input. Keep the
// expensive release work visible separately from the following frame time.
class AssemblyProfileStage {
    MoonFlightApp& app_;
    const char* name_;
    uint64_t started_=0;
public:
    AssemblyProfileStage(MoonFlightApp& app,const char* name):app_(app),name_(name){
        if(app.page=="assembly"&&app.has_meta("blueprint_performance"))started_=Time::get_singleton()->get_ticks_usec();
    }
    ~AssemblyProfileStage(){
        if(!started_)return;
        const double elapsed=(Time::get_singleton()->get_ticks_usec()-started_)/1000.;
        Dictionary stages=app_.get_meta("assembly_cpu_stages",Dictionary());
        const String name(name_);Dictionary stage=stages.get(name,Dictionary());
        stage["count"]=int64_t(stage.get("count",int64_t(0)))+1;
        stage["totalMs"]=double(stage.get("totalMs",0.))+elapsed;
        stage["maximumMs"]=std::max(double(stage.get("maximumMs",0.)),elapsed);
        stage["lastMs"]=elapsed;
        Array samples=stage.get("samplesMs",Array());if(samples.size()<512)samples.push_back(elapsed);
        stage["samplesMs"]=samples;stages[name]=stage;app_.set_meta("assembly_cpu_stages",stages);
    }
};
}
