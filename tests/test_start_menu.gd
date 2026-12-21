# Run with tools/start_gallery.py. All navigation uses viewport input events.
extends SceneTree

const SIZES := [Vector2i(1280, 720), Vector2i(960, 540), Vector2i(1920, 1057)]
const GAME_TITLE := "零和轨道"
const SETTLE_FRAMES := 55  # 60 Hz simulation, including the last dropdown row.
const BUTTONS := {
    "start": ["Choice_mode_campaign", "Choice_mode_create", "Choice_mode_career", "Menu_diagnostics", "Menu_back"],
    "campaign": ["Choice_campaign_custom", "Choice_campaign_story", "Menu_back"],
    "story": ["Menu_back"],
    "career": ["Menu_back"],
    "create": ["Choice_new_blueprint", "Choice_savegames", "Menu_import_save_file", "Menu_back"],
}
var output: String
var app: Control
var pointer := Vector2.ZERO
var failures: Array[String] = []
var entries: Array[String] = []
var captures := []
var returns := []
var actions := []
var hover := {}
var reference: Image
var sky_seed: float
var title_id: int
var title_box: Rect2


func _initialize() -> void:
    run.call_deferred()


func frames(count: int) -> void:
    for i in count:
        await process_frame
        await RenderingServer.frame_post_draw


func button(id: String) -> Button:
    var found := app.find_child(id, true, false) as Button
    if found and found.is_visible_in_tree():
        return found
    if id == "Menu_back":
        for item in app.find_children("*", "Button", true, false):
            if item.is_visible_in_tree() and item.text == "返回":
                return item
    return null


func move(at: Vector2) -> void:
    var event := InputEventMouseMotion.new()
    event.position = at
    event.global_position = at
    event.relative = at - pointer
    pointer = at
    root.push_input(event, true)


func away() -> void:
    move(Vector2(root.size) * Vector2(0.57, 0.82))


func click(id: String) -> bool:
    var target := button(id)
    if not target:
        failures.append("Missing click target " + id)
        return false
    actions.append(id)
    move(target.get_global_rect().get_center())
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
    away()
    await frames(SETTLE_FRAMES)
    return true


func key(code: Key) -> void:
    actions.append(OS.get_keycode_string(code))
    for down in [true, false]:
        var event := InputEventKey.new()
        event.keycode = code
        event.physical_keycode = code
        event.pressed = down
        root.push_input(event, true)
        await frames(2)
    if code == KEY_ESCAPE or code == KEY_ENTER:
        await frames(SETTLE_FRAMES)


func body() -> String:
    return str(app.get_meta("home_body", ""))


func check_header(tag: String) -> void:
    if body() != entries[0] or float(app.get_meta("home_sky_seed", -1.0)) != sky_seed:
        failures.append(tag + " changed the celestial body or sky seed")
    var title := app.find_child("HomeTitle", true, false) as Label
    var viewport := Rect2(Vector2.ZERO, Vector2(root.size)).grow(1)
    if not title or not title.is_visible_in_tree() or title.text.replace(" ", "") != GAME_TITLE:
        failures.append(tag + " game title missing or replaced")
    elif title.get_instance_id() != title_id or not title.get_global_rect().is_equal_approx(title_box):
        failures.append(tag + " game title moved or was recreated")
    elif not title_box.has_area() or not viewport.encloses(title_box):
        failures.append(tag + " game title clipped")


func check_page(page: String) -> Dictionary:
    var layout := {}
    var tag := page + " " + str(root.size)
    check_header(tag)
    var preview := page if page in ["campaign", "career", "story"] else ""
    if str(app.get_meta("start_mode_preview", "")) != preview:
        failures.append(tag + " wrong mode preview")
    var viewport := Rect2(Vector2.ZERO, Vector2(root.size)).grow(1)
    var layer := app.find_child("HomeHover", true, false) as Control
    if not layer or layer.mouse_filter != Control.MOUSE_FILTER_IGNORE:
        failures.append(tag + " missing input-transparent hover layer")
    var boxes: Array[Rect2] = []
    for id in BUTTONS[page]:
        var item := button(id)
        if not item or item.text.is_empty():
            failures.append(tag + " missing action or caption " + id)
            continue
        var box := item.get_global_rect()
        layout[id] = [box.position.x, box.position.y, box.size.x, box.size.y]
        if not box.has_area() or not viewport.encloses(box):
            failures.append(tag + " clipped button " + id)
        for other in boxes:
            if other.intersects(box):
                failures.append(tag + " overlapping button " + id)
        boxes.append(box)
        if item.disabled != (id == "Choice_savegames") or (item.disabled and item.focus_mode != Control.FOCUS_NONE):
            failures.append(tag + " wrong disabled state " + id)
        if not item.disabled:
            var style := item.get_theme_stylebox("normal")
            if not (style is StyleBoxEmpty or (style is StyleBoxFlat and (not style.draw_center or style.bg_color.a < 0.01))):
                failures.append(tag + " opaque button " + id)
            var ink := item.get_theme_color("font_color")
            if item.focus_mode != Control.FOCUS_ALL or ink.r < 0.75 or ink.r - ink.g < 0.24 or ink.b > ink.g + 0.03:
                failures.append(tag + " wrong text color or keyboard focus " + id)
    if button("Menu_resume") or button("Menu_designer") or button("Menu_start") or button("Menu_settings") or button("Menu_quit"):
        failures.append(tag + " unexpected action for fresh profile")
    return layout


# Compare pixels on the right side with the actual home screen at this size.
# A metadata-only check cannot detect a fallback canvas or an opaque overlay.
func sky_difference(frame: Image) -> float:
    var total := 0.0
    var count := 0
    for y in range(10, 85):
        for x in range(53, 97):
            var pos := Vector2i(Vector2(root.size) * Vector2(x, y) / 100.0)
            var diff := frame.get_pixelv(pos) - reference.get_pixelv(pos)
            total += maxf(absf(diff.r), maxf(absf(diff.g), absf(diff.b)))
            count += 1
    return total/count


# Compare the full title against its actual appearance at this resolution,
# including any compositor effects that might leave a live label obscured.
func title_difference(frame: Image) -> float:
    var pixels := Rect2i(title_box).intersection(Rect2i(Vector2i.ZERO, root.size))
    var total := 0.0
    for y in range(pixels.position.y, pixels.end.y):
        for x in range(pixels.position.x, pixels.end.x):
            var diff := frame.get_pixel(x, y) - reference.get_pixel(x, y)
            total += maxf(absf(diff.r), maxf(absf(diff.g), absf(diff.b)))
    return total / maxi(1, pixels.get_area())


func capture(page: String) -> bool:
    await frames(12)
    var layout := check_page(page)
    var frame := root.get_texture().get_image()
    var file := "%s_%dx%d.png" % [page, root.size.x, root.size.y]
    if frame == null or frame.get_size() != root.size or frame.save_png(output.path_join(file)) != OK:
        failures.append("Failed to capture " + file)
        return false
    var delta := sky_difference(frame)
    if delta > 0.015:
        failures.append(file + " changed the rendered background by " + str(delta))
    var title_delta := title_difference(frame)
    if title_delta > 0.015:
        failures.append(file + " changed the rendered game title by " + str(title_delta))
    captures.append({"file": file, "body": body(), "skySeed": sky_seed, "skyDelta": delta, "layout": layout,
        "title": GAME_TITLE, "titleDelta": title_delta,
        "titleRect": [title_box.position.x, title_box.position.y, title_box.size.x, title_box.size.y]})
    return failures.is_empty()


# Sample the white fill near the left end of the pill, outside the label.
func check_hover(name: String, target: Button, active: bool) -> void:
    await frames(45)
    var frame := root.get_texture().get_image()
    var box := target.get_global_rect()
    var probe := Vector2i(box.get_center() - Vector2(box.size.x * 0.40, 0))
    var white := 0.0
    for x in range(-2, 3):
        for y in range(-2, 3):
            var pixel := frame.get_pixelv(probe + Vector2i(x, y))
            white += minf(pixel.r, minf(pixel.g, pixel.b)) / 25.0
    hover[name] = white
    if (active and white < 0.85) or (not active and white > 0.55):
        failures.append("Unexpected hover fill " + name + " " + str(white))
    if frame.save_png(output.path_join(name + ".png")) != OK:
        failures.append("Failed saving " + name)


func open_campaign() -> bool:
    var target := button("Choice_mode_campaign")
    move(target.get_global_rect().get_center())
    await check_hover("start_hover", target, true)
    # This fifth row is beyond the four previously supported on the home page.
    var back := button("Menu_back")
    move(back.get_global_rect().get_center())
    await check_hover("start_hover_back", back, true)
    away()
    await check_hover("start_clear", back, false)
    for i in 8:
        await key(KEY_TAB)
        if root.gui_get_focus_owner() == target:
            await check_hover("start_keyboard", target, true)
            await key(KEY_ENTER)
            away()
            return true
    failures.append("Tab could not focus campaign")
    return false


func exercise(size: Vector2i) -> void:
    if root.size != size:
        root.size = size
        await frames(35)
    away()
    await frames(18)
    if root.size != size or app.size != Vector2(size) or body() != entries.back():
        failures.append("Home screen changed body or failed to resize to " + str(size))
        return
    reference = root.get_texture().get_image()
    var title := app.find_child("HomeTitle", true, false) as Label
    if not title:
        failures.append("Missing title on home screen")
        return
    title_id = title.get_instance_id()
    title_box = title.get_global_rect()
    check_header("home " + str(size))
    if reference == null or reference.get_size() != size or sky_seed < 0:
        failures.append("No reference sky at " + str(size))
        return
    if not await click("Menu_start") or not await capture("start"):
        return
    if size == SIZES[0]:
        if not await open_campaign():
            return
    elif not await click("Choice_mode_campaign"):
        return
    if not await capture("campaign") or not await click("Choice_campaign_story") or not await capture("story"):
        return
    await key(KEY_ESCAPE)
    check_page("campaign")
    if not await click("Menu_back"):
        return
    check_page("start")
    if not await click("Choice_mode_career") or not await capture("career") or not await click("Menu_back"):
        return
    check_page("start")
    if not await click("Choice_mode_create") or not await capture("create"):
        return
    if size == SIZES[0]:
        var disabled := button("Choice_savegames")
        move(disabled.get_global_rect().get_center())
        await check_hover("create_disabled", disabled, false)
    # A disabled slot must ignore a real click and leave the create page intact.
    if not await click("Choice_savegames"):
        return
    await frames(32)
    check_page("create")
    if not await click("Menu_back"):
        return
    check_page("start")
    if not await click("Menu_back"):
        return
    check_header("return " + str(size))
    if not button("Menu_start") or button("Choice_mode_create") or button("Menu_back"):
        failures.append("Home menu did not replace the collapsed dropdown")
    var restored := root.get_texture().get_image()
    var sky_delta := sky_difference(restored)
    var title_delta := title_difference(restored)
    if sky_delta > 0.015 or title_delta > 0.015:
        failures.append("Return to home changed the rendered sky or title at " + str(size))
    returns.append({"size": [size.x, size.y], "skyDelta": sky_delta, "titleDelta": title_delta})
    entries.append(body())


func finish() -> void:
    var report := {"version": ProjectSettings.get_setting("application/config/version"),
        "adapter": RenderingServer.get_video_adapter_name(), "userDirectory": OS.get_user_data_dir(),
        "skySeed": sky_seed, "returns": returns,
        "entries": entries, "captures": captures, "actions": actions, "hover": hover,
        "failures": failures}
    print("START_GALLERY " + JSON.stringify(report))
    quit(0 if failures.is_empty() else 1)


func run() -> void:
    output = OS.get_environment("ORBIT_START_OUTPUT").simplify_path()
    if not output.is_absolute_path() or OS.get_user_data_dir().simplify_path().nocasecmp_to(output.path_join("appdata/MoonFlightCPP")) != 0:
        failures.append("Refusing to load outside the start gallery sandbox")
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
    await frames(SETTLE_FRAMES)
    if app.has_meta("home_preview_body"):
        app.remove_meta("home_preview_body")
    if body() != "moon" or not button("Menu_start"):
        failures.append("Missing initial moon or start button")
    entries.append(body())
    sky_seed = float(app.get_meta("home_sky_seed", -1.0))
    for size in SIZES:
        if not failures.is_empty():
            break
        await exercise(size)
    finish()
