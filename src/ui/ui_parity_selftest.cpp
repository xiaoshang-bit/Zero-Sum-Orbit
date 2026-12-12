#include "lunar_slots.hpp"
#include <godot_cpp/classes/dir_access.hpp>
#include "godot/app.hpp"
#include "core/systems.hpp"
#include "core/blueprint_design.hpp"
#include <godot_cpp/classes/engine.hpp>
#include <godot_cpp/classes/file_access.hpp>
#include <godot_cpp/classes/line_edit.hpp>
#include <godot_cpp/classes/option_button.hpp>
#include <godot_cpp/classes/scene_tree.hpp>
#include <godot_cpp/classes/spin_box.hpp>
#include <godot_cpp/classes/time.hpp>
#include <godot_cpp/classes/viewport.hpp>
#include <algorithm>
#include <cmath>
#include <exception>
#include <functional>
#include <stdexcept>
#include <vector>

using namespace moonflight;
namespace godot {
namespace {
String u(const std::string& value) { return String::utf8(value.c_str()); }
std::string raw(const String& value) { return value.utf8().get_data(); }
Node* find(Node* root, const std::function<bool(Node*)>& predicate) {
    if (!root)return nullptr;
    if (predicate(root))return root;
    for (int i = 0; i < root->get_child_count(); ++i)
        if (auto* result = find(root->get_child(i), predicate))return result;
    return nullptr;
}
void each(Node* root, const std::function<void(Node*)>& visit) {
    if (!root)return;visit(root);
    for (int i = 0; i < root->get_child_count(); ++i)each(root->get_child(i), visit);
}
Json stable_save(const Simulation& simulation) {
    auto result = simulation.save();result.erase("savedAt");return result;
}
}

Json MoonFlightApp::self_test_ui_restore1() {
    Json report{{"scope", "native control signals, routing and state; no pixel/GPU assertions"}, {"checks", Json::array()}};
    size_t assertions = 0;
    auto require = [&](bool okay, const std::string& detail) {
        ++assertions;if (!okay)throw std::runtime_error("UI restoration: " + detail);
    };
    require(catalog && sim && editor, "application models are ready");
    const auto saved_simulation = sim->save();
    // Preserve the complete editor undo history and simulation caches/inputs,
    // not just their serialized subsets. Every tested control uses fresh models.
    auto original_editor = std::move(editor);
    auto original_sim = std::move(sim);
    const Json original_preferences = preferences;
    Dictionary metadata;
    for (const auto& key : get_meta_list())if (get_meta(key).get_type() != Variant::OBJECT)metadata[key] = get_meta(key);
    const String original_page = page, original_file_action = file_action, original_language = language,
                 original_drawer = flight_drawer, original_message = message;
    const auto original_part_id = flight_part_id, original_focus = map_focus;
    const auto original_keys = flight_keys;
    const auto original_part_ids = flight_part_ids, original_target_keys = flight_target_keys,
               original_palette_ids = palette_ids, original_target_ids = target_ids,
               original_material_ids = material_ids, original_preset_names = preset_names,
               original_save_paths = save_paths, original_imported_paths = imported_save_paths;
    const bool original_started = started, original_refitting = refitting,
               original_paused_before_menu = paused_before_menu, original_translation = translation_mode,
               original_map_view = map_view, original_dragging = dragging, original_pan_drag = pan_drag,
               original_refreshing = refreshing, original_window_focused = window_focused;
    const double original_span = span_km, original_ship_scale = ship_scale,
                 original_design_scale = design_scale, original_transfer = transfer_seconds;
    const auto original_camera = camera, original_pan = design_pan, original_mouse = last_mouse;
    const int original_frame_limit = Engine::get_singleton()->get_max_fps();
    String import_slot_fixture;
    std::vector<String> blueprint_fixtures;
    bool restored = false;
    auto restore = [&] {
        if (restored)return;
        if(!import_slot_fixture.is_empty()&&FileAccess::file_exists(import_slot_fixture))DirAccess::remove_absolute(import_slot_fixture);
        for(const auto& path:blueprint_fixtures)if(FileAccess::file_exists(path))DirAccess::remove_absolute(path);
        refreshing = true;
        editor = std::move(original_editor);sim = std::move(original_sim);
        preferences = original_preferences;page = original_page;file_action = original_file_action;
        language = original_language;flight_drawer = original_drawer;message = original_message;
        flight_part_id = original_part_id;map_focus = original_focus;flight_keys = original_keys;
        flight_part_ids = original_part_ids;flight_target_keys = original_target_keys;
        palette_ids = original_palette_ids;target_ids = original_target_ids;material_ids = original_material_ids;
        preset_names = original_preset_names;save_paths = original_save_paths;imported_save_paths = original_imported_paths;
        started = original_started;refitting = original_refitting;paused_before_menu = original_paused_before_menu;
        translation_mode = original_translation;map_view = original_map_view;dragging = original_dragging;pan_drag = original_pan_drag;
        window_focused = original_window_focused;span_km = original_span;ship_scale = original_ship_scale;
        design_scale = original_design_scale;transfer_seconds = original_transfer;
        camera = original_camera;design_pan = original_pan;last_mouse = original_mouse;
        for (const auto& key : get_meta_list())remove_meta(key);
        const auto keys = metadata.keys();for (int i = 0; i < keys.size(); ++i)set_meta(keys[i], metadata[keys[i]]);
        refreshing = false;rebuild();refreshing = original_refreshing;
        Engine::get_singleton()->set_max_fps(original_frame_limit);
        restored = true;
    };
    try {
        editor = std::make_unique<BlueprintEditor>(catalog.get());editor->set_blueprint(catalog->presets.at(0));
        sim = std::make_unique<Simulation>(catalog.get());sim->systems_step = original_sim->systems_step;
        sim->restore(saved_simulation);sim->reset(catalog->presets.at(0), false);sim->systems_step = update_systems;
        preferences["language"] = "zh-CN";language = "zh-CN";
        imported_save_paths.clear();save_paths.clear();flight_keys.clear();flight_drawer = "";
        started = false;refitting = false;paused_before_menu = true;translation_mode = false;map_view = false;
        refreshing = false;page = "menu";rebuild();
        auto by_name = [&](const String& name) {
            return find(screen, [&](Node* node) { return String(node->get_name()) == name; });
        };
        auto press = [&](Button* control, const char* detail) {
            require(control && !control->is_disabled(), detail);control->emit_signal("pressed");
        };
        auto press_named = [&](const String& name) { press(Object::cast_to<Button>(by_name(name)), raw(name).c_str()); };
        auto button_text = [&](const String& caption) {
            return Object::cast_to<Button>(find(screen, [&](Node* node) {
                auto* control = Object::cast_to<Button>(node);return control && control->get_text() == caption;
            }));
        };
        auto toolbar = [&](const String& command) {
            return Object::cast_to<Button>(find(screen, [&](Node* node) {
                return Object::cast_to<Button>(node) && node->has_meta("assembly_command")
                    && String(node->get_meta("assembly_command")) == command;
            }));
        };
        auto key = [&](Key code, bool down, bool control = false) {
            Ref<InputEventKey> input;input.instantiate();input->set_physical_keycode(code);
            input->set_pressed(down);input->set_ctrl_pressed(control);_unhandled_input(input);
        };

        const auto before_start = stable_save(*sim), before_blueprint = editor->blueprint;
        auto* start_button = Object::cast_to<Button>(by_name("Menu_start"));
        require(start_button && start_button->get_focus_mode() == Control::FOCUS_ALL, "main menu start supports keyboard focus");
        press(start_button, "main menu start exists");
        require(page == "start" && !started, "start opens choices without launching a flight");
        require(!preset_picker && editor->blueprint == before_blueprint && stable_save(*sim) == before_start,
                "start does not select a preset or replace the live world");
        for(const char* mode:{"Choice_mode_campaign","Choice_mode_career"}){
            press_named(mode);require(page=="start"&&has_meta("start_mode_preview")&&!started,"unfinished mode opens its information page");
            action("back");require(page=="start"&&!has_meta("start_mode_preview"),"mode preview returns to mode selection");
        }
        press_named("Choice_mode_create");
        require(page=="create"&&!started&&editor->blueprint==before_blueprint&&stable_save(*sim)==before_start,
                "creative mode opens the existing build/load choices without changing the world");
        auto* load_choice = Object::cast_to<Button>(by_name("Choice_savegames"));
        require(load_choice && load_choice->is_disabled() == save_paths.empty(), "load choice reflects available save files");
        press_named("Choice_new_blueprint");require(page == "assembly" && !refitting, "make blueprint enters assembly");
        report["checks"].push_back("menu_button_signals_and_start_choices");

        auto* name = Object::cast_to<LineEdit>(by_name("AssemblyBlueprintName"));
        require(name && name->get_max_length() == 40, "blueprint name uses a bounded editable field");
        const auto old_name = text(editor->blueprint, "name");const auto selection = editor->selection;
        name->set_text(u("  原生界面测试蓝图  "));name->emit_signal("text_submitted", name->get_text());
        require(text(editor->blueprint, "name") == "原生界面测试蓝图" && editor->selection == selection,
                "name submission trims whitespace and preserves selection");
        press(toolbar("undo"), "assembly undo control is enabled");
        require(text(editor->blueprint, "name") == old_name && editor->selection == selection, "name undo restores name and selection");
        require(Object::cast_to<LineEdit>(by_name("AssemblyBlueprintName"))->get_text() == u(old_name), "name undo refreshes the actual field");
        key(KEY_Y, true, true);
        require(text(editor->blueprint, "name") == "原生界面测试蓝图" && editor->selection == selection, "Ctrl+Y redoes the name change");
        require(Object::cast_to<LineEdit>(by_name("AssemblyBlueprintName"))->get_text() == u("原生界面测试蓝图"), "name redo refreshes the actual field");
        report["checks"].push_back("name_lineedit_signal_undo_redo_and_selection");

        name=Object::cast_to<LineEdit>(by_name("AssemblyBlueprintName"));name->grab_focus();name->set_text(u("窗口缩放保留名称"));
        layout_size={-1,-1};_notification(NOTIFICATION_RESIZED);_process(.16);
        require(text(editor->blueprint,"name")=="窗口缩放保留名称" && Object::cast_to<LineEdit>(by_name("AssemblyBlueprintName"))->get_text()==u("窗口缩放保留名称"),"resize commits the focused name before rebuilding");
        name=Object::cast_to<LineEdit>(by_name("AssemblyBlueprintName"));name->grab_focus();name->set_text(u("返回保留名称"));key(KEY_ESCAPE,true);
        require(page=="create" && text(editor->blueprint,"name")=="返回保留名称","Escape commits the focused name before navigating");
        press_named("Choice_new_blueprint");
        report["checks"].push_back("focused_name_resize_and_escape_preserve_draft");

        // Keep the same selected part ID while changing specialized inspector
        // fields. Undo/redo must refresh their actual controls, not just data.
        std::string tank_id;
        for (const auto& part : editor->blueprint["parts"])
            if (text(catalog->definition(part), "category") == "tank") { tank_id = text(part, "id");break; }
        require(!tank_id.empty(), "inspector fixture contains a fuel tank");
        editor->select(tank_id);rebuild();
        auto tank_part = [&]() -> const Json& {
            for (const auto& part : editor->blueprint["parts"])if (text(part, "id") == tank_id)return part;
            throw std::runtime_error("UI restoration: inspector fixture tank disappeared");
        };
        auto after_caption = [&](const String& caption) -> Node* {
            auto* heading = find(screen, [&](Node* node) {
                auto* control = Object::cast_to<Label>(node);return control && control->get_text() == caption;
            });
            if (!heading || !heading->get_parent())return nullptr;
            auto* parent = heading->get_parent();const int next = heading->get_index() + 1;
            return next < parent->get_child_count() ? parent->get_child(next) : nullptr;
        };
        auto fuel_input = [&]() {
            auto* control = Object::cast_to<SpinBox>(after_caption(u("推进剂 / kg")));
            require(control != nullptr, "actual propellant SpinBox exists");return control;
        };
        auto fuel_picker = [&]() {
            auto* control = Object::cast_to<OptionButton>(after_caption(u("装载介质")));
            require(control != nullptr, "actual fuel medium OptionButton exists");return control;
        };
        const auto before_fuel_edit = editor->blueprint;
        const double previous_fuel = number(tank_part(), "fuelKg"), previous_displayed_fuel = fuel_input()->get_value();
        const double capacity = number(catalog->definition(tank_part()), "capacityKg");
        require(capacity > 0, "inspector fixture tank has a positive capacity");
        auto* quantity = fuel_input();quantity->set_value_no_signal(previous_fuel > 1 ? previous_fuel * .5 : capacity * .5);
        const double changed_fuel = quantity->get_value();
        require(std::abs(changed_fuel - previous_fuel) > 1e-6, "propellant edit changes the fixture value");
        quantity->emit_signal("value_changed", changed_fuel);
        require(std::abs(number(tank_part(), "fuelKg") - changed_fuel) < 1e-8, "propellant SpinBox signal updates the selected tank");
        press(toolbar("undo"), "propellant edit can be undone");
        require(editor->blueprint == before_fuel_edit && editor->selection == Json::array({tank_id}), "propellant undo preserves tank identity and restores data");
        require(std::abs(fuel_input()->get_value() - previous_displayed_fuel) < 1e-8, "propellant undo refreshes the same tank's SpinBox");
        key(KEY_Y, true, true);
        require(std::abs(number(tank_part(), "fuelKg") - changed_fuel) < 1e-8
                && std::abs(fuel_input()->get_value() - changed_fuel) < 1e-8, "propellant redo refreshes data and the same tank's SpinBox");

        const auto before_medium_edit = editor->blueprint;
        const auto medium_ids = Json::parse(raw(String(get_meta("assembly_values_fuelId", String("[]")))));
        const int previous_medium = fuel_picker()->get_selected();int changed_medium = -1;
        require(previous_medium >= 0 && size_t(previous_medium) < medium_ids.size()
                && medium_ids[size_t(previous_medium)] == tank_part()["fuelId"], "fuel medium selector initially matches the tank");
        for (size_t i = 0; i < medium_ids.size(); ++i)if (int(i) != previous_medium) { changed_medium = int(i);break; }
        require(changed_medium >= 0, "fuel medium selector contains an alternative");
        auto* medium = fuel_picker();medium->select(changed_medium);medium->emit_signal("item_selected", int64_t(changed_medium));
        require(tank_part()["fuelId"] == medium_ids[size_t(changed_medium)] && number(tank_part(), "fuelKg") == number(catalog->definition(tank_part()), "capacityKg"),
                "fuel medium signal changes medium and initializes full blueprint capacity");
        // The option callback normally requests a deferred rebuild. Rebuild now
        // so all following checks inspect fresh controls in this synchronous test.
        rebuild();const auto after_medium_edit = editor->blueprint;const double full_medium_display=fuel_input()->get_value();
        require(fuel_picker()->get_selected() == changed_medium && std::abs(full_medium_display-number(tank_part(),"fuelKg"))<=std::max(1e-8,fuel_input()->get_step()*.5+1e-8),
                "changed medium and full initial quantity are represented at the inspector's display precision");
        press(toolbar("undo"), "fuel medium edit can be undone");
        require(editor->blueprint == before_medium_edit && editor->selection == Json::array({tank_id}), "fuel medium undo restores data without changing selected tank");
        require(fuel_picker()->get_selected() == previous_medium && std::abs(fuel_input()->get_value() - changed_fuel) < 1e-8,
                "fuel medium undo refreshes medium and propellant controls");
        key(KEY_Y, true, true);
        require(editor->blueprint == after_medium_edit && fuel_picker()->get_selected() == changed_medium && fuel_input()->get_value() == full_medium_display,
                "fuel medium redo refreshes data and both specialized controls");
        report["checks"].push_back("same_tank_propellant_and_medium_controls_undo_redo");

        press(button_text(u("电力")), "power category button exists");
        require(String(get_meta("assembly_category", String())) == "power", "category button routes to the power library");
        size_t thumbnails = 0;
        each(screen, [&](Node* node) {
            auto* preview = Object::cast_to<MoonFlightCanvas>(node);
            if (!preview || preview->context != "assembly_thumbnail")return;
            ++thumbnails;const auto type = raw(String(preview->get_meta("assembly_preview_type", String())));
            require(catalog->parts.contains(type) && text(catalog->parts.at(type), "category") == "power",
                    "power thumbnail refers to a power definition");
        });
        require(thumbnails > 0, "power library contains native thumbnail canvases");
        press(button_text(u("菜单")), "assembly settings menu exists");
        require(page == "settings" && String(get_meta("settings_origin", String())) == "assembly", "settings remembers the assembly origin");
        action("back");require(page == "assembly", "settings back returns to assembly");
        report["checks"].push_back("category_thumbnails_and_settings_origin");

        press(button_text(u("蓝图")), "assembly blueprint button exists");require(page == "blueprints", "blueprint hub opens");
        const auto unmodified = editor->blueprint;
        press_named("GallerySource_draft");
        require(Json::parse(raw(String(get_meta("gallery_blueprint_json"))))==unmodified&&editor->blueprint==unmodified,"current-design preview matches the unmodified editor model");
        press_named("GallerySource_preset");
        require(preset_picker && catalog->presets.size() > 1, "preset preview selector is populated");
        const Array prior_tweens=get_tree()->call("get_processed_tweens");
        preset_picker->emit_signal("item_selected", int64_t(1));
        require(page == "blueprints" && editor->blueprint == unmodified, "choosing a preview does not edit the current blueprint");
        require(int(get_meta("blueprint_preset_index", -1)) == 1 && canvas && canvas->context == "blueprint_preview", "preview selection updates the preview context");
        require(Json::parse(raw(String(get_meta("gallery_blueprint_json"))))==catalog->presets.at(1),"gallery preview and export refer to the selected ship");
        const Array tweens=get_tree()->call("get_processed_tweens");
        Object* reveal=nullptr;
        for(int i=0;i<tweens.size();++i)if(!prior_tweens.has(tweens[i]))reveal=tweens[i].get_validated_object();
        const auto initial_alpha=canvas->get_modulate().a,initial_scale=canvas->get_scale().x;
        require(reveal&&initial_alpha<1&&initial_scale<1,"selection registers a scene-tree tween on the new preview");
        reveal->call("custom_step",.08);
        require(canvas->get_modulate().a>initial_alpha&&canvas->get_modulate().a<1&&canvas->get_scale().x>initial_scale&&canvas->get_scale().x<1,"preview draw transform and opacity interpolate between endpoints");
        reveal->call("custom_step",.2);
        require(std::abs(canvas->get_modulate().a-1)<1e-5&&canvas->get_scale().is_equal_approx(Vector2(1,1)),"preview finishes at full size and opacity");
        press(button_text(u("载入到编辑器")), "apply blueprint control exists");
        require(page == "assembly" && editor->blueprint == moonflight::pristine_design_blueprint(*catalog,catalog->presets.at(1)), "explicit apply loads the selected preview with full initial design resources");

        // Use a different ship from the active editor so accidentally saving
        // the draft in place of the preview cannot pass the round trip.
        const auto draft=editor->blueprint;
        auto external=catalog->presets.at(0);external["name"]="导入试验舰";
        const String stem="user://gallery-roundtrip-"+String::num_uint64(Time::get_singleton()->get_ticks_usec());
        const String input_path=stem+String("-source.ship.json"),output_path=stem+String("-export.ship.json");
        const int slot=5;const String slot_path=lunar_slot_path(true,slot);
        for(const auto& path:{input_path,output_path,slot_path})require(!FileAccess::file_exists(path),"gallery fixture reserves only unused files");
        blueprint_fixtures={input_path,output_path,slot_path};
        {
            auto output=FileAccess::open(input_path,FileAccess::WRITE);require(output.is_valid(),"external blueprint fixture opens");
            output->store_string(u(external.dump()));
        }
        press(button_text(u("蓝图")),"blueprint gallery reopens");
        press_named("GallerySource_slots");preset_picker->emit_signal("item_selected",int64_t(slot));
        require(String(get_meta("gallery_blueprint_json")).is_empty()&&canvas->blueprint_preview_parts.empty(),"empty slot clears export data and the displayed ship");
        for(const char* title:{"保存所选蓝图","导出所选蓝图","载入到编辑器"}){
            auto* button=button_text(u(title));require(button&&button->is_disabled(),"empty slot disables "+std::string(title));
        }
        file_action="load_blueprint";path_selected(input_path);
        const auto imported=Json::parse(raw(String(get_meta("gallery_blueprint_json"))));
        require(page=="blueprints"&&String(get_meta("blueprint_source"))=="imported"&&editor->blueprint==draft,"external import previews without replacing the editor");
        require(imported.at("parts")==pristine_design_blueprint(*catalog,external).at("parts")&&canvas->blueprint_preview_parts==imported.at("parts"),"preview draws the imported ship's actual parts");
        press(button_text(u("保存所选蓝图")),"save imported preview opens naming");
        press_named("LunarSlot5");press_named("LunarSlotBack");
        require(page=="blueprints"&&!FileAccess::file_exists(slot_path)&&editor->blueprint==draft,"cancelled blueprint save preserves both the empty slot and the editor");
        press(button_text(u("保存所选蓝图")),"save imported preview reopens naming");
        press_named("LunarSlot5");
        auto* title_input=Object::cast_to<LineEdit>(by_name("LunarSlotName"));
        require(title_input&&title_input->get_text()==u("导入试验舰"),"slot name initially comes from the chosen preview");
        title_input->set_text(u("月海试验舰"));title_input->emit_signal("text_changed",title_input->get_text());
        press_named("LunarSlotCommit");
        require(page=="blueprints"&&FileAccess::file_exists(slot_path)&&editor->blueprint==draft,"naming commits the slot and returns to the gallery without applying it");
        const auto named_ship=read_lunar_document(slot_path);
        require(text(named_ship,"name")=="月海试验舰"&&text(named_ship,"slotName")=="月海试验舰"&&named_ship.at("parts")==imported.at("parts"),"named slot stores the selected preview's parts");
        press_named("GallerySource_slots");preset_picker->emit_signal("item_selected",int64_t(slot));
        const auto slot_preview=Json::parse(raw(String(get_meta("gallery_blueprint_json"))));
        require(text(slot_preview,"name")=="月海试验舰"&&slot_preview.at("parts")==named_ship.at("parts")&&canvas->blueprint_preview_parts==named_ship.at("parts"),"choosing the saved slot previews its named ship");
        file_action="export_blueprint";path_selected(output_path);
        require(read_lunar_document(output_path)==slot_preview&&read_lunar_document(input_path)==external&&editor->blueprint==draft,"export writes the selected slot and preserves the source file and active draft");
        file_action="load_blueprint";path_selected(output_path);
        require(page=="blueprints"&&String(get_meta("blueprint_source"))=="imported"&&editor->blueprint==draft,"reimporting the exported file again requires explicit application");
        press(button_text(u("载入到编辑器")),"apply reimported export");
        require(page=="assembly"&&editor->blueprint==pristine_design_blueprint(*catalog,slot_preview),"applying the exported document restores the named ship and its design resources");
        report["checks"].push_back("gallery_external_named_slot_export_reimport_and_selection_tween");
        require(!toolbar("back"),"assembly toolbar no longer has a back control");press(toolbar("assembly_external_view"),"external view replaces the assembly back control");require(bool(get_meta("assembly_external_view",false)),"new toolbar control enables external view");press(toolbar("assembly_external_view"),"external view toggles back to editing");action("back");require(page == "create", "assembly back action returns to creative flight choices");
        started = true;paused_before_menu = false;page = "flight";rebuild();action("refit");
        require(page == "assembly" && refitting, "refit enters assembly for the current ship");
        require(!toolbar("back")&&toolbar("assembly_external_view"),"refit also uses the external-view toolbar");action("back");require(page == "flight", "refit back action returns to flight");
        report["checks"].push_back("blueprint_preview_apply_and_contextual_back");

        // Reserved test files live only in user://. Existing files are never
        // overwritten or removed; use a unique suffix if a previous run exists.
        String save_path = "user://ui_parity_selftest.save.json";
        if (FileAccess::file_exists(save_path))save_path = "user://ui_parity_selftest_" + String::num_uint64(Time::get_singleton()->get_ticks_usec()) + ".save.json";
        String invalid_path = save_path.get_basename() + ".invalid.save.json";
        require(!FileAccess::file_exists(save_path) && !FileAccess::file_exists(invalid_path), "test file names do not overwrite existing data");
        Simulation archived(catalog.get());archived.systems_step = update_systems;archived.reset(catalog->presets.at(0), false);
        archived.time = 123.25;for (auto& ship : archived.ships)ship.state.t = archived.time;
        archived.player()->state.x += 3;archived.paused = true;auto saved = archived.save();
        auto write = [&](const String& path, const Json& document) {
            auto output = FileAccess::open(path, FileAccess::WRITE);require(output.is_valid(), "self-test fixture file opens");
            output->store_string(u(document.dump()));output->flush();
        };
        write(save_path, saved);auto invalid = saved;invalid["world"]["parts"] = Json::array();write(invalid_path, invalid);
        navigate("menu");action("load_save");const auto live_before_import=stable_save(*sim);
        const auto destination=lunar_slot_path(false,7);
        require(!FileAccess::file_exists(destination),"import fixture uses an empty private slot");
        import_slot_fixture=destination;
        file_action="import_save";path_selected(invalid_path);
        require(page=="savegames"&&!FileAccess::file_exists(destination)&&stable_save(*sim)==live_before_import,"invalid import leaves slots and simulation untouched");
        require(message.begins_with(u("文件未应用：")),"invalid import reports its validation failure");
        file_action="import_save";path_selected(save_path);
        require(page=="slots"&&has_meta("lunar_import_save_json")&&stable_save(*sim)==live_before_import,"validated import opens the naming screen without restoring the world");
        press_named("LunarSlot7");press_named("LunarSlotBack");
        require(page=="savegames"&&!has_meta("lunar_import_save_json")&&!FileAccess::file_exists(destination),"cancelled import writes no slot");
        file_action="import_save";path_selected(save_path);press_named("LunarSlot7");
        auto* slot_name=Object::cast_to<LineEdit>(by_name("LunarSlotName"));
        require(slot_name&&slot_name->is_editable(),"import can be given a name");
        slot_name->set_text(u("月轨导入"));slot_name->emit_signal("text_changed",slot_name->get_text());
        press_named("LunarSlotCommit");
        const auto stored=read_lunar_document(destination);
        require(page=="savegames"&&text(stored,"slotName")=="月轨导入"&&stored.at("world")==saved.at("world")&&stable_save(*sim)==live_before_import,"confirmed import copies the named world to a game slot without starting it");
        require(read_lunar_document(save_path)==saved,"import leaves the external source untouched");
        press_named("LunarSlot7");press_named("LunarSlotCommit");
        require(page == "flight" && started && !refitting && flight_keys.empty() && std::abs(sim->time - archived.time) < 1e-9
                && std::abs(sim->player()->state.x - archived.player()->state.x) < 1e-9, "explicit load restores the selected archived world");
        report["fixtureFiles"] = Json::array({raw(save_path), raw(invalid_path)});
        report["checks"].push_back("save_import_preview_validation_rollback_and_explicit_load");

        sim->target_id="body:moon";refresh_attitude_controls();
        const std::vector<std::string> modes{"manual", "hold", "prograde", "retrograde", "radial-out", "radial-in", "target", "anti-target", "target-normal"};
        auto attitude = [&](const std::string& mode) {
            return Object::cast_to<Button>(get_meta("attitude_button_" + u(mode).replace("-","_")).get_validated_object());
        };
        auto exclusive = [&](const std::string& selected_mode) {
            size_t pressed_count = 0;
            for (const auto& mode : modes) {
                auto* control = attitude(mode);require(control && control->is_toggle_mode(), "attitude controls exist and toggle");
                if (control->is_pressed())++pressed_count;
                require(control->is_pressed() == (mode == selected_mode), "attitude highlight matches simulation mode");
            }
            require(pressed_count == 1, "exactly one attitude button is selected");
        };
        for (const auto& mode : modes) { press(attitude(mode), "attitude mode is enabled");require(sim->mode == mode, "attitude button signal selects mode");exclusive(mode); }
        get_viewport()->gui_release_focus();sim->paused = false;
        require(sim->controllable(*sim->player()), "keyboard flight fixture is controllable");
        key(KEY_A, true);require(sim->mode == "manual" && sim->input_turn == 1, "keyboard A selects manual and turns");exclusive("manual");
        key(KEY_A, false);require(sim->input_turn == 0, "keyboard A release clears turn input");
        report["checks"].push_back("nine_attitude_buttons_exclusive_after_signals_and_keyboard");
        report["assertionCount"] = assertions;report["passed"] = true;
        restore();return report;
    } catch (...) {
        auto failure = std::current_exception();restore();std::rethrow_exception(failure);
    }
}
}
