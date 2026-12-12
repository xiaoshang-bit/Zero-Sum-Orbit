#pragma once
#include "catalog.hpp"
#include "assembly_placement.hpp"
#include <set>
#include <optional>

namespace moonflight {
class BlueprintEditor {
public:
    Catalog* catalog;
    Json blueprint, selection=Json::array();
    explicit BlueprintEditor(Catalog*);
    void set_blueprint(Json);
    void rename(std::string name);
    void import_blueprint_text(const std::string&);
    std::string export_blueprint_text() const;
    // UI placement can defer pair generation until the final snapped pose.
    void add_part(std::string type_id,double x,double y,bool sync_mirror=true);
    void select(std::string id,bool additive=false);
    void select_all();
    void box_select(double x1,double y1,double x2,double y2,bool additive=false);
    void move_selected(double dx,double dy);
    void rotate_selected(double radians);
    void mirror_selected();
    void flip_selected(std::string axis);
    void set_mirror_mode(bool enabled,std::string axis="x");
    bool mirror_enabled() const {return mirror_enabled_;}
    void delete_selected();
    void duplicate_selected();
    void set_property(std::string key,Json value);
    void set_properties(const Json& values);
    void resize_selected(double width,double height);
    void set_root(std::string id);
    void snap_selected(double step,bool surface_snap=false,bool grid_snap=true);
    void begin_placement_drag(std::string anchor_id);
    bool update_placement_drag(double dx,double dy,double step,bool surface_snap,bool grid_snap);
    void end_placement_drag(bool cancel=false);
    bool placement_dragging() const {return placement_before_.has_value();}
    // Validate/apply each live field value immediately, but record one complete
    // undo snapshot when its focus session finishes. Cancel/no-op preserves redo.
    void begin_edit();
    void end_edit(bool cancel=false);
    bool editing() const {return edit_before_.has_value();}
    void frame_command(std::string command,const Json& args=Json::object());
    void armor_command(std::string command,const Json& args=Json::object());
    void armor_group_command(std::string command);
    void undo();
    void redo();
    Json summary() const;
    const Json& cached_mass_properties() const;
    Vec2d cached_center_of_mass() const;
    Json placement_pose(const Json& candidate,const Json& moving,double step,bool surface,bool grid) const;
    uint64_t revision() const {return revision_;}
    void invalidate_revision() {++revision_;}
private:
    struct Snapshot {Json blueprint,selection;bool mirrored=false;std::string axis="x";};
    std::vector<Snapshot> past_,future_;
    std::optional<Snapshot> placement_before_;
    std::optional<Snapshot> edit_before_;
    std::string placement_anchor_;
    Json placement_attachments_=Json::object();
    bool mirror_enabled_=false;
    std::string mirror_axis_="x";
    uint64_t next_id_=1;
    uint64_t revision_=1;
    mutable Json mass_parts_cache_,mass_result_cache_,summary_parts_cache_,summary_result_cache_;
    mutable uint64_t mass_epoch_=0,summary_epoch_=0;
    mutable Json center_parts_cache_;
    mutable Vec2d center_result_;
    mutable uint64_t center_epoch_=0;
    mutable AssemblyPlacementIndex placement_index_;
    Snapshot snapshot() const;
    void restore(const Snapshot&);
    void transact(const std::function<void()>&,bool sync_mirror=true,bool follow_surfaces=true);
    void normalize_draft();
    void sync_mirrors();
    std::string next_id();
    std::set<std::string> selected_ids(bool tank_groups=true) const;
};
}
