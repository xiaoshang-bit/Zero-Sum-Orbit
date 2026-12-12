#pragma once
#include "core/common.hpp"
#include <limits>
#include <set>

// Presentation-only PPI model. Coordinates come exclusively from the sensor's
// measured position snapshots; display scale never changes detection coverage.
namespace moonflight::radar_scope {
inline std::string canonical(std::string key){return key.empty()||key.find(':')!=std::string::npos?key:"ship:"+key;}
struct AutoRange {
    double range_km=0,pending_since_s=0,pending_range_km=0,last_time_s=0,lock_missing_since_s=-1;
    std::string observer_id,locked_key;
    bool initialized=false;
};
struct Contact {
    std::string key,name,kind;
    Vec2d offset_km;
    double distance_km=0,bearing_deg=0;
    bool locked=false,selected=false,enemy=false,friendly=false;
};
struct Frame {
    bool online=false;
    double range_km=0,ring_step_km=0,nominal_range_km=0,locked_distance_km=0;
    std::string locked_key;
    std::vector<Contact> visible;
    size_t measured_count=0,outside_count=0,passive_count=0,stale_count=0,invalid_count=0,budget_hidden_count=0;
};
struct Layout {Vec2d center;double radius=0;};
inline Layout layout(Vec2d size){const bool compact=size.y<180;const double top=compact?20:28,bottom=compact?28:52;double r=std::max(10.,std::min(std::max(20.,size.x-36),std::max(20.,size.y-top-bottom))*.5);return {{size.x*.5,top+r},r};}
inline Vec2d project(Vec2d delta,double range){return std::isfinite(range)&&range>0?Vec2d{delta.x/range,-delta.y/range}:Vec2d{};}
inline double nice_range(double required){
    constexpr double minimum=.001,maximum=1e12;
    if(!std::isfinite(required)||required<=minimum)return minimum;
    if(required>=maximum)return maximum;
    const double decade=std::pow(10.,std::floor(std::log10(required)));
    for(double digit:{1.,2.,5.,10.})if(required<=digit*decade*(1+1e-12))return std::clamp(digit*decade,minimum,maximum);
    return maximum;
}
inline bool finite_member(const Json& j,const char* key){auto p=j.find(key);return p!=j.end()&&p->is_number()&&std::isfinite(p->get<double>());}
inline Vec2d scan_origin(const Json& radar,Vec2d own_now){
    auto p=radar.find("observerPositionKm");
    if(p!=radar.end()&&p->is_object()&&finite_member(*p,"x")&&finite_member(*p,"y"))return {number(*p,"x"),number(*p,"y")};
    return own_now;
}
inline bool measured_contact(const Json& contact,double now_s){
    if(!contact.is_object()||flag(contact,"passiveOnly")||flag(contact,"stale")||text(contact,"key",text(contact,"id")).empty())return false;
    const auto p=contact.find("state");if(p==contact.end()||!p->is_object()||!finite_member(*p,"x")||!finite_member(*p,"y"))return false;
    if(p->contains("t")&&(!finite_member(*p,"t")||now_s-number(*p,"t")>5.||number(*p,"t")>now_s+.05))return false;
    return true;
}
inline Frame update(AutoRange& state,const Json& radar,Vec2d own,double now_s,const std::string& observer,const std::string& selected_key,const std::string& requested_lock_key,bool available){
    Frame frame;const double nominal=number(radar,"rangeKm");frame.nominal_range_km=std::isfinite(nominal)?std::max(0.,nominal):0;
    if(!available||!flag(radar,"online")||!std::isfinite(own.x)||!std::isfinite(own.y)||!std::isfinite(now_s)){
        state=AutoRange{};return frame;
    }
    frame.online=true;const auto selected=canonical(selected_key),requested=canonical(requested_lock_key);
    const auto origin=scan_origin(radar,own);
    std::vector<Contact> measured;std::set<std::string> seen;double farthest=0;
    const auto contacts=radar.find("contacts");
    if(contacts!=radar.end()&&contacts->is_array())for(const auto& raw:*contacts){
        if(flag(raw,"passiveOnly")){++frame.passive_count;continue;}
        auto p=raw.find("state");if(flag(raw,"stale")||(p!=raw.end()&&p->is_object()&&p->contains("t")&&(!finite_member(*p,"t")||now_s-number(*p,"t")>5.||number(*p,"t")>now_s+.05))){++frame.stale_count;continue;}
        if(!measured_contact(raw,now_s)){++frame.invalid_count;continue;}
        Contact c;c.key=canonical(text(raw,"key",text(raw,"id")));if(!seen.insert(c.key).second)continue;
        c.offset_km={number(*p,"x")-origin.x,number(*p,"y")-origin.y};c.distance_km=c.offset_km.length();
        if(!std::isfinite(c.distance_km)||c.distance_km>1e12){++frame.invalid_count;continue;}
        c.bearing_deg=std::fmod(std::atan2(c.offset_km.x,c.offset_km.y)*180/PI+360,360.);
        c.name=text(raw,"name",c.key);c.kind=text(raw,"kind","ship");c.locked=flag(raw,"locked");c.selected=c.key==selected;c.enemy=flag(raw,"enemy");c.friendly=flag(raw,"friendly")||flag(raw,"mine");
        farthest=std::max(farthest,c.distance_km);measured.push_back(std::move(c));
    }
    const Contact* locked=nullptr;
    for(const auto& c:measured)if(c.locked&&c.key==requested){locked=&c;break;}
    if(!locked)for(const auto& c:measured)if(c.locked&&c.key==selected){locked=&c;break;}
    if(!locked)for(const auto& c:measured)if(c.locked&&c.key==state.locked_key){locked=&c;break;}
    if(!locked)for(const auto& c:measured)if(c.locked){locked=&c;break;}
    if(locked){frame.locked_key=locked->key;frame.locked_distance_km=locked->distance_km;}
    const double distance=locked?locked->distance_km:farthest;
    const double desired=nice_range(locked?std::max(.001,distance/.7):distance>0?distance/.85:std::max(.001,frame.nominal_range_km));
    const bool new_observer=!state.initialized||state.observer_id!=observer||now_s<state.last_time_s;
    const bool missing=!new_observer&&!locked&&!requested.empty()&&requested==state.locked_key;
    if(missing&&state.lock_missing_since_s<0)state.lock_missing_since_s=now_s;
    if(!missing)state.lock_missing_since_s=-1;
    // A missed scan immediately removes the plotted lock. Only the ruler
    // stays at its last scale briefly while the same track is requested.
    const bool hold_ruler=missing&&now_s-state.lock_missing_since_s<2.;
    if(hold_ruler){state.pending_range_km=0;state.pending_since_s=now_s;}
    else if(new_observer||state.locked_key!=frame.locked_key){state.range_km=desired;state.pending_range_km=0;state.pending_since_s=now_s;}
    else if(distance>state.range_km*(locked?.85:.98)){
        state.range_km=desired;state.pending_range_km=0;state.pending_since_s=now_s;
    }else if(desired<state.range_km&&distance<state.range_km*.28){
        if(state.pending_range_km!=desired){state.pending_range_km=desired;state.pending_since_s=now_s;}
        else if(now_s-state.pending_since_s>=2.){state.range_km=desired;state.pending_range_km=0;state.pending_since_s=now_s;}
    }else{state.pending_range_km=0;state.pending_since_s=now_s;}
    state.initialized=true;state.observer_id=observer;if(!hold_ruler)state.locked_key=frame.locked_key;state.last_time_s=now_s;
    frame.range_km=state.range_km;frame.ring_step_km=frame.range_km/4;frame.measured_count=measured.size();
    for(const auto& c:measured)if(c.distance_km>frame.range_km*(1+1e-12))++frame.outside_count;
    // Preserve the primary lock even when more than 512 other tracks are locked.
    // Then keep selected/other locked plots in source order, before background.
    std::vector<int> priority;priority.reserve(measured.size());
    for(const auto& c:measured)priority.push_back(c.key==frame.locked_key?0:c.locked||c.selected?1:2);
    for(int group:{0,1,2})for(size_t i=0;i<measured.size();++i){auto& c=measured[i];
        if(c.distance_km>frame.range_km*(1+1e-12)||priority[i]!=group)continue;
        if(frame.visible.size()>=512){++frame.budget_hidden_count;continue;}
        frame.visible.push_back(std::move(c));
    }
    return frame;
}
inline Json diagnostics(const Frame& f){return {{"online",f.online},{"displayRangeKm",f.range_km},{"ringSpacingKm",f.ring_step_km},{"detectorRangeKm",f.nominal_range_km},{"lockedKey",f.locked_key},{"lockedDistanceKm",f.locked_distance_km},{"mode",f.locked_key.empty()?"auto-overview":"auto-track"},{"orientation","inertial-y-up"},{"measuredContacts",f.measured_count},{"visibleContacts",f.visible.size()},{"outsideContacts",f.outside_count},{"passiveOnlyContacts",f.passive_count},{"staleContacts",f.stale_count},{"invalidContacts",f.invalid_count},{"budgetHiddenContacts",f.budget_hidden_count}};}
}
