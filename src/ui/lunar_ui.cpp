#include "lunar_palette.hpp"
#include "lunar_ui.hpp"
#include "lunar_motion.hpp"
#include "godot/app.hpp"
#include <godot_cpp/classes/image.hpp>
#include <godot_cpp/classes/image_texture.hpp>
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/shader.hpp>
#include <godot_cpp/classes/shader_material.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

namespace godot {
namespace {
Ref<StyleBoxFlat> surface(const char* fill,const char* edge,int radius,int horizontal,int vertical) {
    Ref<StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(Color::html(fill));
    box->set_border_color(Color::html(edge));
    box->set_border_width_all(1);
    box->set_corner_radius_all(radius);
    box->set_content_margin(SIDE_LEFT,horizontal);
    box->set_content_margin(SIDE_RIGHT,horizontal);
    box->set_content_margin(SIDE_TOP,vertical);
    box->set_content_margin(SIDE_BOTTOM,vertical);
    return box;
}
}
namespace {
Ref<Texture2D> ui_icon(const char* shape) {
    Ref<Image> img;img.instantiate();
    const auto svg=String("<svg xmlns='http://www.w3.org/2000/svg' width='16' height='16' viewBox='0 0 16 16'>")+shape+"</svg>";
    if(img->load_svg_from_string(svg)!=OK)return {};
    return ImageTexture::create_from_image(img);
}

// Godot supplies pale icons and font colors for many controls by default.
// Give popup windows, checkboxes and scrollers the same contrast as the page.
void light_controls(const Ref<Theme>& theme) {
    const Color ink=Color::html(lunar_palette::text);
    const Color blue=Color::html(lunar_palette::edge);
    const Color quiet=Color::html(lunar_palette::subdued);
    for(auto type:{"CheckButton","CheckBox","MenuButton","OptionButton","Button","PopupMenu",
                   "Tree","ItemList","TabBar","TabContainer","TooltipLabel","RichTextLabel","LinkButton",
                   "LineEdit","TextEdit","CodeEdit","ProgressBar"}) {
        for(auto state:{"font_color","font_focus_color","font_hover_color","font_pressed_color",
                        "font_hover_pressed_color","font_selected_color","font_unselected_color",
                        "font_hovered_color","font_readonly_color","font_uneditable_color","default_color"})
            theme->set_color(state,type,ink);
        theme->set_color("font_disabled_color",type,quiet);
        theme->set_color("font_placeholder_color",type,quiet);
    }
    const auto rail=surface("#00000000","#00000000",4,5,5);
    rail->set_border_width_all(0);
    const auto knob=surface(lunar_palette::edge,lunar_palette::edge,5,5,5);
    const auto hot=surface(lunar_palette::edge_hover,lunar_palette::edge_hover,5,5,5);
    for(auto type:{"HScrollBar","VScrollBar"}){
        theme->set_stylebox("scroll",type,rail);
        theme->set_stylebox("scroll_focus",type,rail);
        theme->set_stylebox("grabber",type,knob);
        theme->set_stylebox("grabber_highlight",type,hot);
        theme->set_stylebox("grabber_pressed",type,hot);
    }
    const auto check=ui_icon("<rect x='1' y='1' width='14' height='14' rx='3' fill='#254e62'/><path d='M4 8L7 11L12 5' fill='none' stroke='white' stroke-width='2'/>");
    const auto empty=ui_icon("<rect x='1.5' y='1.5' width='13' height='13' rx='3' stroke='#254e62' stroke-width='1.5' fill='#fffef6'/>");
    for(auto type:{"CheckBox","PopupMenu"}){
        theme->set_icon("checked",type,check);
        theme->set_icon("unchecked",type,empty);
        theme->set_icon("radio_checked",type,check);
        theme->set_icon("radio_unchecked",type,empty);
    }
    theme->set_icon("arrow","OptionButton",ui_icon("<path d='M2 5L8 12L14 5Z' fill='#254e62'/>"));
    theme->set_icon("updown","SpinBox",ui_icon("<path d='M3 6L8 1L13 6ZM3 10L8 15L13 10Z' fill='#254e62'/>"));
    const auto handle=ui_icon("<circle cx='8' cy='8' r='7' fill='#254e62' stroke='#f0f0e8'/>");
    const auto active=ui_icon("<circle cx='8' cy='8' r='7' fill='#ec6856' stroke='#254e62'/>");
    for(auto type:{"HSlider","VSlider"}){
        theme->set_icon("grabber",type,handle);
        theme->set_icon("grabber_highlight",type,active);
    }
    theme->set_color("separator","PopupMenu",blue);
    theme->set_color("font_separator_color","PopupMenu",blue);
}
}

void apply_ui_style(MoonFlightApp* app,bool sun) {
    const bool installed=app->has_node("LunarMotion");
    if(installed && lunar_palette::second_sun()==sun)return;
    lunar_palette::select(sun);
    // Fresh theme discards light-only overrides when switching back.
    Ref<Theme> theme;theme.instantiate();
    theme->set_default_font(app->ui_font);theme->set_default_font_size(15);
    const auto normal=surface(lunar_palette::surface,lunar_palette::edge,6,9,4);
    const auto hover=surface(lunar_palette::hover,lunar_palette::edge_hover,6,9,4);
    const auto pressed=surface(lunar_palette::selected,lunar_palette::bone,6,9,4);
    const auto disabled=surface(lunar_palette::disabled,lunar_palette::edge_soft,6,9,4);
    const auto field=surface(lunar_palette::field,lunar_palette::edge,5,6,3);
    const auto panel=surface(sun?lunar_palette::panel:"#1b1b1af2",lunar_palette::edge,10,8,6);
    const auto focus=surface("#00000000",lunar_palette::bone,6,0,0);
    focus->set_draw_center(false);
    for(auto type:{"Button","MenuButton","OptionButton"}) {
        theme->set_stylebox("normal",type,normal);
        theme->set_stylebox("hover",type,hover);
        theme->set_stylebox("pressed",type,pressed);
        theme->set_stylebox("hover_pressed",type,pressed);
        theme->set_stylebox("disabled",type,disabled);
        theme->set_stylebox("focus",type,focus);
        theme->set_color("font_color",type,Color::html(lunar_palette::text));
        theme->set_color("font_pressed_color",type,Color::html(lunar_palette::text_bright));
        theme->set_color("font_hover_color",type,Color::html(lunar_palette::text_bright));
        theme->set_color("font_disabled_color",type,Color::html(lunar_palette::subdued));
    }
    for(auto type:{"Panel","PanelContainer","PopupPanel","PopupMenu","TooltipPanel"})
        theme->set_stylebox("panel",type,panel);
    for(auto type:{"LineEdit","TextEdit","CodeEdit"}) {
        theme->set_stylebox("normal",type,field);
        theme->set_stylebox("read_only",type,disabled);
        theme->set_stylebox("focus",type,focus);
        theme->set_color("font_color",type,Color::html(lunar_palette::text));
        theme->set_color("caret_color",type,Color::html(lunar_palette::cream));
        theme->set_color("selection_color",type,Color::html(lunar_palette::selection));
    }
    theme->set_color("font_color","Label",Color::html(lunar_palette::text));
    for(auto type:{"Tree","ItemList"}) {
        theme->set_stylebox("panel",type,field);
        theme->set_stylebox("selected",type,pressed);
        theme->set_stylebox("selected_focus",type,pressed);
        theme->set_stylebox("focus",type,focus);
    }
    const auto track=surface(lunar_palette::track,lunar_palette::edge_soft,3,2,2);
    const auto bar=surface(lunar_palette::fill,lunar_palette::bone,3,2,2);
    theme->set_stylebox("background","ProgressBar",track);
    theme->set_stylebox("fill","ProgressBar",bar);
    for(auto type:{"HSlider","VSlider"}) {
        theme->set_stylebox("slider",type,track);
        theme->set_stylebox("grabber_area",type,bar);
        theme->set_stylebox("grabber_area_highlight",type,surface(lunar_palette::cream,lunar_palette::bone,3,2,2));
    }
    theme->set_stylebox("hover","PopupMenu",hover);
    theme->set_stylebox("tab_selected","TabContainer",pressed);
    theme->set_stylebox("tab_unselected","TabContainer",normal);
    theme->set_stylebox("tab_hovered","TabContainer",hover);
    theme->set_stylebox("panel","TabContainer",panel);
    if(sun)light_controls(theme);
    app->set_theme(theme);
    if(installed)return;
    auto* motion=memnew(LunarMotion);
    motion->set_name("LunarMotion");
    app->add_child(motion);
}
moonflight::Json verify_lunar_motion(Control* app) {
    auto* motion=Object::cast_to<LunarMotion>(app->get_node_or_null("LunarMotion"));
    auto* button=memnew(Button);
    app->add_child(button);
    button->set_size({100,32});
    const bool passed=motion && motion->verify_button(button);
    app->remove_child(button);
    memdelete(button);
    if(!passed) throw std::runtime_error("Button sound binding, underline or bounds check failed");
    return {{"passed",true},{"noButtonUnderline",true},{"pressSoundBound",true},{"hitRectPreserved",true}};
}
void present_lunar_page(Control* app,Control* screen,const String& page,const String& section) {
    if(auto* motion=Object::cast_to<LunarMotion>(app->get_node_or_null("LunarMotion")))
        motion->present(screen,page,section);
}
void apply_lunar_glass(Control* panel) {
    if(lunar_palette::second_sun())return;
    Ref<Shader> shader;
    shader.instantiate();
    shader->set_code(R"(
shader_type canvas_item;
render_mode unshaded;
uniform sampler2D behind : hint_screen_texture, repeat_disable, filter_linear;
void fragment() {
    vec2 d=3.0*SCREEN_PIXEL_SIZE;
    vec3 haze=0.28*texture(behind, SCREEN_UV).rgb;
    haze+=0.18*(texture(behind,SCREEN_UV+vec2(d.x,d.y)).rgb+texture(behind,SCREEN_UV-d).rgb+
                texture(behind,SCREEN_UV+vec2(d.x,-d.y)).rgb+texture(behind,SCREEN_UV+vec2(-d.x,d.y)).rgb);
    float grain=fract(52.9829189*fract(dot(FRAGCOORD.xy,vec2(0.06711056,0.00583715))))-.5;
    COLOR.rgb=mix(COLOR.rgb,haze,.36)+grain*.015+vec3(.012,.011,.009);
})");
    Ref<ShaderMaterial> glass; glass.instantiate();glass->set_shader(shader);
    panel->set_material(glass);
}
}
