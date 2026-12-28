// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - the picture of the consoles made of big pixels, on a screen of
// small ones. In this order:
//  - every pixel sharp and of the same size at any window size: only the
//    screen pixel across an edge is a mix of the two sides;
//  - the colours of the console's own screen (Game Boy Color, Game Boy
//    Advance), that its games were drawn for: raw, they are too strong;
//  - the thin gaps between the pixels of a handheld's LCD, or the lines of a
//    television, both light. They are averaged over the screen pixel, not
//    sampled, so they never make bands; where there is no room for them, they
//    fade away.
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float colors;   // 0: as they are, 1: Game Boy Color, 2: Game Boy Advance
    float grid;     // 0..1, an LCD's gaps
    float scan;     // 0..1, a television's lines
    vec2 frameSize; // console pixels
    vec2 outSize;   // screen pixels
};

layout(binding = 1) uniform sampler2D source;

const float kGap = 0.16;   // of a pixel
const float kColors = 0.6; // of the way: a dim LCD's look on a good screen is too pale

// How much of the gaps [n + 1 - kGap, n + 1) is in x-h .. x+h.
float gaps(float x, float h)
{
    float a = x - h, b = x + h;
    float ga = floor(a) * kGap + max(0.0, fract(a) - (1.0 - kGap));
    float gb = floor(b) * kGap + max(0.0, fract(b) - (1.0 - kGap));
    return (gb - ga) / (2.0 * h);
}

void main()
{
    vec2 scale = max(outSize / frameSize, vec2(1.0));
    vec2 p = qt_TexCoord0 * frameSize;
    vec2 c = fract(p) - 0.5;
    vec2 flat_ = 0.5 - 0.5 / scale;
    vec2 q = floor(p) + (c - clamp(c, -flat_, flat_)) * scale + 0.5;
    vec3 rgb = texture(source, q / frameSize).rgb;

    if (colors > 1.5) {
        vec3 l = pow(rgb, vec3(2.2));
        l = vec3(dot(l, vec3(0.800, 0.275, -0.075)), dot(l, vec3(0.135, 0.640, 0.225)), dot(l, vec3(0.195, 0.155, 0.650)));
        rgb = mix(rgb, pow(clamp(l, 0.0, 1.0), vec3(1.0 / 2.2)), kColors);
    } else if (colors > 0.5) {
        rgb = mix(rgb, min(vec3(dot(rgb, vec3(26.0, 4.0, 2.0)), dot(rgb, vec3(0.0, 24.0, 8.0)), dot(rgb, vec3(6.0, 4.0, 22.0))) / 31.0, vec3(1.0)), kColors);
    }

    float room = clamp((min(scale.x, scale.y) - 2.5) / 1.5, 0.0, 1.0);
    if (grid > 0.0 && room > 0.0) {
        float k = grid * room;
        vec2 h = 0.5 / scale;
        float light = (1.0 - k * gaps(p.x, h.x)) * (1.0 - k * gaps(p.y, h.y));
        // The light the gaps take goes back to the rest, as far as it can.
        rgb = min(rgb * light / ((1.0 - k * kGap) * (1.0 - k * kGap)), vec3(1.0));
    }
    if (scan > 0.0 && room > 0.0) {
        // A frame of twice the lines (512x448) still has a line every two.
        float lines = frameSize.y > 300.0 ? 0.5 : 1.0;
        float y = p.y * lines, w = 3.14159265 * lines / scale.y;
        float wave = 0.5 + 0.5 * cos(6.2831853 * (y - 0.5)) * sin(w) / w; // 1 in the middle of a line
        float luma = dot(rgb, vec3(0.299, 0.587, 0.114));
        float k = scan * room * (1.0 - 0.6 * luma); // bright lines are thicker
        rgb = min(rgb * (1.0 - k * (1.0 - wave)) / (1.0 - k * 0.5), vec3(1.0));
    }
    fragColor = vec4(rgb, 1.0) * qt_Opacity;
}
