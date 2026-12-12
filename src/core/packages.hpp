#pragma once
#include "common.hpp"

namespace moonflight {
void configure_package_types(const Json& surface);
Json developer_types();
Json developer_fields(const std::string& type);
Json material_node_types();
Json make_part_project(const Json& developer_type);
Json validate_part_project(const Json& project,bool for_export=false);
Json import_part_package(const Json&);
Json import_part_package_text(const std::string&);
Json export_part_package(const Json&);
std::string project_svg(const Json&);
Json default_shape(std::string kind="rectangle",std::string id="shape-1");
Json shape_rings(const Json&);
Json collision_rings(const Json&);
Json boolean_rings(const Json& a,const Json& b,std::string operation);
Json knife_rings(const Json& rings,Vec2d a,Vec2d b);
Json polygon_shape(const Json& rings,const Json& prototype=Json::object());
bool rings_contain(const Json& rings,Vec2d point);
Json rings_bounds(const Json&);
Json project_rig_sectors(const Json&);
void sync_mount_emitters(Json&);
Json default_material_graph(std::string texture="noise");
Json upgrade_material_graph(Json);
Json validate_material_graph(const Json&);
// Fit an adaptive continuous color field; the resulting asset stores coefficients,
// approximation bounds and alpha, without retaining source pixels or file paths.
Json image_to_procedural_color(int width,int height,const std::vector<uint8_t>& rgba,double tolerance=.025);
class MaterialGraphEvaluator {
public:
    explicit MaterialGraphEvaluator(const Json& graph);
    Json sample(double u,double v,double time=0) const;
private:
    struct Impl;
    std::shared_ptr<const Impl> impl_;
};
Json evaluate_material_graph(const Json& graph,double u,double v,double time=0);
Json default_plume(std::string type="engine",double width=2);
Json upgrade_plume(Json);
void validate_plume(const Json&);
Json plume_envelope(const Json&,double time);
// RGB channels use the same normalized 0..1 range as plume_frame colors.
Json plume_color(const Json& layer,double position,double phase=0);
Json plume_frame(const Json&,double time,int longitudinal_samples=48);
Json default_shortcuts();
void validate_shortcuts(const Json&);
std::string shortcut_key(std::string code,bool ctrl,bool alt,bool shift);

class PartProjectEditor {
public:
    Json project,selection=Json::array();
    explicit PartProjectEditor(Json initial);
    void set_project(Json);
    // Every modifying command validates and commits atomically; errors keep the draft/history.
    Json execute(std::string command,const Json& args=Json::object());
    // Coalesce one live numeric/color/drag gesture into a single undo entry.
    void begin_edit();
    void end_edit(bool cancel=false);
    bool editing() const { return !edit_before_.is_null(); }
    void undo();
    void redo();
    Json summary() const;
private:
    std::vector<Json> past_,future_;
    Json edit_before_=nullptr;
    uint64_t counter_=1;
    std::string id(std::string prefix);
    Json snapshot() const;
    void restore(const Json&);
    Json summary_from_validation(Json) const;
};
}
