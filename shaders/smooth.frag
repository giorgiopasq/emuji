// SPDX-License-Identifier: GPL-3.0-or-later
// Emuji - rounds blocky text and 2D art in hardware-rendered frames.
//
// When a PSP game draws text with blocky (nearest) pixels and PPSSPP renders
// at k× the console resolution, every console pixel of that text becomes an
// exact k×k square, aligned to a k-pixel grid in the frame. 3D drawn at k×
// has real detail and no such squares.
//
// So, for each point of the frame:
//  - if its k×k square is not uniform, it isn't blocky art: draw it as is;
//  - otherwise rebuild the console-resolution neighbours (one sample per
//    square) and apply the Scale2x/EPX rule: where two neighbouring squares
//    of the same colour meet at a corner, that corner takes their colour,
//    with an antialiased edge. Staircases become diagonals; straight edges
//    and one-pixel lines stay as they are.
//
// Everything happens on the finished frame, where the other letters of the
// game's font sheet don't exist, so nothing can bleed in from them (which is
// what forcing smooth texture filtering inside the emulator does).
#version 440

layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 frameSize; // frame size in pixels
    float block;    // k: frame pixels per console pixel (integer, >= 1)
    float strength; // 0..1
};

layout(binding = 1) uniform sampler2D source;

// Exact value of one frame pixel. Sampling the pixel centre (rather than
// texelFetch) also works for textures stored upside down (render targets).
vec3 px(ivec2 p)
{
    vec2 q = clamp(vec2(p), vec2(0.0), frameSize - 1.0) + 0.5;
    return texture(source, q / frameSize).rgb;
}

bool same(vec3 a, vec3 b) { return dot(abs(a - b), vec3(1.0)) < 0.06; }
// Blocky art repeats a pixel exactly; 3D never makes k×k identical squares.
bool identical(vec3 a, vec3 b) { return dot(abs(a - b), vec3(1.0)) < 0.004; }

void main()
{
    vec2 pos = qt_TexCoord0 * frameSize;          // frame coordinates
    int k = max(1, int(block + 0.5));
    ivec2 b = ivec2(floor(pos / float(k)));        // console pixel
    ivec2 o = b * k;                               // its top-left frame pixel
    vec2 f = pos / float(k) - vec2(b);             // position inside it, 0..1

    // Uniform square? (corners and centre)
    vec3 c = px(o + ivec2(k / 2));
    bool uniformSquare = identical(c, px(o)) && identical(c, px(o + ivec2(k - 1, 0)))
             && identical(c, px(o + ivec2(0, k - 1))) && identical(c, px(o + ivec2(k - 1)));
    if (!uniformSquare || strength <= 0.0) {
        fragColor = texture(source, qt_TexCoord0) * qt_Opacity;
        return;
    }

    vec3 n = px(o + ivec2(k / 2, -k + k / 2));
    vec3 s = px(o + ivec2(k / 2, k + k / 2));
    vec3 w = px(o + ivec2(-k + k / 2, k / 2));
    vec3 e = px(o + ivec2(k + k / 2, k / 2));

    // Distance from each corner along the diagonal (0 at the corner, 2 far).
    // The corner triangle is d < 0.5; the edge is softened over one frame pixel.
    float aa = 0.5 / float(k);
    vec3 col = c;
    float d;
    if (same(n, w) && !same(n, e) && !same(w, s) && !same(c, n)) {
        d = f.x + f.y;
        col = mix(col, n, 1.0 - smoothstep(0.5 - aa, 0.5 + aa, d));
    }
    if (same(n, e) && !same(n, w) && !same(e, s) && !same(c, n)) {
        d = (1.0 - f.x) + f.y;
        col = mix(col, n, 1.0 - smoothstep(0.5 - aa, 0.5 + aa, d));
    }
    if (same(s, w) && !same(s, e) && !same(w, n) && !same(c, s)) {
        d = f.x + (1.0 - f.y);
        col = mix(col, s, 1.0 - smoothstep(0.5 - aa, 0.5 + aa, d));
    }
    if (same(s, e) && !same(s, w) && !same(e, n) && !same(c, s)) {
        d = (1.0 - f.x) + (1.0 - f.y);
        col = mix(col, s, 1.0 - smoothstep(0.5 - aa, 0.5 + aa, d));
    }
    fragColor = vec4(mix(c, col, strength), 1.0) * qt_Opacity;
}
