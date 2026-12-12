#pragma once
#include "godot/app.hpp"
#include "core/packages.hpp"
#include "ui/designer_nodes_ui.hpp"

namespace godot {
inline bool designer_pointer_active(MoonFlightApp* app) {
    if (!String(app->get_meta("designer_link_from", String())).is_empty()) return true;
    for (const char* key : {"designer_dragging", "designer_mount_drag", "designer_vertex_drag", "designer_resizing", "designer_pivot_drag", "designer_creating", "designer_panning", "designer_box_select", "designer_knife", "designer_part_preview_drag", "designer_material_preview_drag", "designer_rig_preview_drag"})
        if (bool(app->get_meta(key, false))) return true;
    return false;
}
inline void designer_cancel_pointer(MoonFlightApp* app) {
    designer_nodes_cancel(app);
    bool restore = false;
    for (const char* key : {"designer_dragging", "designer_mount_drag", "designer_vertex_drag", "designer_resizing", "designer_pivot_drag"})
        restore = restore || bool(app->get_meta(key, false));
    if (restore && app->designer && app->has_meta("designer_drag_project"))
        app->designer->project = moonflight::Json::parse(std::string(String(app->get_meta("designer_drag_project")).utf8().get_data()));
    for (const char* key : {"designer_dragging", "designer_drag_moved", "designer_mount_drag", "designer_vertex_drag", "designer_resizing", "designer_pivot_drag", "designer_creating", "designer_panning", "designer_space_pan", "designer_box_select", "designer_knife", "designer_part_preview_drag", "designer_material_preview_drag", "designer_rig_preview_drag", "designer_link_dragged", "designer_selection_dirty"})
        app->set_meta(key, false);
    app->set_meta("designer_link_from", String());
}
}
