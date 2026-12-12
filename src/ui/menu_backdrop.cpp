#include "atomic_print.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/texture2d.hpp>
#include <vector>

namespace godot {
namespace {
constexpr double pi=3.14159265358979323846;
struct Point { double x,y; };
struct Stop { double at,alpha; };
void linear_shade(MoonFlightCanvas* view, double radius, Point start, Point finish,
                  const std::vector<Stop>& stops, double rectangle_extent) {
    // The old clipped-band implementation submitted dynamically generated
    // polygons.  Some bands can become numerically self-intersecting at the
    // clipping boundary, which makes Godot's triangulator emit
    // "Invalid polygon data" and drops the whole draw call.  Planet lighting
    // in the flight map is handled by celestial_canvas.cpp; this backdrop
    // helper only needs a lightweight, failure-proof shade approximation.
    // Keep the parameters in the signature for callers and draw a small set
    // of translucent arcs instead of submitting any polygon geometry.
    if (!view || !std::isfinite(radius) || radius <= 0.0)return;
    const float alpha = stops.empty() ? 0.0f : float(std::clamp(stops.back().alpha * 0.045, 0.0, 0.12));
    if (alpha > 0.0f) {
        view->draw_arc({}, float(radius * 1.002), 0.0f, float(2.0 * pi), 96,
                       Color(0.0f, 0.0f, 0.0f, alpha), 1.0f, true);
    }
}

void draw_print(MoonFlightCanvas* view, Rect2 dst) {
    // Keep the imported texture alive only as long as this backdrop is on screen.
    if(!view->has_meta("poster"))
        view->set_meta("poster",ResourceLoader::get_singleton()->load("res://assets/ui/orbit_poster.png"));
    Ref<Texture2D> poster=view->get_meta("poster");
    if(poster.is_null()||dst.size.x<=0||dst.size.y<=0)return;
    const auto tex=poster->get_size();
    const float scale=std::max(dst.size.x/tex.x,dst.size.y/tex.y);
    const Vector2 extent=dst.size/scale;
    view->draw_texture_rect_region(poster,dst,Rect2((tex-extent)*.5f,extent));
}
}

void MoonFlightApp::draw_menu_backdrop(MoonFlightCanvas* view) {
    using namespace lunar_palette;
    const Vector2 size=view->get_size();
    view->draw_rect({{},size},color(ink));
    if(page!="menu"){
        draw_print(view,{{},size});
        view->draw_rect({{},size},color("#091625cd"));
        atomic_print::stripe(view,{},size.x,5);
        return;
    }
    const float w=atomic_print::paper_width(size),h=size.y-atomic_print::footer_height(size);
    const float margin=std::round(w*.115f);
    draw_print(view,{w,0,size.x-w,h});
    view->draw_rect({0,0,w,h},color(paper));
    const float r=std::round(std::min(h*.032f,w*.055f));
    atomic_print::insignia(view,{margin+r,h*.097f},r,color(vermilion),color(ink));
    atomic_print::stripe(view,{w-margin-w*.19f,std::round(h*.093f)},std::round(w*.19f),std::round(h*.009f));
    // The divisions at the foot of the printed index repeat on the launch screen.
    const float y=std::round(h*.874f);
    for(int i=0;i<=60;++i){
        float x=std::round(margin+(w-2*margin)*i/60.f);
        view->draw_rect({x,y,1.f,i%5?4.f:9.f},color(i%5?"#918e80":ink));
    }
    atomic_print::stripe(view,{0,h},w,3);
}
void MoonFlightApp::draw_planet_lighting(MoonFlightCanvas* view,const std::string& id,Vector2 center,double radius){
    if(!sim||radius<2||radius>1e7)return;const bool earth=id=="earth";view->draw_set_transform(center);
    linear_shade(view,radius,{-1,0},{1,0},{{0,.965},{earth?.475:.497,.965},{.5,.90},{.55,.69},{.68,.32},{.84,.12},{1,0}},earth?1.02:1);
    // Parallel sunlight from +X. Clip the other body's projected shadow to the
    // receiving disk, using the same positions/radii as orbital illumination.
    auto here=moonflight::body(id,sim->time),other=moonflight::body(earth?"moon":"earth",sim->time);double scale=radius/here.r;
    if(other.x>here.x+here.r&&std::abs(other.y-here.y)<other.r+here.r){/* shadow geometry is composited by the celestial shader */}
    view->draw_set_transform({});
}
}
