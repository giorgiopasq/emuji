// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - text, menus, painted backgrounds and videos of games drawn at k times
// the console's resolution.
//
// The 3D has real detail at k times; what was drawn or rendered beforehand has
// not: each of its pixels is a k x k square, all of one colour, on the grid of
// the console. Next to sharp 3D the squares are all one sees.
//
// So, for each point of the finished frame:
//  - if its square isn't of one colour, or the point is of another, there is
//    detail in it: left as it is;
//  - otherwise the console's picture is rebuilt there from one sample for each
//    square around, with a kernel that turns and stretches along the edges it
//    finds: backgrounds and videos come out smooth, slanted lines straight;
//  - where the contrast is strong (letters, frames of menus) the passage from
//    one colour to the other is made short again, so text is sharp, not soft.
//
// On the finished frame a picture made of many small tiles is whole: no seams
// between them, and nothing from the other images of the game's memory, as
// when an emulator filters each piece by itself.
//
// The kernel is the one of FidelityFX Super Resolution 1.0 (EASU):
// Copyright (c) 2021 Advanced Micro Devices, Inc., MIT licence, whole in
// third_party/fidelityfx/LICENSE.txt.
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    float block;    // k: frame pixels for one of the console (whole, >= 1)
    vec2 frameSize; // in frame pixels
};

layout(binding = 1) uniform sampler2D source;

// The exact value of one frame pixel (its centre: also for textures that are
// stored upside down).
vec3 px(vec2 p) { return texture(source, (clamp(floor(p), vec2(0.0), frameSize - 1.0) + 0.5) / frameSize).rgb; }

float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }

// One of the console's pixels, by its square. One with detail in it is 3D: it
// stays out, or its edges would leak into what is around them.
vec3 pixelAt(vec2 at, float k, float m, vec3 instead)
{
    vec2 o = at * k;
    vec3 c = px(o + m);
    if (k < 2.0)
        return c;
    vec3 d = max(abs(c - px(o)), abs(c - px(o + k - 1.0)));
    return max(d.r, max(d.g, d.b)) > 0.024 ? instead : c;
}

// Which way the edge around one of the four nearest pixels goes, and how much
// of an edge it is.
void look(inout vec2 dir, inout float len, float w, float up, float left, float here, float right, float down)
{
    vec2 d = vec2(right - left, down - up);
    vec2 most = vec2(max(abs(right - here), abs(here - left)), max(abs(down - here), abs(here - up)));
    vec2 l = clamp(abs(d) / max(most, vec2(1e-5)), 0.0, 1.0);
    dir += d * w;
    len += dot(l * l, vec2(w));
}

void tap(inout vec3 sum, inout float weights, vec2 off, vec2 dir, vec2 len, float lob, float clp, vec3 c)
{
    vec2 v = vec2(dot(off, dir), dot(off, vec2(-dir.y, dir.x))) * len;
    float d = min(dot(v, v), clp);
    float b = 0.4 * d - 1.0, a = lob * d - 1.0;
    float w = (1.5625 * b * b - 0.5625) * a * a;
    sum += c * w;
    weights += w;
}

void main()
{
    vec2 pos = qt_TexCoord0 * frameSize;
    float k = max(1.0, floor(block + 0.5));
    vec2 o = floor(pos / k) * k; // the square's corner
    float m = floor(k * 0.5);    // from there to its middle

    // Of one colour? (Nearly: the shaded boxes of menus change a little inside
    // a square; what is lost of a 3D surface so even can't be seen.)
    vec3 c = px(o + m), lo = c, hi = c;
    vec3 s1 = px(o), s2 = px(o + vec2(k - 1.0, 0.0)), s3 = px(o + vec2(0.0, k - 1.0)), s4 = px(o + k - 1.0);
    lo = min(lo, min(min(s1, s2), min(s3, s4)));
    hi = max(hi, max(max(s1, s2), max(s3, s4)));
    vec3 range = hi - lo;
    if (max(range.r, max(range.g, range.b)) > 0.024) {
        fragColor = vec4(texture(source, qt_TexCoord0).rgb, 1.0) * qt_Opacity;
        return;
    }

    //     b c        the console's pixels around the point, that is between
    //   e f g h      f, g, j and l
    //   i j l n
    //     q r
    vec2 p = pos / k - 0.5, base = floor(p), t = p - base;
#define AT(x, y) pixelAt(base + vec2(x, y), k, m, c)
    vec3 f = AT(0, 0), g = AT(1, 0), j = AT(0, 1), l = AT(1, 1);
    // A thin line of 3D can pass between the samples above, or run along the edge
    // of the next square. What the screen would show here is known, if there are
    // only squares: anything else is kept.
    vec2 next = clamp(t * k - 0.5 * k + 0.5, 0.0, 1.0);
    vec3 here = texture(source, qt_TexCoord0).rgb;
    vec3 off = abs(here - mix(mix(f, g, next.x), mix(j, l, next.x), next.y));
    if (k > 1.0 && max(off.r, max(off.g, off.b)) > 0.03) {
        fragColor = vec4(here, 1.0) * qt_Opacity;
        return;
    }
    // The result is never past these four. All the same: done, a third of the work.
    vec3 low = min(min(f, g), min(j, l)), high = max(max(f, g), max(j, l));
    if (low == high) {
        fragColor = vec4(f, 1.0) * qt_Opacity;
        return;
    }
    vec3 b = AT(0, -1), cc = AT(1, -1), e = AT(-1, 0), h = AT(2, 0);
    vec3 i = AT(-1, 1), n = AT(2, 1), q = AT(0, 2), r = AT(1, 2);
    float bL = luma(b), cL = luma(cc), eL = luma(e), fL = luma(f), gL = luma(g), hL = luma(h);
    float iL = luma(i), jL = luma(j), lL = luma(l), nL = luma(n), qL = luma(q), rL = luma(r);

    vec2 dir = vec2(0.0);
    float len = 0.0;
    look(dir, len, (1.0 - t.x) * (1.0 - t.y), bL, eL, fL, gL, jL);
    look(dir, len, t.x * (1.0 - t.y), cL, fL, gL, hL, lL);
    look(dir, len, (1.0 - t.x) * t.y, fL, iL, jL, lL, qL);
    look(dir, len, t.x * t.y, gL, jL, lL, nL, rL);
    float size = dot(dir, dir);
    dir = size < 1.0 / 32768.0 ? vec2(1.0, 0.0) : dir / sqrt(size);
    len *= 0.5;
    len *= len;
    float stretch = 1.0 / max(abs(dir.x), abs(dir.y));
    vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    float lob = 0.5 - 0.29 * len, clp = 1.0 / lob;

    vec3 sum = vec3(0.0);
    float w = 0.0;
    tap(sum, w, vec2(0, -1) - t, dir, len2, lob, clp, b);
    tap(sum, w, vec2(1, -1) - t, dir, len2, lob, clp, cc);
    tap(sum, w, vec2(-1, 0) - t, dir, len2, lob, clp, e);
    tap(sum, w, vec2(0, 0) - t, dir, len2, lob, clp, f);
    tap(sum, w, vec2(1, 0) - t, dir, len2, lob, clp, g);
    tap(sum, w, vec2(2, 0) - t, dir, len2, lob, clp, h);
    tap(sum, w, vec2(-1, 1) - t, dir, len2, lob, clp, i);
    tap(sum, w, vec2(0, 1) - t, dir, len2, lob, clp, j);
    tap(sum, w, vec2(1, 1) - t, dir, len2, lob, clp, l);
    tap(sum, w, vec2(2, 1) - t, dir, len2, lob, clp, n);
    tap(sum, w, vec2(0, 2) - t, dir, len2, lob, clp, q);
    tap(sum, w, vec2(1, 2) - t, dir, len2, lob, clp, r);

    // Never past the four pixels around: no halos.
    vec3 col = clamp(sum / w, low, high);
    // Letters and lines: a short passage.
    float contrast = luma(high) - luma(low);
    float sharp = 1.0 + 2.2 * smoothstep(0.18, 0.55, contrast);
    vec3 span = max(high - low, vec3(1e-4));
    col = low + span * clamp(((col - low) / span - 0.5) * sharp + 0.5, 0.0, 1.0);
    fragColor = vec4(col, 1.0) * qt_Opacity;
}
