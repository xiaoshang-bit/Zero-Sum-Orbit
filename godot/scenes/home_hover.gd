extends Control
# A small, input-transparent layer between the sky and the native menu buttons.
var buttons: Array[Button] = []
const SHADER := preload("res://assets/home_hover.gdshader")
# In menu design pixels. Keep the same approach distance at any UI scale.
const FOCUS_RANGE := 380.0
const SOFT_EDGE := 25.0
const ORB_RADIUS := 34.0
var ink := ShaderMaterial.new()
var rows: Array[Rect2] = []
var origins: Array[Vector2] = []
var fills: Array[float] = []
var unit := 1.0
var target := Vector2.ZERO
var bead := Vector2.ZERO
var radius := 0.0
var strength := 0.0
var clarity := 0.0
var paint_bounds := Rect2()
var near_menu := false
var keyboard := false
var selected := -1

func _ready() -> void:
    set_process(false)
    ink.shader = SHADER
    material = ink
    _bind_rows.call_deferred()

func _bind_rows() -> void:
    if not is_inside_tree():
        return
    var bounds := Rect2()
    # The longest list is the mode selector with a resumable flight.
    for button in get_parent().get_children():
        if not button is Button or not button.has_meta("sky_menu_action"):
            continue
        var box: Rect2 = button.get_rect()
        var i := rows.size()
        bounds = bounds.merge(box) if i else box
        rows.append(box)
        buttons.append(button)
        origins.append(Vector2.ZERO)
        fills.append(0.0)
        button.focus_entered.connect(_focus_row.bind(i))
        button.focus_exited.connect(_blur_row.bind(i))
    if rows.is_empty():
        return
    unit = rows[0].size.x / 164.0
    bounds = bounds.grow((FOCUS_RANGE + ORB_RADIUS + SOFT_EDGE + 4.0) * unit)
    position = bounds.position
    size = bounds.size
    for i in rows.size():
        rows[i] = Rect2(rows[i].position-position, rows[i].size)
    get_window().mouse_exited.connect(_leave)
    get_window().focus_exited.connect(_leave)

func _draw() -> void:
    # The approach zone reaches across much of the sky. Shade only the
    # droplet and expanding buttons, even on a high-DPI display.
    if paint_bounds.has_area():
        draw_rect(paint_bounds, Color.WHITE)

func _distance_to_actions(point: Vector2) -> float:
    var distance := INF
    for i in rows.size():
        if not buttons[i].disabled:
            var box := rows[i]
            distance = minf(distance,point.distance_to(point.clamp(box.position,box.end)))
    return distance/unit

func _choose(index: int) -> void:
    if selected != index:
        selected = index
        if index >= 0:
            var box := rows[index]
            origins[index] = target.clamp(box.position,box.end)
    if not visible and (near_menu or selected >= 0):
        bead = target
        clarity = 1.0 if keyboard else 0.0
        show()
    set_process(visible)

func _focus_row(i: int) -> void:
    if keyboard:
        near_menu = false
        target = rows[i].get_center()
        _choose(i)

func _blur_row(i: int) -> void:
    if keyboard and selected == i:
        _choose(-1)

func _leave() -> void:
    near_menu = false
    keyboard = false
    _choose(-1)

func _input(event: InputEvent) -> void:
    if rows.is_empty() or get_parent().get_meta("menu_animating",false):
        return
    if event is InputEventKey or event is InputEventJoypadButton:
        keyboard = true
        var owner_button := get_viewport().gui_get_focus_owner()
        if owner_button:
            var idx := buttons.find(owner_button)
            if idx >= 0:
                _focus_row(idx)
        return
    if not (event is InputEventMouseMotion or event is InputEventMouseButton):
        return
    keyboard = false
    var local: Vector2 = get_global_transform_with_canvas().affine_inverse() * event.position
    near_menu = _distance_to_actions(local) < FOCUS_RANGE
    if not near_menu:
        # On a fast exit let the orb follow the last step out of the
        # interaction area instead of shrinking in place on the button.
        if visible and (selected >= 0 or strength > 0.002):
            target = local.clamp(Vector2.ZERO,size)
        _choose(-1)
        return
    target = local
    var hit := -1
    for i in rows.size():
        var pad := 25.0 if i == selected else 5.0
        if rows[i].grow_individual(pad*unit,2*unit,pad*unit,2*unit).has_point(target):
            if buttons[i].disabled:
                _leave()
                return
            hit = i
            break
    _choose(hit)

func _process(delta: float) -> void:
    # 16% pointer tracking and 12% focus adjustment per frame at 60 Hz.
    # Focus follows the moving orb so a quick swipe cannot snap it sharp.
    var dt := minf(delta,0.06)
    bead = bead.lerp(target,1.0-exp(-10.46*dt))
    var active := near_menu or selected >= 0
    var moving := bead.distance_to(target)>0.2
    var max_fill := 0.0
    paint_bounds = Rect2()
    for i in rows.size():
        var to := 1.0 if i == selected else 0.0
        var t := lerpf(fills[i],to,1.0-exp(-(17.0 if to > 0.0 else 15.0)*dt))
        if absf(t-to)<0.002:
            t = to
        else:
            moving = true
        fills[i] = t
        max_fill = maxf(max_fill,t)
        var center := origins[i].lerp(rows[i].get_center(),t)
        ink.set_shader_parameter("row"+str(i),Vector4(center.x,center.y,80.0*unit*t,25.5*unit*t))
        if t > 0.0:
            var area := rows[i].grow(10.0*unit)
            paint_bounds = paint_bounds.merge(area) if paint_bounds.has_area() else area
    var distance := _distance_to_actions(bead)
    var focus_goal := 1.0-smoothstep(0.0,FOCUS_RANGE,distance) if active else 0.0
    # Keep a retracting button crisp while the white liquid pulls free.
    focus_goal = maxf(focus_goal,minf(1.0,max_fill*1.4))
    clarity = lerpf(clarity,focus_goal,1.0-exp(-7.67*dt))
    var softness := SOFT_EDGE*unit*(1.0-clarity)
    var intensity := lerpf(0.58,1.0,smoothstep(0.0,0.78,clarity))
    intensity *= 1.0-smoothstep(FOCUS_RANGE*0.71,FOCUS_RANGE,distance)
    var alpha_goal := maxf(intensity,max_fill) if active else 0.0
    strength = lerpf(strength,alpha_goal,1.0-exp(-(19.0 if active else 12.0)*dt))
    moving = moving or absf(clarity-focus_goal)>0.002 or absf(strength-alpha_goal)>0.002
    var desired := lerpf(26.0,ORB_RADIUS,clarity)
    if selected >= 0:
        desired = lerpf(desired,lerpf(16.0,ORB_RADIUS,smoothstep(0.0,23.0,distance)),fills[selected])
    desired = desired*unit if near_menu else 0.0
    radius = lerpf(radius,desired,1.0-exp(-18.0*dt))
    # The resting circle is wholly absorbed into the capsule. On the
    # outer edge it widens and forms a narrow bridge to the button.
    var join_width := 24.0
    if selected >= 0:
        var offset := (bead-rows[selected].get_center()).abs()/unit
        join_width = lerpf(7.0,24.0,smoothstep(0.0,1.0,maxf(offset.y/22.0,(offset.x-50.0)/30.0)))
    ink.set_shader_parameter("bridge",join_width*unit)
    ink.set_shader_parameter("softness",softness)
    ink.set_shader_parameter("drop",Vector3(bead.x,bead.y,radius))
    ink.set_shader_parameter("opacity",strength)
    if radius > 0.25:
        var area := Rect2(bead,Vector2.ZERO).grow(radius+softness+8.0*unit+2.0)
        paint_bounds = paint_bounds.merge(area) if paint_bounds.has_area() else area
    queue_redraw()
    if not active and strength < 0.002:
        radius = 0.0
        strength = 0.0
        hide()
        set_process(false)
    elif not moving and absf(desired-radius)<0.1:
        set_process(false)
