#pragma once
#include "core/common.hpp"
#include <array>
#include <map>
#include <functional>

namespace moonflight {
enum class ArmorSound {hit,heavy,batch,penetration,vibration};
struct ArmorSoundCue {ArmorSound sound=ArmorSound::hit;double volume_db=-30,pitch=1,delay_s=0,local_x_m=0;};
struct ArmorSoundFrame {std::array<ArmorSoundCue,2> cues{};size_t count=0;};
// Presentation state only: reads completed damage snapshots, never changes
// damage, RNG, projectile contacts or the simulation clock.
class ArmorAudioModel {
    std::map<std::string,uint64_t> serials_;
    std::string context_;
    double previous_time_=-1,clock_=0,last_primary_=-10,last_rattle_=-10;
    int pending_count_=0;double pending_age_=0,pending_energy_=0,pending_x_=0;
    bool pending_penetration_=false;
    uint32_t sequence_=0;
    static uint64_t serial(const Json& p){double value=number(p,"cppDamageSerial");return std::isfinite(value)?uint64_t(std::clamp(value,0.,9e15)):0;}
    void seed(const Json& parts){serials_.clear();for(const auto& p:parts)serials_[text(p,"id")]=serial(p);}
    void clear_pending(){pending_count_=0;pending_age_=pending_energy_=pending_x_=0;pending_penetration_=false;}
public:
    ArmorSoundFrame sample(const Json& parts,double simulation_time,double real_dt,const std::string& context,bool active,const std::function<bool(const Json&)>& armored,bool laboratory_contacts=false){
        ArmorSoundFrame result;
        if(context_!=context||previous_time_<0||simulation_time+1e-8<previous_time_){context_=context;previous_time_=simulation_time;seed(parts);clear_pending();return result;}
        const double previous_sample_time=previous_time_;previous_time_=simulation_time;clock_+=std::clamp(real_dt,0.,.25);
        if(!active){seed(parts);clear_pending();return result;}
        if(pending_count_)pending_age_+=std::clamp(real_dt,0.,.25);
        for(const auto& p:parts){
            const auto id=text(p,"id");const uint64_t current=serial(p),previous=serials_[id];serials_[id]=current;
            if(current<=previous||!p.contains("cppImpactSites")||!p["cppImpactSites"].is_array())continue;
            const bool protected_part=armored(p);if(!protected_part&&!laboratory_contacts)continue;
            const double last=number(p,"cppLastImpactS",-1);if(!laboratory_contacts&&(last<simulation_time-.75||last>simulation_time+1e-6))continue;
            const Json* latest=nullptr;double absorbed=0;bool through=false;
            for(const auto& site:p["cppImpactSites"]){
                const double time=number(site,"timeS",-2);if(text(site,"kind")!="impact"&&text(site,"kind")!="collision")continue;
                if(laboratory_contacts?(time<previous_sample_time-1e-7||time>simulation_time+1e-6):std::abs(time-last)>=1e-7)continue;
                const double incident=number(site,"incidentJ"),residual=number(site,"residualJ");if(!std::isfinite(incident)||!std::isfinite(residual)||incident<=0)continue;
                // A bare test body still has an actual mechanical contact. Its
                // presentation excitation does not invent physical absorption.
                const double work=std::max(0.,incident-residual),excitation=laboratory_contacts&&!protected_part?std::max(work,incident*.01):work;
                const double threshold=laboratory_contacts?(protected_part?1.:.01):std::max(1.,incident*.0001);if(excitation<=threshold)continue;
                if(!latest||excitation>absorbed){latest=&site;absorbed=excitation;}
                through=through||(residual>std::max(150.,incident*.02));
            }
            if(!latest)continue;
            if(!pending_count_)pending_age_=0;
            pending_count_=std::min(128,pending_count_+int(std::min<uint64_t>(64,current-previous)));
            if(absorbed>pending_energy_){pending_energy_=absorbed;const auto hit=rotate({number(*latest,"x"),number(*latest,"y")*(flag(p,"mirrored")?-1.:1.)},number(p,"angle"));pending_x_=number(p,"x")+hit.x;}
            // The mark's penetrated flag is cumulative. Classify this hit from
            // its residual energy instead, including armor-only frame impacts.
            pending_penetration_|=through;
        }
        if(!pending_count_||clock_-last_primary_<.115||(!pending_penetration_&&pending_age_<.045))return result;
        uint32_t random=++sequence_*0x9e3779b9u;random^=random>>16;random*=0x7feb352du;random^=random>>15;
        auto& main=result.cues[result.count++];main.sound=pending_penetration_?ArmorSound::penetration:pending_count_>=3?ArmorSound::batch:pending_energy_>=25000?ArmorSound::heavy:ArmorSound::hit;
        main.pitch=.96+.08*double(random&65535)/65535.;main.volume_db=std::clamp(-31.+std::log10(std::max(10.,pending_energy_))*1.25,-30.,-24.);main.local_x_m=pending_x_;
        if(pending_penetration_&&clock_-last_rattle_>=.45){auto& tail=result.cues[result.count++];tail={ArmorSound::vibration,main.volume_db-7.,.96+.04*double((random>>16)&65535)/65535.,.065,pending_x_};last_rattle_=clock_;}
        last_primary_=clock_;clear_pending();return result;
    }
};
}
