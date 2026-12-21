extends SceneTree
# Compare matched crops from two runs of test_planet_materials.gd without
# resampling them. Run in a graphical sandbox with -- old_dir new_dir font out.
const CROPS = [
    ["jupiter", "木星", "大红斑与涡旋", 448, 114],
    ["io", "木卫一", "火山与硫质沉积", 414, 232],
    ["europa", "木卫二", "冰壳裂纹", 458, 154],
    ["enceladus", "土卫二", "南极断裂带", 448, 180],
    ["phobos", "火卫一", "沟槽与撞击坑", 437, 232]
]
const W = 618
const H = 272

func _initialize() -> void:
    run.call_deferred()

func caption(parent: Node, font: Font, text: String, x: int, y: int, size: int, color: String) -> void:
    var label := Label.new()
    label.text = text
    label.position = Vector2(x, y)
    label.add_theme_font_override("font", font)
    label.add_theme_font_size_override("font_size", size)
    label.add_theme_color_override("font_color", Color(color))
    parent.add_child(label)

func run() -> void:
    var args := OS.get_cmdline_user_args()
    var face := FontFile.new()
    if args.size() != 4 or face.load_dynamic_font(args[2]) != OK:
        quit(1)
        return
    var font := FontVariation.new()
    font.base_font = face
    font.variation_embolden = 0.69
    var sheet := Image.create(2*W+64, 84+(H+60)*CROPS.size(), false, Image.FORMAT_RGB8)
    sheet.fill(Color("0d141e"))
    var layer := SubViewport.new()
    layer.size = sheet.get_size()
    layer.transparent_bg = true
    layer.disable_3d = true
    root.add_child(layer)
    caption(layer,font,"零和轨道    /    轨道地图实机局部",24,12,23,"ecf1fa")
    caption(layer,font,"同视角    ·    相同缩放    ·    原像素裁切",947,18,17,"8ba5bf")
    for j in 2:
        var record: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(args[j].path_join("result.json")))
        var x := 24+j*(W+16)
        caption(layer,font,"上一版    /    dev91" if j==0 else "本次更新    /    dev92",x,60,19,"aec1d6" if j==0 else "77e4ca")
        var row := 0
        for spec in CROPS:
            var f := Image.load_from_file(args[j].path_join(spec[0]+".png"))
            if not record.passed or not record.version.ends_with("dev9"+str(j+1)) or f == null or f.get_size() != Vector2i(1600,900):
                quit(1)
                return
            f.convert(Image.FORMAT_RGB8)
            var y := 97+row*(H+60)
            sheet.blit_rect(f, Rect2i(spec[3],spec[4],W,H),Vector2i(x,y))
            if j==0:
                caption(layer,font,spec[1],x,y+H+9,20,"ebf0fa")
                caption(layer,font,spec[0].capitalize(),x+90,y+H+11,18,"90a8c0")
            else:
                caption(layer,font,spec[2],x,y+H+9,20,"c0dddb")
            row += 1
    layer.render_target_update_mode = SubViewport.UPDATE_ONCE
    await process_frame
    await RenderingServer.frame_post_draw
    var labels := layer.get_texture().get_image()
    labels.convert(Image.FORMAT_RGBA8)
    sheet.convert(Image.FORMAT_RGBA8)
    sheet.blend_rect(labels, Rect2i(Vector2i.ZERO,layer.size), Vector2i.ZERO)
    sheet.convert(Image.FORMAT_RGB8)
    quit(0 if sheet.save_png(args[3]) == OK else 1)
