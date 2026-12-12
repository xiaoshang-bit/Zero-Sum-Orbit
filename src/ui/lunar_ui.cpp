#include "lunar_palette.hpp"
#include "lunar_ui.hpp"
#include "lunar_motion.hpp"
#include <godot_cpp/classes/button.hpp>
#include <godot_cpp/classes/style_box_flat.hpp>

namespace godot {
namespace {
Ref<StyleBoxFlat> surface(const char* fill,const char* edge,int radius,int horizontal,int vertical) {
    Ref<StyleBoxFlat> box;
    box.instantiate();
    box->set_bg_color(Color::html(fill));
    box->set_border_color(Color::html(edge));
    box->set_border_width_all(1);
    box->set_corner_radius_all(radius>3?2:radius?1:0);
    box->set_content_margin(SIDE_LEFT,horizontal);
    box->set_content_margin(SIDE_RIGHT,horizontal);
    box->set_content_margin(SIDE_TOP,vertical);
    box->set_content_margin(SIDE_BOTTOM,vertical);
    return box;
}
}
void install_lunar_ui(Control* app,const Ref<Theme>& theme) {
    const auto normal=surface(lunar_palette::surface,lunar_palette::edge,6,9,4);
    const auto hover=surface(lunar_palette::hover,lunar_palette::edge_hover,6,9,4);
    const auto pressed=surface(lunar_palette::selected,lunar_palette::bone,6,9,4);
    const auto disabled=surface(lunar_palette::disabled,lunar_palette::edge_soft,6,9,4);
    const auto field=surface(lunar_palette::field,lunar_palette::edge,5,6,3);
    const auto panel=surface(lunar_palette::panel_glass,lunar_palette::edge,10,8,6);
    const auto focus=surface("#00000000",lunar_palette::bone,6,0,0);
    focus->set_draw_center(false);
    focus->set_border_width_all(2);
    focus->set_border_color(Color::html(lunar_palette::cream));
    normal->set_border_width(SIDE_BOTTOM,3);
    hover->set_border_width(SIDE_BOTTOM,3);
    pressed->set_border_width(SIDE_BOTTOM,3);
    pressed->set_border_color(Color::html(lunar_palette::cream));
    panel->set_border_width(SIDE_TOP,2);
    for(auto type:{"CheckBox","CheckButton","Tree","ItemList","RichTextLabel","PopupMenu","TooltipLabel","TabBar"}){
        theme->set_color("font_color",type,Color::html(lunar_palette::text));
        theme->set_color("font_hover_color",type,Color::html(lunar_palette::text_bright));
        theme->set_color("font_selected_color",type,Color::html(lunar_palette::cream));
    }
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
    const auto bar=surface(lunar_palette::fill,lunar_palette::orange,3,2,2);
    theme->set_stylebox("background","ProgressBar",track);
    theme->set_stylebox("fill","ProgressBar",bar);
    for(auto type:{"HSlider","VSlider"}) {
        theme->set_stylebox("slider",type,track);
        theme->set_stylebox("grabber_area",type,bar);
        theme->set_stylebox("grabber_area_highlight",type,surface(lunar_palette::cream,lunar_palette::bone,3,2,2));
    }
    const auto rail=surface(lunar_palette::field,lunar_palette::field,0,4,4);
    const auto handle=surface(lunar_palette::edge,lunar_palette::edge,0,4,4);
    const auto handle_hot=surface(lunar_palette::cream,lunar_palette::orange,0,4,4);
    for(auto type:{"HScrollBar","VScrollBar"}){
        theme->set_stylebox("scroll",type,rail);
        theme->set_stylebox("scroll_focus",type,rail);
        theme->set_stylebox("grabber",type,handle);
        theme->set_stylebox("grabber_highlight",type,handle_hot);
        theme->set_stylebox("grabber_pressed",type,handle_hot);
    }
    theme->set_stylebox("hover","PopupMenu",hover);
    theme->set_stylebox("tab_selected","TabContainer",pressed);
    theme->set_stylebox("tab_unselected","TabContainer",normal);
    theme->set_stylebox("tab_hovered","TabContainer",hover);
    theme->set_stylebox("panel","TabContainer",panel);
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
    if(!passed) throw std::runtime_error("Lunar control hover/press/release animation failed");
    return {{"passed",true},{"hoverInterpolated",true},{"pressReleaseInterpolated",true},{"hitRectPreserved",true}};
}
void present_lunar_page(Control* app,Control* screen,const String& page,const String& section) {
    if(auto* motion=Object::cast_to<LunarMotion>(app->get_node_or_null("LunarMotion")))
        motion->present(screen,page,section);
}
}
