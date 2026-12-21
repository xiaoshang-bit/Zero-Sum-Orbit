# Godot --headless --script tests/test_triton_grid.gd -- [absolute_image_path]
# Read the atlas input directly, without importing it or starting a game.
extends SceneTree

const ATLAS := "reference/atlas/satellites/triton.jpg"
const SAMPLES := 192

# Return the largest fraction of dark marks along one expected grid line.
# Check a narrow band for rounding differences in the source mosaic.
func line_score(image: Image, meridian: bool, center: int) -> float:
    var best := -1.0
    for offset in range(-2, 3):
        var visible := 0
        var dark := 0
        for i in SAMPLES:
            var t := (i + 0.5) / SAMPLES
            # Voyager coverage is incomplete in the north. Stay in the
            # observed southern hemisphere and away from the map edges.
            var p := Vector2i(center + offset, roundi((0.53 + 0.40*t)*image.get_height()))
            var across := Vector2i(3, 0)
            if not meridian:
                p = Vector2i(roundi((0.08 + 0.84*t)*image.get_width()), center + offset)
                across = Vector2i(0, 3)
            var side := minf(image.get_pixelv(p - across).get_luminance(),
                             image.get_pixelv(p + across).get_luminance())
            if side < 0.20:
                continue
            visible += 1
            if image.get_pixelv(p).get_luminance() < side*0.4:
                dark += 1
        if visible >= SAMPLES*0.5:
            best = maxf(best, float(dark)/visible)
    return best

func _initialize() -> void:
    var args := OS.get_cmdline_user_args()
    var script_path := ProjectSettings.globalize_path(get_script().resource_path)
    var path := script_path.get_base_dir().get_base_dir().path_join(ATLAS)
    if not args.is_empty():
        path = args[0]
    var image := Image.new()
    var err := image.load(path)
    if err != OK or image.get_width() != 2*image.get_height() or image.get_height() < 512:
        print(JSON.stringify({"passed": false, "error": "Invalid Triton atlas image", "loadError": err}))
        quit(2)
        return

    var meridians := 0
    var parallels := 0
    var missing := 0
    var peak := 0.0
    # PIA18668 overlays meridians every 30 degrees, plus the equator
    # and two southern parallels at 30 and 60 degrees south.
    for longitude in range(30, 360, 30):
        var x := roundi(longitude * image.get_width()/360.0)
        var score := line_score(image, true, x)
        peak = maxf(peak, score)
        if score < 0.0:
            missing += 1
        elif score >= 0.60:
            meridians += 1
    for latitude in [0, -30, -60]:
        var y := roundi((90-latitude) * image.get_height()/180.0)
        var score := line_score(image, false, y)
        peak = maxf(peak, score)
        if score < 0.0:
            missing += 1
        elif score >= 0.60:
            parallels += 1
    var passed := meridians + parallels + missing == 0
    print(JSON.stringify({
        "passed": passed, "width": image.get_width(), "height": image.get_height(),
        "checkedMeridians": 11, "checkedParallels": 3, "unmeasurable": missing,
        "gridMeridians": meridians, "gridParallels": parallels, "maxDarkFraction": peak,
    }))
    quit(0 if passed else 1)
