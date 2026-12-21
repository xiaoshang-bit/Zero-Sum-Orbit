extends SceneTree

# Use tools/style_gallery.py to run with an isolated profile and executable.
var app: Control
var output: String
var phase: String
var failures: Array[String] = []
var samples := {}

func _initialize() -> void:
    run.call_deferred()

func frames(n := 8) -> void:
    for i in n:
        await process_frame
        await RenderingServer.frame_post_draw

func capture(label: String) -> Image:
    await frames(18)
    var image := root.get_texture().get_image()
    if image.save_png(output.path_join(label + ".png")) != OK:
        failures.append(label + " screenshot")
    return image

func press(key: String) -> void:
    var button := app.find_child(key, true, false) as Button
    if not button or not button.is_visible_in_tree() or button.disabled:
        failures.append(key + " unavailable")
        return
    button.emit_signal("pressed")
    await frames()

func action(key: String) -> void:
    app.call("action", key)
    await frames()

func assembly(tag: String, sun: bool) -> void:
    var image := await capture(tag)
    var header := image.get_pixel(int(image.get_width() * 0.66), 4)
    var expected := Color("#d5d4be" if sun else "#1b1b1a")
    samples[tag] = header.to_html(false)
    if maxf(absf(header.r - expected.r), maxf(absf(header.g - expected.g),absf(header.b - expected.b))) > 0.04:
        failures.append(tag + " unexpected header " + samples[tag])
    if not app.find_child("AssemblyLaboratory",true,false) or app.get_meta("assembly_page_failed",false):
        failures.append("Assembly not available")

func choose(index: int, confirm: bool) -> void:
    await action("settings")
    await press("SettingsTab_graphics")
    var picker := app.find_child("Setting_uiStyle",true,false) as OptionButton
    if not picker or picker.item_count != 2 or picker.selected != 1-index:
        failures.append("Style selector selection " + str(index))
        return
    if index == 1 and confirm:
        await capture("settings_original")
    picker.select(index)
    picker.item_selected.emit(index)
    await frames()
    if confirm:
        await press("settings_apply")
        var config = JSON.parse_string(FileAccess.get_file_as_string("user://settings.json"))
        if not config is Dictionary or config.get("uiStyle") != ("second_sun" if index else "tranquility"):
            failures.append("Saved choice")
        if index == 1:
            await capture("settings_sun")
    await press("settings_back")

func run() -> void:
    output = OS.get_environment("STYLE_OUTPUT").simplify_path()
    phase = OS.get_environment("STYLE_PHASE")
    if not output.is_absolute_path() or OS.get_user_data_dir().simplify_path().nocasecmp_to(output.path_join("appdata/MoonFlightCPP")) != 0:
        quit(2)
        return
    app = load("res://scenes/main.tscn").instantiate()
    root.add_child(app)
    current_scene = app
    for i in 650:
        await process_frame
        if not app.get_meta("startup_loading",false) and app.get_meta("runtime_initialization_succeeded",false):
            break
    await frames(24)
    if phase == "legacy":
        await assembly("assembly_original",false)
        await choose(1,false)
        await assembly("after_cancel",false)
        await choose(1,true)
        await assembly("assembly_sun",true)
        await action("assembly_decal_toggle")
        await capture("decals")
        await action("assembly_decal_toggle")
        await action("lab")
        await capture("lab")
        await action("assembly")
        await action("blueprints")
        await capture("blueprints")
        await action("assembly")
        await action("launch")
        await capture("flight")
        await action("designer")
        await capture("designer")
    else:
        await assembly("after_restart",true)
        await choose(0,true)
        await assembly("restored",false)
    if app.find_children("LunarMotion*", "", false, false).size() != 1:
        failures.append("Duplicate or missing LunarMotion")
    print("STYLE_TEST ", JSON.stringify({"phase":phase, "samples":samples, "failures":failures, "version":ProjectSettings.get_setting("application/config/version")}))
    quit(0 if failures.is_empty() else 1)
