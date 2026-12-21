#include "tracking.hpp"
#include "projectiles.hpp"
#include "navigation.hpp"
#include <set>
namespace moonflight {
std::string canonical_target_key(const std::string& key){if(key.empty()||key.find(':')!=std::string::npos)return key;return "ship:"+key;}
namespace {
bool fleet_telemetry(const Ship& observer,const Ship& body){
    return !is_orbital_debris(observer)&&!is_orbital_debris(body)&&observer.faction!="neutral"&&observer.faction==body.faction;
}
Json local_body_contact(const Ship& body){
    const bool debris=is_orbital_debris(body);
    return {{"key","ship:"+body.id},{"id",body.id},{"kind",debris?"debris":"ship"},{"name",body.name},
        {"faction",body.faction},{"friendly",!debris},{"orbitReady",true},{"state",state_to_json(body.state)},{"orbit",state_to_json(body.state)}};
}
std::string_view observation_text(const Json& value,std::string_view key,std::string_view fallback={}){auto found=value.find(key);return found!=value.end()&&found->is_string()?std::string_view(found->get_ref<const std::string&>()):fallback;}
void store_observation_text(Json& value,std::string_view text){if(!value.is_string()||value.get_ref<const std::string&>()!=text)value=std::string(text);}
void store_position_observation(Json& value,const State& measured,double time){
    // The normal sensor path already owns these seven sorted object nodes.
    // Retain them and replace only scalars. Noncanonical public inputs still
    // receive exactly the original rebuilt seven-key observation schema.
    static const char* keys[]={"omega","t","theta","vx","vy","x","y"};
    if(value.is_object()&&value.size()==7){auto& object=value.get_ref<Json::object_t&>();size_t index=0;bool canonical=true;for(const auto& field:object)if(field.first!=keys[index++]){canonical=false;break;}
        if(canonical){const double values[]={0,time,0,0,0,measured.x,measured.y};index=0;for(auto& field:object)field.second=values[index++];return;}
    }
    value=state_to_json({measured.x,measured.y,0,0,0,0,time});
}
}
bool radar_observations_available(const Ship& own){
    if(own.crashed||!flag(own.runtime,"radarEnabled",true))return false;
    const auto radar=own.runtime.find("radar");
    // Legacy saves may not yet contain their first power sample.
    return radar==own.runtime.end()||!radar->is_object()||flag(*radar,"online",true);
}
void invalidate_sensor_tracks(Simulation& sim,Ship& own){
    auto external=[&](const std::string& raw){
        const auto key=canonical_target_key(raw);if(key.empty()||key.rfind("body:",0)==0)return false;
        if(key.rfind("ship:",0)==0){auto* ship=sim.ship(key.substr(5));return !ship||(ship->id!=own.id&&!fleet_telemetry(own,*ship));}
        if(key.rfind("missile:",0)==0||key.rfind("projectile:",0)==0){auto offset=key.find(':');for(const auto& p:sim.projectiles)if(text(p,"id")==key.substr(offset+1)){return is_orbital_debris(own)||own.faction=="neutral"||projectile_faction(sim,p)!=own.faction;}}
        return true;
    };
    auto tracks=own.runtime.find("sensorTracks");if(tracks!=own.runtime.end()&&(!tracks->is_object()||!tracks->empty()))*tracks=Json::object();
    for(auto key:{"radarLockKey","automaticRadarLockKey"})if(own.runtime.contains(key)&&!text(own.runtime,key).empty())own.runtime[key]="";
    if(auto r=own.runtime.find("radar");r!=own.runtime.end()&&r->is_object()){
        r->erase("observerPositionKm");(*r)["online"]=false;(*r)["contacts"]=Json::array();(*r)["lockedCount"]=0;(*r)["predictionMode"]="offline";(*r)["predictionIntervalS"]=0.;
    }
    const bool selected=external(own.id==sim.player_id?sim.target_id:own.target_id);
    if(external(own.target_id))own.target_id.clear();
    if(own.id==sim.player_id&&selected){sim.target_id.clear();if(sim.mode=="target"||sim.mode=="anti-target"||sim.mode=="target-normal")sim.mode="hold";}
    if(auto p=own.runtime.find("maneuverPlan");p!=own.runtime.end()&&p->is_object()&&external(text(*p,"targetKey"))){
        if(own.id==sim.player_id&&flag(*p,"active"))maneuver_stop(sim,"雷达离线 · 目标轨道丢失，自动执行停止");
        (*p)["active"]=false;(*p)["status"]="雷达离线 · 目标轨道丢失";p->erase("targetKey");p->erase("arrivalTime");
    }
    if(auto p=own.runtime.find("rendezvous");p!=own.runtime.end()&&p->is_object()&&external(text(*p,"targetKey"))){
        if(flag(*p,"active"))cancel_rendezvous(sim,own.id,"雷达离线 · 目标丢失");
        *p={{"active",false},{"phase","cancelled"},{"reason","雷达离线 · 目标丢失"}};
    }
    if(auto p=own.runtime.find("navigation");p!=own.runtime.end()&&p->is_object()&&external(text(*p,"targetId"))){*p={{"active",false},{"status","雷达离线 · 目标丢失"}};own.runtime["commandThrottle"]=0.;}
    for(auto& part:own.parts)for(auto field:{"gunTargetKey","laserTargetKey","targetKey"})if(external(text(part,field))){
        if(std::string(field)=="gunTargetKey")part["gunFiring"]=false;
        if(std::string(field)=="laserTargetKey")part["laserFiring"]=false;
        part.erase(field);
    }
    own.runtime["infrared"]={{"signal",false},{"reason","Lock an enemy or incoming projectile target"}};
}
Json update_sensor_tracks(Simulation& sim,Ship& own,Json radar){
    if(!flag(own.runtime,"radarEnabled",true)||!flag(radar,"online")){
        invalidate_sensor_tracks(sim,own);radar["online"]=false;radar["searchOnline"]=false;radar["trackingOnline"]=false;radar["rangeKm"]=0.;radar["searchRangeKm"]=0.;radar["trackingRangeKm"]=0.;radar["loadW"]=0.;radar["contacts"]=Json::array();radar["lockedCount"]=0;
        radar["predictionIntervalS"]=0.;radar["predictionMode"]="offline";radar.erase("observerPositionKm");return radar;
    }
    radar["observerPositionKm"]={{"x",own.state.x},{"y",own.state.y}};
    auto& tracks=own.runtime["sensorTracks"];if(!tracks.is_object())tracks=Json::object();
    double strength=number(radar,"strength"),interval=flag(radar,"online")?std::clamp(18./std::max(.1,strength),.75,24.):120.;
    radar["predictionIntervalS"]=interval;radar["predictionMode"]=flag(radar,"online")?"radar":"passive";
    Json contacts=Json::array();std::vector<std::string_view> detected;
    auto& track_objects=tracks.get_ref<Json::object_t&>();
    // radar already owns this list. Process its entries in place and move the
    // resulting observations; copying value("contacts") first deep-copied the
    // whole list, and push_back(detection) copied every finished entry again.
    auto detections=radar.find("contacts");if(detections!=radar.end()){contacts.get_ref<Json::array_t&>().reserve(detections->size());detected.reserve(detections->size());}
    if(detections!=radar.end())for(auto& detection:*detections){
        auto key=observation_text(detection,"key");if(key.empty())continue;
        auto measured=state_from_json(detection.at("state"));auto at=track_objects.lower_bound(key);if(at==track_objects.end()||std::string_view(at->first)!=key)at=track_objects.emplace_hint(at,std::string(key),Json{});auto& track=at->second;
        const double echo=std::clamp(number(detection,"echoStrength",1),.0001,1.);
        double delay=flag(detection,"passiveOnly")?120.:std::clamp(interval/std::sqrt(echo),.75,120.);
        if(!track.is_object()||!track.contains("firstSeenS")||!flag(track,"detected",true)&&sim.time-number(track,"lastSeenS")>5||sim.time<number(track,"lastSeenS"))
            track={{"firstSeenS",sim.time},{"nextPredictionS",sim.time+delay},{"sampleCount",0},{"orbitReady",false}};
        if(!track.contains("displayId")){double next=number(own.runtime,"nextContactDisplayId",1);track["displayId"]=next;own.runtime["nextContactDisplayId"]=next+1;}
        track["lastSeenS"]=sim.time;track["detected"]=true;detected.emplace_back(at->first);
        store_observation_text(track["kind"],observation_text(detection,"kind","ship"));store_observation_text(track["id"],observation_text(detection,"id"));track["enemy"]=flag(detection,"enemy");track["incoming"]=flag(detection,"incoming");track["lastRelKm"]={{"x",measured.x-own.state.x},{"y",measured.y-own.state.y}};
        // Velocity comes from separate position observations, never target truth.
        if(!track.contains("sample")||sim.time-number(track["sample"],"t")>=.5){
            if(track.contains("sample")){
                auto previous=state_from_json(track["sample"]);double dt=sim.time-previous.t;
                auto acceleration=gravity(measured.x,measured.y,sim.time);
                State fitted{measured.x,measured.y,(measured.x-previous.x)/dt+acceleration.x*dt/2,(measured.y-previous.y)/dt+acceleration.y*dt/2,0,0,sim.time};
                track["fit"]=state_to_json(fitted);
            }
            store_position_observation(track["sample"],measured,sim.time);track["sampleCount"]=number(track,"sampleCount")+1;
        }
        double due=number(track,"lastPredictionS",number(track,"firstSeenS"))+delay;
        track["nextPredictionS"]=due;
        if(sim.time+1e-6>=due&&track.contains("fit")){
            track["orbit"]=track["fit"];track["orbitReady"]=true;track["lastPredictionS"]=sim.time;track["nextPredictionS"]=sim.time+delay;
        }
        store_position_observation(detection["state"],measured,sim.time);
        detection["orbitReady"]=flag(track,"orbitReady");detection["predictionIntervalS"]=delay;
        detection["predictionWaitS"]=std::max(0.,number(track,"nextPredictionS")-sim.time);
        if(flag(track,"orbitReady")){
            detection["orbit"]=track["orbit"];detection["lastPredictionS"]=track["lastPredictionS"];
            detection["predictionAgeS"]=std::max(0.,sim.time-number(track,"lastPredictionS"));
        }
        // Do not identify the design or report hull/crew/weapon condition.
        const bool is_missile=observation_text(detection,"kind")=="missile";
        const std::string display_num=std::to_string(int(number(track,"displayId")));
        if(is_missile)detection["name"]=flag(detection,"incoming")?"来袭 KKV "+display_num:flag(detection,"enemy")?"敌方 KKV "+display_num:"中立 KKV "+display_num;
        else detection["name"]=flag(detection,"enemy")?"敌方接触 "+display_num:"中立接触 "+display_num;
        contacts.push_back(std::move(detection));
    }
    // Views refer to persistent map keys, not moved detection strings. Detected
    // tracks just received lastSeenS=time and cannot expire in this cleanup.
    std::sort(detected.begin(),detected.end());
    for(auto it=tracks.begin();it!=tracks.end();)if(sim.time-number(it.value(),"lastSeenS")>600)it=tracks.erase(it);else{if(!std::binary_search(detected.begin(),detected.end(),std::string_view(it.key())))it.value()["detected"]=false;++it;}
    radar["contacts"]=std::move(contacts);return radar;
}
Json known_contacts(const Simulation& sim,const std::string& observer_id){
    const auto* observer=observer_id.empty()?sim.player():sim.ship(observer_id);Json out=Json::array();if(!observer)return out;
    for(const auto& ship:sim.ships)if(!ship.crashed&&(ship.id==observer->id||fleet_telemetry(*observer,ship)))
        out.push_back(local_body_contact(ship));
    for(const auto& p:sim.projectiles)if(selectable_projectile(p)){
        if(!is_orbital_debris(*observer)&&observer->faction!="neutral"&&projectile_faction(sim,p)==observer->faction)
            out.push_back({{"key","missile:"+text(p,"id")},{"id",text(p,"id")},{"kind","missile"},{"name","友军 KKV "+text(p,"id")},{"friendly",true},{"orbitReady",true},{"state",p.value("state",p.value("s",Json::object()))},{"orbit",p.value("state",p.value("s",Json::object()))}});
    }
    if(!radar_observations_available(*observer))return out;
    const auto radar=observer->runtime.find("radar");
    if(radar==observer->runtime.end())return out;
    const auto contacts=radar->find("contacts");
    if(contacts==radar->end()||contacts->empty())return out;
    // Keep every local entry in its original position, then append the first
    // measurement for each raw key. Reserve before borrowing local key views.
    // The other views point into the observer's immutable sensor snapshot.
    out.get_ref<Json::array_t&>().reserve(out.size()+contacts->size());
    std::set<std::string_view> seen;
    for(const auto& local:out)seen.insert(observation_text(local,"key"));
    for(const auto& contact:*contacts){
        if(!seen.insert(observation_text(contact,"key")).second)continue;
        out.push_back(contact);
        auto& stored=out.back();
        stored["friendly"]=false;
        stored["faction"]=flag(stored,"enemy")?"enemy":"neutral";
    }
    return out;
}
Json known_contact(const Simulation& sim,const std::string& key,const std::string& observer_id){
    const auto canonical=canonical_target_key(key);const auto* observer=observer_id.empty()?sim.player():sim.ship(observer_id);if(!observer)return nullptr;
    // Preserve known_contacts' exact precedence: live friendly ship, friendly
    // selectable projectile, then the first measured radar contact. A single
    // lookup need not construct/copy every unrelated fleet contact.
    if(canonical.rfind("ship:",0)==0)for(const auto& ship:sim.ships)if(!ship.crashed&&(ship.id==observer->id||fleet_telemetry(*observer,ship))&&canonical=="ship:"+ship.id)
        return local_body_contact(ship);
    if(canonical.rfind("missile:",0)==0)for(const auto& p:sim.projectiles)if(canonical=="missile:"+text(p,"id")&&selectable_projectile(p)){
        if(!is_orbital_debris(*observer)&&observer->faction!="neutral"&&projectile_faction(sim,p)==observer->faction)
            return {{"key",canonical},{"id",text(p,"id")},{"kind","missile"},{"name","友军 KKV "+text(p,"id")},{"friendly",true},{"orbitReady",true},{"state",p.value("state",p.value("s",Json::object()))},{"orbit",p.value("state",p.value("s",Json::object()))}};
    }
    if(!radar_observations_available(*observer))return nullptr;
    const auto radar=observer->runtime.find("radar");if(radar!=observer->runtime.end()&&radar->is_object()){auto contacts=radar->find("contacts");if(contacts!=radar->end()&&contacts->is_array())for(const auto& entry:*contacts)if(text(entry,"key")==canonical){auto contact=entry;contact["friendly"]=false;contact["faction"]=flag(contact,"enemy")?"enemy":"neutral";return contact;}}
    return nullptr;
}
Json known_orbit_contacts(const Simulation& sim,const std::string& observer_id){
    Json out=Json::array();std::set<std::string> included;
    for(auto contact:known_contacts(sim,observer_id))if(flag(contact,"orbitReady")&&contact.contains("orbit")){
        contact["stale"]=false;included.insert(text(contact,"key"));out.push_back(std::move(contact));
    }
    const auto* observer=observer_id.empty()?sim.player():sim.ship(observer_id);if(!observer)return out;
    if(!radar_observations_available(*observer))return out;
    const auto tracks=observer->runtime.value("sensorTracks",Json::object());
    for(const auto& item:tracks.items()){
        const auto& track=item.value();if(included.count(item.key())||!flag(track,"orbitReady")||!track.contains("orbit"))continue;
        double age=sim.time-number(track,"lastSeenS");if(age<0||age>600)continue;
        bool enemy=flag(track,"enemy");const auto kind=text(track,"kind","ship");out.push_back({{"key",item.key()},{"id",text(track,"id")},{"kind",kind},
            {"name",std::string(kind=="missile"?(enemy?"敌方 KKV ":"中立 KKV "):(enemy?"敌方接触 ":"中立接触 "))+std::to_string(int(number(track,"displayId")))},
            {"faction",enemy?"enemy":"neutral"},{"friendly",false},{"stale",true},{"orbitReady",true},
            {"orbit",track["orbit"]},{"predictionAgeS",std::max(0.,sim.time-number(track,"lastPredictionS"))}});
    }
    return out;
}
bool target_orbit_available(const Simulation& sim,const std::string& key,const std::string& observer){if(key.rfind("body:",0)==0)return true;auto c=known_contact(sim,key,observer);return !c.is_null()&&flag(c,"orbitReady");}
}
