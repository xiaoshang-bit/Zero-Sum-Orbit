# Run with --path godot --script <absolute path to this file> -- --page flight --action fixture:dev85-node
# Uses real viewport input and the flight canvas's published hit coordinates.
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
    print("MANEUVER_GRIP " + JSON.stringify(report))
    quit(0 if failures.is_empty() else 1)

func hits() -> Array:
    return JSON.parse_string(str(app.get_meta("navigation_hits", "[]")))

func preview() -> Dictionary:
    return JSON.parse_string(str(app.get_meta("burn_preview_stats", "{}")))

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

func pos(hit: Dictionary) -> Vector2:
    return Vector2(hit.x, hit.y)

func run() -> void:
    app = load("res://scenes/main.tscn").instantiate()
    root.add_child(app)
    current_scene = app
    for i in range(280):
        await process_frame
        if not app.get_meta("startup_loading", false) and hits().size() == 5:
            await process_frame
            break
    var handles := hits()
    if not check(handles.size() == 5 and handles[0].kind == "center", "expected an editable node"):
        finish()
        return
    var center := pos(handles[0])
    var axes := {}
    for h in handles.slice(1):
        var key: String = h.kind + ("+" if h.sign > 0 else "-")
        var offset := pos(h) - center
        axes[key] = offset.length()
        check(absf(offset.length() - 44.0) < 0.01, "handle distance " + key)
        check(offset.normalized().dot(Vector2(h.axis.x, h.axis.y) * h.sign) > 0.999, "handle direction " + key)
    report["axes"] = axes
    check(axes.size() == 4, "expected four directions")
    var epoch := float(preview().firstTime)
    var tangent := Vector2(handles[1].axis.x, handles[1].axis.y)
    var start := center + Vector2(8.5, 0)
    var end := start + tangent * 18.0
    report["pressAt"] = [start.x, start.y]
    button(start, true)
    var drag: Dictionary = JSON.parse_string(str(app.get_meta("navigation_drag", "{}")))
    if not check(drag.get("kind") == "center", "rim grabs the center"):
        button(start, false)
        finish()
        return
    check(absf(drag.initialTime - epoch) < 0.01, "press must not relocate the node")
    move_held(start, start + tangent)
    check(not bool(app.get_meta("navigation_drag_moved", false)), "ignore click jitter")
    move_held(start + tangent, end)
    button(end, false)
    for i in range(5):
        await process_frame
    if not check(hits().size() == 5, "keep node selected after dragging"):
        finish()
        return
    var next := pos(hits()[0])
    var after := preview()
    report["center"] = [center.x, center.y]
    report["movementPx"] = center.distance_to(next)
    report["fromSeconds"] = epoch
    report["toSeconds"] = after.firstTime
    report["gapPx"] = after.maxNodeGapPx
    var rate := sqrt(398600.435507 / pow(6771.0, 3.0))
    var elapsed := atan(18.0 / (6771.0 * 900.0 / 8000.0)) / rate
    check(absf(after.firstTime - epoch - elapsed) < 0.05, "drag adjusts ignition time")
    check(absf(center.distance_to(next) - 18.0) < 0.6, "node follows pointer along orbit")
    check(after.maxNodeGapPx < 0.01, "burn and grip center must coincide")
    check(not bool(app.get_meta("navigation_dragging", true)), "release ends drag")
    for h in hits().slice(1):
        var at := pos(h)
        button(at, true)
        var lever: Dictionary = JSON.parse_string(str(app.get_meta("navigation_drag", "{}")))
        check(lever.get("kind") == h.kind and lever.get("sign") == h.sign, "handle must retain direction")
        check(absf(lever.initial - (3500.0 if h.kind == "prograde" else 0.0)) < 0.01, "center drag preserves delta-v")
        button(at, false)
    finish()
