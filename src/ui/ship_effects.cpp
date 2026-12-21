#include "godot/app.hpp"
#include "core/presentation.hpp"
#include "exhaust_visual_mesh.hpp"
#include "plume_control_preview.hpp"
using namespace moonflight;
namespace godot {
void MoonFlightApp::draw_ship_exhaust(MoonFlightCanvas* view,const Ship& ship,Vector2 origin,double scale){
    std::vector<ExhaustVisualJet> jets;bool simple=flag(preferences,"simplePlumes");
    static const Json empty_jets=Json::array();
    const auto preview=paused_main_exhaust_preview(*this,ship);
    const auto& main_jets=preview?*preview:ship.runtime.contains("lastEngineJets")?ship.runtime.at("lastEngineJets"):empty_jets;
    const auto& rcs_jets=ship.runtime.contains("lastRcsJets")?ship.runtime.at("lastRcsJets"):empty_jets;
    if(main_jets.empty()&&rcs_jets.empty())return;
    for(bool main:{true,false})for(const auto& j:main?main_jets:rcs_jets){if(number(j,"level")<=0)continue;const Json* source=nullptr;for(const auto& p:ship.parts)if(text(p,"id")==text(j,"partId")&&!flag(p,"destroyed")&&flag(p,"attached",true)){source=&p;break;}if(!source)continue;
        if(flag(*source,"cppFusionInert"))continue;
        const auto& d=catalog->definition(*source);auto outlets=main?main_engine_exhaust_outlets(*catalog,*source):Json::array({exhaust_outlet(*catalog,*source,int(number(j,"index")))});auto fuel=main?text(*source,"fuelId",text(d,"fuelId")):text(d,"resourceId");
        const double dt=get_process_delta_time()*(sim&&sim->actual_warp>0.?sim->actual_warp:1.);
        auto look=reference_exhaust_look(fuel,main,d,sim&&sim->paused?1./60.:dt);
        if(flag(look,"magnetic"))look["enhanced"]=flag(preferences,"enhancedFusionPlumes");
        for(const auto& outlet:outlets)jets.push_back({outlet,look,number(j,"level")});
    }
    if(jets.empty())return;
    const auto submitted=draw_reference_exhaust_jets(view,jets,ship.state.t,scale,Transform2D(float(-ship.state.theta),origin),simple,&view->effect_meshes);
    view->effect_counts["referencePlumeJets"]=number(view->effect_counts,"referencePlumeJets")+number(submitted,"drawnJets");
    view->effect_counts["referencePlumeSkippedOff"]=number(view->effect_counts,"referencePlumeSkippedOff")+number(submitted,"skippedOff");view->effect_counts["referencePlumeSubpixel"]=number(view->effect_counts,"referencePlumeSubpixel")+number(submitted,"subpixel");
    view->effect_counts["referencePlumeLastSubmission"]=submitted;view->effect_counts["referencePlumeCache"]=reference_exhaust_cache_stats();
}
}
