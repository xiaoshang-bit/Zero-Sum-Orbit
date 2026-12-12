#pragma once
#include "navigation_display.hpp"
#include <stdexcept>

namespace moonflight::navigation_display {
inline Json regression_checks(){
    size_t checks=0;auto require=[&](bool yes,const char* reason){++checks;if(!yes)throw std::runtime_error(std::string("Navigation display: ")+reason);};
    auto distance=[&](const Curve& curve,Vec2d at,double time){
        auto next=std::upper_bound(curve.points.begin(),curve.points.end(),time,[](double t,const Sample& p){return t<p.time;});
        if(next==curve.points.begin())return (at-next->screen).length();
        if(next==curve.points.end())return (at-curve.points.back().screen).length();
        return distance_to_segment(at,(next-1)->screen,next->screen);
    };
    const auto earth=body("earth",0.);auto source=circular_state("earth",400.,.35);
    source.vx=earth.vx+(source.vx-earth.vx)*1.025;source.vy=earth.vy+(source.vy-earth.vy)*1.025;
    const auto untouched=state_to_json(source);const double period=number(orbital_elements(source,"earth"),"period");
    double maximum_error=0,maximum_current_error=0,fixed_grid_error=0;Json cases=Json::array();
    for(double span:{19000.,200.,20.}){
        const double middle=source.t+period*.271;const auto state=conic_state_at(source,middle,"earth");const auto future=body("earth",middle);
        const Vec2d center=span>1000?Vec2d{earth.x,earth.y}:Vec2d{earth.x+(state.x-future.x),earth.y+(state.y-future.y)};
        Frame frame{{center,1600.,900.,span},"earth",0.};const auto curve=conic(source,"earth",source.t+period,frame);
        OrbitDisplayCurve guarded;require(orbit_display_conic(source,0.,frame.camera.scale(),guarded)&&guarded.closed,"the production green-orbit guard accepts this real ellipse");
        const auto green=current_curve(source,0.,frame.camera,guarded);
        require(green.adaptive&&!green.limited&&green.maximum_visible_error_bound<=.250001,"the actual green draw/pick helper refines only the visible closed arc within a quarter pixel");
        const auto forecast=orbit_path(source,32);const auto fallback_green=current_curve(forecast,frame.camera);
        require(forecast.closed&&!forecast.impacted&&fallback_green.adaptive&&fallback_green.points.size()==green.points.size(),"closed fallback forecasts use the same visible ellipse without changing their event decision or epoch");
        require(curve.points.size()>2&&curve.points.size()<8500&&!curve.limited,"visible closed orbit obtains a finite, uncapped adaptive curve");
        require(curve.maximum_visible_error_bound<=.300001,"accepted visible conic chords retain the declared screen error bound");
        size_t visible=0;double error=0,current_error=0;
        auto inspect=[&](double epoch){const auto screen=frame.screen(conic_state_at(source,epoch,"earth"));if(!frame.camera.visible(screen,0,0))return;++visible;error=std::max(error,distance(curve,screen,epoch));double nearest=INFINITY;for(size_t i=1;i<green.points.size();++i)nearest=std::min(nearest,distance_to_segment(screen,frame.camera.project(green.points[i-1]),frame.camera.project(green.points[i])));current_error=std::max(current_error,nearest);};
        for(int i=0;i<=1024;++i)inspect(source.t+period*double(i)/1024);
        const double half=std::min(period*.2,span/std::max(1.,std::hypot(state.vx-future.vx,state.vy-future.vy)));
        for(int i=0;i<=512;++i)inspect(std::clamp(middle+half*(2.*i/512-1.),source.t,source.t+period));
        require(visible>10&&error<.33,"independent dense propagation stays subpixel on wide and deep-zoom visible arcs");
        require(current_error<.3,"independent dense exact propagation bounds the actual green displayed arc and its picking curve");
        maximum_current_error=std::max(maximum_current_error,current_error);maximum_error=std::max(maximum_error,error);cases.push_back({{"spanKm",span},{"samples",curve.points.size()},{"currentOrbitVisibleSamples",green.points.size()},{"currentOrbitMaximumErrorPixels",current_error},{"evaluations",curve.evaluations},{"visibleDenseChecks",visible},{"maximumErrorPixels",error}});
    }
    {
        const auto circle=circular_state("earth",400.,0.);const double radius=earth.r+400.,angle=PI/768.;const Vec2d at{earth.x+radius*std::cos(angle),earth.y+radius*std::sin(angle)};
        const celestial_map::Projection camera{at,1600.,900.,20.};OrbitDisplayCurve guarded;
        require(orbit_display_conic(circle,0.,camera.scale(),guarded)&&guarded.closed,"the deepest counterfactual uses the original production 768-segment grid");
        const auto green=current_curve(circle,0.,camera,guarded);double improved=INFINITY;const Vec2d middle{800,450};
        fixed_grid_error=INFINITY;for(size_t i=1;i<guarded.points.size();++i)fixed_grid_error=std::min(fixed_grid_error,distance_to_segment(middle,camera.project(guarded.points[i-1]),camera.project(guarded.points[i])));
        for(size_t i=1;i<green.points.size();++i)improved=std::min(improved,distance_to_segment(middle,camera.project(green.points[i-1]),camera.project(green.points[i])));
        require(fixed_grid_error>2.&&improved<.3,"a real 20km close-up removes the old multi-pixel green chord error without changing the ellipse");
    }
    require(state_to_json(source)==untouched,"drawing samples do not change the physical state");
    {
        Frame frame{{{earth.x,earth.y},1600.,900.,1800.},"earth",0.};const double epoch=123456.;const auto future=body("earth",epoch);
        State at{future.x+1,future.y-2,future.vx,future.vy,0,0,epoch};const auto pixel=frame.screen(at);
        require(std::abs(pixel.x-800.5)<1e-8&&std::abs(pixel.y-451.)<1e-8,"a future node is translated into the selected Earth frame before projection");
        Frame solar=frame;solar.reference=celestial_root_id();const auto sun=body(solar.reference,0.);solar.camera.center={sun.x,sun.y};solar.camera.span=1e9;
        require((solar.screen(at)-pixel).length()>1.,"switching to the root frame retains the real inertial node rather than an Earth-frozen site");
    }
    {
        Frame frame{{{9e11+1.,-8e11+1.5},1600.,900.,10.},celestial_root_id(),0.};
        State a{9e11,-8e11,.2,.1,0,0,0},b{9e11+2,-8e11+3,.6,.9,0,0,10};Curve curve;append_hermite(curve,a,b,frame,2,true);
        require(!curve.limited&&curve.points.size()>2,"numerical samples receive bounded screen refinement");
        double error=0;for(int i=0;i<=1024;++i){const double u=double(i)/1024,u2=u*u,u3=u2*u;
            const Vec2d offset=Vec2d{2,3}*(-2*u3+3*u2)+Vec2d{.2,.1}*(10*(u3-2*u2+u))+Vec2d{.6,.9}*(10*(u3-u2));
            const Vec2d pixel{800+(a.x-frame.camera.center.x+offset.x)*90,450-(a.y-frame.camera.center.y+offset.y)*90};
            error=std::max(error,distance(curve,pixel,u*10));
        }
        require(error<.35,"Hermite uses original velocities and subtracts huge origins before screen conversion");maximum_error=std::max(maximum_error,error);
        require(curve.points.front().time==a.t&&curve.points.back().time==b.t,"the exact numerical segment endpoints retain their epochs");
        for(const auto& p:curve.points)require(p.stage==2&&p.planned,"refinement preserves stage and planned flags");
        const auto& sample=curve.points[curve.points.size()*2/3];const auto hit=nearest(curve,sample.screen,0.,2);
        require(hit.distance<1e-8&&std::abs(hit.time-sample.time)<1e-7,"mouse picking uses the same refined curve and time coordinates");
        require(!std::isfinite(nearest(curve,sample.screen,0.,7).distance),"picking cannot jump across a different maneuver stage");
    }
    {
        const auto root=celestial_root_id();const auto sun=body(root,0.);State injection{earth.x,earth.y,sun.vx+(earth.vx-sun.vx)*1.1,sun.vy+(earth.vy-sun.vy)*1.1,0,0,0};
        Frame frame{{{sun.x,sun.y},1600.,900.,8e8},root,0.};const double end=30*86400.;
        Json plan={{"central",root},{"approximation",true},{"points",Json::array({state_to_json(injection),state_to_json(conic_state_at(injection,end,root))})}};
        const auto original=plan;const auto legacy=transfer(plan,frame);
        require(legacy.points.size()>1&&!legacy.limited,"a legacy transfer uses its explicit central body even at a departure planet center");
        plan["displaySegments"]=Json::array({{{"start",state_to_json(injection)},{"reference",root},{"endTime",end},{"stage",1},{"planned",true},{"closed",false}}});
        const auto modern=transfer(plan,frame);require(modern.points.size()==legacy.points.size(),"old and descriptor-based saves recover the same Lambert display");
        for(size_t i=0;i<modern.points.size();++i)require((modern.points[i].screen-legacy.points[i].screen).length()==0&&modern.points[i].time==legacy.points[i].time,"legacy compatibility preserves every projected point and time");
        plan.erase("displaySegments");require(plan==original,"displaying a transfer never edits its plan, budget or physics");
        auto a=legacy.points.front().screen,b=legacy.points.back().screen;
        if(celestial_map::clip_segment(a,b,1600,900))require(std::abs(a.x)<=1632&&std::abs(b.x)<=1632&&std::abs(a.y)<=932&&std::abs(b.y)<=932,"only bounded viewport coordinates reach float drawing");
    }
    return {{"passed",true},{"assertions",checks},{"conicCases",cases},{"maximumDenseErrorPixels",maximum_error},{"maximumCurrentOrbitErrorPixels",maximum_current_error},{"fixedGridDeepZoomErrorPixels",fixed_grid_error},{"screenTolerancePixels",.3},{"openCurrentOrbitBoundary","Open/impact current-orbit paths retain their original guarded event curve; only closed current conics use visible-ellipse refinement."},{"scope","Pure display sampling, selected-reference projection and same-curve picking; no changes to simulation states, trajectory integration, fuel or maneuver budgets; no GPU screenshot claim."}};
}
}
