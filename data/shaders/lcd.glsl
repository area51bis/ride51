// The picture as an LCD shows it (D-135): each of its pixels a cell, sharp, the cells parted
// by a dark grid. Each window pixel takes the grid's share of its area (the gaps integrated
// over its width and height), so every cell looks the same at any size, whole times or not.
// plat/display.h's plat_window_set_shader gives the uniforms, each parameter its value.
#version 110
#pragma parameter grid "Pixel &grid" 0.5 0.0 1.0 0.05
#pragma parameter gridWidth "Grid &width" 0.2 0.05 0.5 0.05
#pragma parameter brightness "B&rightness" 1.0 0.5 1.5 0.05
uniform sampler2D u_texture;
uniform vec2 u_source_size;
uniform vec2 u_output_size;
uniform float grid;
uniform float gridWidth;
uniform float brightness;
varying vec2 v_uv;

// The gaps' length from 0 to t (in cells), each gridWidth wide round a cell's edge.
vec2 gaps(vec2 t) {
    vec2 f = fract(t);
    float edge = gridWidth * 0.5;
    return floor(t) * gridWidth + min(f, vec2(edge)) + max(f - vec2(1.0 - edge), vec2(0.0));
}

void main() {
    vec2 t = v_uv * u_source_size;
    vec2 size = u_source_size / u_output_size;   // a window pixel, in cells
    vec2 gap = (gaps(t + size * 0.5) - gaps(t - size * 0.5)) / size;
    float lit = (1.0 - gap.x) * (1.0 - gap.y);
    vec3 c = texture2D(u_texture, (floor(t) + 0.5) / u_source_size).rgb;
    gl_FragColor = vec4(c * mix(1.0, lit, grid) * brightness, 1.0);
}
