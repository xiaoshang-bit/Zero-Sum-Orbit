#include "shang_hong_intro.hpp"
#include "shang_hong_shader.hpp"
#include "html_opening.hpp"
#include <godot_cpp/classes/display_server.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include "godot/app.hpp"
#include <godot_cpp/classes/texture_rect.hpp>
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/os.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/variant/utility_functions.hpp>
#include <algorithm>
#include <cmath>
#include <vector>

namespace godot::shang_hong {
namespace {
// Native fallback for machines without the WebView2 runtime.
constexpr double kDuration=8., kIgnition=3.89, kClipIn=1.79, kAim=kDuration-(7.90-kClipIn);
constexpr double kArc[][2]={{0, -7.52}, {26.45, -7.52}, {43.96, -23.54}, {49, -30.31}, {52.35, -34.81}, {53.85, -35.13}, {54.5, -35.13}, {55.66, -35.13}, {56.32, -34.05}, {56.32, -31.78}, {56.32, -12.16}, {33.94, 16.1}, {0, 16.1}};
constexpr char kWordmark[]=R"SVG(<svg xmlns="http://www.w3.org/2000/svg" width="405" height="46" viewBox="-2 -2 405 46" fill-rule="evenodd">
<path transform="translate(0 0)" d="M30.9 4.6L27.2 10.1C23.6 7.4 19.7 6 15.5 6C10.9 6 8.2 7.9 8.2 10.8C8.2 13.9 10.4 15 17.7 16.7C27.3 18.9 31.4 21.9 31.4 28.7C31.4 36.2 25.3 40.7 16.3 40.7C10.2 40.7 4.4 38.6 0 34.6L4.3 29.4C8.1 32.7 12 34.3 16.7 34.3C21.5 34.3 24.4 32.4 24.4 29.2C24.4 26.4 22.6 24.9 15.3 23.3C5.9 21.2 1.2 18.6 1.2 11.4C1.2 4.4 7.2 -.7 15.6 -.7C21.5 -.7 26.6 1 30.9 4.6Z"/>
<path transform="translate(39 0)" d="M0 0H7V16.5H27V0H34V40H27V23H7V40H0Z"/>
<path transform="translate(80 0)" d="M0 40L17.1 -.3H23.9L41 40H33.5L29.5 30.4H11.3L7.3 40ZM13.8 24.1H27L20.4 8.6Z"/>
<path transform="translate(128 0)" d="M0 40V0H6.5L28.1 27.9V0H35V40H29L6.9 11.4V40Z"/>
<path transform="translate(170 0)" d="M36.7 5.4L32.2 10.6C29 7.6 25.5 5.9 20.8 5.9C12.8 5.9 7.2 12.1 7.2 20C7.2 28.4 12.7 34.2 21.3 34.2C25.3 34.2 28.6 33 31.1 31.1V24H20.6V17.8H38V34.4C33.4 38.3 27.5 40.7 21.1 40.7C8.5 40.7 0 31.9 0 20C0 8.3 8.9 -.7 20.9 -.7C27.7 -.7 32.5 1.6 36.7 5.4Z"/>
<path transform="translate(232 0)" d="M0 0H7V16.5H27V0H34V40H27V23H7V40H0Z"/>
<path transform="translate(273 0)" d="M20.5 -.7C32.2 -.7 41 8.2 41 20C41 31.8 32.2 40.7 20.5 40.7C8.8 40.7 0 31.8 0 20C0 8.2 8.8 -.7 20.5 -.7ZM20.5 5.9C12.7 5.9 7.2 12 7.2 20C7.2 28 12.7 34.1 20.5 34.1C28.3 34.1 33.8 28 33.8 20C33.8 12 28.3 5.9 20.5 5.9Z"/>
<path transform="translate(321 0)" d="M0 40V0H6.5L28.1 27.9V0H35V40H29L6.9 11.4V40Z"/>
<path transform="translate(363 0)" d="M36.7 5.4L32.2 10.6C29 7.6 25.5 5.9 20.8 5.9C12.8 5.9 7.2 12.1 7.2 20C7.2 28.4 12.7 34.2 21.3 34.2C25.3 34.2 28.6 33 31.1 31.1V24H20.6V17.8H38V34.4C33.4 38.3 27.5 40.7 21.1 40.7C8.5 40.7 0 31.9 0 20C0 8.3 8.9 -.7 20.9 -.7C27.7 -.7 32.5 1.6 36.7 5.4Z"/>
</svg>)SVG";
struct Pulse { double peak,power,rise,fall; };
constexpr Pulse kPulses[]={
    {.13,.120,.029,.068}, {.58,.196,.020,.041}, {.79,.143,.024,.048},
    {1.19,.173,.021,.056}, {1.43,.223,.029,.043}, {1.77,.144,.020,.060},
    {2.18,.208,.028,.064}, {2.41,.163,.021,.044}, {2.79,.256,.024,.054},
    {kIgnition-.66,.32,.029,.068}, {kIgnition-.21,.60,.020,.041}
  };

double ease(double a,double b,double t) {
    const double u=std::clamp((t-a)/(b-a),0.,1.);
    return u*u*(3.-2.*u);
}
double intensity(double t,double age) {
    if(t>=kIgnition) return (.5+.5*std::exp(-4.2*age))*(1.-ease(.67,1.70,age));
    double level=.012*ease(.044,.092,t);
    for(const auto& pulse:kPulses) {
        double u=(t-pulse.peak)/(t<pulse.peak?pulse.rise:pulse.fall);
        level+=pulse.power*std::exp(-u*u);
    }
    return level+(1.-level)*ease(kIgnition-.054,kIgnition,t);
}
Ref<ImageTexture> svg_mask(const String& svg,bool mipmaps=false) {
    Ref<Image> img;img.instantiate();
    if(img->load_svg_from_string(svg,6.f)!=OK||img->is_empty())return {};
    if(mipmaps)img->generate_mipmaps();
    return ImageTexture::create_from_image(img);
}
Ref<ImageTexture> arc_mask() {
    String svg="<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"120\" height=\"120\" viewBox=\"-60 -60 120 120\"><path d=\"M0 -7.52";
    for(int side:{1,-1})for(int i=1;i<=12;i++) {
        const auto& p=kArc[side==1?i:12-i];
        svg+=String(i%3==1?"C":" ")+String::num(side*p[0],2)+" "+String::num(p[1],2);
    }
    return svg_mask(svg+"Z\"/></svg>",true);
}
Ref<ImageTexture> rgba(int width,int height,const PackedByteArray& bytes) {
    return ImageTexture::create_from_image(Image::create_from_data(width,height,false,Image::FORMAT_RGBA8,bytes));
}
Ref<ImageTexture> noise_field() {
    PackedByteArray bytes;bytes.resize(256*256*4);
    auto* out=bytes.ptrw();uint32_t seed=78137;
    for(int i=0;i<256*256*4;i++) {
        seed=seed*1664525u+1013904223u;
        out[i]=uint8_t(seed>>24);
    }
    return rgba(256,256,bytes);
}
// Trace the very same Bezier used for the red logo so its two edges stay
// registered as the moving field condenses. Pack each radius as 8.8 fixed point.
Ref<ImageTexture> ray_profile(double& angle) {
    struct Sample { double a,r; };
    std::vector<Sample> points;points.reserve(2804);
    for(int j=0;j<12;j+=3)for(int i=0;i<=700;++i) {
        const double u=i/700.,v=1.-u;
        auto axis=[&](int k) {
            return 3.1*(v*v*v*kArc[j][k]+3*v*v*u*kArc[j+1][k]+3*v*u*u*kArc[j+2][k]+u*u*u*kArc[j+3][k]);
        };
        const double x=axis(0),y=axis(1)+169.;
        points.push_back({std::atan2(x,y),std::hypot(x,y)});
    }
    const auto peak=std::max_element(points.begin(),points.end(),[](const Sample& a,const Sample& b){return a.a<b.a;});
    angle=peak->a;
    const int last=int(peak-points.begin());
    constexpr int n=2048;
    PackedByteArray bytes;bytes.resize(n*4);auto* out=bytes.ptrw();
    for(int side:{0,1}) {
        int step=side?-1:1, j=side?int(points.size())-1:0;
        for(int i=0;i<n;++i) {
            const double a=angle*i/(n-1);
            while(j+step!=last && points[j+step].a<a)j+=step;
            const auto& lo=points[j];const auto& hi=points[j+step];
            const double f=std::clamp((a-lo.a)/std::max(hi.a-lo.a,1.e-10),0.,1.);
            const auto r=int(std::round((lo.r+(hi.r-lo.r)*f)*256.));
            out[4*i+side*2]=uint8_t(r>>8);out[4*i+side*2+1]=uint8_t(r&255);
        }
    }
    return rgba(n,1,bytes);
}
void animate(const Ref<ShaderMaterial>& mat,double elapsed) {
    const double t=elapsed<kAim?elapsed*kIgnition/kAim:kIgnition+(elapsed-kAim);
    const double age=std::max(0.,t-kIgnition),clip=kClipIn+age;
    mat->set_shader_parameter("scene_time",t);
    mat->set_shader_parameter("clip_time",clip);
    mat->set_shader_parameter("level",intensity(t,age));
    mat->set_shader_parameter("origin",-115.*ease(1.70,2.47,age));
    mat->set_shader_parameter("spread",ease(kClipIn,1.96,clip));
    mat->set_shader_parameter("fold",ease(2.74,4.82,clip));
    mat->set_shader_parameter("inside",ease(3.37,4.35,clip));
    mat->set_shader_parameter("cool",ease(3.89,4.91,clip));
}

bool prepare_fallback(TextureRect& layer) {
    auto arc=arc_mask(), letters=svg_mask(String::utf8(kWordmark));
    if(arc.is_null()||letters.is_null()) {
        UtilityFunctions::printerr("Opening logo unavailable, using the standard loading screen.");
        return false;
    }
    Ref<Shader> shader;shader.instantiate();shader->set_code(String::utf8(kShader));
    Ref<ShaderMaterial> mat;mat.instantiate();mat->set_shader(shader);
    double angle=0.;
    mat->set_shader_parameter("profile",ray_profile(angle));
    mat->set_shader_parameter("angle",angle);
    mat->set_shader_parameter("field",noise_field());
    mat->set_shader_parameter("arc",arc);mat->set_shader_parameter("letters",letters);
    animate(mat,0.);
    layer.set_texture(arc);
    layer.set_material(mat);
    return true;
}

#ifdef _WIN32
std::wstring wide(const String& value) {
    auto chars = value.utf16();
    return std::wstring(reinterpret_cast<const wchar_t*>(chars.get_data()), chars.length());
}
#endif
} // namespace

void attach(MoonFlightApp& app) {
    const auto args = OS::get_singleton()->get_cmdline_user_args();
    if (args.has("--skip-intro") || args.has("--capture-ui") || args.has("--benchmark-seconds")) return;

    auto* layer = memnew(TextureRect);
    layer->set_name("ShangHongOpening");
    layer->set_expand_mode(TextureRect::EXPAND_IGNORE_SIZE);
    layer->set_stretch_mode(TextureRect::STRETCH_SCALE);
    layer->set_mouse_filter(Control::MOUSE_FILTER_IGNORE);
    app.startup_overlay->add_child(layer);
    layer->set_anchors_and_offsets_preset(Control::PRESET_FULL_RECT);
    // Cover the loading labels while the embedded renderer starts.
    auto black = Image::create_empty(1, 1, false, Image::FORMAT_RGB8);
    black->fill(Color(0, 0, 0));
    layer->set_texture(ImageTexture::create_from_image(black));
#ifdef _WIN32
    const String source = "res://assets/intro/shang_hong.html";
    const String local = OS::get_singleton()->get_environment("LOCALAPPDATA");
    if (!local.is_empty() && FileAccess::file_exists(source)) {
        const auto handle = DisplayServer::get_singleton()->window_get_native_handle(DisplayServer::WINDOW_HANDLE);
        app.html_opening = moonflight::HtmlOpening::open(handle, wide(FileAccess::get_file_as_string(source)),
                                                        wide(local.path_join("MoonFlightCPP/Opening")));
    }
#endif
    app.set_process_input(true);
    app.set_meta("opening_active", true);
}

bool advance(MoonFlightApp& app) {
    if (!bool(app.get_meta("opening_active", false))) return false;
    auto* layer = Object::cast_to<TextureRect>(app.startup_overlay->get_node_or_null(NodePath("ShangHongOpening")));
    if (!layer) {
        app.html_opening.reset();
        app.set_meta("opening_active", false);
        return false;
    }

    bool skipped = app.get_meta("opening_skip", false);
    double elapsed = layer->get_meta("elapsed", 0.);
    if (app.html_opening) {
        using State = moonflight::HtmlOpening::State;
        const auto state = app.html_opening->poll();
        elapsed = app.html_opening->seconds();
        skipped = skipped || state == State::Skipped;
        if (!skipped && app.startup_stage >= 0 && state != State::Finished) {
            if (state == State::Starting) return true;
            if (state == State::Playing) {
                if (!app.has_meta("opening_first_pulse")) {
                    app.probe_event("opening_started", {{"renderer", "html"}});
                    app.set_meta("opening_first_pulse", true);
                }
                return true;
            }
            // Continue from the last reported position if a renderer exits mid-scene.
            app.probe_event("opening_fallback", {{"error", app.html_opening->failure_code()}, {"seconds", elapsed}});
            app.html_opening.reset();
        }
    }
    if (!app.html_opening && !skipped && app.startup_stage >= 0) {
        if (layer->get_material().is_null()) {
            if (!prepare_fallback(*layer)) {
                layer->queue_free();
                app.set_meta("opening_active", false);
                return false;
            }
            app.probe_event("opening_started", {{"renderer", "native"}});
        }
        const auto now = int64_t(Time::get_singleton()->get_ticks_usec());
        const auto last = int64_t(layer->get_meta("last_usec", now));
        if (app.startup_presented_frames > 0) layer->set_meta("last_usec", now);
        elapsed += std::clamp(double(now-last)/1.e6, 0., .085);
        layer->set_meta("elapsed", elapsed);
        if (elapsed < kDuration) {
            if (elapsed >= .06 && !app.has_meta("opening_first_pulse")) app.set_meta("opening_first_pulse", true);
            animate(layer->get_material(), elapsed);
            return true;
        }
    }

    app.probe_event("opening_finished", {{"seconds", elapsed}, {"skipped", skipped},
                                        {"renderer", app.html_opening ? "html" : "native"}, {"stage", app.startup_stage}});
    app.html_opening.reset();
    app.set_meta("opening_active", false);
    layer->hide();
    layer->queue_free();
    return false;
}
}
