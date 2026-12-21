# Run through tools/planet_gallery.py to isolate user:// before loading
# the actual game and its runtime probe. Requires a GPU, including in CI.
extends SceneTree

const GRID := 5
const TILE := 320
const CAPTION := 42
# Vertical span in mean radii. Leave room for the prominent rings and for
# non-circular silhouettes instead of cropping them to a mean-radius disk.
const SPANS := {"sun": 2.85, "saturn": 5.45, "uranus": 8.4,
    "phobos": 2.95, "deimos": 3.1, "haumea": 3.3}

var output := ""
var app: Node
var failures: Array[String] = []
var results := []
var sun_profiles := {}
var ring_profiles := {}
var sheet := Image.create(GRID * TILE, GRID * (TILE + CAPTION), false, Image.FORMAT_RGB8)

func _initialize() -> void:
    run.call_deferred()

func finish() -> void:
    var report := {
        "version": ProjectSettings.get_setting("application/config/version"),
        "engine": Engine.get_version_info().string,
        "adapter": RenderingServer.get_video_adapter_name(),
        "userDirectory": OS.get_user_data_dir(),
        "sunProfiles": sun_profiles,
        "ringProfiles": ring_profiles,
        "bodies": results, "failures": failures, "passed": failures.is_empty(),
    }
    print("PLANET_GALLERY " + JSON.stringify(report))
    quit(0 if failures.is_empty() else 1)

func inspect_disc(frame: Image, span_radii: float) -> Dictionary:
    # Stay inside the body even along Haumea's short axis. Test more than
    # the center pixel, since a night side can legitimately be almost black.
    var mid := Vector2(frame.get_size()) * 0.5
    var radius := minf(mid.x, mid.y) * 2.0 / span_radii
    var peak := 0.0
    var lit := 0
    var total := 0.0
    var square := 0.0
    var count := 0
    for y in range(-25, 26):
        for x in range(-25, 26):
            if x*x + y*y > 625:
                continue
            var point := Vector2i(mid + Vector2(x, y) * (0.75 * radius / 25.0))
            var lum := frame.get_pixelv(point).get_luminance()
            peak = maxf(lum, peak)
            if lum > 0.04:
                lit += 1
            total += lum
            square += lum * lum
            count += 1
    var mean := total / count
    var deviation := sqrt(maxf(0.0, square / count - mean * mean))
    return {"peak": peak, "mean": mean, "deviation": deviation, "litFraction": float(lit) / count}

func tile_origin(index: int) -> Vector2i:
    return Vector2i(index % GRID * TILE, floori(float(index) / GRID) * (TILE + CAPTION))

func capture(body: Dictionary, index: int) -> void:
    var id := str(body.id)
    var factor := float(SPANS.get(id, 2.44))
    var span := factor * float(body.radiusKm)
    # Enceladus is eclipsed at epoch zero. Inspect ice and fissures after
    # a quarter Earth rotation, with the normal occlusion shader still on.
    if id == "enceladus":
        app.call("action", "fixture:earth-quarter")
    elif id == "triton":
        app.call("action", "fixture:earth-epoch")
    app.call("action", "celestial:offset:%s:0:0:%.9f" % [id, span])
    var presentation := {}
    var settled := 0
    for i in range(150):
        await process_frame
        await RenderingServer.frame_post_draw
        presentation = JSON.parse_string(str(app.get_meta("celestial_presentation", "{}")))
        var mapped := id not in ["eris","haumea","makemake"]
        var ready := not mapped or int(presentation.get("surfacePixels",0)) >= 1024
        if ready and presentation.get("detailPending",1)==0 and presentation.get("focusedBody") == id and is_equal_approx(float(presentation.spanKm), span):
            settled += 1
            if settled >= 2:
                break
        else:
            settled = 0
    if settled < 2:
        failures.append("%s camera did not settle at %.6f km" % [id, span])
        return
    if presentation.get("drawnLabels", -1) != 0:
        failures.append(id + " map labels visible during capture")
    var frame := root.get_texture().get_image()
    if frame == null or frame.is_empty():
        failures.append(id + " empty viewport")
        return
    frame.convert(Image.FORMAT_RGB8)
    var stats := inspect_disc(frame, factor)
    if stats.peak < 0.07 or stats.litFraction < 0.03 or stats.deviation < 0.004:
        failures.append(id + " dark or featureless disk " + JSON.stringify(stats))
    var filename := id + ".png"
    if frame.save_png(output.path_join(filename)) != OK:
        failures.append(id + " could not save screenshot")
    results.append({"id": id, "name": body.name, "file": filename,
        "spanKm": span, "view": presentation, "luma": stats})
    var side := mini(frame.get_width(), frame.get_height())
    var origin := Vector2i((frame.get_size() - Vector2i(side, side)) * 0.5)
    var tile := frame.get_region(Rect2i(origin, Vector2i(side, side)))
    tile.resize(TILE, TILE, Image.INTERPOLATE_LANCZOS)
    sheet.blit_rect(tile, Rect2i(0, 0, TILE, TILE), tile_origin(index))

func add_captions(bodies: Array) -> void:
    # Render only the captions offscreen. Individual game screenshots stay clean.
    var layer := SubViewport.new()
    layer.size = sheet.get_size()
    layer.transparent_bg = true
    layer.disable_3d = true
    root.add_child(layer)
    var font: Font = load("res://assets/fonts/NotoSansSC.ttf")
    for index in range(bodies.size()):
        var label := Label.new()
        label.text = str(bodies[index].name) + "   " + str(bodies[index].id).capitalize()
        label.position = Vector2(tile_origin(index)) + Vector2(0, TILE)
        label.size = Vector2(TILE, CAPTION)
        label.horizontal_alignment = HORIZONTAL_ALIGNMENT_CENTER
        label.add_theme_font_override("font", font)
        label.add_theme_font_size_override("font_size", 18)
        label.add_theme_color_override("font_color", Color("d8dce4"))
        layer.add_child(label)
    layer.render_target_update_mode = SubViewport.UPDATE_ONCE
    await process_frame
    await RenderingServer.frame_post_draw
    var captions := layer.get_texture().get_image()
    sheet.convert(Image.FORMAT_RGBA8)
    captions.convert(Image.FORMAT_RGBA8)
    sheet.blend_rect(captions, Rect2i(Vector2i.ZERO, layer.size), Vector2i.ZERO)
    layer.queue_free()

func inspect_sun_glow(frame: Image, spec: Array, radius_km: float) -> void:
    # Project independently of the renderer. At the extreme limb the center
    # is off screen, so only use rays crossing the visible arc.
    var scale := frame.get_height() / float(spec[4])
    var center := Vector2(frame.get_size()) * 0.5 + Vector2(-spec[2], spec[3]) * scale
    var radius := radius_km * scale
    var bounds := Rect2(Vector2.ZERO, Vector2(frame.get_size()))
    var rays: Array[Vector2] = []
    for i in 192:
        var direction := Vector2.from_angle(TAU * i / 192.0)
        if bounds.has_point(center + direction * radius):
            rays.append(direction)
    if rays.size() < 8:
        failures.append(spec[0] + " expected solar limb outside viewport")
        return
    # Median over angles ignores individual rays, stars, spots and orbit
    # lines. Test continuity rather than prescribing a hue or flare shape.
    var profile := PackedFloat32Array()
    var seam := 1.0
    var cutoff := 0.0
    for offset in range(-3, 600):
        var samples := PackedFloat32Array()
        for direction in rays:
            var p := center + direction * (radius + offset)
            if bounds.has_point(p):
                samples.append(frame.get_pixelv(Vector2i(p)).get_luminance())
        if samples.size() < 8:
            break
        samples.sort()
        var value := samples[samples.size() / 2]
        if abs(offset) <= 3:
            seam = minf(seam, value)
        # An abrupt drop into empty sky far beyond the photosphere
        # indicates that the glow was cropped instead of fading out.
        if offset >= 16 and value < 0.04:
            cutoff = maxf(cutoff, profile[-2] - value)
        profile.append(value)
    if profile.size() < 7:
        failures.append(spec[0] + " insufficient solar edge samples")
        return
    sun_profiles[spec[0]] = {"radiusPx": radius, "inside": profile[0],
        "edgeMin": seam, "outside": profile[6], "outerDrop": cutoff}
    if spec[0] == "sun_wide":
        # Directional contrast at 2.5 radii catches long radial stripes
        # that a median radial profile would miss. Ignore isolated stars.
        if profile.size() <= 3 + roundi(4.0 * radius):
            failures.append("Insufficient coverage of the outer corona")
            return
        var ring := PackedFloat32Array()
        for degree in 360:
            var direction := Vector2.from_angle(deg_to_rad(degree))
            var point := center + direction * (radius * 2.5)
            ring.append(frame.get_pixelv(Vector2i(point)).get_luminance())
        var jumps := PackedFloat32Array()
        for degree in 360:
            jumps.append(absf(ring[degree] - ring[degree - 1]))
        jumps.sort()
        var p95 := jumps[342]
        var sky := profile[3 + roundi(4.0 * radius)]
        sun_profiles[spec[0]]["angularJumpP95"] = p95
        sun_profiles[spec[0]]["skyAt5R"] = sky
        if p95 > 0.012 or sky > 0.035:
            failures.append("Excessive solar streaks or bright sky " + JSON.stringify(sun_profiles[spec[0]]))
    # A broad hotspot can wash out the surface without forming a stripe.
    # Check that the central patch still contains photospheric detail.
    if radius >= 32.0 and bounds.has_point(center):
        var half := floori(radius * 0.25)
        var patch := frame.get_region(Rect2i(Vector2i(center) - Vector2i(half, half), Vector2i(half, half) * 2))
        var stats := inspect_disc(patch, 2.0)
        sun_profiles[spec[0]]["center"] = stats
        if stats.mean > 0.99 or stats.mean < 0.12 or stats.deviation < 0.002:
            failures.append(spec[0] + " obscured solar center " + JSON.stringify(stats))
    if profile[0] < 0.12 or seam < 0.032 or cutoff > 0.035:
        failures.append(spec[0] + " missing disc, dark seam or clipped halo " + JSON.stringify(sun_profiles[spec[0]]))

# Sample the actual projected bands, not a row of texture data. A green
# or magenta fringe puts G above or below both R and B; warm ice with
# R >= G >= B need not be neutral gray. Ignore isolated star pixels.
func inspect_saturn_rings(frame: Image, spec: Array) -> void:
    var name := str(spec[0])
    var scale := frame.get_height() / float(spec[4])
    var offset := Vector2(spec[2], -spec[3])
    var center := Vector2(frame.get_size()) * 0.5 - offset * scale
    var axis := offset.normalized()
    var excursion := PackedFloat32Array()
    for y in range(0, frame.get_height(), 8):
        for x in range(frame.get_width()):
            var c := frame.get_pixel(x, y)
            excursion.append(maxf(0.0, maxf(c.g - maxf(c.r, c.b), minf(c.r, c.b) - c.g)) * 255.0)
    excursion.sort()
    var fringe := excursion[floori(0.99 * excursion.size())]
    if fringe > 3.0:
        failures.append(name + " green/magenta fringe, 8-bit p99 = %.2f" % fringe)

    # Median brightness on each side and inside the Maxwell gap, Cassini
    # Division and Encke gap. Stay clear of the edges and their sub-rings.
    var samples: Array = {
        "saturn_inner": [[86500, 87200], [87375, 87440], [87800, 88300]],
        "saturn_cassini": [[114500, 116500], [118000, 121000], [123000, 125000]],
        "saturn_encke": [[132600, 133350], [133480, 133690], [133810, 134560]],
    }[name]
    var light := PackedFloat32Array()
    for span in samples:
        var values := PackedFloat32Array()
        for i in 99:
            var r := lerpf(span[0], span[1], i / 98.0)
            var p := Vector2i(center + axis * (r * scale))
            if not Rect2i(Vector2i.ZERO, frame.get_size()).has_point(p):
                failures.append(name + " missing reference radius %.2f" % r)
                return
            values.append(frame.get_pixelv(p).get_luminance())
        values.sort()
        light.append(values[49])
    # The Maxwell ringlet occupies only the middle of the gap.
    if name == "saturn_inner":
        var ringlet := frame.get_pixelv(Vector2i(center + axis * (87510.0 * scale))).get_luminance()
        if ringlet < light[1] + 0.1:
            failures.append(name + " missing Maxwell ringlet")
    ring_profiles[name] = {"offsetKm": [spec[2], spec[3]], "spanKm": spec[4],
        "greenMagentaP99": fringe, "medianLuma": Array(light), "intervalsKm": samples}
    if light[1] + 0.012 >= minf(light[0], light[2]):
        failures.append(name + " missing gap " + JSON.stringify(ring_profiles[name]))

func inspect_close_views(sun_radius_km: float) -> void:
    # Cover a tiny disc, the reported wide shot, an offset Sun, close-up
    # and off-screen limb, plus a survey view with the old grid visible.
    for spec in [
        ["sun_tiny","sun",0,0,104451000],
        ["sun_wide","sun",0,0,8469000],
        ["sun_moved","sun",1650000,-950000,6310000],
        ["sun_close","sun",0,0,2360000],
        ["sun_limb","sun",690000,0,200000],
        ["saturn_inner","saturn",-86828,-31603,8360],
        ["saturn_cassini","saturn",-112575,-40974,10200],
        ["saturn_encke","saturn",-125528,-45688,2200],
        ["triton_close","triton",270,0,2190]
    ]:
        app.call("action","celestial:offset:%s:%d:%d:%d" % [spec[1],spec[2],spec[3],spec[4]])
        var settled := 0
        for i in 180:
            await process_frame
            await RenderingServer.frame_post_draw
            var state: Dictionary = JSON.parse_string(str(app.get_meta("celestial_presentation","{}")))
            if state.get("focusedBody")==spec[1] and state.get("detailPending")==0 and state.get("spanKm")==spec[4]:
                settled += 1
                if settled>=3:
                    break
            else:
                settled=0
        if settled<3:
            failures.append(spec[0]+" camera failed to settle")
            continue
        var frame := root.get_texture().get_image()
        if frame==null or frame.is_empty() or frame.save_png(output.path_join(spec[0]+".png"))!=OK:
            failures.append(spec[0]+" missing screenshot")
            continue
        if spec[1]=="saturn":
            inspect_saturn_rings(frame, spec)
        if spec[1]=="sun":
            inspect_sun_glow(frame, spec, sun_radius_km)
        if spec[0]=="sun_wide":
            # The horizontal glare must not cut through the solar disk.
            var mid:=frame.get_size()/2
            var ridge:=0.0
            for x in range(-48,49):
                var c:=frame.get_pixel(mid.x+x,mid.y).get_luminance()
                var above:=frame.get_pixel(mid.x+x,mid.y-8).get_luminance()
                var below:=frame.get_pixel(mid.x+x,mid.y+8).get_luminance()
                ridge+=c-(above+below)*0.5
            print("SUN_RIDGE ",ridge/97.0)
            if absf(ridge/97.0)>0.018:
                failures.append("additive glow visible through the photosphere")

func run() -> void:
    output = OS.get_environment("ORBIT_GALLERY_OUTPUT").simplify_path()
    var expected := output.path_join("appdata/MoonFlightCPP")
    if not output.is_absolute_path() or OS.get_user_data_dir().simplify_path().nocasecmp_to(expected) != 0:
        failures.append("Refusing to load flight outside gallery sandbox")
        finish()
        return
    var catalog: Dictionary = JSON.parse_string(FileAccess.get_file_as_string("res://data/celestial_bodies.json"))
    var bodies: Array = catalog.galaxies[0].systems[0].bodies
    if bodies.size() != GRID * GRID:
        failures.append("Unexpected body count " + str(bodies.size()))
        finish()
        return
    app = load("res://scenes/main.tscn").instantiate()
    if not app.has_method("action"):
        failures.append("MoonFlightApp.action binding missing")
        app.free()
        finish()
        return
    root.add_child(app)
    current_scene = app
    for i in range(500):
        await process_frame
        if not app.get_meta("startup_loading", false) and app.get_meta("runtime_initialization_succeeded", false):
            break
    if app.get_meta("startup_loading", false) or not app.get_meta("cinematic_clear_screen", false):
        failures.append("Flight startup failed or HUD enabled")
        finish()
        return
    sheet.fill(Color("05060a"))
    for index in range(bodies.size()):
        await capture(bodies[index], index)
    var sun := bodies.filter(func(body): return body.id == "sun")
    if sun.is_empty():
        failures.append("Solar radius missing from body catalog")
        finish()
        return
    await inspect_close_views(float(sun[0].radiusKm))
    await add_captions(bodies)
    if sheet.save_png(output.path_join("gallery.png")) != OK:
        failures.append("Could not write gallery")
    finish()
