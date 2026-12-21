# Run with tools/menu_proximity.py debug --dropdown at a fixed 60 Hz.
extends SceneTree

var app: Control
var output: String
var pointer := Vector2.ZERO
var failures: Array[String] = []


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


func run() -> void:
    output = OS.get_environment("ORBIT_PROXIMITY_OUTPUT").simplify_path()
    var profile_root := output.path_join("appdata/MoonFlightCPP")
    if not output.is_absolute_path() or OS.get_user_data_dir().simplify_path().nocasecmp_to(profile_root) != 0:
        failures.append("Refusing to load outside the test profile")
        quit(2)
        return
    app = load("res://scenes/main.tscn").instantiate()
    app.set_meta("home_preview_body", "moon")
    root.add_child(app)
    current_scene = app
    for i in 500:
        await process_frame
        if not app.get_meta("startup_loading", false) and app.get_meta("runtime_initialization_succeeded", false):
            break
    # Let the HD moon surface finish replacing the preview before sampling.
    await frames(150)


    var title := app.find_child("HomeTitle",true,false) as Label
    var seed: float = app.get_meta("home_sky_seed")
    var body: String = app.get_meta("home_body")
    var sky := Rect2i(710,105,430,450)
    var heading := Rect2i(115,82,444,89)
    var before := root.get_texture().get_image()
    var title_bytes := before.get_region(heading).get_data()
    var sky_bytes := before.get_region(sky).get_data()
    var changed := 0
    var hchanged:=0
    var schanged:=0
    var diff_at: Array[int] = []
    var unfolded: Array[int] = []
    var folded: Array[int] = []
    var count := 0
    var blocker := false
    for i in 220:
        if i == 3:move(Vector2(188,230))
        if i == 34 or i == 36: mouse(i==34)
        if i == 38:move(Vector2(1050,580))
        if i == 103:move(Vector2(188,474))
        if i == 134 or i == 136:mouse(i==134)
        if i == 138:move(Vector2(1050,580))
        await frames(1)
        var layer := app.find_child("HomeActions",true,false) as Control
        if layer.has_meta("menu_animating"):
            var x := 0
            for row in layer.get("incoming"):
                if row.modulate.a>0.6: x+=1
            if i<100:unfolded.append(x)
            else:folded.append(x)
            for action in layer.find_children("*","Button",true,false):
                if action.is_visible_in_tree():blocker=true
            count+=1
        if app.find_child("HomeTitle",true,false)!=title or title.text!="零和轨道" or seed!=app.get_meta("home_sky_seed") or body!=app.get_meta("home_body"):
            failures.append("persistent UI changed")
        var frame := root.get_texture().get_image()
        var hdata:=frame.get_region(heading).get_data()
        var sdata:=frame.get_region(sky).get_data()
        if hdata!=title_bytes:hchanged+=1
        if sdata!=sky_bytes:schanged+=1
        if hdata!=title_bytes or sdata!=sky_bytes:
            changed+=1
            if diff_at.size()<12:diff_at.append(i)
            title_bytes=hdata
            sky_bytes=sdata
        if i in [32, 42, 56, 93, 156, 170, 210]:
            frame.get_region(Rect2i(44,45,550,502)).save_png(output.path_join("%03d.png" % i))
    if changed or blocker or count<65 or unfolded.is_empty() or folded.is_empty() or unfolded.max()<5 or folded.max()<5:
        failures.append("transition incomplete or scene changed")
    for i in range(1, unfolded.size()):
        if unfolded[i] < unfolded[i-1]: failures.append("item vanished while opening")
    for i in range(1, folded.size()):
        if folded[i] > folded[i-1]: failures.append("item appeared while closing")
    if not app.find_child("Menu_start",true,false): failures.append("return")
    app.call("action","start")
    await frames(15)
    key_esc(true)
    await frames(1)
    key_esc(false)
    await frames(50)
    if not app.find_child("Menu_start",true,false) or app.find_child("DropdownMotion",true,false):failures.append("esc")
    if app.get_meta("home_sky_seed")!=seed or title!=app.find_child("HomeTitle",true,false):failures.append("esc backdrop")
    print("DROPDOWN " + JSON.stringify({
        "body": body, "frames": 220, "movingFrames": count,
        "firstChanges": diff_at, "headingChanges": hchanged, "skyChanges": schanged,
        "titleAndPlanetRegionChanges": changed, "rowCountsOpening": unfolded,
        "rowCountsClosing": folded, "failures": failures, "passed": failures.is_empty(),
        "version": ProjectSettings.get_setting("application/config/version")
    }))
    quit(0 if failures.is_empty() else 1)

func mouse(down:bool):
    var event:=InputEventMouseButton.new()
    event.position=pointer
    event.global_position=pointer
    event.pressed=down
    event.button_index=MOUSE_BUTTON_LEFT
    event.button_mask=MOUSE_BUTTON_MASK_LEFT if down else 0
    root.push_input(event,true)

func key_esc(down:bool):
    var key:=InputEventKey.new()
    key.keycode=KEY_ESCAPE
    key.physical_keycode=KEY_ESCAPE
    key.pressed=down
    root.push_input(key,true)
