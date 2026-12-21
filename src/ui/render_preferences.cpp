#include "godot/app.hpp"
#include "ui/debug_overlay.hpp"
#include "navigation_lunar.hpp"
#include "assembly_palette_selftest.hpp"
#include "part_visual_cache.hpp"
#include "core/combat_benchmark.hpp"
#include <godot_cpp/classes/image_texture.hpp>
#include <algorithm>
#include <future>
#include <chrono>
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
    prepare_planet_fields();
    apply_frame_policy();
    if(canvas)canvas->queue_redraw();
}

// ORB2 stores a small whole-disk preview followed by the high-resolution
// WebP field. Only the active close-ups need a full-resolution GPU image.
struct SurfaceAtlas {
    struct Layer { uint32_t preview=0,detail=0; size_t bytes=0; uint64_t touch=0; };
    std::map<std::string,Layer> layers;
    std::set<std::string> failed;
    std::future<Ref<Image>> decode;
    std::string loading;
    uint64_t clock=0;
};
namespace {
String atlas_path(const std::string& id){
    return String("res://data/orbit/")+String::utf8(id.c_str())+".orb";
}
Ref<Image> decode_surface(const PackedByteArray& data,bool grey){
    Ref<Image> im;im.instantiate();
    if(im->load_webp_from_buffer(data)!=OK||im->get_width()!=im->get_height()||im->get_width()>4096)return {};
    im->convert(grey?Image::FORMAT_R8:Image::FORMAT_RGBA8);
    if(im->generate_mipmaps()!=OK)return {};
    return im;
}
void map_upload(MoonFlightApp& app,const std::string& key,Ref<Image> image){
    const auto bytes=size_t(image->get_data_size());
    auto& atlas=*app.surface_atlas;
    // Previews are permanent. Evict only the least recently used detailed
    // layers. The largest active set is Earth's surface, lights and clouds.
    while(app.planet_texture_resident_bytes+bytes>app.planet_texture_budget_bytes){
        auto victim=atlas.layers.end();
        for(auto it=atlas.layers.begin();it!=atlas.layers.end();++it)
            if(it->second.bytes&&(victim==atlas.layers.end()||it->second.touch<victim->second.touch))victim=it;
        if(victim==atlas.layers.end())break;
        app.planet_texture_levels.erase(victim->first);
        app.planet_texture_resident_bytes-=victim->second.bytes;
        victim->second.bytes=0;
    }
    app.planet_texture_levels[key]=ImageTexture::create_from_image(image);
    app.planet_texture_resident_bytes+=bytes;
    if(key.front()!='@')atlas.layers.at(key).bytes=bytes;
}
}
void MoonFlightApp::finish_planet_load(){
    if(!surface_atlas||!planet_texture_pending)return;
    auto& a=*surface_atlas;
    if(a.decode.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return;
    auto image=a.decode.get();
    if(image.is_valid())map_upload(*this,a.loading,image);
    else{
        UtilityFunctions::push_error("Surface detail decode failed: ",atlas_path(a.loading));
        a.failed.insert(a.loading);
    }
    a.loading.clear();planet_texture_pending=0;
    if(canvas)canvas->queue_redraw();
}

Ref<Texture2D> MoonFlightApp::planet_texture(const std::string& id,double radius){
    if(!surface_atlas)return {};
    auto& a=*surface_atlas;
    auto entry=a.layers.find(id);
    if(entry==a.layers.end())return {};
    auto& field=entry->second;
    field.touch=++a.clock;
    if(field.bytes)return planet_texture_levels.at(id);
    if(radius>=92.&&planet_texture_pending==0&&!a.failed.count(id)&&text(preferences,"textureQuality","auto")!="low"){
        // The worker owns the encoded bytes and its own Image. RenderingServer
        // and the app cache are accessed only from the main thread.
        auto file=FileAccess::open(atlas_path(id),FileAccess::READ);
        if(file.is_valid()){
            file->seek(12ull+field.preview);
            const auto data=file->get_buffer(field.detail);
            const bool grey=(id=="earth_night"||id=="earth_clouds");
            a.loading=id;
            a.decode=std::async(std::launch::async,[data,grey]{return decode_surface(data,grey);});
            planet_texture_pending=1;
        }else a.failed.insert(id);
    }
    return planet_texture_levels.at("@"+id);
}
void MoonFlightApp::prepare_planet_fields(){
    surface_atlas=std::make_shared<SurfaceAtlas>();
    planet_texture_levels.clear();
    planet_texture_resident_bytes=0;
    planet_texture_pending=0;
    for(const std::string id:{"sun","venus","jupiter","saturn","uranus","neptune","earth","earth_night",
            "earth_clouds","moon","mercury","mars","ceres","pluto","phobos","deimos","io","europa",
            "ganymede","callisto","titan","enceladus","triton","charon"}){
        auto file=FileAccess::open(atlas_path(id),FileAccess::READ);
        if(file.is_null()||file->get_32()!=0x3242524fu){
            UtilityFunctions::push_error("Missing ORB2 field: ",atlas_path(id));continue;
        }
        const uint32_t preview=file->get_32(),detail=file->get_32();
        if(!preview||!detail||preview>2*1024*1024||detail>32*1024*1024||file->get_length()!=12ull+preview+detail){
            UtilityFunctions::push_error("Invalid surface field length: ",atlas_path(id));continue;
        }
        Ref<Image> im=decode_surface(file->get_buffer(preview),id=="earth_night"||id=="earth_clouds");
        if(im.is_null()){UtilityFunctions::push_error("Invalid surface preview: ",atlas_path(id));continue;}
        surface_atlas->layers[id]={preview,detail};
        map_upload(*this,"@"+id,im);
    }
    earth_texture=planet_texture("earth",0.);
    moon_texture=planet_texture("moon",0.);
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
    if(has_meta("burn_preview_stats")&&sim&&sim->player()&&map_view&&!sim->nodes.empty()){
        auto& report=result["burnPreview"];
        report=Json::parse(std::string(String(get_meta("burn_preview_stats")).utf8().get_data()));
        const auto& ship=*sim->player();
        const auto plan=ship.runtime.value("maneuverPlan",Json::object());
        report["executing"]=sim->executing;report["holdAngle"]=ship.hold_angle;
        report["alignId"]=text(plan,"alignId");report["reverse"]=flag(plan,"alignReverse");
        report["mode"]=sim->mode;report["engineLatched"]=sim->engine_latched;
    }
    if(has_meta("orbit_display_stats")){result["orbitDisplay"]=Json::parse(std::string(String(get_meta("orbit_display_stats")).utf8().get_data()));if(sim&&sim->player()){result["orbitDisplay"]["physicalState"]=state_to_json(sim->player()->state);result["orbitDisplay"]["actualEngineJets"]=sim->player()->runtime.value("lastEngineJets",Json::array());result["orbitDisplay"]["engineLatched"]=sim->engine_latched;}}
    if(has_meta("effects_stats"))result["effects"]=Json::parse(std::string(String(get_meta("effects_stats")).utf8().get_data()));
    if(result.contains("fixtureVerification")){
        const auto fixture=text(result["fixtureVerification"],"case");
        if(fixture.rfind("fragment-materials",0)==0||fixture.rfind("impact-surface",0)==0)result["partVisualCache"]=part_visual_cache_stats();
    }
    if(has_meta("infrared_stats"))result["infrared"]=Json::parse(std::string(String(get_meta("infrared_stats")).utf8().get_data()));
    if(has_meta("infrared_frame_stats"))result["infraredFrame"]=Json::parse(std::string(String(get_meta("infrared_frame_stats")).utf8().get_data()));
    for(const auto* key:{"infrared_scope","radar_scope"})if(canvas_draw_timings.contains(key))
        result["sensorDrawTimings"][key]=canvas_draw_timings.at(key);
    if(has_meta("radar_scope_stats"))result["radarScope"]=Json::parse(std::string(String(get_meta("radar_scope_stats")).utf8().get_data()));
    if(has_meta("sensor_radar_canvas"))if(auto* scope=Object::cast_to<Control>(get_meta("sensor_radar_canvas").get_validated_object())){auto at=scope->get_global_position();result["radarScope"]["screen"]["globalX"]=at.x;result["radarScope"]["screen"]["globalY"]=at.y;}
    result["radarScopeMenu"]={{"visible",false}};
    if(has_meta("flight_contact_menu"))if(auto* menu=Object::cast_to<Control>(get_meta("flight_contact_menu").get_validated_object())){auto rect=menu->get_global_rect();result["radarScopeMenu"]={{"visible",menu->is_visible_in_tree()},{"x",rect.position.x},{"y",rect.position.y},{"width",rect.size.x},{"height",rect.size.y},{"key",std::string(String(get_meta("flight_contact_key",String())).utf8().get_data())}};}
    if(has_meta("celestial_presentation"))result["celestial"]=Json::parse(std::string(String(get_meta("celestial_presentation")).utf8().get_data()));
    if(page=="flight"&&map_view){auto lunar=navigation_lunar_preview(this);Json summary=Json::object();for(auto key:{"encounterFound","inMoonSOI","periapsisFound","periapsisTimeS","periapsisAltitudeKm","predictedBound","currentBound","incomplete","reason","computing","currentBody"})if(lunar.contains(key))summary[key]=lunar[key];summary["segments"]=lunar.value("segments",Json::array()).size();result["lunarNavigation"]=summary;}
    UtilityFunctions::print("MOONFLIGHT_UI_CAPTURE ",String::utf8(result.dump().c_str()));get_tree()->quit();
}
}

