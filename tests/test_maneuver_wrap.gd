# Run with --resolution 1600x900 --path godot --script <absolute path to this file>
# -- --page flight --action fixture:dev84-burn
# Repeat with --action navigation/delete --action navigation/add --action navigation/adjust:time:1780
# for an uncommitted node at the same point on the same orbit.
extends SceneTree

var app: Node
var failures: Array[String] = []
var report := {}
var expected_prograde := 3500.0

func _initialize() -> void:
    run.call_deferred()

func check(ok: bool, message: String) -> bool:
    if not ok:
        failures.append(message)
    return ok

func finish() -> void:
    report["failures"] = failures
    report["passed"] = failures.is_empty()
    print("MANEUVER_WRAP " + JSON.stringify(report))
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

func sweep(direction: int) -> void:
    # This paused fixture puts Earth at the viewport center. Its 400 km
    # circular orbit is counterclockwise in screen coordinates.
    var earth := root.get_visible_rect().size * 0.5
    var rate := sqrt(398600.435507 / pow(6371.0 + 400.0, 3.0))
    var period := TAU / rate
    var first := grip()
    var radius := Vector2(first.x, first.y) - earth
    var previous := radius
    var last_time := float(first.time)
    var rim := Vector2(8.5, 0)
    var cursor := earth + radius + rim
    var label := "clockwise" if direction > 0 else "counterclockwise"
    var crossings := []
    var max_error := 0.0
    button(cursor, true)
    for i in range(1, 41):
        # Sweep 240 degrees without releasing. Positive screen angles go clockwise.
        var angle := deg_to_rad(direction * i * 6.0)
        var target := radius.rotated(angle)
        var next := earth + target + rim
        move_held(cursor, next)
        cursor = next
        await process_frame
        await process_frame
        var current := grip()
        var step := "%s %d deg" % [label, i * 6]
        if not check(current.get("id") == first.id, step + " lost the selected node"):
            break
        var actual := Vector2(current.x, current.y) - earth
        var error := actual.distance_to(target)
        max_error = maxf(max_error, error)
        check(previous.angle_to(actual) * direction > 0.0, step + " moved backward or stalled")
        check(error < 2.0, "%s cursor error %.3f px" % [step, error])
        var epoch := float(current.time)
        var expected := fposmod(float(first.time) - angle / rate, period)
        check(epoch > 0.0 and epoch <= period + 2.0, step + " outside the next orbit")
        check(absf(epoch - expected) < 6.0, "%s expected %.2f s, got %.2f s" % [step, expected, epoch])
        check(absf(current.prograde - expected_prograde) < 0.01 and absf(current.radial) < 0.01,
            step + " changed delta-v")
        if absf(epoch - last_time) > period * 0.5:
            crossings.append([last_time, epoch])
            check((epoch - last_time) * direction > 0, step + " crossed in the wrong direction")
        previous = actual
        last_time = epoch
    button(cursor, false)
    for i in range(4):
        await process_frame
    report[label] = {"crossings": crossings, "maxErrorPx": max_error, "endSeconds": last_time}
    check(crossings.size() == 1, label + " must cross the ship exactly once")
    var released := grip()
    check(released.get("id") == first.id and absf(released.time - last_time) < 0.1,
        label + " release changed the node")
    var preview: Dictionary = JSON.parse_string(str(app.get_meta("burn_preview_stats", "{}")))
    if expected_prograde > 0.0:
        check(absf(preview.firstTime - last_time) < 0.1 and preview.maxNodeGapPx < 0.01,
            label + " burn must start at the moved node")
    else:
        check(preview.plannedStages == 0, label + " temporary node started a burn")

func run() -> void:
    if OS.get_cmdline_user_args().has("navigation/add"):
        expected_prograde = 0.0
    report["prograde"] = expected_prograde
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
    await sweep(1)
    if not grip().is_empty():
        await sweep(-1)
    var final := grip()
    check(not final.is_empty() and absf(final.time - 1900.0) < 6.0, "round trip did not restore ignition time")
    finish()
