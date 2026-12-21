shader_type canvas_item;
render_mode unshaded, blend_premul_alpha;

// Only the short home action list is drawn into this transparent texture.
// Sample its premultiplied colors, never the title, stars or planet behind it.
uniform float sigma_px;
uniform float amount;

void fragment() {
    vec2 step_uv = TEXTURE_PIXEL_SIZE * sigma_px;
    vec4 sum = vec4(0.0);
    for (int y = -4; y <= 4; y++) {
        for (int x = -4; x <= 4; x++) {
            vec2 offset = 0.5 * vec2(float(x), float(y));
            float weight = exp(-0.5 * dot(offset,offset));
            sum += texture(TEXTURE, UV + step_uv * offset) * weight;
        }
    }
    COLOR = sum * (amount / 23.990704);
}
