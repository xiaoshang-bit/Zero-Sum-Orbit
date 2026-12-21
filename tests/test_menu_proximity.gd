# Drive the real viewport through tools/menu_proximity.py. The assertions
# inspect the rendered pixels, independent of the hover shader's parameters.
extends SceneTree

const DISTANCES := [380, 290, 210, 155, 105, 65, 24]
var app: Control
var output: String
var pointer := Vector2.ZERO
var failures: Array[String] = []
var pages := {}


func _initialize() -> void:
    run.call_deferred()


func frames(count: int) -> void:
    for i in count:
        await process_frame
        await RenderingServer.frame_post_draw


func move(at: Vector2) -> void:
    var event := InputEventMouseMotion.new()
    event.position = at
    event.global_position = at
    event.relative = at - pointer
    pointer = at
    root.push_input(event, true)


func capture(name: String) -> Image:
    var frame := root.get_texture().get_image()
    if frame.save_png(output.path_join(name + ".png")) != OK:
        failures.append("Cannot save " + name)
    return frame


# Remove the sky's contribution before measuring the white overlay. Average
# across five scanlines to reduce the influence of film grain and tiny stars.
func profile(frame: Image, sky: Image, at: Vector2i) -> Dictionary:
    var levels := PackedFloat32Array()
    for x in 120:
        var difference := 0.0
        var available := 0.0
        for y in range(-2, 3):
            var pos := at + Vector2i(x, y)
            var base := sky.get_pixelv(pos).r
            difference += frame.get_pixelv(pos).r - base
            available += 1.0 - base
        levels.append(clampf(difference / maxf(available, 0.01), 0.0, 1.0))
    var center := (levels[0] + levels[1] + levels[2]) / 3.0
    # Relative thresholds prevent a sharp, translucent circle from passing
    # as a blurred one. Widening the radius alone won't increase this width.
    var edge90 := -1
    var edge10 := -1
    if center > 0.04:
        for x in levels.size():
            if edge90 < 0 and levels[x] <= 0.9 * center:
                edge90 = x
            if levels[x] <= 0.1 * center:
                edge10 = x
                break
    return {"center": center, "edge90": edge90, "edge10": edge10, "width": edge10 - edge90}


func check_page(page: String, id: String) -> void:
    var button := app.find_child(id, true, false) as Button
    if not button or not button.is_visible_in_tree():
        failures.append("Missing " + id)
        return
    var box := button.get_global_rect()
    var rim := Vector2(box.end.x, box.get_center().y)
    var away := Vector2(1000, 600)
    move(away)
    await frames(65)
    var sky := capture(page + "_away")
    var samples := []
    for distance in DISTANCES:
        move(rim + Vector2(distance, 0))
        await frames(60)
        var name := page + "_" + str(distance)
        var image := capture(name)
        var sample := profile(image, sky, Vector2i(pointer))
        sample["distance"] = distance
        sample["file"] = name + ".png"
        samples.append(sample)
    var soft: Dictionary = samples[1]
    var near: Dictionary = samples.back()
    if soft.center < 0.08 or soft.width < 7:
        failures.append(page + " missing blurred circle before hover")
    if near.center < 0.85 or near.width > 5 or near.edge10 < 8:
        failures.append(page + " circle not sharp near the button")
    for i in range(2, samples.size()):
        var prev: Dictionary = samples[i - 1]
        var current: Dictionary = samples[i]
        if current.center < prev.center - 0.025 or current.width > prev.width + 1:
            failures.append(page + " focus interrupted at " + str(current.distance))
    var intermediate := false
    for i in range(2, samples.size() - 1):
        var m: Dictionary = samples[i]
        if m.center > 0.12 and m.width > near.width + 1 and m.width < soft.width - 1:
            intermediate = true
    if not intermediate:
        failures.append(page + " no intermediate focus state")
    var probe := Vector2i(box.position.x + 17, box.get_center().y)
    move(box.get_center())
    await frames(60)
    var filled := capture(page + "_hover").get_pixelv(probe).r
    if filled < 0.85:
        failures.append(page + " button did not fill on hover")
    move(away)
    await frames(80)
    var clear := capture(page + "_clear")
    var residue := 0.0
    for pos in [probe, Vector2i(away), Vector2i(rim + Vector2(24, 0))]:
        residue = maxf(residue, absf(clear.get_pixelv(pos).r - sky.get_pixelv(pos).r))
    if residue > 0.04:
        failures.append(page + " highlight stayed after pointer left")
    pages[page] = {"samples": samples, "hover": filled, "residue": residue}


func finish() -> void:
    print("MENU_PROXIMITY " + JSON.stringify({
        "version": ProjectSettings.get_setting("application/config/version"),
        "adapter": RenderingServer.get_video_adapter_name(),
        "pages": pages, "failures": failures,
    }))
    quit(0 if failures.is_empty() else 1)


func run() -> void:
    output = OS.get_environment("ORBIT_PROXIMITY_OUTPUT").simplify_path()
    var profile_root := output.path_join("appdata/MoonFlightCPP")
    if not output.is_absolute_path() or OS.get_user_data_dir().simplify_path().nocasecmp_to(profile_root) != 0:
        failures.append("Refusing to load outside the test profile")
        finish()
        return
    app = load("res://scenes/main.tscn").instantiate()
    app.set_meta("home_preview_body", "moon")
    root.add_child(app)
    current_scene = app
    for i in 500:
        await process_frame
        if not app.get_meta("startup_loading", false) and app.get_meta("runtime_initialization_succeeded", false):
            break
    await frames(55)
    await check_page("home", "Menu_start")
    var start := app.find_child("Menu_start", true, false) as Button
    if start:
        start.emit_signal("pressed")
        # Wait for the dropdown to settle before sampling its button edges.
        await frames(55)
        await check_page("start", "Choice_mode_campaign")
    finish()
