#include "hull_fragment_performance.hpp"
#include "core/hull_fragment_benchmark.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <set>

namespace godot {
using namespace moonflight;
namespace {
struct HullMeasurement {
    MoonFlightApp* owner=nullptr;
    Vector2 viewport;
    Json frames=Json::array();
    double previous_simulation=0,first_advance_ms=0,opening_ms=0;
    uint64_t scheduled_process=0;
    uint64_t requested_draw=0,requested_post=0;
    bool captured=false;
};
HullMeasurement hull;
void capture_hull_viewport(MoonFlightApp& app){
    Ref<Texture2D> texture=app.get_viewport()->call("get_texture");
    if(texture.is_null())throw std::runtime_error("Hull-fragment visual oracle has no viewport texture");
    const auto image=texture->get_image();
    if(image.is_null()||image->is_empty()||image->save_png("user://hull_fragment_viewport.png")!=OK)
        throw std::runtime_error("Hull-fragment viewport PNG readback failed");
    Json record={{"scored",false},{"source","ViewportTexture.get_image"},{"desktopCapture",false},{"width",image->get_width()},{"height",image->get_height()},
        {"processFrame",app.process_count},{"drawCount",number(app.canvas_draw_counts,"flight")},{"postDrawCount",app.render_post_draw_count},
        {"simulationTime",app.sim->time},{"effects",app.canvas->effect_counts}};
    auto file=FileAccess::open("user://hull_fragment_viewport.json",FileAccess::WRITE);
    if(file.is_null())throw std::runtime_error("Cannot write hull-fragment visual oracle metadata");
    file->store_string(String::utf8(record.dump().c_str()));hull.captured=true;
}
bool active(const MoonFlightApp& app){return hull.owner==&app&&app.sim&&app.sim->settings.contains("hullFragmentBenchmark");}
void fit_hull(MoonFlightApp& app){
    if(!app.canvas||!app.sim->player())return;
    const auto size=app.canvas->get_size();if(size.x<=120||size.y<=120||size==hull.viewport)return;
    const auto& fixture=app.sim->settings.at("hullFragmentBenchmark");
    const auto& box=fixture.at("layoutBoundsM");const auto& offset=fixture.at("observerOffsetM");
    const double width=number(box,"right")-number(box,"left"),height=number(box,"top")-number(box,"bottom");
    app.camera={-number(offset,"x")+(number(box,"left")+number(box,"right"))*.5,
                -number(offset,"y")+(number(box,"bottom")+number(box,"top"))*.5};
    app.ship_scale=std::min((size.x-48.)/std::max(1.,width),(size.y-48.)/std::max(1.,height));hull.viewport=size;
}
Json hull_visibility(MoonFlightApp& app){
    const auto* observer=app.sim->player();if(!observer||!app.canvas)return Json::object();
    const auto size=app.canvas->get_size();const auto& fixture=app.sim->settings.at("hullFragmentBenchmark");
    size_t records=0,destroyed=0,live=0,in_view=0,resolved=0,missing_source=0,id_mismatch=0,type_mismatch=0;
    std::set<std::string> sources,primary,secondary,retained_primary,live_primary;
    for(const auto& piece:app.sim->debris){
        if(!flag(piece,"cppFragment"))continue;++records;
        const auto id=text(piece,"sourcePartId");const bool is_primary=fixture.at("primaryIds").contains(id);
        if(is_primary)retained_primary.insert(id);
        const auto* source=app.sim->debris_visual_source(piece);
        if(!source||!source->is_object())++missing_source;
        else{if(text(*source,"id")!=id)++id_mismatch;if(text(*source,"typeId")!=text(piece,"typeId"))++type_mismatch;}
        if(flag(piece,"destroyed")){++destroyed;continue;}++live;if(is_primary)live_primary.insert(id);
        const auto state=piece.find("s");if(state==piece.end()||!state->is_object())continue;
        const double radius=number(piece,"fragmentRadiusM")*app.ship_scale;
        const double x=((number(*state,"x")-observer->state.x)*1000-app.camera.x)*app.ship_scale;
        const double y=((number(*state,"y")-observer->state.y)*1000-app.camera.y)*app.ship_scale;
        if(std::abs(x)>size.x*.5+radius+12||std::abs(y)>size.y*.5+radius+12)continue;
        ++in_view;resolved+=radius>=2.;sources.insert(id);if(is_primary)primary.insert(id);
        if(fixture.at("receiverIds").contains(id))secondary.insert(id);
    }
    return {{"inViewFragments",in_view},{"resolvedInViewFragments",resolved},{"inViewSourceCoverage",sources.size()},
        {"inViewPrimarySourceCoverage",primary.size()},{"inViewSecondarySourceCoverage",secondary.size()},
        {"retainedPrimarySourceCoverage",retained_primary.size()},{"livePrimarySourceCoverage",live_primary.size()},
        {"sourceAudit",{{"fragmentRecords",records},{"destroyedFragmentRecords",destroyed},{"liveFragmentRecords",live},
            {"unresolvedFragmentSources",missing_source},{"sourcePartIdMismatches",id_mismatch},{"sourceTypeMismatches",type_mismatch}}}};
}
}

bool apply_hull_fragment_performance_fixture(MoonFlightApp& app,const std::string& command){
    const auto kind=command.rfind("fixture:",0)==0?command.substr(8):command;
    if(kind!="hull1000-same"&&kind!="hull1000-catalog")return false;
    const auto begin=Time::get_singleton()->get_ticks_usec();app.cancel_laboratory();setup_hull_fragment_benchmark(*app.sim,kind);
    app.started=true;app.page="flight";app.map_view=false;app.flight_drawer="";app.flight_part_id.clear();app.flight_keys.clear();
    app.preferences["materialDetail"]="ultra";app.preferences["renderScale"]=1.;
    for(const auto* key:{"showShadows","showParticles","showEffects"})app.preferences[key]=true;app.preferences["showPartBoxes"]=false;
    hull={};hull.owner=&app;
    app.set_meta("fragment_performance",true);app.set_meta("fixture_verification",String::utf8(hull_fragment_benchmark_summary(*app.sim).dump().c_str()));
    app.rebuild();fit_hull(app);hull.opening_ms=(Time::get_singleton()->get_ticks_usec()-begin)/1000.;return true;
}

bool tick_hull_fragment_performance_fixture(MoonFlightApp& app){
    if(!active(app)||app.page!="flight"||!app.canvas)return false;
    fit_hull(app);app.canvas->queue_redraw();
    if(flag(app.preferences,"captureHullFragmentViewport")&&!hull.captured&&hull.scheduled_process&&
       uint64_t(number(app.canvas_draw_counts,"flight"))>hull.requested_draw&&app.render_post_draw_count>hull.requested_post&&
       number(app.canvas->effect_counts,"liveFragmentRecordsVisited")>0)capture_hull_viewport(app);
    // The production advance already emits, splits and recenters the connected
    // hull. This is an idempotent metadata capture, never a manual emission path.
    capture_hull_fragment_benchmark_birth(*app.sim);
    if(hull.scheduled_process&&app.process_count==hull.scheduled_process+1)hull.first_advance_ms=app.last_physics_ms;
    if(app.run_elapsed>=3&&!app.frame_times.empty()&&hull.frames.size()<40000){
        auto row=hull_visibility(app);row["frameMs"]=app.frame_times.back();row["physicsMs"]=app.last_physics_ms;
        row["previousDrawPreparationMs"]=app.last_draw_ms;row["simulationDelta"]=app.sim->time-hull.previous_simulation;
        row["simulationTime"]=app.sim->time;row["processFrame"]=app.process_count;row["elapsedWallS"]=app.run_elapsed-3.;
        row["breakupFrame"]=hull.scheduled_process&&app.process_count==hull.scheduled_process+1;
        row["breakupWindow"]=hull.scheduled_process&&app.process_count>hull.scheduled_process&&app.process_count<=hull.scheduled_process+4;
        row["bodyCount"]=app.sim->ships.size();row["debrisRecords"]=app.sim->debris.size();row["observerSurvived"]=app.sim->player()&&!app.sim->player()->crashed;
        row["limited"]=app.sim->physics_limited;row["effects"]=app.canvas->effect_counts;
        row["completedDrawCount"]=number(app.canvas_draw_counts,"flight");row["postDrawCount"]=app.render_post_draw_count;
        const auto& contact=app.sim->settings.at("hullFragmentBenchmark").at("contacts");
        for(const auto* key:{"total","receiverHits","sweptReceiverHits","secondaryDestroyed"})row["contacts"][key]=number(contact,key);
        if(app.sim->settings.contains("lastPerformanceMs"))row["physicsStages"]=app.sim->settings.at("lastPerformanceMs");
        hull.frames.push_back(std::move(row));
    }
    hull.previous_simulation=app.sim->time;auto& fixture=app.sim->settings["hullFragmentBenchmark"];
    if(app.run_elapsed>=4&&!hull.scheduled_process&&!flag(fixture,"triggered")&&!flag(fixture,"armed")){
        hull.scheduled_process=app.process_count;schedule_hull_fragment_benchmark(*app.sim);
        hull.requested_draw=uint64_t(number(app.canvas_draw_counts,"flight"));hull.requested_post=app.render_post_draw_count;
        fixture["triggerProcessFrame"]=app.process_count;fixture["triggerWallSeconds"]=app.run_elapsed-3.;
    }
    return true;
}

Json hull_fragment_performance_report(MoonFlightApp& app){
    if(!active(app)||!app.has_meta("fragment_performance"))return Json();
    auto result=hull_fragment_benchmark_summary(*app.sim);result["samples"]=hull.frames;result["openingMs"]=hull.opening_ms;
    result["firstArmedAdvanceMs"]=hull.first_advance_ms;result["viewportWidth"]=hull.viewport.x;result["viewportHeight"]=hull.viewport.y;result["pixelsPerMetre"]=app.ship_scale;
    result["unscoredViewportCaptureRequested"]=flag(app.preferences,"captureHullFragmentViewport");result["unscoredViewportCaptured"]=hull.captured;
    double peak=0;for(const auto& row:hull.frames)if(flag(row,"breakupWindow"))peak=std::max(peak,number(row,"frameMs"));result["maxBreakupFrameMs"]=peak;
    result["timingProtocol"]="Native full wall intervals; scheduling only arms the next ordinary advance. The first armed advance includes actual 500-part damage, bulk emission, normal separation/recentering and collision work. Its subsequent presented interval and first four complete intervals remain in scores.";
    result["sourceEligibilityProtocol"]="All 500 primary sources must be born. Later source eligibility follows actual destruction, viewport/optical/fade rules, exact artwork void proofs and natural tiny-fragment merging; no ghosts are retained to satisfy coverage.";
    return result;
}
}
