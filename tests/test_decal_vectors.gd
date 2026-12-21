extends SceneTree

# Run through tools/test_decal_vectors.py. Rasterize the same bytes and
# resolution levels as decal_assets.cpp without loading a scene or a save.
const LEVELS := [192, 512, 1024, 2048]
const SIGNS := ["sign-002", "sign-007", "sign-009", "sign-010", "sign-011"]
const FLAGS := ["flag-1", "flag-2", "flag-3", "flag-4", "flag-5"]
const CANVAS := Vector2i(1820, 1250)
var failures: Array[String] = []
var renders := 0
var gallery := Image.create(CANVAS.x, CANVAS.y, false, Image.FORMAT_RGBA8)


func sample(im: Image, x: float, y: float) -> Color:
    return im.get_pixel(int(x * im.get_width()), int(y * im.get_height()))


func check_alpha(id: String, im: Image, kind: String) -> void:
    var desc := "%s at %s" % [id, im.get_size()]
    for p in [Vector2(.02,.02),Vector2(.98,.02),Vector2(.02,.98),Vector2(.98,.98)]:
        var alpha := sample(im, p.x, p.y).a
        if (kind == "opaque" and alpha < .99) or (kind != "opaque" and alpha > 0):
            failures.append(desc + " unexpected background at " + str(p))
    if kind == "safety":
        if sample(im, .5, .32) != Color.YELLOW or sample(im, .5, .85) != Color.BLACK:
            failures.append(desc + " missing yellow field or black rim")
        if sample(im, .13, .48).a > 0 or sample(im, .87, .48).a > 0:
            failures.append(desc + " opaque region outside triangle")
    elif kind == "cutout":
        # Paired squares need empty opposing quadrants. Rings and corner
        # brackets need an empty center. The star needs a clean recess.
        if id == "ship-mark" or id <= "mark-04":
            if sample(im, .3, .3).a > 0 or sample(im, .7, .7).a > 0:
                failures.append(desc + " square gaps are filled")
        elif id == "mark-12":
            if sample(im, .5, .76).a > 0:
                failures.append(desc + " filled star recess")
        elif sample(im, .5, .5).a > 0:
            failures.append(desc + " filled center")
    if im.get_used_rect().get_area() < im.get_width() * im.get_height() * .25:
        failures.append(desc + " missing or truncated artwork")


func place_image(im: Image, index: int) -> void:
    var box := Vector2i(214, 182)
    var center: Vector2i
    if index < 10:
        box = Vector2i(326, 226) if index < 5 else Vector2i(250, 250)
        center = Vector2i(210 + (index % 5) * 350, 155 if index < 5 else 411)
    else:
        var pos := index - 10
        center = Vector2i(160 + (pos % 7) * 250, 653 + floori(pos / 7.0) * 228)
    var scale := minf(float(box.x) / im.get_width(), float(box.y) / im.get_height())
    im.resize(roundi(im.get_width() * scale), roundi(im.get_height() * scale), Image.INTERPOLATE_LANCZOS)
    gallery.blend_rect(im, Rect2i(Vector2i.ZERO, im.get_size()), center - im.get_size() / 2)


func _initialize() -> void:
    var out := OS.get_environment("DECAL_TEST_OUT")
    if not out.is_absolute_path():
        quit(2)
        return
    var catalog: Dictionary = JSON.parse_string(OS.get_environment("DECAL_TEST_CATALOG"))
    var order := FLAGS + SIGNS + ["ship-mark"]
    for i in range(1,16):
        order.append("mark-%02d" % i)
    order.append_array(["cn", "banner-01", "banner-02", "symbol", "badge"])
    gallery.fill(Color("a3a6a9"))
    var details := {}
    for index in order.size():
        var id: String = order[index]
        var kind := "opaque"
        if id in SIGNS:
            kind = "safety"
        elif id == "ship-mark" or (id.begins_with("mark-") and id <= "mark-12"):
            kind = "cutout"
        elif id == "mark-13":
            kind = "emblem"
        var bytes := FileAccess.get_file_as_bytes("res://data/decals/" + id + ".svg")
        if bytes.is_empty() or not catalog.has(id):
            failures.append(id + " missing vector or catalog entry")
            continue
        var sizes := {}
        var w := int(catalog[id][0])
        var h := int(catalog[id][1])
        for edge in LEVELS:
            var image := Image.new()
            var scale := float(edge) / maxi(w,h)
            if image.load_svg_from_buffer(bytes, scale) != OK or image.is_empty():
                failures.append("%s at %d failed to rasterize" % [id, edge])
                continue
            var size := image.get_size()
            if absf(size.x - w * scale) > 1 or absf(size.y - h * scale) > 1:
                failures.append("%s unexpected size %s at %d" % [id, size, edge])
            image.convert(Image.FORMAT_RGBA8)
            image.fix_alpha_edges()
            check_alpha(id, image, kind)
            sizes[str(edge)] = [size.x, size.y]
            renders += 1
            if edge == 1024:
                place_image(image, index)
        details[id] = {"kind":kind,"bytes":bytes.size(),"sizes":sizes}
    if gallery.save_png(out.path_join("gallery.png")) != OK:
        failures.append("Could not write gallery")
    if catalog.size() != order.size() or renders != order.size() * LEVELS.size():
        failures.append("Incomplete catalog coverage")
    var report := {"passed":failures.is_empty(),"failures":failures,"count":details.size(),
        "engine":Engine.get_version_info().string,"renders":renders,"levels":LEVELS,"entries":details}
    var file := FileAccess.open(out.path_join("probe.json"), FileAccess.WRITE)
    file.store_string(JSON.stringify(report, "  "))
    file.close()
    print("Vector decal checks ", renders, " renders, failures ", failures)
    quit(0 if failures.is_empty() else 1)
