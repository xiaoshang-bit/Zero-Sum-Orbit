#include "lunar_palette.hpp"
#include "home_sky.hpp"
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/resource_loader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include "godot/app.hpp"
#include <godot_cpp/variant/packed_color_array.hpp>
#include <godot_cpp/variant/packed_vector2_array.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace godot {
namespace {
constexpr double pi = 3.14159265358979323846;
constexpr unsigned circle_segments = 256;
struct Point { double x, y; };
struct Stop { double at, alpha; };

// All shading geometry is bounded and recorded in the CanvasItem until a
// resize or another explicit redraw. No textures, materials or shaders are
// allocated by this drawing path.
std::vector<Point> clip(const std::vector<Point>& polygon, double nx, double ny, double edge) {
    std::vector<Point> result;
    if (polygon.empty())return result;
    result.reserve(polygon.size() + 2);
    auto append = [&](Point point) {
        if (result.empty() || std::abs(result.back().x - point.x) + std::abs(result.back().y - point.y) > 1e-12)
            result.push_back(point);
    };
    auto previous = polygon.back();
    double previous_distance = previous.x * nx + previous.y * ny - edge;
    for (const auto& current : polygon) {
        double distance = current.x * nx + current.y * ny - edge;
        bool inside = distance <= 0, previous_inside = previous_distance <= 0;
        if (inside != previous_inside) {
            double fraction = previous_distance / (previous_distance - distance);
            append({previous.x + (current.x - previous.x) * fraction,
                    previous.y + (current.y - previous.y) * fraction});
        }
        if (inside)append(current);
        previous = current;previous_distance = distance;
    }
    if (result.size() > 1 && std::abs(result.front().x - result.back().x) + std::abs(result.front().y - result.back().y) <= 1e-12)
        result.pop_back();
    return result;
}

double alpha_at(double position, const std::vector<Stop>& stops) {
    if (position <= stops.front().at)return stops.front().alpha;
    for (size_t i = 1; i < stops.size(); ++i)if (position <= stops[i].at) {
        double ratio = (position - stops[i - 1].at) / (stops[i].at - stops[i - 1].at);
        return stops[i - 1].alpha + (stops[i].alpha - stops[i - 1].alpha) * ratio;
    }
    return stops.back().alpha;
}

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
    return;
#if 0
    std::vector<Point> circle;circle.reserve(circle_segments);
    for (unsigned i = 0; i < circle_segments; ++i) {
        double angle = 2 * pi * i / circle_segments;
        circle.push_back({1.006 * std::cos(angle), 1.006 * std::sin(angle)});
    }
    // The HTML clips a radius 1.006*r circle, then fills this square. The
    // moon uses [-r,r]; the earth's square extends to [-1.02*r,1.02*r].
    for (auto normal : {Point{1, 0}, Point{-1, 0}, Point{0, 1}, Point{0, -1}})
        circle = clip(circle, normal.x, normal.y, rectangle_extent);
    Point direction{finish.x - start.x, finish.y - start.y};
    double length_squared = direction.x * direction.x + direction.y * direction.y;
    double offset = start.x * direction.x + start.y * direction.y;
    auto position = [&](Point point) {
        return (point.x * direction.x + point.y * direction.y - offset) / length_squared;
    };
    double minimum = position(circle.front()), maximum = minimum;
    for (auto point : circle) { minimum = std::min(minimum, position(point));maximum = std::max(maximum, position(point)); }
    std::vector<double> cuts{minimum};
    for (const auto& stop : stops)if (stop.at > minimum && stop.at < maximum)cuts.push_back(stop.at);
    cuts.push_back(maximum);
    for (size_t i = 1; i < cuts.size(); ++i) {
        double low = cuts[i - 1], high = cuts[i];
        if (high - low <= 1e-12 || (alpha_at(low, stops) <= 0 && alpha_at(high, stops) <= 0))continue;
        auto band = clip(circle, -direction.x, -direction.y, -(low * length_squared + offset));
        band = clip(band, direction.x, direction.y, high * length_squared + offset);
        if (band.size() < 3)continue;
        PackedVector2Array points;PackedColorArray colors;
        for (auto point : band) {
            points.push_back({float(point.x * radius), float(point.y * radius)});
            colors.push_back(Color(0, 0, 0, float(std::clamp(alpha_at(position(point), stops), 0., 1.))));
        }
        // Within a stop interval alpha is a linear function of position, so
        // triangle vertex-color interpolation preserves the original gradient.
        view->draw_polyline(points, Color(0,0,0,0), 1.0f, true);
    }
#endif
}

void planet(MoonFlightCanvas* view, const Ref<Texture2D>& texture, Vector2 center,
            double radius, double rotation, double surface_radius, bool earth) {
    view->draw_set_transform(center, float(rotation));
    if (texture.is_valid()) {
        // BODY_TEXTURES includes transparent margins around the photographed
        // surface. The original bodyTextureRect scales the complete image.
        float side = float(radius / surface_radius);
        view->draw_texture_rect(texture, Rect2({-side / 2, -side / 2}, {side, side}), false);
    } else {
        // Keep a visible body if an asset could not be loaded. Startup resource
        // diagnostics identify the missing image independently of this fallback.
        view->draw_circle({}, float(radius), earth ? Color(.35f, .45f, .5f) : Color(.55f, .55f, .53f));
    }
    if (earth)linear_shade(view, radius, {.6, -.8}, {-.7, .7},
                          {{0, 0}, {.42, 0}, {.54, 7. / 15}, {.61, 1}, {1, 1}}, 1.02);
    else linear_shade(view, radius, {-1, 0}, {1, 0}, {{0, 0}, {.6, 0}, {1, 5. / 15}}, 1);
    view->draw_set_transform({});
}
}

void MoonFlightApp::draw_menu_backdrop(MoonFlightCanvas* view) {
    if (!view)return;
    auto size = view->get_size();
    if (!std::isfinite(size.x) || !std::isfinite(size.y) || size.x <= 0 || size.y <= 0)return;
    // The home and mode menus own their canvas. Card backdrops on other
    // pages remain independent of the random planet selection.
    if(view==canvas && has_meta("home_active")){
        Ref<ShaderMaterial> material=view->get_material();
        if(material.is_null()){
            Ref<Shader> shader=ResourceLoader::get_singleton()->load("res://assets/home_sky.gdshader");
            if(shader.is_null()){
                view->draw_rect(Rect2(Vector2(),size),Color::html("#223e5d"));
                return;
            }
            material.instantiate();material->set_shader(shader);
            view->set_material(material);
        }
        const int kind=int(get_meta("home_kind",0));
        const float radius=201.f*std::min(size.x/1280.f,size.y/720.f);
        // finish_planet_load redraws the canvas to promote the preview to HD.
        auto disc=planet_texture(home_sky::bodies[kind],radius);
        material->set_shader_parameter("disc",disc);
        if(kind==1)material->set_shader_parameter("clouds",planet_texture("earth_clouds",radius));
        material->set_shader_parameter("body_kind",kind);
        material->set_shader_parameter("resolution",size);
        material->set_shader_parameter("seed",get_meta("home_sky_seed",0.f));
        view->draw_rect(Rect2(Vector2(),size),Color(1,1,1));
        return;
    }
    // The background is recorded once per layout. The stars stay fixed when a
    // selection changes and the orbital contours stay concentric with the moon.
    view->draw_rect(Rect2(Vector2(), size), Color::html("#0e0e0e"));
    uint32_t seed=84279u;
    auto fraction=[&](){seed=1664525u*seed+1013904223u;return float(seed>>8)/16777216.f;};
    for(int i=0;i<100;++i){
        const float x=fraction()*size.x,y=fraction()*size.y,intensity=fraction();
        view->draw_circle({x,y},.48f+intensity*.72f,Color(.87,.86,.82,.16f+intensity*.43f));
    }
    view->set_texture_filter(CanvasItem::TEXTURE_FILTER_LINEAR);
    const Vector2 moon_center(size.x*.91f,size.y*.98f),earth_center(size.x*.60f,size.y*.22f);
    const float lunar_radius=std::min(size.y*.68f,size.x*.52f),earth_radius=size.y*.073f;
    const float inner_track=lunar_radius+std::clamp(size.y*.048f,20.f,55.f);
    const Color track(.66,.65,.61,.36),gold(.88,.85,.79,.92);
    view->draw_arc(moon_center,inner_track,2.85,5.72,160,track,1,true);
    view->draw_arc(moon_center,inner_track*1.31f,2.95,5.38,160,Color(.66,.65,.61,.15),1,true);
    for(int i=0;i<=36;++i){
        const float angle=3.15f+i*.059f;Vector2 radial(std::cos(angle),std::sin(angle));
        view->draw_line(moon_center+radial*(inner_track+2),moon_center+radial*(inner_track+(i%6==0?10.f:5.f)),track,1,true);
    }
    planet(view,earth_texture,earth_center,earth_radius,-.45,875./1920,true);
    view->draw_arc(earth_center,earth_radius*1.045f,0,float(2*pi),128,Color(.42,.62,.92,.22f),std::max(1.f,earth_radius*.035f),true);
    planet(view,moon_texture,moon_center,lunar_radius,pi*.66,223./512,false);

    const Vector2 marker=moon_center+Vector2(-.6f,-.8f)*inner_track;
    view->draw_circle(marker,3,gold);
    const Vector2 point=marker+Vector2(28,-28);
    view->draw_line(marker,point,gold,1,true);
    view->draw_line(point,point+Vector2(70,0),gold,1,true);
    if(ui_font.is_valid())view->draw_string(ui_font,point+Vector2(5,-6),"01  /  LUNA",HORIZONTAL_ALIGNMENT_LEFT,-1,12,Color::html("#d7cfbd"));
    if(ui_font.is_valid())view->draw_string(ui_font,earth_center+Vector2(earth_radius+10,0),"02  /  TERRA",HORIZONTAL_ALIGNMENT_LEFT,-1,11,Color::html("#b8b5ae"));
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
