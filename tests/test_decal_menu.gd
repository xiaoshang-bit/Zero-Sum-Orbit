extends SceneTree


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


func finish() -> void:
    print("DECAL_TEST " + JSON.stringify({
        "version": ProjectSettings.get_setting("application/config/version"),
        "adapter": RenderingServer.get_video_adapter_name(),
        "pages": pages, "failures": failures,
    }))
    quit(0 if failures.is_empty() else 1)


func run() -> void:
    output = OS.get_environment("ORBIT_DECAL_OUTPUT").simplify_path()
    var profile_root := output.path_join("appdata/MoonFlightCPP")
    if not output.is_absolute_path() or OS.get_user_data_dir().simplify_path().nocasecmp_to(profile_root) != 0:
        failures.append("Refusing to load outside the test profile")
        finish()
        return
    app = load("res://scenes/main.tscn").instantiate()
    root.add_child(app)
    current_scene = app
    for i in 500:
        await process_frame
        if not app.get_meta("startup_loading", false) and app.get_meta("runtime_initialization_succeeded", false):
            break
    await frames(32)
    capture("assembly")
    var comm := app.find_child("AssemblyCategory_sensor", true, false) as Button
    var paint := app.find_child("AssemblyDecalToggle", true, false) as Button
    if not comm or not paint or paint.get_parent() != comm.get_parent() or paint.get_index() != comm.get_index() + 1:
        failures.append("Decal library should follow communications in category rail")
        finish()
        return
    var rail := paint.get_global_rect()
    pages["rail"] = [rail.position.x, rail.position.y, rail.size.x, rail.size.y]
    if rail.position.y < comm.get_global_rect().end.y or rail.end.y > root.size.y:
        failures.append("Decal category out of bounds")
    await click(rail.get_center())
    await frames(6)
    if not app.get_meta("decal_mode", false):
        failures.append("Could not open decal palette")
        finish()
        return
    var tiles := app.find_children("AssemblyDecalTile_*", "Button", true, false)
    pages["count"] = tiles.size()
    var factions := ["社会主义共同防御条约组织", "北大西洋 - 太平洋公约组织", "世界人民团结阵线", "全球共同防御条约组织", "不结盟国家共同体"]
    for i in factions.size():
        var faction_tile := app.find_child("AssemblyDecalTile_flag-%d" % (i+1), true, false) as Button
        if not faction_tile or not faction_tile.tooltip_text.begins_with(factions[i] + " · "):
            failures.append("Missing faction name " + factions[i])
            continue
        var caption := faction_tile.get_child(1) as Label
        if caption.text.replace("\n", "").replace(" ", "") != factions[i].replace(" ", "") or caption.get_line_count() != 2:
            failures.append("Faction caption " + factions[i])
    pages["factions"] = factions
    if tiles.size() != 31:
        failures.append("Decal count")
    for item in tiles:
        if item.disabled or not item.get_child(0).texture:
            failures.append("Empty " + str(item.name))
            continue
        var asset := str(item.get_meta("decal_asset_id"))
        var img: Image = item.get_child(0).texture.get_image()
        if img == null or img.is_empty():
            failures.append("Empty raster " + asset)
            continue
        if asset == "ship-mark" or asset.begins_with("sign-") or (asset.begins_with("mark-") and asset <= "mark-12"):
            if img.get_pixel(0,0).a > 0.01:
                failures.append("Opaque background " + asset)
        if asset.begins_with("flag-") and img.get_pixel(2,2).a < 0.99:
            failures.append("Missing flag background " + asset)
    capture("factions")
    var tank := Vector2(634, 568)
    var cabin := Vector2(1012, 568)
    var away := Vector2(1360, 325)
    await check_unarmed_palette(tank, away)
    var rates := []
    for key in ["ship-mark", "cn", "sign-002"]:
        await press("AssemblyDecalTile_" + key)
        var label := app.find_child("AssemblyDecalUnitPrice", true, false) as Label
        if label and not label.text in rates:
            rates.append(label.text)
    pages["rates"] = rates
    if rates.size() != 3:
        failures.append("Expected 3 price tiers")
    await press("AssemblyDecalTile_cn")
    set_bar("Width", log(1.6))
    await frames(10)
    # Drive a real library tile with a held mouse button. Releasing it
    # over a tank must only arm a preview. Only a new LMB press may stamp.
    var tile := app.find_child("AssemblyDecalTile_ship-mark", true, false) as Button
    if tile:
        move(tile.get_global_rect().get_center())
        await frames(2)
        mouse_event(MOUSE_BUTTON_LEFT, true)
        await frames(2)
        drag(tank, MOUSE_BUTTON_MASK_LEFT, false)
        await frames(5)
        if not app.has_meta("decal_pointer") or app.get_meta("decal_id", "") != "ship-mark":
            failures.append("Tile drag did not bring the preview into the canvas")
        mouse_event(MOUSE_BUTTON_LEFT, false)
        await frames(4)
        if app.get_meta("decal_selected_index", -1) != -1:
            failures.append("Tile drag prematurely stamped decal")
    await press("AssemblyDecalTile_cn")
    set_bar("Width", log(1.6))
    move(away)
    await frames(5)
    var ghost := capture("ghost")
    var off := ghost.get_pixel(1370, 338)
    await click(away)
    if app.get_meta("decal_selected_index", -1) != -1 or not (off.r > .19 and off.r < .66 and off.r > off.g + .12):
        failures.append("Invalid surface must remain translucent and unpainted")
    move(tank)
    await frames(5)
    var anchor: Vector2 = app.get_meta("decal_pointer", Vector2.ZERO)
    mouse_event(MOUSE_BUTTON_RIGHT, true)
    await frames(2)
    var readings := []
    for step in [[40, false], [65, true], [-20, false]]:
        drag(pointer + Vector2(step[0], 0), MOUSE_BUTTON_MASK_RIGHT, step[1])
        await frames(3)
        readings.append([app.get_meta("decal_angle", 0.0), app.get_meta("decal_width", 0.0)])
        if app.get_meta("decal_pointer", Vector2.ZERO) != anchor:
            failures.append("Anchor moved while adjusting")
    mouse_event(MOUSE_BUTTON_LEFT, true)
    mouse_event(MOUSE_BUTTON_LEFT, false)
    await frames(2)
    if app.get_meta("decal_selected_index", -1) != -1 or not app.get_meta("decal_adjust", false):
        failures.append("Click during adjustment must not commit or move the decal")
    mouse_event(MOUSE_BUTTON_RIGHT, false)
    await frames(5)
    if app.get_meta("decal_adjust", false) or app.get_meta("decal_pointer", Vector2.ZERO) != anchor:
        failures.append("Releasing the right button moved the preview")
    pages["gesture"] = readings
    if readings != [[-20., 1.6], [-20., 2.4], [-10., 2.4]]:
        failures.append("Shift did not preserve rotation/size during a continuous gesture")
    if not is_equal_approx(float(app.get_meta("decal_angle", 0.)), -10.) or not is_equal_approx(float(app.get_meta("decal_width", 0.)), 2.4):
        failures.append("Gesture result did not persist")
    set_bar("Angle", 0.)
    move(tank)
    await frames(6)
    var preview := capture("preview")
    var inner := preview.get_pixel(641, 585)
    var outer := preview.get_pixel(695, 585)
    pages["red"] = [off.r, inner.r, outer.r]
    if inner.r - inner.g < .35 or outer.r - outer.g < .12 or outer.r > inner.r - .1:
        failures.append("Expected solid hull and translucent overhang")
    tank = Vector2(581, 568)
    set_bar("Width", log(1.6))
    await click(tank)
    check_selected("tank")
    var p1 := price()
    set_bar("Width", log(2.2))
    var p2 := price()
    set_bar("Angle", 15.0)
    set_bar("Opacity", 79.0)
    await frames(12)
    pages["prices"] = [p1, p2, price()]
    if p1 == p2 or price() != p2:
        failures.append("Pricing should follow size only for one design")
    await check_next_stamp()
    # Clearing the brush on exit must leave the ship's artwork editable.
    await press("AssemblyCategory_sensor")
    await press("AssemblyDecalToggle")
    check_unselected("Return to painted ship")
    await click(tank)
    check_unselected("Idle click on existing decal")
    await press("AssemblyDecalSelect")
    await click(tank, tank + Vector2(10, -9))
    check_selected("moved")
    if absf(app.get_meta("decal_width", 0.0) - 2.2) > .002 or absf(app.get_meta("decal_angle", 0.) - 15.) > .01 or absf(app.get_meta("decal_opacity", 0.) - .79) > .001:
        failures.append("Did not persist transforms")
    # A second held gesture affects the selected mark in a single undo.
    mouse_event(MOUSE_BUTTON_RIGHT, true)
    await frames(2)
    drag(pointer + Vector2(0, -52), MOUSE_BUTTON_MASK_RIGHT, true)
    await frames(3)
    drag(pointer + Vector2(30, 0), MOUSE_BUTTON_MASK_RIGHT, false)
    await frames(3)
    mouse_event(MOUSE_BUTTON_RIGHT, false)
    await frames(5)
    if absf(app.get_meta("decal_width", 0.) - 3.04) > .011 or absf(app.get_meta("decal_angle", 1.)) > .01:
        failures.append("Right drag on selected decal")
    await press("AssemblyDecalUndo")
    await press("AssemblyDecalSelect")
    await click(tank)
    if absf(app.get_meta("decal_width", 0.) - 2.2) > .01 or absf(app.get_meta("decal_angle", 0.) - 15.) > .01:
        failures.append("Undo should revert all changes from one right drag")
    set_bar("Angle", 0.0)
    set_bar("Opacity", 100.)
    set_bar("Width", log(3.12))
    move(away)
    await frames(10)
    var curved := capture("curved")
    pages["curved_red"] = [curved.get_pixel(607, 569).r, curved.get_pixel(607, 515).r]
    if pages["curved_red"][0] < pages["curved_red"][1] + .1:
        failures.append("Missing shading across the painted cylinder")
    await press("AssemblyDecalTile_cn")
    set_bar("Angle", 0.0)
    set_bar("Opacity", 100)
    set_bar("Width", log(2.35))
    await click(cabin)
    check_selected("cabin")
    move(away)
    await frames(16)
    capture("decal_edit")
    await press("AssemblyDecalDelete")
    if app.get_meta("decal_selected_index", -1) != -1:
        failures.append("Delete did not clear selection")
    await press("AssemblyDecalUndo")
    await press("AssemblyDecalSelect")
    await click(cabin)
    check_selected("undo")
    await press("AssemblyDecalRedo")
    await press("AssemblyDecalSelect")
    await click(cabin)
    if app.get_meta("decal_selected_index", -1) != -1:
        failures.append("Redo did not remove decal")
    await press("AssemblyDecalUndo")
    await press("AssemblyExternalView")
    if app.get_meta("decal_select", true) or app.get_meta("decal_id", "") != "cn":
        failures.append("Switching to the exterior should keep the current stamp armed")
    await click(tank)
    if app.get_meta("decal_selected_index", -1) >= 0:
        failures.append("Exterior mode painted the exposed internal tank")
    await press("AssemblyDecalTile_flag-1")
    set_bar("Width", log(2.35))
    set_bar("Opacity", 89.)
    await click(cabin)
    check_selected("armor")
    if pages["armor"] == pages["cabin"]:
        failures.append("Armor and cabin must be separate paint surfaces")
    move(away)
    await frames(12)
    capture("decal_exterior")
    await press("AssemblyDecalErase")
    await click(cabin)
    await press("AssemblyDecalSelect")
    await click(cabin)
    if app.get_meta("decal_selected_index", -1) != -1:
        failures.append("Eraser did not remove exterior decal")
    await press("AssemblyDecalUndo")
    await press("AssemblyDecalSelect")
    await click(cabin)
    check_selected("restored_armor")
    await press("AssemblyExternalView")
    await press("AssemblyDecalSelect")
    await click(cabin)
    check_selected("restored_cabin")
    if pages["restored_cabin"] != pages["cabin"]:
        failures.append("Exterior design overwrote the internal cabin")
    await press("AssemblyExternalView")
    await press("AssemblyCategory_sensor")
    if app.get_meta("decal_mode", false) or app.find_child("AssemblyDecalTiles", true, false):
        failures.append("Selecting communications should restore part library")
    await check_part_escape()
    move(away)
    await frames(16)
    capture("decal_applied")
    app.call("action", "launch")
    await frames(35)
    var flight := capture("flight")
    var red_upper := 0
    var red_lower := 0
    for y in range(240, 780, 2):
        for x in range(760, 1150, 2):
            var pixel := flight.get_pixel(x, y)
            if pixel.r > .35 and pixel.r - pixel.g > .25 and pixel.r - pixel.b > .25:
                if y < 515: red_upper += 1
                else: red_lower += 1
    pages["flight_red_samples"] = [red_upper, red_lower]
    if red_upper < 40 or red_lower < 40:
        failures.append("Missing visible decals during flight")
    finish()


func escape() -> void:
    for down in [true, false]:
        var event := InputEventKey.new()
        event.keycode = KEY_ESCAPE
        event.physical_keycode = KEY_ESCAPE
        event.pressed = down
        root.push_input(event, true)
        await frames(3)


func preview_pixels(at: Vector2) -> PackedByteArray:
    var sample := Rect2i(Vector2i(at) - Vector2i(64, 64), Vector2i(128, 128))
    return root.get_texture().get_image().get_region(sample).get_data()


func check_brush(stage: String, id: String, width: float, angle: float) -> void:
    var size_field := app.find_child("AssemblyDecalWidth", true, false) as SpinBox
    var angle_field := app.find_child("AssemblyDecalAngle", true, false) as SpinBox
    if app.get_meta("decal_id", "") != id or app.get_meta("decal_select", true) or app.get_meta("decal_selected_index", -1) != -1:
        failures.append(stage + " did not arm a fresh design")
    if not is_equal_approx(float(app.get_meta("decal_width", -1.)), width) or not is_equal_approx(float(app.get_meta("decal_angle", 999.)), angle):
        failures.append(stage + " wrong brush transform")
    if not size_field or not angle_field or not is_equal_approx(size_field.value, width) or not is_equal_approx(angle_field.value, angle):
        failures.append(stage + " inspector disagrees with the brush")


func check_next_stamp() -> void:
    # The tank carries an edited 2.2 m / 15 degree design. Its saved values
    # are checked again after these placements are cancelled and it is reselected.
    var before := failures.size()
    var at := Vector2(870, 292)
    var baseline := preview_pixels(at)
    for step in [["AssemblyDecalPlace", "cn"], ["AssemblyDecalTile_ship-mark", "ship-mark"], ["AssemblyDecalTile_ship-mark", "ship-mark"]]:
        var button := app.find_child(step[0], true, false) as Button
        if not button or not button.is_visible_in_tree() or button.disabled:
            failures.append("Cannot click " + step[0])
            return
        await click(button.get_global_rect().get_center())
        check_brush(step[0], step[1], 1., 0.)
        set_bar("Width", log(1.65))
        set_bar("Angle", -26.)
        await frames(3)
        check_brush("Adjusted design", step[1], 1.65, -26.)
    for view in ["Exterior", "Interior"]:
        await press("AssemblyExternalView")
        check_brush(view, "ship-mark", 1.65, -26.)
    pages["independent_stamps"] = failures.size() == before
    before = failures.size()
    move(at)
    await frames(4)
    if preview_pixels(at) == baseline:
        failures.append("No held decal before Escape")
    await escape()
    move(at + Vector2(8, 0))
    await frames(4)
    check_unselected("Escape while placing")
    var paint := app.find_child("AssemblyDecalToggle", true, false) as Button
    if not paint or not paint.button_pressed or not app.find_child("AssemblyDecalTiles", true, false) or preview_pixels(at) != baseline:
        failures.append("Escape should clear the ghost and keep the decal library")
    # Escape during a held right-button gesture must also unlock the pointer.
    await press("AssemblyDecalTile_ship-mark")
    move(at)
    await frames(2)
    mouse_event(MOUSE_BUTTON_RIGHT, true)
    drag(at + Vector2(35, 0), MOUSE_BUTTON_MASK_RIGHT, true)
    await frames(3)
    if not app.get_meta("decal_adjust", false):
        failures.append("Failed to start scaling before Escape")
    await escape()
    mouse_event(MOUSE_BUTTON_RIGHT, false)
    await frames(3)
    check_unselected("Escape while scaling")
    if app.has_meta("decal_mouse_mode") or app.has_meta("decal_pointer") or preview_pixels(at) != baseline:
        failures.append("Escape did not release the held sticker")
    pages["decal_escape"] = failures.size() == before


func check_part_escape() -> void:
    var before := failures.size()
    var grid := app.find_child("AssemblyPaletteTiles", true, false) as GridContainer
    var library := app.find_child("AssemblyPaletteScroll", true, false) as ScrollContainer
    if not grid or not grid.get_child_count() or not library:
        failures.append("Missing communications parts")
        return
    library.scroll_vertical = 35
    await frames(4)
    var offset := library.scroll_vertical
    var tile := grid.get_child(0) as Button
    var at := Vector2(870, 292)
    var baseline := preview_pixels(at)
    move(tile.get_global_rect().get_center())
    await frames(2)
    mouse_event(MOUSE_BUTTON_LEFT, true)
    drag(at, MOUSE_BUTTON_MASK_LEFT, false)
    await frames(4)
    if preview_pixels(at) == baseline:
        failures.append("No part drag preview before Escape")
    await escape()
    if preview_pixels(at) != baseline:
        failures.append("Escape did not clear the part preview before mouse release")
    mouse_event(MOUSE_BUTTON_LEFT, false)
    await frames(5)
    var comm := app.find_child("AssemblyCategory_sensor", true, false) as Button
    library = app.find_child("AssemblyPaletteScroll", true, false) as ScrollContainer
    if not comm or not comm.button_pressed or app.get_meta("assembly_category", "") != "sensor" or not library or library.scroll_vertical != offset:
        failures.append("Escape lost the communications category or its scroll position")
    if preview_pixels(at) != baseline:
        failures.append("Released mouse placed a cancelled part")
    pages["part_escape"] = failures.size() == before
    # Moving an existing tank used to route Escape to the page back action.
    before = failures.size()
    move(Vector2(612, 568))
    await frames(2)
    mouse_event(MOUSE_BUTTON_LEFT, true)
    await frames(3)
    drag(at, MOUSE_BUTTON_MASK_LEFT, false)
    await frames(5)
    if preview_pixels(at) == baseline:
        failures.append("Tank did not move before Escape")
    await escape()
    mouse_event(MOUSE_BUTTON_LEFT, false)
    await frames(5)
    if preview_pixels(at) != baseline or not app.find_child("AssemblyCategory_sensor", true, false) or app.get_meta("assembly_category", "") != "sensor":
        failures.append("Escape did not roll back a moved part in the same category")
    pages["move_escape"] = failures.size() == before


func check_unselected(stage: String) -> void:
    if not app.get_meta("decal_mode", false) or app.get_meta("decal_id", "") != "":
        failures.append(stage + " should open without a brush")
    if app.get_meta("decal_selected_index", -1) != -1 or app.get_meta("decal_drag", false) or app.get_meta("decal_adjust", false):
        failures.append(stage + " selected or started editing a mark")
    var place := app.find_child("AssemblyDecalPlace", true, false) as Button
    if not place or not place.disabled or place.button_pressed:
        failures.append(stage + " placement enabled without a design")
    for tile in app.find_children("AssemblyDecalTile_*", "Button", true, false):
        if tile.button_pressed:
            failures.append(stage + " auto-selected " + str(tile.name))
    for id in ["AssemblyDecalPrice", "AssemblyDecalUnitPrice", "AssemblyDecalCost", "AssemblyDecalRate"]:
        var label := app.find_child(id, true, false) as Label
        if label and not label.text.is_empty():
            failures.append(stage + " stale price in " + id)


func check_unarmed_palette(tank: Vector2, away: Vector2) -> void:
    var before := failures.size()
    check_unselected("Initial palette")
    var baseline := capture("unselected")
    for point in [away, tank]:
        move(point)
        await frames(4)
        # Check pixels as well as state, so an unselected but rendered ghost
        # cannot slip through on empty space or a valid surface.
        var hover := root.get_texture().get_image()
        var sample := Rect2i(Vector2i(point) - Vector2i(10, 10), Vector2i(20, 20))
        if hover.get_region(sample).get_data() != baseline.get_region(sample).get_data():
            failures.append("Preview visible before picking a design at " + str(point))
        for key in [MOUSE_BUTTON_LEFT, MOUSE_BUTTON_RIGHT]:
            mouse_event(key, true)
            await frames(2)
            check_unselected("Held mouse button")
            mouse_event(key, false)
            await frames(2)
            check_unselected("Mouse release")
    await press("AssemblyExternalView")
    check_unselected("Exterior")
    await press("AssemblyExternalView")
    check_unselected("Interior")
    await press("AssemblyDecalTile_mark-01")
    if app.get_meta("decal_id", "") != "mark-01":
        failures.append("Explicit tile selection did not arm the design")
    await press("AssemblyDecalBack")
    await press("AssemblyDecalToggle")
    check_unselected("Reopened palette")
    pages["unselected"] = failures.size() == before


func check_selected(label: String) -> void:
    var key := str(app.get_meta("decal_selected_part", ""))
    pages[label] = key
    if key.is_empty() or app.get_meta("decal_selected_index", -1) < 0:
        failures.append("No selected decal for " + label)


func price() -> String:
    var label := app.find_child("AssemblyDecalPrice", true, false) as Label
    return label.text if label else ""


func set_bar(id: String, value: float) -> void:
    var control := app.find_child("AssemblyDecal" + id + "Slider", true, false) as Range
    if control:
        control.value = value
    else:
        failures.append("Missing " + id)


func press(id: String) -> void:
    var button := app.find_child(id, true, false) as Button
    if button and button.is_visible_in_tree() and not button.disabled:
        button.emit_signal("pressed")
    else:
        failures.append("Missing or disabled button " + id)
    await frames(6)


func click(at: Vector2, end: Vector2 = Vector2.ZERO) -> void:
    move(at)
    await frames(2)
    for down in [true, false]:
        if not down and end != Vector2.ZERO:
            move(end)
            await frames(3)
        var event := InputEventMouseButton.new()
        event.position = pointer
        event.global_position = pointer
        event.button_index = MOUSE_BUTTON_LEFT
        event.button_mask = MOUSE_BUTTON_MASK_LEFT if down else 0
        event.pressed = down
        root.push_input(event, true)
        await frames(3)


func mouse_event(key: MouseButton, down: bool) -> void:
    var event := InputEventMouseButton.new()
    event.position = pointer
    event.global_position = pointer
    event.button_index = key
    event.button_mask = (MOUSE_BUTTON_MASK_RIGHT if key == MOUSE_BUTTON_RIGHT else MOUSE_BUTTON_MASK_LEFT) if down else 0
    event.pressed = down
    root.push_input(event, true)


func drag(at: Vector2, mask: int, shift: bool) -> void:
    var event := InputEventMouseMotion.new()
    event.position = at
    event.global_position = at
    event.relative = at - pointer
    event.shift_pressed = shift
    event.button_mask = mask
    pointer = at
    root.push_input(event, true)
