#include "kkv_intercept.hpp"

namespace moonflight {
KkvApproach plan_kkv_approach(State craft,State observation,double budget,double accel,double turn_rate,
                              double horizon,double capture_radius,double turn_dv_per_rad){
    KkvApproach best;
    if(!std::isfinite(budget)||!std::isfinite(accel)||!std::isfinite(turn_rate)||
       !std::isfinite(horizon)||!std::isfinite(capture_radius)||!std::isfinite(turn_dv_per_rad)||
       budget<0||accel<0||turn_rate<=0||horizon<=0||capture_radius<0||turn_dv_per_rad<0||
       std::abs(craft.t-observation.t)+horizon>1e7)return best;
    const auto current_target=conic_state_at(observation,craft.t);
    const Vec2d initial{current_target.x-craft.x,current_target.y-craft.y};
    const Vec2d relative_velocity{current_target.vx-craft.vx,current_target.vy-craft.vy};
    // Include the unpowered closest pass explicitly. Geometric sampling alone
    // can miss a metre-wide target travelling several kilometres per second.
    const double vv=relative_velocity.dot(relative_velocity);
    const double closest=vv>1e-18?std::clamp(-initial.dot(relative_velocity)/vv,0.,horizon):0.;
    auto sample=[&](double t){
        const auto own=conic_state_at(craft,craft.t+t),goal=conic_state_at(observation,craft.t+t);
        const Vec2d displacement{(goal.x-own.x)*1000,(goal.y-own.y)*1000};
        const double distance=displacement.length();
        KkvApproach p;
        if(!std::isfinite(distance))return p;
        p.valid=true;p.time_s=t;p.direction=distance>0?displacement/distance:Vec2d{};
        const double slew=distance>capture_radius?std::abs(wrap_angle(std::atan2(p.direction.y,p.direction.x)-craft.theta))/turn_rate:0.;
        const double available_time=std::max(0.,t-slew);
        if(distance>capture_radius&&accel>0&&available_time>0){
            const double motor_budget=std::max(0.,budget-slew*turn_rate*turn_dv_per_rad);
            const double maximum_dv=std::min(motor_budget,accel*available_time);
            // Full acceleration for u/a seconds, then coast to t. Solve
            // d = u*(T - u/(2a)) using the numerically stable smaller root.
            const double discriminant=available_time*available_time-2*distance/accel;
            const double desired=discriminant>=0?2*distance/(available_time+std::sqrt(discriminant)):maximum_dv;
            p.burn_dv_ms=std::min(maximum_dv,desired);
        }
        const double covered=p.burn_dv_ms>0?p.burn_dv_ms*(available_time-p.burn_dv_ms/(2*accel)):0.;
        p.miss_m=std::max(0.,distance-covered);
        p.reachable=p.miss_m<=capture_radius+1e-7;
        const Vec2d crossing{(own.vx-goal.vx)*1000,(own.vy-goal.vy)*1000};
        p.relative_speed_ms=(crossing+p.direction*p.burn_dv_ms).length();
        return p;
    };
    if(closest>0){auto coast=sample(closest);if(coast.valid&&coast.reachable&&coast.burn_dv_ms==0)return coast;}
    double previous=0;
    for(double t=std::min(.1,horizon);;t=std::min(horizon,t*1.5)){
        auto candidate=sample(t);
        if(candidate.valid&&candidate.reachable){
            double lo=previous,hi=t;
            for(int i=0;i<8;++i){const double mid=(lo+hi)*.5;auto trial=sample(mid);if(trial.valid&&trial.reachable){hi=mid;candidate=trial;}else lo=mid;}
            // A slightly later pass commonly permits an initial burn followed
            // by a coast, leaving propellant for terminal course corrections.
            const auto economical=sample(std::min(horizon,candidate.time_s*1.35));
            if(economical.valid&&economical.reachable&&economical.burn_dv_ms<candidate.burn_dv_ms*.85)return economical;
            return candidate;
        }
        if(candidate.valid&&(!best.valid||candidate.miss_m<best.miss_m))best=candidate;
        if(t>=horizon)break;
        previous=t;
    }
    return best;
}

Vec2d steer_kkv_intercept(Json& p,State& state,const State& observation,const Json& weapon,bool terminal,double dt){
    p["burning"]=false;
    if(dt<=0)return {};
    double fuel=number(p,"remainingDvMS");
    const double acceleration=number(weapon,"accelerationMS2",50),turn_rate=number(weapon,"turnRate",.3);
    if(!p.contains("interceptPlan")||state.t>=number(p["interceptPlan"],"replanAt")||
       flag(p["interceptPlan"],"terminal")!=terminal){
        const double horizon=number(p,"maxAgeS",5400)-number(p,"age");
        auto pass=plan_kkv_approach(state,observation,fuel,acceleration,turn_rate,horizon,std::max(.1,number(p,"radiusM")*.5),std::max(.001,number(weapon,"height")*.25));
        if(!pass.valid){p.erase("interceptPlan");p["propulsionPhase"]="coast";return {};}
        // Re-evaluate new observations during cruise without wasting propellant
        // on sub-m/s micro-pulses that would continuously interrupt coast warp.
        const bool midcourse_coast=!terminal&&pass.time_s>25.&&pass.reachable&&pass.burn_dv_ms<.5;
        const double planned_burn=midcourse_coast?0.:pass.burn_dv_ms;
        const double delay=midcourse_coast?std::clamp(pass.time_s*.25,10.,45.):std::clamp(pass.time_s*.18,.15,terminal?2.:10.);
        const double heading=std::atan2(pass.direction.y,pass.direction.x)+(terminal?0.:number(p,"aimBias")*.1);
        p["interceptPlan"]={{"heading",heading},{"burnLeftMS",planned_burn},{"timeToPassS",pass.time_s},{"missM",pass.miss_m},
            {"replanAt",state.t+delay},{"terminal",terminal},{"reachable",pass.reachable}};
    }
    auto& plan=p["interceptPlan"];
    const double burn=number(plan,"burnLeftMS");
    if(burn<=1e-6){p["propulsionPhase"]=flag(plan,"reachable")?"coast":"closest-pass";return {};}
    const double heading=number(plan,"heading");
    const double turn_cost=std::max(.001,number(weapon,"height")*.25);
    const double max_turn=std::min(turn_rate*dt,fuel/turn_cost);
    const double turn=std::clamp(wrap_angle(heading-state.theta),-max_turn,max_turn);
    state.theta=wrap_angle(state.theta+turn);p["aimAngle"]=heading;
    const double attitude=std::abs(turn)*turn_cost;
    fuel=std::max(0.,fuel-attitude);
    const bool aligned=std::abs(wrap_angle(heading-state.theta))<.035;
    const double delivered=aligned?std::min({acceleration*dt,fuel,burn}):0.;
    const double spent=attitude+delivered;
    p["remainingDvMS"]=std::max(0.,fuel-delivered);
    p["massKg"]=std::max(number(p,"dryMassKg"),number(p,"massKg")*std::exp(-spent/(G0*number(p,"ispSeconds",400))));
    plan["burnLeftMS"]=std::max(0.,burn-delivered);
    p["burning"]=delivered>0.;
    p["propulsionPhase"]=aligned?(flag(plan,"reachable")?"intercept-burn":"closest-pass"):"turning";
    const double a=delivered/(dt*1000.);
    return {std::cos(state.theta)*a,std::sin(state.theta)*a};
}

double kkv_estimated_hit_fraction(const KkvApproach& p,double radius,double age,double echo){
    if(!p.valid||!std::isfinite(radius)||radius<=0||!std::isfinite(age)||!std::isfinite(echo))return 0.;
    // 2D game model: normally distributed cross-track error. Echo sets a
    // 2 m observation floor and 0.15 m/s unmodelled transverse drift; target
    // motion during the unobserved interval broadens the predicted corridor.
    const double sigma=(2.+.15*(std::max(0.,age)+p.time_s))/std::sqrt(std::clamp(echo,.01,1.));
    const double width=std::sqrt(2.)*sigma;
    return std::clamp(.5*(std::erf((radius-p.miss_m)/width)-std::erf((-radius-p.miss_m)/width)),0.,1.);
}
}
