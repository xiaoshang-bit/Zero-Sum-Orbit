extends Control
# The native menu owns routing and focus. This layer exists only while the
# action list changes. It never captures the sky or moves the game title.
const BLUR := preload("res://assets/menu_blur.gdshader")
const DURATION := 0.64
var timeline := 0.0
var direction := 1.0
var with_home := false
var unit := 1.0
var blur: ShaderMaterial
var mask: TextureRect
var visuals: Control
var incoming: Array[Control] = []
var outgoing: Array[Control] = []
var from_route := ""
var highlight := -1

func _ready() -> void:
    set_process(false)

func _labels(group: Control) -> Array[Control]:
    var labels: Array[Control] = []
    for node in group.get_children():
        if node is Button or node is Label:
            labels.append(node)
    return labels

# Keep the native buttons at their true positions for input and HomeHover.
# The temporary text copies cannot fire an action, even on a double click.
func _replica(item: Control, parent: Node, origin: Vector2) -> Label:
    var copy: Label
    if item is Label:
        copy = item.duplicate(0) as Label
    else:
        copy = Label.new()
        copy.text = item.text
        copy.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
        copy.vertical_alignment = VERTICAL_ALIGNMENT_CENTER
        copy.add_theme_font_override("font",item.get_theme_font("font"))
        copy.add_theme_font_size_override("font_size",item.get_theme_font_size("font_size"))
        copy.add_theme_color_override("font_color",item.get_theme_color("font_disabled_color" if item.disabled else "font_color"))
    copy.name = "TransitionText"
    copy.mouse_filter = Control.MOUSE_FILTER_IGNORE
    parent.add_child(copy)
    copy.position = item.position-origin
    copy.size = item.size
    copy.show()
    return copy

func _home_texture(group: Control) -> void:
    var labels := _labels(group)
    var bounds := labels[0].get_rect()
    for item in labels:
        bounds = bounds.merge(item.get_rect())
    bounds = bounds.grow(ceilf(18.0*unit))
    var viewport := SubViewport.new()
    viewport.name = "HomeText"
    viewport.size = Vector2i(bounds.size.ceil())
    viewport.transparent_bg = true
    viewport.disable_3d = true
    viewport.gui_disable_input = true
    viewport.render_target_update_mode = SubViewport.UPDATE_ONCE
    visuals.add_child(viewport)
    if highlight >= 0 and highlight < labels.size():
        var pill := Panel.new()
        var style := StyleBoxFlat.new()
        style.bg_color = Color.WHITE
        style.set_corner_radius_all(roundi(26*unit))
        pill.add_theme_stylebox_override("panel",style)
        pill.position = labels[highlight].position-bounds.position+Vector2(2,-0.5)*unit
        pill.size = Vector2(160,51)*unit
        viewport.add_child(pill)
    for item in labels:
        _replica(item,viewport,bounds.position)
    mask = TextureRect.new()
    mask.mouse_filter = Control.MOUSE_FILTER_IGNORE
    mask.position = bounds.position
    mask.texture = viewport.get_texture()
    mask.texture_filter = CanvasItem.TEXTURE_FILTER_LINEAR
    blur = ShaderMaterial.new()
    blur.shader = BLUR
    mask.material = blur
    visuals.add_child(mask)

func _make_list(group: Control, rows: Array[Control]) -> void:
    var row := -1
    for item in _labels(group):
        if item is Button or row < 0:
            row += 1
        var copy := _replica(item,visuals,Vector2.ZERO)
        copy.set_meta("index",row)
        copy.set_meta("end_y",item.position.y)
        rows.append(copy)

func animate_from(previous: Control) -> void:
    if DisplayServer.get_name()=="headless":
        return
    var route := str(get_meta("route"))
    from_route = str(previous.get_meta("route"))
    with_home = route=="menu" or from_route=="menu"
    direction = -1.0 if route=="menu" else 1.0
    unit = minf(size.x/1280.0,size.y/720.0)
    timeline = DURATION if direction < 0.0 else 0.0
    var reversing: bool = with_home and previous.is_processing() and previous.get("from_route")==route
    if reversing:
        timeline = previous.get("timeline")
        highlight = previous.get("highlight")
    elif from_route=="menu":
        var hover := previous.get_node_or_null("HomeHover")
        if hover and hover.visible:
            highlight = int(hover.get("selected"))
    visuals = Control.new()
    visuals.name = "DropdownMotion"
    visuals.mouse_filter = Control.MOUSE_FILTER_IGNORE
    add_child(visuals)
    if with_home:
        _home_texture(previous if direction>0.0 else self)
        _make_list(self if direction>0.0 else previous,incoming)
    else:
        _make_list(previous,outgoing)
        _make_list(self,incoming)
    for item in _labels(self):
        item.hide()
    set_meta("menu_animating",true)
    _paint()
    set_process(true)

func _unfold(rows: Array[Control], progress: float) -> void:
    var count := int(rows.back().get_meta("index"))+1
    var origin := float(rows[0].get_meta("end_y"))-20.0*unit
    for item in rows:
        var delay := 0.44*float(item.get_meta("index"))/maxi(1,count-1)
        var t := clampf((progress-delay)/0.56,0.0,1.0)
        item.position.y = lerpf(origin,float(item.get_meta("end_y")),1.0-pow(1.0-t,3.0))
        item.modulate.a = smoothstep(0.10,0.91,t)

func _paint() -> void:
    if with_home:
        var fade := smoothstep(0.0,0.235,timeline)
        mask.visible = fade<1.0
        blur.set_shader_parameter("sigma_px",3.6*unit*fade)
        blur.set_shader_parameter("amount",1.0-fade)
        _unfold(incoming,(timeline-0.135)/(DURATION-0.135))
    else:
        _unfold(outgoing,1.0-timeline/0.255)
        _unfold(incoming,(timeline-0.18)/(DURATION-0.18))

func _process(delta: float) -> void:
    timeline = clampf(timeline + delta*direction,0.0,DURATION)
    if timeline>0.0 and timeline<DURATION:
        _paint()
        return
    set_process(false)
    visuals.hide()
    visuals.queue_free()
    incoming.clear()
    outgoing.clear()
    blur = null
    remove_meta("menu_animating")
    for item in _labels(self):
        item.show()
