# Run with --resolution 1600x900 --path godot --script <absolute path to this file>
# -- --page flight --action fixture:dev84-burn
extends SceneTree

var app: Node
var failures: Array[String] = []
var report := {}

func _initialize() -> void:
    run.call_deferred()

func check(ok: bool, message: String) -> bool:
    if not ok:
        failures.append(message)
    return ok

func finish() -> void:
    report["failures"] = failures
    report["passed"] = failures.is_empty()
    print("MANEUVER_ASYNC " + JSON.stringify(report))
    quit(0 if failures.is_empty() else 1)

func grip() -> Dictionary:
    var hits: Array = JSON.parse_string(str(app.get_meta("navigation_hits", "[]")))
    if hits.size() != 5 or hits[0].kind != "center":
        return {}
    return hits[0]

func button(at: Vector2, pressed: bool) -> void:
    var e := InputEventMouseButton.new()
    e.button_index = MOUSE_BUTTON_LEFT
    e.button_mask = MOUSE_BUTTON_MASK_LEFT if pressed else 0
    e.pressed = pressed
    e.position = at
    e.global_position = at
    root.push_input(e, true)

func move_held(start: Vector2, to: Vector2) -> void:
    var e := InputEventMouseMotion.new()
    e.button_mask = MOUSE_BUTTON_MASK_LEFT
    e.position = to
    e.global_position = to
    e.relative = to - start
    root.push_input(e, true)


func preview() -> Dictionary:
    return JSON.parse_string(str(app.get_meta("burn_preview_stats", "{}")))

func verify_plan(expected: float, label: String) -> void:
    var marker := grip()
    var stats := preview()
    check(not stats.get("editing", true), label + " is still showing an unfinished forecast")
    check(absf(marker.get("time", -1.0) - expected) < 6.0, label + " wrong ignition time")
    check(absf(marker.get("prograde", 0.0) - 3500.0) < 0.01 and absf(marker.get("radial", -1.0)) < 0.01,
        label + " changed delta-v")
    check(absf(stats.get("firstTime", -1.0) - marker.get("time", 0.0)) < 0.1 and stats.get("maxNodeGapPx", 1.0) < 0.01,
        label + " applied a superseded forecast")

func run() -> void:
    app = load("res://scenes/main.tscn").instantiate()
    root.add_child(app)
    current_scene = app
    for i in range(280):
        await process_frame
        if not app.get_meta("startup_loading", false) and not grip().is_empty():
            await process_frame
            break
    var initial := grip()
    if not check(initial.has_all(["id", "time", "prograde", "radial"]) and absf(initial.time - 1900.0) < 0.1,
            "expected one dev84-burn node at 1900 s with published time and delta-v"):
        finish()
        return

    var earth := root.get_visible_rect().size * 0.5
    var rate := sqrt(398600.435507 / pow(6771.0, 3.0))
    var radius := Vector2(initial.x, initial.y) - earth
    var rim := Vector2(8.5, 0)
    var cursor := earth + radius + rim
    button(cursor, true)
    # No frame boundary inside either burst. Cross the ship while a previous
    # forecast may still be running, then hold still without releasing.
    var started := Time.get_ticks_usec()
    for i in range(1, 25):
        var target := earth + radius.rotated(deg_to_rad(i * 6.0)) + rim
        move_held(cursor, target)
        cursor = target
    report["firstBurstUs"] = Time.get_ticks_usec() - started
    check(app.get_meta("nav_drag_async_submitted", 0) > 0, "no asynchronous drag job")
    await process_frame
    await process_frame
    var held := grip()
    if check(held.has_all(["x", "y"]), "handle disappeared while dragging"):
        var error := (Vector2(held.x, held.y) + rim).distance_to(cursor)
        report["cursorErrorPx"] = error
        check(error < 2.0, "handle lagged behind burst")
    for i in range(180):
        if not preview().get("editing", true) and app.get_meta("nav_drag_async_published", 0) > 0:
            break
        await process_frame
    check(app.get_meta("nav_drag_async_published", 0) > 0, "last held input never published")
    verify_plan(fposmod(1900.0 - deg_to_rad(144.0) / rate, TAU / rate), "held")
    # Release in the same frame as the final motion. Neither a partial preview
    # nor a later stale completion may displace this exact result.
    for i in range(23, -1, -1):
        var target := earth + radius.rotated(deg_to_rad(i * 6.0)) + rim
        move_held(cursor, target)
        cursor = target
    button(cursor, false)
    for i in range(4):
        await process_frame
    verify_plan(1900.0, "release")
    for i in range(30):
        await process_frame
    verify_plan(1900.0, "settled")
    # A continuous stream used to discard every solution until release.
    # A fast worker may finish current requests directly. A slower worker
    # must still update the dimmed curve from this same grab.
    var intermediate := int(app.get_meta("nav_drag_intermediate_draws", 0))
    var published := int(app.get_meta("nav_drag_async_published", 0))
    button(cursor, true)
    for i in range(1, 61):
        var target := earth + radius.rotated(deg_to_rad(mini(i, 60 - i) * 2.0)) + rim
        move_held(cursor, target)
        cursor = target
        await process_frame
    var refreshes := int(app.get_meta("nav_drag_intermediate_draws", 0)) - intermediate
    refreshes += int(app.get_meta("nav_drag_async_published", 0)) - published
    report["heldRefreshes"] = refreshes
    check(refreshes > 0, "continuous movement starved every map update")
    button(cursor, false)
    for i in range(12):
        await process_frame
    verify_plan(1900.0, "continuous release")
    for name in ["submitted", "coalesced", "published"]:
        report[name] = app.get_meta("nav_drag_async_" + name, 0)
    check(report.submitted + report.coalesced >= 48, "lost edit requests")
    finish()
