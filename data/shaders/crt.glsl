// The picture as a monitor shows it (D-135). Besides plat/display.h's uniforms, the window's
// (EmuWindow):
//   u_lines   the monitor's lines in the picture (its rows, or half of them: half lines)
//   u_signal  the machine's output: 0 RGB, 1 composite (its bandwidth blurs across)
//   u_scale   the desktop's scale (plat_display_scale: 1 at 96 dpi)
// and the parameters below (emu_shader.h), each a uniform of its id.
//
// Each line is the beam's light across it, a bell (brighter is wider) whose light over a whole
// line is the pixel's: each window pixel takes the light that falls on it (the bell integrated
// over the pixel's height), so every line looks the same at any size, whole times or not, and
// the lines only darken the picture between them, not on average.
#version 110
#pragma parameter scanlines "Scan &lines" 0.7 0.0 1.0 0.05
#pragma parameter beamWidth "&Beam width" 0.5 0.0 1.0 0.05
#pragma parameter mask "Phosphor &mask" 1 0 3 1 "None" "Aperture grille" "Slot mask" "Shadow mask"
#pragma parameter maskStrength "Mask stre&ngth" 0.3 0.0 1.0 0.05
#pragma parameter maskSize "Mask si&ze" 0 0 4 1 "Default" "1 pixel" "2 pixels" "3 pixels" "4 pixels"
#pragma parameter curvature "C&urvature" 0.5 0.0 1.0 0.05
#pragma parameter glow "&Glow" 0.3 0.0 1.0 0.05
#pragma parameter brightness "B&rightness" 1.0 0.5 1.5 0.05
uniform sampler2D u_texture;
uniform vec2 u_source_size;
uniform vec2 u_output_size;
uniform float u_lines;
uniform float u_signal;
uniform float u_scale;
uniform float scanlines;
uniform float beamWidth;
uniform float mask;
uniform float maskStrength;
uniform float maskSize;
uniform float curvature;
uniform float glow;
uniform float brightness;
varying vec2 v_uv;

vec2 bend(vec2 uv) {
    vec2 c = uv * 2.0 - 1.0;
    c *= 1.0 + vec2(c.y * c.y, c.x * c.x) * vec2(0.062, 0.082) * curvature;
    return c * 0.5 + 0.5;
}

// The line's light at uv.x (uv.y the line's middle): RGB sharp between pixels, composite
// blurred across.
vec3 line(vec2 uv) {
    float dx = 1.0 / u_source_size.x;
    float x = uv.x * u_source_size.x;
    if (u_signal > 0.5) {
        return texture2D(u_texture, uv - vec2(dx, 0.0)).rgb * 0.25 +
               texture2D(u_texture, uv).rgb * 0.5 +
               texture2D(u_texture, uv + vec2(dx, 0.0)).rgb * 0.25;
    }
    float k = clamp((fract(x) - 0.5) * 3.0, -0.5, 0.5);
    return texture2D(u_texture, vec2((floor(x) + 0.5 + k) * dx, uv.y)).rgb;
}

// erf, within 0.0002 (Winitzki's)
vec3 erf3(vec3 x) {
    vec3 x2 = x * x;
    vec3 r = sqrt(1.0 - exp(-x2 * (1.2732395 + 0.147 * x2) / (1.0 + 0.147 * x2)));
    return sign(x) * r;
}

// What a line of `color` lights of the window pixel from d - h to d + h lines from its middle,
// for each of its pixel's light: the bell's area there over the pixel's height.
vec3 beam(float d, float h, vec3 color) {
    float wide = mix(0.22, 0.42, beamWidth);
    vec3 sigma = mix(vec3(wide * 0.65), vec3(wide), color);
    vec3 k = vec3(0.70710678) / sigma;
    return color * (erf3((d + h) * k) - erf3((d - h) * k)) / (4.0 * h);
}

void main() {
    vec2 uv = curvature > 0.0 ? bend(v_uv) : v_uv;
    if (uv.x < 0.0 || uv.y < 0.0 || uv.x > 1.0 || uv.y > 1.0) {
        gl_FragColor = vec4(0.0, 0.0, 0.0, 1.0);
        return;
    }
    float lines = u_output_size.y / u_lines;   // window pixels a line
    float columns = u_output_size.x / u_source_size.x;
    float y = uv.y * u_lines;
    float row = floor(y) + 0.5;
    float d = y - row;
    vec3 c = line(vec2(uv.x, row / u_lines));
    if (scanlines > 0.0) {
        float h = 0.5 / max(lines, 1.0);
        vec3 above = line(vec2(uv.x, (row - 1.0) / u_lines));
        vec3 below = line(vec2(uv.x, (row + 1.0) / u_lines));
        vec3 lit = beam(d, h, c) + beam(d + 1.0, h, above) + beam(d - 1.0, h, below);
        c = mix(c, lit, scanlines * clamp(lines - 1.0, 0.0, 1.0));
    }
    if (mask > 0.5 && maskStrength > 0.0) {
        // a phosphor as many window pixels wide as the size says (Default: the desktop's
        // scale): a color changing at every pixel makes many LCD panels flicker
        float size = maskSize > 0.5 ? maskSize : max(u_scale, 1.0);
        float px = floor(gl_FragCoord.x / size), py = floor(gl_FragCoord.y / size);
        float i = mod(px, 3.0);
        float dark = 1.0 - maskStrength;
        vec3 m;
        if (mask > 2.5) {          // shadow mask: dots, each line's moved on
            i = mod(px + 2.0 * mod(py, 2.0), 3.0);
        }
        m = i < 1.0 ? vec3(1.0, dark, dark) : i < 2.0 ? vec3(dark, 1.0, dark)
                                                      : vec3(dark, dark, 1.0);
        m /= (1.0 + 2.0 * dark) / 3.0;   // as bright on average
        if (mask > 1.5 && mask < 2.5 &&  // slot mask: the slots' ends
            mod(py + 2.0 * mod(floor(px / 3.0), 2.0), 4.0) < 1.0) {
            m *= dark;
        }
        c = mix(c, c * m, clamp((columns / size - 1.5) / 1.5, 0.0, 1.0));
    }
    if (glow > 0.0) {
        vec2 t = 2.0 / u_source_size;
        vec3 g = texture2D(u_texture, uv + vec2(t.x, 0.0)).rgb +
                 texture2D(u_texture, uv - vec2(t.x, 0.0)).rgb +
                 texture2D(u_texture, uv + vec2(0.0, t.y)).rgb +
                 texture2D(u_texture, uv - vec2(0.0, t.y)).rgb;
        c += g * 0.1 * glow;
    }
    gl_FragColor = vec4(c * brightness, 1.0);
}
