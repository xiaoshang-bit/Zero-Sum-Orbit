# Read a planet_gallery.py capture made at epoch zero. Compare the visible
# edge with the measured radii that drive the core collision tests.
extends SceneTree

func radius_km(body: String, i: int, values: PackedFloat64Array) -> float:
	var angle := TAU*i/256.0
	if body == "haumea":
		return 1.0 / Vector2(cos(angle)/1161.0,sin(angle)/852.0).length()
	var k := i >> 1
	if i%2 == 0:
		return values[k]
	# Catmull-Rom midpoint of the two measured radii.
	return (9.0*(values[k]+values[(k+1)%128])-values[(k+127)%128]-values[(k+2)%128])/16.0

func _initialize():
	var args := OS.get_cmdline_user_args()
	var path := args[0]
	var shape := FileAccess.get_file_as_string(args[1])
	var result: Dictionary = JSON.parse_string(FileAccess.get_file_as_string(path.path_join("result.json")))
	var checks := {}
	var ok := true
	for row in result.bodies:
		var id := str(row.id)
		if id not in ["phobos","deimos","haumea"]:
			continue
		var km := PackedFloat64Array()
		if id != "haumea":
			for token in shape.split(id+"_km = {")[1].split("};")[0].split(","):
				if token.strip_edges() != "":
					km.append(token.to_float())
			if km.size()!=128:
				quit(2)
				return
		var frame := Image.load_from_file(path.path_join(row.file))
		var mid := Vector2(frame.get_size())*0.5
		var error := []
		for i in 256:
			var ray := Vector2.RIGHT.rotated(-TAU*i/256.0)
			var r := radius_km(id,i,km)*frame.get_height()/float(row.spanKm)
			# Two consecutive non-sky pixels reject lone background stars.
			var prev := false
			var diff := 10.0
			for j in range(10,-11,-1):
				var c := frame.get_pixelv(Vector2i(mid+ray*(r+j)))
				var lit := c.get_luminance() > 0.029
				if lit and prev:
					diff=absf(float(j)+1.5)
					break
				prev=lit
			error.append(diff)
		error.sort()
		checks[id]={"rays":error.size(),"medianPixels":error[128],"p95Pixels":error[243],"maximumPixels":error[-1]}
		if error[243]>1.6 or error[128]>1.0:
			ok=false
	print("SHAPE_CHECK ",JSON.stringify(checks))
	quit(0 if ok and checks.size()==3 else 1)
