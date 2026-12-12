#pragma once
#include "common.hpp"

namespace moonflight {

// Immutable coefficients for one normalized definition. Rebuild this value at
// the same boundary that replaces the owning resource definition.
struct ThermalDefinition {
    bool engine=false,weapon=false,laser=false;
    double dry_mass=1,specific_heat=700;
    double weapon_fraction=.06,weapon_tau=45,weapon_body_cutoff=850;
    double weapon_damage=900,weapon_critical=1250;
    double nozzle_fraction=.035,nozzle_tau=90,engine_body_cutoff=875;
    double nozzle_cutoff=1500,nozzle_damage=1600,nozzle_critical=2100,engine_critical=1500;
    double nozzle_heat_share=.85,nozzle_area_fraction=.18,nozzle_emissivity=.65;

    explicit ThermalDefinition(const Json& d){
        const auto category=text(d,"category");const bool rcs=category=="rcs",ntr=d.contains("ntrVariant");
        engine=category=="engine"||rcs;weapon=d.contains("gunId")||d.contains("laserId");laser=d.contains("laserId");
        dry_mass=number(d,"dryMassKg",1);specific_heat=number(d,"heatCapacityJKgK",700);
        weapon_fraction=std::clamp(number(d,"thermalLocalCapacityFraction",laser?.12:text(d,"gunId")=="railgun"?.08:d.contains("ciwsVariant")?.01:.06),.005,.35);
        weapon_tau=std::max(.1,number(d,"thermalLocalEqualizationS",laser?10:45));
        weapon_body_cutoff=number(d,"thermalBodyCutoffK",laser?430:850);
        weapon_damage=number(d,"thermalBodyDamageK",laser?500:900);weapon_critical=number(d,"thermalBodyCriticalK",laser?800:1250);
        nozzle_fraction=std::clamp(number(d,"nozzleCapacityFraction",rcs?.06:ntr?.025:.035),.005,.25);
        nozzle_tau=std::max(.1,number(d,"nozzleEqualizationS",rcs?35:ntr?180:90));
        engine_body_cutoff=number(d,"engineBodyCutoffK",number(d,"damageTemperatureK",ntr?1100:rcs?900:950)-75);
        nozzle_cutoff=number(d,"nozzleCutoffK",rcs?1200:ntr?1750:1500);
        nozzle_damage=number(d,"nozzleDamageK",nozzle_cutoff+100);
        nozzle_critical=number(d,"nozzleCriticalK",nozzle_damage+500);
        engine_critical=number(d,"criticalTemperatureK",ntr?1800:1500);
        nozzle_heat_share=std::clamp(number(d,"nozzleHeatShare",.85),0.,1.);
        nozzle_area_fraction=std::clamp(number(d,"nozzleRadiatingAreaFraction",.18),0.,.5);
        nozzle_emissivity=number(d,"nozzleEmissivity",.65);
    }
    double capacity(const Json& p) const {return std::max(1.,dry_mass*specific_heat+number(p,"fuelKg")*1800);}
    double local_fraction() const {return engine?nozzle_fraction:weapon?weapon_fraction:0.;}
};

// A synchronous resource-pass scratchpad, never shared with another writer.
// Every operation retains the old arithmetic order. Telemetry is evaluated at
// its original call, including deliberately stale values after a later mean
// clamp; only JSON materialization is deferred. flush()/pull() delimit external
// helpers that read or modify any of these fields.
class ThermalScratch {
public:
    ThermalScratch(const Json& p,const ThermalDefinition& definition):definition_(&definition){pull(p);}
    const ThermalDefinition& definition() const {return *definition_;}
    void rebind(const ThermalDefinition& definition){definition_=&definition;}
    double mean_temperature() const {return mean_;}
    void set_mean_temperature(double value){mean_=value;dirty_|=Mean;}
    void set_weapon_excess(double value){weapon_excess_=value;dirty_|=WeaponExcess;}
    double weapon_local_temperature(double capacity) const {return mean_+(definition_->weapon?weapon_excess_/(std::max(1.,capacity)*definition_->weapon_fraction):0);}
    double weapon_body_temperature(double capacity) const {return mean_-(definition_->weapon?weapon_excess_/(std::max(1.,capacity)*(1-definition_->weapon_fraction)):0);}
    double nozzle_temperature(double capacity) const {return mean_+nozzle_excess_/(std::max(1.,capacity)*definition_->nozzle_fraction);}
    double engine_body_temperature(double capacity) const {return mean_-nozzle_excess_/(std::max(1.,capacity)*(1-definition_->nozzle_fraction));}
    double body_temperature(double capacity) const {return definition_->engine?engine_body_temperature(capacity):weapon_body_temperature(capacity);}

    void update_weapon_telemetry(double capacity){
        if(!definition_->weapon)return;
        weapon_body_=weapon_body_temperature(capacity);weapon_local_=weapon_local_temperature(capacity);
        dirty_|=WeaponBody|(definition_->laser?Optic:Barrel);
        // A definition may be explicitly rebound in this pass. Retain both
        // original telemetry keys if calls occurred for both weapon types.
        if(definition_->laser)optic_=weapon_local_;else barrel_=weapon_local_;
    }
    void update_engine_telemetry(double capacity){nozzle_=nozzle_temperature(capacity);engine_body_=engine_body_temperature(capacity);dirty_|=Nozzle|EngineBody;}
    void apply_weapon_body_heat(double capacity,double joules){
        capacity=std::max(1.,capacity);mean_=mean_+joules/capacity;dirty_|=Mean;
        if(definition_->weapon){weapon_excess_=weapon_excess_-definition_->weapon_fraction*joules;dirty_|=WeaponExcess;update_weapon_telemetry(capacity);}
    }
    void apply_weapon_local_heat(double capacity,double joules){
        capacity=std::max(1.,capacity);mean_=mean_+joules/capacity;dirty_|=Mean;
        if(definition_->weapon){weapon_excess_=weapon_excess_+(1-definition_->weapon_fraction)*joules;dirty_|=WeaponExcess;update_weapon_telemetry(capacity);}
    }
    void apply_engine_body_heat(double capacity,double joules){
        capacity=std::max(1.,capacity);mean_=mean_+joules/capacity;nozzle_excess_=nozzle_excess_-definition_->nozzle_fraction*joules;
        dirty_|=Mean|NozzleExcess;update_engine_telemetry(capacity);
    }
    void apply_engine_nozzle_heat(double capacity,double joules){
        capacity=std::max(1.,capacity);mean_=mean_+joules/capacity;nozzle_excess_=nozzle_excess_+(1-definition_->nozzle_fraction)*joules;
        dirty_|=Mean|NozzleExcess;update_engine_telemetry(capacity);
    }
    void apply_body_heat(double capacity,double joules){if(definition_->engine)apply_engine_body_heat(capacity,joules);else apply_weapon_body_heat(capacity,joules);}
    void advance_weapon(double capacity,double dt,bool never){
        if(!definition_->weapon)return;
        const double before=weapon_excess_,after=before*std::exp(-std::max(0.,dt)/definition_->weapon_tau);
        weapon_excess_=after;weapon_to_body_=dt>0?(before-after)/dt:0;dirty_|=WeaponExcess|WeaponTransfer;update_weapon_telemetry(capacity);
        if(never){weapon_trip_=false;dirty_|=WeaponTrip;}
        else if(weapon_trip_&&weapon_local_temperature(capacity)<(has_weapon_cutoff_?weapon_cutoff_:(definition_->laser?450:1200))-(definition_->laser?30:120)&&weapon_body_temperature(capacity)<definition_->weapon_body_cutoff-(definition_->laser?20:80)){weapon_trip_=false;dirty_|=WeaponTrip;}
    }
    void advance_engine(double capacity,double dt,bool never){
        if(!definition_->engine)return;
        if(never){mean_=285.;nozzle_excess_=0.;engine_trip_=false;nozzle_to_body_=0.;dirty_|=Mean|NozzleExcess|EngineTrip|NozzleTransfer;update_engine_telemetry(capacity);return;}
        const double before=nozzle_excess_,after=before*std::exp(-std::max(0.,dt)/definition_->nozzle_tau);
        nozzle_excess_=after;nozzle_to_body_=dt>0?(before-after)/dt:0.;dirty_|=NozzleExcess|NozzleTransfer;update_engine_telemetry(capacity);
    }
    void update_engine_protection(double capacity,bool never){
        if(!definition_->engine)return;update_engine_telemetry(capacity);
        if(never){engine_trip_=false;dirty_|=EngineTrip;return;}
        const double body=engine_body_temperature(capacity),nozzle=nozzle_temperature(capacity),body_limit=definition_->engine_body_cutoff,nozzle_limit=definition_->nozzle_cutoff;
        if(body>=body_limit||nozzle>=nozzle_limit){engine_trip_=true;dirty_|=EngineTrip;}
        else if(engine_trip_&&body<body_limit-100&&nozzle<nozzle_limit-150){engine_trip_=false;dirty_|=EngineTrip;}
        if(body>=definition_->engine_critical||nozzle>=definition_->nozzle_critical){engine_failed_=true;dirty_|=EngineFailed;}
    }

    void flush(Json& p){
        if(dirty_&Mean)p["temperatureK"]=mean_;
        if(dirty_&WeaponExcess)p["weaponLocalExcessJ"]=weapon_excess_;
        if(dirty_&NozzleExcess)p["engineNozzleExcessJ"]=nozzle_excess_;
        if(dirty_&WeaponBody)p["weaponBodyTemperatureK"]=weapon_body_;
        if(dirty_&Optic)p["opticTemperatureK"]=optic_;
        if(dirty_&Barrel)p["barrelTemperatureK"]=barrel_;
        if(dirty_&EngineBody)p["engineBodyTemperatureK"]=engine_body_;
        if(dirty_&Nozzle)p["nozzleTemperatureK"]=nozzle_;
        if(dirty_&WeaponTransfer)p["weaponLocalToBodyW"]=weapon_to_body_;
        if(dirty_&NozzleTransfer)p["engineNozzleToBodyW"]=nozzle_to_body_;
        if(dirty_&WeaponTrip)p["weaponThermalTrip"]=weapon_trip_;
        if(dirty_&EngineTrip)p["engineThermalTrip"]=engine_trip_;
        if(dirty_&EngineFailed)p["engineThermalFailed"]=engine_failed_;
        dirty_=0;
    }
    void pull(const Json& p){
        if(dirty_)throw std::logic_error("Flush thermal scratch before an external writer/pull");
        mean_=number(p,"temperatureK",285);weapon_excess_=number(p,"weaponLocalExcessJ");nozzle_excess_=number(p,"engineNozzleExcessJ");
        weapon_trip_=flag(p,"weaponThermalTrip");engine_trip_=flag(p,"engineThermalTrip");engine_failed_=flag(p,"engineThermalFailed");
        auto cutoff=p.find("weaponThermalCutoffK");has_weapon_cutoff_=cutoff!=p.end()&&cutoff->is_number();weapon_cutoff_=has_weapon_cutoff_?cutoff->get<double>():0.;
    }
private:
    enum : uint32_t {Mean=1u<<0,WeaponExcess=1u<<1,NozzleExcess=1u<<2,WeaponBody=1u<<3,Optic=1u<<4,Barrel=1u<<5,EngineBody=1u<<6,Nozzle=1u<<7,WeaponTransfer=1u<<8,NozzleTransfer=1u<<9,WeaponTrip=1u<<10,EngineTrip=1u<<11,EngineFailed=1u<<12};
    const ThermalDefinition* definition_;
    double mean_=285,weapon_excess_=0,nozzle_excess_=0,weapon_cutoff_=0;
    double weapon_body_=0,weapon_local_=0,optic_=0,barrel_=0,nozzle_=0,engine_body_=0,weapon_to_body_=0,nozzle_to_body_=0;
    bool weapon_trip_=false,engine_trip_=false,engine_failed_=false,has_weapon_cutoff_=false;
    uint32_t dirty_=0;
};
}
