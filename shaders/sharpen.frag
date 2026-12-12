// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - wide, halo-free sharpening for upscaled video.
//
// PSP videos are 480x272 and reach the screen bilinearly enlarged, so every
// edge is a soft ramp several screen pixels wide. A plain 1-pixel sharpener
// barely touches that. This filter compares each pixel with a blur taken at
// `radius` screen pixels (about half a video pixel) and pushes it away from
// the blur (unsharp mask), then clamps the result to the darkest/brightest
// neighbour at the same distance: ramps get steeper, but nothing overshoots,
// so no bright or dark halos appear around edges and text.
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 texel;   // one texture pixel, in texture coordinates
    float radius; // in texture pixels
    float amount; // 0 = off
};

layout(binding = 1) uniform sampler2D source;

void main()
{
    vec2 uv = qt_TexCoord0;
    vec2 dx = vec2(texel.x * radius, 0.0);
    vec2 dy = vec2(0.0, texel.y * radius);

    vec3 c  = texture(source, uv).rgb;
    vec3 n  = texture(source, uv - dy).rgb;
    vec3 s  = texture(source, uv + dy).rgb;
    vec3 w  = texture(source, uv - dx).rgb;
    vec3 e  = texture(source, uv + dx).rgb;
    vec3 nw = texture(source, uv - dx - dy).rgb;
    vec3 ne = texture(source, uv + dx - dy).rgb;
    vec3 sw = texture(source, uv - dx + dy).rgb;
    vec3 se = texture(source, uv + dx + dy).rgb;

    // 3x3 Gaussian at the chosen distance.
    vec3 blur = c * 0.25 + (n + s + e + w) * 0.125 + (nw + ne + sw + se) * 0.0625;

    vec3 lo = min(c, min(min(n, s), min(e, w)));
    vec3 hi = max(c, max(max(n, s), max(e, w)));

    vec3 sharp = clamp(c + amount * (c - blur), lo, hi);
    fragColor = vec4(sharp, 1.0) * qt_Opacity;
}
