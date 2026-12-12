#include "godot/app.hpp"
#include "ui/debug_overlay.hpp"
#include "navigation_lunar.hpp"
#include "assembly_palette_selftest.hpp"
#include "part_visual_cache.hpp"
#include "core/combat_benchmark.hpp"
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/label.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <limits>

using namespace moonflight;
namespace godot {
void MoonFlightApp::apply_render_preferences(){
    // A settings change invalidates authored surface geometry once. Rotation
    // and ordinary frames continue to reuse the bounded mesh cache.
    clear_part_visual_cache();clear_designer_visual_cache();
    planet_texture_levels.clear();planet_texture_lru.clear();planet_texture_entry_bytes.clear();planet_texture_loading.clear();planet_texture_resident_bytes=0;
    apply_frame_policy();
    if(canvas)canvas->queue_redraw();
}

Ref<Texture2D> MoonFlightApp::planet_texture(const std::string& body_id,double radius){
    const auto quality=text(preferences,"textureQuality","auto");
    // 16384² source / runtime tier: 8192 = 2x, 4096 = 4x, 2048 = 8x.
    // Autoload only a tier that can actually be resolved; fall back to the
    // next lower level if a body has no authored high-resolution layer.
    int level=8;
    if(quality!="low"){
        if(radius>560.)level=2;
        else if(radius>180.)level=4;
        if(quality=="5x"&&radius>320.)level=2;
    }
    // Profiles may name an asset stem ("earth") or an authored LOD file
    // ("earth_8x"). Normalize both forms before selecting the runtime LOD;
    // otherwise the latter would incorrectly request earth_8x_8x.png.
    std::string stem=body_id;
    for(const auto suffix:{std::string("_1x"),std::string("_2x"),std::string("_4x"),std::string("_8x")})
        if(stem.size()>suffix.size()&&stem.compare(stem.size()-suffix.size(),suffix.size(),suffix)==0){stem.erase(stem.size()-suffix.size());break;}
    const auto texture_bytes=[](const Ref<Texture2D>& texture)->size_t{
        if(texture.is_null())return 0;
        const uint64_t pixels=uint64_t(texture->get_width())*uint64_t(texture->get_height());
        // Authored 4x/2x imports generate mipmaps; account for the +1/3
        // mip chain so the LRU budget reflects real GPU residency.
        return size_t(std::min<uint64_t>(pixels*16u/3u,uint64_t(std::numeric_limits<size_t>::max())));
    };
    auto evict=[&](){
        while(!planet_texture_lru.empty()&&(planet_texture_lru.size()>planet_texture_budget||planet_texture_resident_bytes>planet_texture_budget_bytes)){
            const auto old=planet_texture_lru.front();planet_texture_lru.pop_front();
            const auto bytes=planet_texture_entry_bytes.find(old);
            if(bytes!=planet_texture_entry_bytes.end()){planet_texture_resident_bytes-=std::min(planet_texture_resident_bytes,bytes->second);planet_texture_entry_bytes.erase(bytes);}
            planet_texture_levels.erase(old);
        }
    };
    auto touch=[&](const std::string& id,const Ref<Texture2D>& texture){
        planet_texture_lru.erase(std::remove(planet_texture_lru.begin(),planet_texture_lru.end(),id),planet_texture_lru.end());
        planet_texture_lru.push_back(id);
        const auto bytes=texture_bytes(texture);
        auto entry=planet_texture_entry_bytes.find(id);
        if(entry==planet_texture_entry_bytes.end())planet_texture_entry_bytes.emplace(id,bytes);
        else{planet_texture_resident_bytes-=std::min(planet_texture_resident_bytes,entry->second);entry->second=bytes;}
        planet_texture_resident_bytes+=bytes;
        evict();
    };
    const auto path_for=[](const std::string& candidate){return String::utf8(("res://assets/planets/"+candidate+".png").c_str());};
    const auto load_existing=[&](const std::string& candidate){
        const String path=path_for(candidate);
        // Check the virtual resource table before loading. This keeps
        // procedural-only bodies from emitting a missing-resource error on
        // every redraw while preserving imported PCK resources.
        if(!ResourceLoader::get_singleton()->exists(path,"Texture2D"))return Ref<Texture2D>();
        Ref<Texture2D> result=ResourceLoader::get_singleton()->load(path);
        return result;
    };
    const auto begin_load=[&](const std::string& candidate){
        if(planet_texture_loading.count(candidate))return;
        const String path=path_for(candidate);
        if(!ResourceLoader::get_singleton()->exists(path,"Texture2D"))return;
        // Decode/read on a worker and let the render loop keep the previous
        // tier until it is ready. Synchronous 8K loads were the visible hitch
        // when crossing a zoom threshold.
        const auto error=ResourceLoader::get_singleton()->load_threaded_request(path,"Texture2D",true);
        if(error==OK)planet_texture_loading.insert(candidate);
    };
    const auto take_loaded=[&](const std::string& candidate){
        if(!planet_texture_loading.count(candidate))return Ref<Texture2D>();
        const auto path=path_for(candidate);
        const auto status=ResourceLoader::get_singleton()->load_threaded_get_status(path);
        if(status==ResourceLoader::THREAD_LOAD_FAILED||status==ResourceLoader::THREAD_LOAD_INVALID_RESOURCE){planet_texture_loading.erase(candidate);return Ref<Texture2D>();}
        if(status!=ResourceLoader::THREAD_LOAD_LOADED)return Ref<Texture2D>();
        Ref<Resource> resource=ResourceLoader::get_singleton()->load_threaded_get(path);
        Ref<Texture2D> texture=resource;
        planet_texture_loading.erase(candidate);
        if(texture.is_valid()){planet_texture_levels.emplace(candidate,texture);touch(candidate,texture);}
        return texture;
    };
    // Preload one tier before it becomes active. The thresholds here are
    // deliberately lower than the draw thresholds, so the first close-up frame
    // already has a decoded texture instead of stalling the render thread.
    if(quality!="low"){
        if(radius>140.)begin_load(stem+"_4x");
        if(radius>440.)begin_load(stem+"_2x");
    }
    for(const int candidate:{level,4,8}){
        if(candidate<level)continue;
        const auto key=stem+"_"+std::to_string(candidate)+"x";
        auto found=planet_texture_levels.find(key);
        if(found!=planet_texture_levels.end()){touch(key,found->second);return found->second;}
        if(candidate==8){
            // The 2K fallback is small and already decoded; keep it synchronous
            // so a body never disappears while a high-resolution tier loads.
            auto texture=load_existing(key);
            if(texture.is_valid()){planet_texture_levels.emplace(key,texture);touch(key,texture);return texture;}
            continue;
        }
        // High-resolution tiers never block the draw. Start/continue the
        // threaded request and use the next lower tier until it finishes.
        auto texture=take_loaded(key);
        if(texture.is_valid())return texture;
        begin_load(key);
    }
    return Ref<Texture2D>();
}

void MoonFlightApp::capture_ui_frame(){
    // Explicit development capture only. The automatic probe never reads back
    // GPU pixels or writes screenshots during ordinary play.
    if(process_count<int64_t(get_meta("capture_ui_min_frame",int64_t(0))))return;
    // Freeze a sampled panel until it has actually reached the viewport. The
    // screenshot and its JSON then describe the same displayed F3 values.
    if(debug_overlay_visible(*this)){
        if(!has_meta("f3_capture_draw_after")){update_debug_overlay(*this,0,true);set_meta("f3_capture_draw_after",int64_t(render_post_draw_count+1));return;}
        if(render_post_draw_count<uint64_t(int64_t(get_meta("f3_capture_draw_after"))))return;
    }
    if(has_meta("f3_capture_draw_after"))remove_meta("f3_capture_draw_after");
    const String path=get_meta("capture_ui_path",String());remove_meta("capture_ui_path");
    if(path.is_empty())return;
    if(DisplayServer::get_singleton()->get_name()=="headless"){UtilityFunctions::printerr("UI capture requires a visible rendering device");get_tree()->quit(2);return;}
    Ref<Texture2D> texture=get_viewport()->call("get_texture");
    Ref<Image> image=texture.is_valid()?texture->get_image():Ref<Image>();
    if(image.is_null()||image->is_empty()||image->save_png(path)!=OK){UtilityFunctions::printerr("UI capture failed");get_tree()->quit(2);return;}
    Json result{{"path",std::string(path.utf8().get_data())},{"width",image->get_width()},{"height",image->get_height()},{"layoutWidth",get_size().x},{"layoutHeight",get_size().y},{"page",std::string(page.utf8().get_data())},{"frames",process_count},{"worldSamplingScale",number(preferences,"renderScale",1)}};
    if(debug_overlay_visible(*this))result["debugOverlay"]=debug_overlay->snapshot;
    if(page=="menu"&&screen){if(auto* version=Object::cast_to<Label>(screen->find_child("ApplicationVersion",true,false))){result["menuVersionText"]=std::string(version->get_text().utf8().get_data());result["menuVersionVisible"]=version->is_visible_in_tree();}}
    if(canvas&&canvas->render_target){auto size=canvas->render_target->get_viewport()->get_visible_rect().size;result["worldRenderSize"]={{"width",size.x},{"height",size.y}};}
    if(has_meta("fixture_verification"))result["fixtureVerification"]=Json::parse(std::string(String(get_meta("fixture_verification")).utf8().get_data()));
    if(sim&&sim->settings.contains("combatBenchmark"))result["combatAtCapture"]=combat_benchmark_summary(*sim);
    if(canvas)result["selectionDrawCounts"]={{"rcsSelectedParts",number(canvas->effect_counts,"rcsSelectedParts")},{"rcsSelectedOutlineRings",number(canvas->effect_counts,"rcsSelectedOutlineRings")},{"selectedOutlineRings",number(canvas->effect_counts,"selectedOutlineRings")}};
    const auto palette_state=assembly_palette_capture_state(this);if(!palette_state.empty())result["fixtureVerification"]=palette_state;
    if(has_meta("map_friendly_orbit_styles"))result["friendlyOrbitStyles"]=Json::parse(std::string(String(get_meta("map_friendly_orbit_styles")).utf8().get_data()));
    if(has_meta("orbit_display_stats")){result["orbitDisplay"]=Json::parse(std::string(String(get_meta("orbit_display_stats")).utf8().get_data()));if(sim&&sim->player()){result["orbitDisplay"]["physicalState"]=state_to_json(sim->player()->state);result["orbitDisplay"]["actualEngineJets"]=sim->player()->runtime.value("lastEngineJets",Json::array());result["orbitDisplay"]["engineLatched"]=sim->engine_latched;}}
    if(has_meta("effects_stats"))result["effects"]=Json::parse(std::string(String(get_meta("effects_stats")).utf8().get_data()));
    if(result.contains("fixtureVerification")){
        const auto fixture=text(result["fixtureVerification"],"case");
        if(fixture.rfind("fragment-materials",0)==0||fixture.rfind("impact-surface",0)==0)result["partVisualCache"]=part_visual_cache_stats();
    }
    if(has_meta("infrared_stats"))result["infrared"]=Json::parse(std::string(String(get_meta("infrared_stats")).utf8().get_data()));
    if(has_meta("radar_scope_stats"))result["radarScope"]=Json::parse(std::string(String(get_meta("radar_scope_stats")).utf8().get_data()));
    if(has_meta("sensor_radar_canvas"))if(auto* scope=Object::cast_to<Control>(get_meta("sensor_radar_canvas").get_validated_object())){auto at=scope->get_global_position();result["radarScope"]["screen"]["globalX"]=at.x;result["radarScope"]["screen"]["globalY"]=at.y;}
    result["radarScopeMenu"]={{"visible",false}};
    if(has_meta("flight_contact_menu"))if(auto* menu=Object::cast_to<Control>(get_meta("flight_contact_menu").get_validated_object())){auto rect=menu->get_global_rect();result["radarScopeMenu"]={{"visible",menu->is_visible_in_tree()},{"x",rect.position.x},{"y",rect.position.y},{"width",rect.size.x},{"height",rect.size.y},{"key",std::string(String(get_meta("flight_contact_key",String())).utf8().get_data())}};}
    if(has_meta("celestial_presentation"))result["celestial"]=Json::parse(std::string(String(get_meta("celestial_presentation")).utf8().get_data()));
    if(page=="flight"&&map_view){auto lunar=navigation_lunar_preview(this);Json summary=Json::object();for(auto key:{"encounterFound","inMoonSOI","periapsisFound","periapsisTimeS","periapsisAltitudeKm","predictedBound","currentBound","incomplete","reason","computing","currentBody"})if(lunar.contains(key))summary[key]=lunar[key];summary["segments"]=lunar.value("segments",Json::array()).size();result["lunarNavigation"]=summary;}
    UtilityFunctions::print("MOONFLIGHT_UI_CAPTURE ",String::utf8(result.dump().c_str()));get_tree()->quit();
}
}

