# Run via tools/home_gallery.py only. The test uses real button signals,
# project materials and textures, plus a fresh user:// profile.
extends SceneTree

const MENU := {"Menu_start": "开始游戏", "Menu_settings": "设置", "Menu_quit": "退出游戏",
    "Menu_designer": "开发者工具"}
const MENU_Y := [230, 286, 342, 397]
const SETTLE_FRAMES := 55  # Allow the last dropdown row to finish at 60 Hz.
const BODIES := ["moon", "earth", "mars", "mercury", "europa", "callisto",
    "ganymede", "jupiter", "io", "pluto"]
var output: String
var app: Control
var failures: Array[String] = []
var entries: Array[String] = []
var sky_seeds: Array[float] = []
var captures := []
var routes := []
var surfaces := {}
var surface_deltas := {}
var hover_samples := {}
var pointer := Vector2.ZERO


func _initialize() -> void:
    run.call_deferred()


func finish() -> void:
    var report := {
        "version": ProjectSettings.get_setting("application/config/version"),
        "adapter": RenderingServer.get_video_adapter_name(),
        "userDirectory": OS.get_user_data_dir(),
        "entries": entries, "skySeeds": sky_seeds, "routes": routes, "captures": captures,
        "meanSurfaceDeltas": surface_deltas,
        "hoverSamples": hover_samples,
        "failures": failures, "passed": failures.is_empty(),
    }
    print("HOME_GALLERY " + JSON.stringify(report))
    if not failures.is_empty():
        quit(1)
        return
    # The real quit action should terminate normally from this isolated run.
    app.find_child("Menu_quit", true, false).emit_signal("pressed")
    for i in 10:
        await process_frame
    push_error("Menu_quit did not exit")
    quit(2)


func frames(count: int) -> void:
    for i in count:
        await process_frame
        await RenderingServer.frame_post_draw


func current_body() -> String:
    return str(app.get_meta("home_body", ""))


func click(id: String) -> bool:
    var button := app.find_child(id, true, false) as Button
    if button == null or not button.is_visible_in_tree() or button.disabled:
        failures.append("No available button " + id)
        return false
    button.emit_signal("pressed")
    await frames(SETTLE_FRAMES)
    return true


func check_entry() -> void:
    var body := current_body()
    var seed_value := float(app.get_meta("home_sky_seed", -1.0))
    if body not in BODIES:
        failures.append("No eligible celestial body on entry: " + body)
    if seed_value < 0.0:
        failures.append("Missing sky seed")
    if not entries.is_empty() and (body != entries[0] or seed_value != sky_seeds[0]):
        failures.append("Returning to the home screen changed the session sky")
    entries.append(body)
    sky_seeds.append(seed_value)


func check_menu_style(tag: String, button: Button) -> void:
    var normal := button.get_theme_stylebox("normal")
    if not (normal is StyleBoxEmpty or (normal is StyleBoxFlat and (not normal.draw_center or normal.bg_color.a < 0.01))):
        failures.append(tag + " opaque button background " + str(button.name))
    var ink := button.get_theme_color("font_color")
    if ink.a < 0.9 or ink.r < 0.75 or ink.g < 0.14 or ink.g > 0.68 or ink.r - ink.g < 0.24 or ink.b > ink.g + 0.03:
        failures.append(tag + " expected orange-red button text " + str(button.name) + " " + str(ink))


func check_layout(tag: String) -> Dictionary:
    var rects := {}
    var viewport := Rect2(Vector2.ZERO, Vector2(root.size)).grow(1.0)
    var previous := Rect2()
    var labels := ["HomeTitle", "ApplicationVersion", "HomeAuthor"]
    var ids := MENU.keys() + labels
    for id in ids:
        var ctrl := app.find_child(id, true, false) as Control
        if ctrl == null or not ctrl.is_visible_in_tree():
            failures.append(tag + " missing " + id)
            continue
        var box := ctrl.get_global_rect()
        rects[id] = [box.position.x, box.position.y, box.size.x, box.size.y]
        if not box.has_area() or not viewport.encloses(box):
            failures.append(tag + " out of viewport " + id + " " + str(box))
        if id in MENU:
            if not ctrl is Button or ctrl.text != MENU[id] or ctrl.disabled or ctrl.focus_mode != Control.FOCUS_ALL:
                failures.append(tag + " wrong button text or focus " + id)
            else:
                check_menu_style(tag, ctrl)
            if previous.has_area() and (previous.end.y > box.position.y or absf(previous.get_center().x - box.get_center().x) > 2):
                failures.append(tag + " misaligned buttons " + id)
            if root.size == Vector2i(1280, 720) and box.get_center().distance_to(Vector2(188, MENU_Y[ids.find(id)])) > 6.0:
                failures.append(tag + " misplaced button " + id)
            previous = box
        elif id == "ApplicationVersion" and (not ctrl is Label or ctrl.text != ProjectSettings.get_setting("application/config/version")):
            failures.append(tag + " incorrect version")
        elif id == "HomeTitle" and (not ctrl is Label or ctrl.text.replace(" ", "") != "零和轨道"):
            failures.append(tag + " incorrect game title")
        elif id == "HomeTitle" and root.size == Vector2i(1280, 720):
            if absf(box.get_center().y - 128) > 8 or absf(box.size.x - 404) > 30:
                failures.append(tag + " incorrect title bounds " + str(box))
        elif id == "HomeAuthor" and (not ctrl is Label or not ctrl.text.contains("小尚")):
            failures.append(tag + " no author")
    for id in ["Menu_diagnostics", "Menu_resume"]:
        var other := app.find_child(id, true, false) as Control
        if other and other.is_visible_in_tree():
            failures.append(tag + " extra button " + id)
    return rects


func visit_start() -> bool:
    if not await click("Menu_start"):
        return false
    for id in ["Choice_mode_create", "Menu_diagnostics"]:
        var button := app.find_child(id, true, false) as Button
        if button == null or not button.is_visible_in_tree() or button.disabled:
            failures.append("Start page missing " + id)
            return false
    var designer := app.find_child("Menu_designer", true, false) as Button
    if designer and designer.is_visible_in_tree():
        failures.append("Developer tools duplicated on start page")
        return false
    routes.append("start")
    return true


func return_from_start() -> bool:
    for node in app.find_children("*", "Button", true, false):
        if node.is_visible_in_tree() and node.text == "返回":
            node.emit_signal("pressed")
            await frames(SETTLE_FRAMES)
            routes.append("start-back")
            return true
    failures.append("Start page missing return button")
    return false


func move_pointer(at: Vector2) -> void:
    var motion := InputEventMouseMotion.new()
    motion.position = at
    motion.global_position = at
    motion.relative = at - pointer
    pointer = at
    root.push_input(motion, true)


func pointer_click(id: String) -> bool:
    var button := app.find_child(id, true, false) as Button
    if button == null or not button.is_visible_in_tree() or button.disabled:
        failures.append("No clickable button " + id)
        return false
    move_pointer(button.get_global_rect().get_center())
    await frames(2)
    for down in [true, false]:
        var event := InputEventMouseButton.new()
        event.button_index = MOUSE_BUTTON_LEFT
        event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
        event.pressed = down
        event.position = pointer
        event.global_position = pointer
        root.push_input(event, true)
        await frames(1)
    await frames(SETTLE_FRAMES)
    return true


# Sample clear space inside the button, away from glyphs and the rounded ends.
func hover_whiteness(frame: Image, center: Vector2) -> float:
    var total := 0.0
    for x in range(-68, -63):
        for y in range(-2, 3):
            var pixel := frame.get_pixelv(Vector2i(center) + Vector2i(x, y))
            total += minf(pixel.r, minf(pixel.g, pixel.b))
    return total / 25.0


func check_home_pointer() -> void:
    var layer := app.find_child("HomeHover", true, false) as Control
    if root.size != Vector2i(1280, 720) or layer == null or layer.mouse_filter != Control.MOUSE_FILTER_IGNORE:
        failures.append("Expected a non-interactive HomeHover layer at 1280x720")
        return
    var centers: Array[Vector2] = []
    for id in MENU:
        var button := app.find_child(id, true, false) as Button
        if button == null or button.get_global_rect().size != Vector2(164, 50):
            failures.append("Unexpected hover target bounds " + id)
            return
        centers.append(button.get_global_rect().get_center())
    var away := Vector2(600, 500)
    var names := ["hover_start", "hover_settings", "hover_clear"]
    for i in names.size():
        move_pointer(centers[i] if i < 2 else away)
        await frames(45)
        var frame := root.get_texture().get_image()
        var file := str(names[i]) + ".png"
        if frame == null or frame.save_png(output.path_join(file)) != OK:
            failures.append("Could not save " + file)
            return
        var samples := {}
        for j in 2:
            var white := hover_whiteness(frame, centers[j])
            var id := str(MENU.keys()[j])
            samples[id] = white
            if (j == i and white < 0.85) or (j != i and white > 0.55):
                failures.append("%s unexpected white level on %s: %.3f" % [file, id, white])
        hover_samples[file] = samples
        if i == 0:
            move_pointer(centers[0] + Vector2(100, 19))
            await frames(35)
            var edge := root.get_texture().get_image()
            if edge.save_png(output.path_join("hover_bridge.png")) != OK:
                failures.append("Unable to capture droplet edge")
            # Verify that the rounded end joins the expanded pointer.
            for x in range(58, 126):
                if edge.get_pixelv(Vector2i(centers[0]) + Vector2i(x, 9)).b < 0.86:
                    failures.append("Gap between pill and pointer at " + str(x))
                    break
    var tab := InputEventKey.new()
    tab.keycode = KEY_TAB
    tab.pressed = true
    root.push_input(tab, true)
    await frames(1)
    var release := tab.duplicate() as InputEventKey
    release.pressed = false
    root.push_input(release, true)
    await frames(40)
    var focused := root.gui_get_focus_owner()
    if focused == null or str(focused.name) not in MENU:
        failures.append("Tab failed to focus a menu action")
    elif hover_whiteness(root.get_texture().get_image(),focused.get_global_rect().get_center()) < 0.85:
        failures.append("Keyboard focus has no white highlight")
    if not await pointer_click("Menu_designer"):
        return
    if not await pointer_click("Dev_back_home"):
        return
    move_pointer(away)
    await frames(3)
    if app.find_child("Dev_back_home", true, false) != null:
        failures.append("Developer workspace remained open after back-home click")
        return
    check_layout("designer-back")
    check_entry()
    routes.append("designer-back")


# Compare the two hemispheres at the same height so the sky gradient
# cannot be mistaken for illumination. Sample regions avoid UI and rim.
func inspect_background(frame: Image) -> Dictionary:
    var size := Vector2(frame.get_size())
    var center := size * Vector2(0.716, 0.481)
    var radius := minf(size.x/1280.0, size.y/720.0) * 201.0
    var lit := 0.0
    var dark := 0.0
    var sky := 0.0
    var count := 0
    for i in range(50, 83, 2):
        for j in range(-45, -8, 2):
            var offset := Vector2(i, j) * (radius / 100.0)
            lit += frame.get_pixelv(Vector2i(center + offset * Vector2(-1, 1))).get_luminance()
            dark += frame.get_pixelv(Vector2i(center + offset)).get_luminance()
            sky += frame.get_pixelv(Vector2i(center - Vector2(radius * 1.15, -offset.y))).get_luminance()
            count += 1
    # On the unlit limb the foreground sky must stay continuous, including
    # its colour. Average across a patch to ignore fixed grain and stars.
    var inside := Color(0, 0, 0, 0)
    var outside := Color(0, 0, 0, 0)
    for x in range(16):
        for y in range(16):
            var step := Vector2(x, y) * 0.007
            inside += frame.get_pixelv(Vector2i(center + radius * (Vector2(0.66, 0.40) + step)))
            outside += frame.get_pixelv(Vector2i(center + radius * (Vector2(1.01, 0.40) + step)))
    var diff := (inside - outside) / 256.0
    return {"lit": lit/count, "shadow": dark/count, "sky": sky/count,
        "nightSkyDelta": maxf(absf(diff.r), maxf(absf(diff.g), absf(diff.b)))}


# The same image with regenerated stars would have a different PNG hash.
# Compare only pixels well inside each illuminated disc at the same size.
func compare_surfaces(body: String, frame: Image) -> void:
    var sample := PackedFloat32Array()
    var center := Vector2(frame.get_size()) * Vector2(0.716, 0.481)
    for y in range(-130, 21, 5):
        for x in range(-148, 41, 5):
            if x*x + y*y < 160*160:
                sample.append(frame.get_pixelv(Vector2i(center) + Vector2i(x, y)).get_luminance())
    for previous in surfaces:
        var other: PackedFloat32Array = surfaces[previous]
        var distance := 0.0
        for i in sample.size():
            distance += absf(sample[i] - other[i])
        distance /= sample.size()
        surface_deltas[previous + "-" + body] = distance
        if distance < 0.01:
            failures.append("%s and %s have indistinguishable surfaces" % [previous, body])
    surfaces[body] = sample


# A transposed italic transform makes the horizontal strokes slope downhill.
# Count level top edges, since overlapping strokes also form long white runs.
func horizontal_title_rows(frame: Image, box: Array) -> int:
    var left := maxi(0, floori(box[0]))
    var right := mini(frame.get_width(), ceili(box[0] + box[2]))
    var top := maxi(0, floori(box[1]))
    var bottom := mini(frame.get_height(), ceili(box[1] + box[3]))
    var min_run := maxi(4, ceili(box[2] * 0.018))
    var rows := 0
    for y in range(top + 1, bottom):
        var run := 0
        for x in range(left, right):
            if frame.get_pixel(x, y).r8 > 204 and frame.get_pixel(x, y - 1).r8 <= 204:
                run += 1
                if run >= min_run:
                    rows += 1
                    break
            else:
                run = 0
    return rows


func capture(body: String, size: Vector2i) -> void:
    var tag := "%s_%dx%d" % [body, size.x, size.y]
    var seed_before := float(app.get_meta("home_sky_seed", -1.0))
    if root.size != size:
        var old := app.find_child("Menu_start", true, false).get_instance_id()
        root.size = size
        # The game debounces actual resize notifications before rebuilding.
        for i in 90:
            await frames(1)
            var fresh := app.find_child("Menu_start", true, false)
            if fresh and fresh.get_instance_id() != old and app.size == Vector2(size):
                break
    await frames(12)
    if seed_before != float(app.get_meta("home_sky_seed", -1.0)):
        failures.append(tag + " star field changed on resize")
    if current_body() != body:
        failures.append(tag + " unexpected body " + current_body())
    var layout := check_layout(tag)
    var frame := root.get_texture().get_image()
    var name := tag + ".png"
    if frame == null or frame.get_size() != size or frame.save_png(output.path_join(name)) != OK:
        failures.append(tag + " frame capture failed, window " + str(root.size))
        return
    if size == Vector2i(1280, 720):
        compare_surfaces(body, frame)
    var light := inspect_background(frame)
    if light.lit < light.sky + 0.035 or light.lit < light.shadow + 0.015:
        failures.append(tag + " missing sunlit hemisphere " + JSON.stringify(light))
    if light.nightSkyDelta > 0.022:
        failures.append(tag + " night side obscures the sky " + JSON.stringify(light))
    var title_rows := horizontal_title_rows(frame, layout.HomeTitle) if layout.has("HomeTitle") else 0
    if title_rows < 4:
        failures.append(tag + " title has too few level horizontal edges: " + str(title_rows))
    captures.append({"lighting": light, "body": body, "size": [size.x, size.y], "file": name,
        "layout": layout, "horizontalTitleRows": title_rows})


func run() -> void:
    output = OS.get_environment("ORBIT_HOME_OUTPUT").simplify_path()
    if not output.is_absolute_path() or OS.get_user_data_dir().simplify_path().nocasecmp_to(output.path_join("appdata/MoonFlightCPP")) != 0:
        failures.append("Refusing to load menu outside gallery sandbox")
        finish()
        return
    app = load("res://scenes/main.tscn").instantiate()
    root.add_child(app)
    current_scene = app
    for i in 500:
        await process_frame
        if not app.get_meta("startup_loading", false) and app.get_meta("runtime_initialization_succeeded", false):
            break
    await frames(SETTLE_FRAMES)
    check_entry()
    check_layout("startup")
    if not failures.is_empty():
        finish()
        return
    if await visit_start() and await return_from_start():
        check_entry()
    if await click("Menu_settings"):
        if app.find_child("SettingsContent", true, false) == null:
            failures.append("Settings not shown")
        if await click("settings_back"):
            routes.append("settings-back")
            check_entry()
    if failures.is_empty() and OS.get_environment("ORBIT_HOME_HOVER") == "1":
        await check_home_pointer()
    if not failures.is_empty():
        finish()
        return
    # Only this gallery loop deliberately changes the body. All preceding
    # entries come from real returns without any preview overrides.
    var targets := ["moon", "earth", "mars", "jupiter"]
    if OS.get_environment("ORBIT_HOME_ALL") == "1":
        targets = BODIES.duplicate()
    for body in targets:
        if not await visit_start():
            break
        app.set_meta("home_preview_body", body)
        if not await return_from_start():
            break
        if app.has_meta("home_preview_body"):
            app.remove_meta("home_preview_body")
        await capture(body, Vector2i(1280, 720))
        if body == "moon":
            for size in [Vector2i(960, 540), Vector2i(1280, 960), Vector2i(1920, 1080), Vector2i(2560, 1080)]:
                await capture(body, size)
    finish()
