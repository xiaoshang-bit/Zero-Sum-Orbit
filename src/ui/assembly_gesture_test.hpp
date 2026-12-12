#pragma once
#include "godot/app.hpp"
#include <stdexcept>

namespace godot {
// Exercise the real palette signal route. Shared by the native UI regressions
// whose former inspector creation button has been removed.
inline Button* frame_palette_test_tile(Node* root){
    if(auto* preview=Object::cast_to<MoonFlightCanvas>(root))
        if(preview->context=="assembly_thumbnail"&&String(preview->get_meta("assembly_preview_type",String()))=="armor-frame")
            for(auto* ancestor=preview->get_parent();ancestor;ancestor=ancestor->get_parent())if(auto* tile=Object::cast_to<Button>(ancestor))return tile;
    for(int i=0;i<root->get_child_count();++i)if(auto* result=frame_palette_test_tile(root->get_child(i)))return result;
    return nullptr;
}
inline std::string drag_frame_from_palette_for_test(MoonFlightApp* app,const std::string& host_id){
    moonflight::Json host;
    for(const auto& part:app->editor->blueprint["parts"])if(moonflight::text(part,"id")==host_id){host=part;break;}
    if(host.is_null())throw std::runtime_error("Palette drag test host missing");
    app->set_meta("assembly_category",String("components"));app->set_meta("assembly_fit_pending",false);app->rebuild();
    app->design_scale=100;app->design_pan={-moonflight::number(host,"x")*100,moonflight::number(host,"y")*100};app->canvas->set_size({800,500});
    auto* tile=frame_palette_test_tile(app->screen);if(!tile)throw std::runtime_error("Armor frame is missing from the component palette");
    const Vector2 target=app->canvas->get_global_rect().position+app->canvas->get_size()*.5;
    Vector2 start=tile->get_global_rect().position+Vector2(6,6);if(start.distance_to(target)<10)start-=Vector2(30,0);
    Ref<InputEventMouseButton> button;button.instantiate();button->set_button_index(MOUSE_BUTTON_LEFT);button->set_pressed(true);button->set_position({6,6});button->set_global_position(start);tile->emit_signal("gui_input",button);
    Ref<InputEventMouseMotion> motion;motion.instantiate();motion->set_button_mask(BitField<MouseButtonMask>(MOUSE_BUTTON_MASK_LEFT));motion->set_position(target-tile->get_global_position());motion->set_global_position(target);tile->emit_signal("gui_input",motion);
    button->set_pressed(false);button->set_position(target-tile->get_global_position());button->set_global_position(target);tile->emit_signal("gui_input",button);
    if(app->editor->selection.size()!=1)throw std::runtime_error("Palette drop did not select its new frame");
    return app->editor->selection.front().get<std::string>();
}
}
