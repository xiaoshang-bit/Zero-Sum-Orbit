#include "assembly_warnings_ui.hpp"
#include "lunar_palette.hpp"
#include "core/blueprint_warnings.hpp"
#include "core/blueprint_design.hpp"
#include "core/panels.hpp"
#include "launch_feedback_ui.hpp"
#include "assembly_performance_profile.hpp"
#include "assembly_assessments.hpp"
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/dir_access.hpp>
#include <godot_cpp/classes/project_settings.hpp>
#include <set>
using namespace moonflight;
namespace godot {
namespace {
String s(const std::string& t){return String::utf8(t.c_str());}
String issue_text(MoonFlightApp& app,const Json& issue,bool detailed){
    String line=app.tr_text(text(issue,"message"));
    if(issue.contains("missing")){line+=s("：");bool first=true;for(const auto& missing:issue["missing"]){if(!first)line+=s("、");first=false;line+=app.tr_text(text(missing,"name"));}}
    if(detailed){if(issue.contains("partName"))line+=s(" · ")+app.tr_text(text(issue,"partName"));if(issue.contains("requiredW"))line+=s(" · ")+app.unit_value(number(issue,"requiredW"),"W",1)+s(" / ")+app.unit_value(number(issue,"availableW"),"W",1);if(text(issue,"code")=="crew-shortfall")line+=s(" · 需 ")+String::num(number(issue,"required"),0)+s(" 人 / 配备 ")+String::num(number(issue,"available"),0)+s(" 人");}
    return line;
}
}
void update_blueprint_warnings(MoonFlightApp& app){
    if(app.page!="assembly"||!app.editor||!app.catalog||!app.status_label)return;
    auto* label=app.status_label;label->set_name("AssemblyWarnings");label->add_theme_color_override("font_color",lunar_palette::second_sun()?lunar_palette::color("#ffba99"):Color(1,.34,.29));label->set_horizontal_alignment(HORIZONTAL_ALIGNMENT_RIGHT);label->set_mouse_filter(Control::MOUSE_FILTER_PASS);label->set_clip_text(true);
    if(bool(app.get_meta("assembly_page_failed",false))){label->set_text(app.message);label->set_tooltip_text(app.message);return;}
    if(app.editor->placement_dragging())return;const auto revision=int64_t(app.editor->revision());
    assembly_assessments().prepare(*app.catalog);static const MoonFlightApp* assessed_app=nullptr;static const BlueprintEditor* assessed_editor=nullptr;static Json assessed_parts;static uint64_t assessed_generation=0;
    const bool inputs_same=assessed_app==&app&&assessed_editor==app.editor.get()&&assessed_generation==assembly_assessments().generation()&&assessed_parts==app.editor->blueprint["parts"];
    const String action_error=String(app.get_meta("assembly_action_error",String()));
    if(inputs_same&&app.has_meta("assembly_warnings_revision")&&int64_t(app.get_meta("assembly_warnings_revision"))==revision&&app.has_meta("assembly_warnings_action_error")&&String(app.get_meta("assembly_warnings_action_error"))==action_error)return;
    app.set_meta("assembly_warnings_action_error",action_error);Json report;
    if(inputs_same&&app.has_meta("assembly_warnings_revision")&&int64_t(app.get_meta("assembly_warnings_revision"))==revision&&app.has_meta("assembly_warnings_data"))report=Json::parse(std::string(String(app.get_meta("assembly_warnings_data")).utf8().get_data()));
    else{const Json* assessed;{AssemblyProfileStage stage(app,"warnings.compute");assessed=&assembly_warning_report(*app.catalog,app.editor->blueprint,app.catalog->components(app.editor->blueprint["parts"]));}assessed_app=&app;assessed_editor=app.editor.get();assessed_generation=assembly_assessments().generation();assessed_parts=app.editor->blueprint["parts"];const auto serial=int64_t(assembly_warning_cache().serial());const bool same=app.has_meta("assembly_warnings_report_serial")&&int64_t(app.get_meta("assembly_warnings_report_serial"))==serial&&app.has_meta("assembly_warning_visible_text")&&app.has_meta("assembly_warning_tooltip_text");app.set_meta("assembly_warnings_revision",revision);app.set_meta("assembly_action_error",String());if(same&&action_error.is_empty()&&String(app.get_meta("assembly_warning_visible_action_error",String())).is_empty()){label->set_text(String(app.get_meta("assembly_warning_visible_text")));label->set_tooltip_text(String(app.get_meta("assembly_warning_tooltip_text")));return;}report=*assessed;app.set_meta("assembly_warnings_report_serial",serial);if(!same){AssemblyProfileStage stage(app,"warnings.serialize");app.set_meta("assembly_warnings_data",s(report.dump()));}}
    AssemblyProfileStage text_stage(app,"warnings.text");
    String summary=String(app.get_meta("assembly_action_error",String())),detail=summary;std::set<std::string> shown;const bool multiple=report["bodies"].size()>1;
    size_t tooltip_issues=0;
    for(const auto& issue:report["issues"]){String prefix=multiple?s("船体 ")+String::num_int64(int(number(issue,"bodyIndex"))+1)+s("："):String();String line=prefix+issue_text(app,issue,false);const auto key=std::string(line.utf8().get_data());if(shown.insert(key).second){if(!summary.is_empty())summary+=s(" ｜ ");summary+=line;}if(tooltip_issues<32){if(!detail.is_empty())detail+="\n";detail+=prefix+issue_text(app,issue,true);++tooltip_issues;}}
    // Canvas clipping still retains a glyph command for text outside the
    // footer. Keep the complete diagnostic payload, but submit only a bounded
    // visible summary when a design contains many independently warned bodies.
    constexpr int64_t max_visible_codepoints=256;
    const int64_t original_chars=summary.length();
    const bool elided=original_chars>max_visible_codepoints;
    app.set_meta("assembly_warnings_full_summary",summary);
    if(elided){const String suffix=s(" …… 共 ")+String::num_int64(int64_t(report["issues"].size()))+s(" 条提示，悬停查看摘要");summary=summary.substr(0,std::max(int64_t(0),max_visible_codepoints-suffix.length()))+suffix;}
    constexpr int64_t max_tooltip_codepoints=2048;
    const int64_t remaining=int64_t(report["issues"].size()-tooltip_issues);
    if(remaining>0||detail.length()>max_tooltip_codepoints){const String suffix=remaining>0?s("\n另有 ")+String::num_int64(remaining)+s(" 条提示未在此摘要中显示"):s("\n此处仅显示诊断摘要");detail=detail.substr(0,std::max(int64_t(0),max_tooltip_codepoints-suffix.length()))+suffix;}
    app.set_meta("assembly_warning_summary_chars",original_chars);
    app.set_meta("assembly_warning_visible_chars",int64_t(summary.length()));
    app.set_meta("assembly_warning_issue_count",int64_t(report["issues"].size()));
    app.set_meta("assembly_warning_body_count",int64_t(report["bodies"].size()));
    app.set_meta("assembly_warning_tooltip_chars",int64_t(detail.length()));
    app.set_meta("assembly_warning_summary_truncated",elided);
    app.set_meta("assembly_warning_visible_text",summary);app.set_meta("assembly_warning_tooltip_text",detail);app.set_meta("assembly_warning_visible_action_error",String(app.get_meta("assembly_action_error",String())));label->set_text(summary);label->set_tooltip_text(detail);
}
bool apply_blueprint_warnings_fixture(MoonFlightApp& app,const String& command){
    if(command!="fixture:dev25-diagnostics")return false;
    apply_launch_feedback_fixture(app,s("fixture:dev24-feedback-assembly"));auto design=pristine_design_blueprint(*app.catalog,app.editor->blueprint);for(auto& part:design["parts"])if(text(part,"thermalCircuit")=="low"){const auto previous=part;part["size"]={{"width",.2},{"height",.2}};part["panelCount"]=1;preserve_panel_root(*app.catalog,part,previous,design["parts"]);}app.editor->set_blueprint(design);app.rebuild();update_blueprint_warnings(app);
    auto report=Json::parse(std::string(String(app.get_meta("assembly_warnings_data")).utf8().get_data()));
    app.set_meta("fixture_verification",s(Json{{"case","fixture:dev25-diagnostics"},{"portedHardware",true},{"intentionallyUndersizedLowLoop",true},{"diagnostics",report},{"visibleWarnings",std::string(app.status_label->get_text().utf8().get_data())},{"warningsTooltip",std::string(app.status_label->get_tooltip_text().utf8().get_data())},{"initialParts",app.editor->blueprint["parts"]}}.dump()));return true;
}
Json blueprint_warnings_ui_self_test(MoonFlightApp* app){
    int checks=0;auto require=[&](bool okay,const char* why){++checks;if(!okay)throw std::runtime_error(std::string("Blueprint warnings UI: ")+why);};
    auto old_sim=std::move(app->sim);auto old_editor=std::move(app->editor);const auto old_page=app->page,old_action=app->file_action,old_message=app->message,old_drawer=app->flight_drawer;const bool old_started=app->started,old_refitting=app->refitting,old_pause=app->paused_before_menu,old_map=app->map_view;const auto old_camera=app->camera;const auto old_keys=app->flight_keys;const double old_scale=app->ship_scale,old_design_scale=app->design_scale;const auto old_design_pan=app->design_pan;const bool old_dragging=app->dragging,old_pan_drag=app->pan_drag;Dictionary metadata;for(auto key:app->get_meta_list())if(app->get_meta(key).get_type()!=Variant::OBJECT)metadata[key]=app->get_meta(key);const auto path=s("user://dev25-initial-resources-test.json");
    auto restore=[&]{app->sim=std::move(old_sim);app->editor=std::move(old_editor);app->file_action=old_action;app->message=old_message;app->page=old_page;app->flight_drawer=old_drawer;app->started=old_started;app->refitting=old_refitting;app->paused_before_menu=old_pause;app->map_view=old_map;app->camera=old_camera;app->flight_keys=old_keys;app->ship_scale=old_scale;app->design_scale=old_design_scale;app->design_pan=old_design_pan;app->dragging=old_dragging;app->pan_drag=old_pan_drag;for(auto key:app->get_meta_list())app->remove_meta(key);for(auto key:metadata.keys())app->set_meta(key,metadata[key]);DirAccess::remove_absolute(ProjectSettings::get_singleton()->globalize_path(path));app->rebuild();app->design_scale=old_design_scale;app->design_pan=old_design_pan;};
    try{
        app->sim=std::make_unique<Simulation>(app->catalog.get());app->editor=std::make_unique<BlueprintEditor>(app->catalog.get());
        auto design=app->catalog->presets[0];for(auto& p:design["parts"]){const auto& d=app->catalog->definition(p);if(d.contains("capacityKg"))p["fuelKg"]=0;if(d.contains("capacityWh"))p["chargeWh"]=0;}
        auto file=FileAccess::open(path,FileAccess::WRITE);require(file.is_valid(),"isolated import fixture opens");file->store_string(s(design.dump()));file.unref();app->file_action="load_blueprint";app->path_selected(path);
        require(app->page=="assembly","real blueprint import opens the construction page");int tanks=0;for(const auto& p:app->editor->blueprint["parts"]){const auto& d=app->catalog->definition(p);if(d.contains("capacityKg")){++tanks;require(number(p,"fuelKg")==number(d,"capacityKg"),"blueprint imports show initial full tanks");}}require(tanks>0,"initial-fill test contains real tanks");
        apply_blueprint_warnings_fixture(*app,s("fixture:dev25-diagnostics"));require(app->status_label&&app->status_label->get_name()==StringName("AssemblyWarnings"),"actual footer is the diagnostic label");require(app->status_label->get_text().contains(s("甲烷")),"real footer names the missing engine propellant");require(!app->status_label->get_text().contains(s("新航行开始")),"simulation success events cannot replace design diagnostics");require(app->status_label->get_theme_color("font_color").r>.9,"diagnostic text is red");require(!app->status_label->get_tooltip_text().is_empty(),"clipped warnings retain the complete hover list");
        auto changed=app->editor->blueprint;for(auto& p:changed["parts"])if(text(p,"typeId")=="tank-large")p["fuelId"]="liquid-methane";app->editor->set_blueprint(pristine_design_blueprint(*app->catalog,changed));update_blueprint_warnings(*app);require(!app->status_label->get_text().contains(s("燃料与发动机不匹配")),"editing tank medium immediately removes the resolved mismatch");
        app->show_message(s("文件未应用：验证失败"));require(app->status_label->get_text().contains(s("文件未应用")),"design diagnostics must not swallow actual file/action failures");app->show_message(s("文件操作完成"));require(!app->status_label->get_text().contains(s("文件未应用")),"success clears an obsolete action error without removing current design warnings");
        restore();return {{"passed",true},{"assertions",checks},{"scope","real blueprint-import path initializes tanks; live red per-body diagnostics and full hover text respond to a resolved fuel mismatch"}};
    }catch(...){restore();throw;}
}
}
