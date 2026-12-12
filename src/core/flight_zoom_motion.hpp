#pragma once
#include "core/common.hpp"
#include "core/view_zoom.hpp"

namespace moonflight {
// Pan is in ship-local metres. Screen offsets point right and down.
class FlightZoomMotion {
    double start_log_=0, goal_=0, last_scale_=0, elapsed_=0, duration_=0;
    Vec2d anchor_, last_pan_;
public:
    bool active() const { return duration_>0; }
    void cancel(){ duration_=0; }

    void request(double scale,Vec2d pan,Vec2d screen_offset,double detents) {
        if(!std::isfinite(detents)||detents==0)return;
        if(scale!=last_scale_||pan.x!=last_pan_.x||pan.y!=last_pan_.y)cancel();
        const double base=active()?goal_:scale;
        goal_=clamp_view_scale(base*std::pow(1.15,std::clamp(detents,-256.,256.)));
        const double distance=std::abs(std::log(goal_/scale));
        if(distance<1e-12){cancel();return;}
        start_log_=std::log(scale);
        last_scale_=scale;last_pan_=pan;anchor_=screen_offset;elapsed_=0;
        // One detent settles in 135 ms. Rapid scrolling increases travel time
        // in proportion to the remaining logarithmic distance.
        duration_=std::max(.135,distance*.5);
    }

    bool advance(double seconds,double& scale,Vec2d& pan) {
        if(!active())return false;
        if(scale!=last_scale_||pan.x!=last_pan_.x||pan.y!=last_pan_.y){cancel();return false;}
        if(!std::isfinite(seconds)||seconds<=0)return false;
        elapsed_=std::min(duration_,elapsed_+seconds);
        const double remaining=1.-elapsed_/duration_;
        const double goal_log=std::log(goal_);
        const double ideal_log=goal_log+(start_log_-goal_log)*remaining*remaining;
        const double current_log=std::log(scale);
        // Advance the easing clock in real time, while limiting a single
        // presented jump after a stall to about thirteen percent.
        const double next_log=std::clamp(ideal_log,current_log-.12,current_log+.12);
        const double next=elapsed_==duration_&&next_log==goal_log?goal_:std::exp(next_log);
        const double delta=1./scale-1./next;
        pan.x+=anchor_.x*delta;pan.y-=anchor_.y*delta;
        scale=last_scale_=next;last_pan_=pan;
        if(scale==goal_)cancel();
        return true;
    }
};
}
