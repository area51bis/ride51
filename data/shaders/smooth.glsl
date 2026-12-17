// The picture smooth (D-135): each of its pixels scaled by the whole times that fit, sharp,
// and blended with its neighbors only across the last window pixel (sharp bilinear); less
// sharpness blends them over more of the pixel, none plain bilinear.
// plat/display.h's plat_window_set_shader gives the uniforms, the parameter its value.
#version 110
#pragma parameter sharpness "S&harpness" 1.0 0.0 1.0 0.05
uniform sampler2D u_texture;
uniform vec2 u_source_size;
uniform vec2 u_output_size;
uniform float sharpness;
varying vec2 v_uv;

void main() {
    vec2 texel = v_uv * u_source_size;
    vec2 scale = max(floor(u_output_size / u_source_size), vec2(1.0));
    vec2 region = (0.5 - 0.5 / scale) * sharpness;
    vec2 from_middle = fract(texel) - 0.5;
    vec2 f = (from_middle - clamp(from_middle, -region, region)) / (1.0 - 2.0 * region) + 0.5;
    gl_FragColor = vec4(texture2D(u_texture, (floor(texel) + f) / u_source_size).rgb, 1.0);
}
