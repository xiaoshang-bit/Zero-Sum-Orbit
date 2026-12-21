#include "flight_pan_input.hpp"
#include "core/view_zoom.hpp"
using namespace moonflight;
namespace godot {
void cancel_flight_pan(MoonFlightApp& app){app.set_meta("flight_pointer_pan_active",false);app.pan_drag=false;}
void begin_flight_pan(MoonFlightApp& app,MoonFlightCanvas* view){
    app.flight_zoom_motion.cancel();
    app.set_meta("flight_pointer_pan_active",true);app.pan_drag=true;
    if(view&&view->is_inside_tree())view->grab_focus();
}
bool handle_flight_pan_input(MoonFlightApp& app,const Ref<InputEvent>& event){
    if(app.page!="flight"||!bool(app.get_meta("flight_pointer_pan_active",false)))return false;
    Ref<InputEventMouseButton> button=event;
    if(button.is_valid()&&button->get_button_index()==MOUSE_BUTTON_MIDDLE){
        if(!button->is_pressed())cancel_flight_pan(app);
        return true;
    }
    Ref<InputEventMouseMotion> motion=event;if(motion.is_null())return false;
    // The event's actual button mask survives a replaced canvas. Never infer
    // a held drag from stale UI state after release or a focus change.
    if(!motion->get_button_mask().has_flag(MOUSE_BUTTON_MASK_MIDDLE)){cancel_flight_pan(app);return false;}
    if(!app.canvas||!app.sim)return false;
    const auto viewport=app.canvas->get_size();const auto delta=motion->get_relative();
    const double scale=app.map_view?std::min(viewport.x,viewport.y)/std::max(app.celestial_map_min_span(),app.span_km):app.ship_scale;
    if(!(scale>0)||!std::isfinite(scale))return true;
    const double limit=app.map_view?1e12:VIEW_PAN_MAX;
    app.camera.x=std::clamp(app.camera.x-double(delta.x)/scale,-limit,limit);
    app.camera.y=std::clamp(app.camera.y+double(delta.y)/scale,-limit,limit);
    if(delta.length_squared()>0)app.set_meta("flight_pan_input_events",int64_t(app.get_meta("flight_pan_input_events",int64_t(0)))+1);
    app.pan_drag=true;app.sync_scene();app.canvas->queue_redraw();
    return true;
}
}
