#version 450
// Mednafen - Multi-system Emulator.  GPL-2.0-or-later.
// See shader.cpp, shader_scale2x.inc and shader_sabr.inc for the OpenGL
// implementations of the corresponding filters.

layout(location = 0) out vec4 color;
layout(constant_id = 0) const int effect = 0; // 0: interpolation, 1: Scale2x, 2: SABR, 3: GOAT, 4: OSD

// Each strip is tightly packed at a word-aligned offset. This avoids creating
// textures for every change in line width and supports very wide VB modes.
layout(std430, set = 0, binding = 0) readonly buffer Pixels { uint pixels[]; };
layout(push_constant) uniform Blit
{
    vec4 dest;
    ivec2 size;
    uint start;
    int format;
    vec2 sharp;
    int rotation;
    int alpha;
    vec4 scan; // half-lines, field phase, opacity, field source offset
    vec4 goat; // horizontal and vertical divergence, mask transparency, scanlines
    int pattern;
    int screenHeight;
    int srgb;
    int lineAxis;
} p;

vec4 pixel(ivec2 xy)
{
    xy = clamp(xy, ivec2(0), p.size - 1);
    uint i = uint(xy.y * p.size.x + xy.x);
    if (p.format == 0)
        return unpackUnorm4x8(pixels[p.start + i]).bgra; // ARGB8888

    uint word = pixels[p.start + (i >> 1)];
    uint c = word >> (((i ^ uint(p.format >> 2)) & 1u) * 16u);
    if ((p.format & 3) == 1)
        return vec4(vec3((c >> 11) & 31u, (c >> 5) & 63u, c & 31u) / vec3(31, 63, 31), 1);
    return vec4(vec3((c >> 10) & 31u, (c >> 5) & 31u, c & 31u) / 31.0, 1);
}

// A zero sharpness selects nearest on that axis. One is linear, and larger
// values narrow the transition region without ringing or crossing a strip.
vec3 interpolate(vec2 pos)
{
    ivec2 nearest = ivec2(floor(pos));
    if (p.sharp == vec2(0))
        return pixel(nearest).rgb;

    vec2 coord = pos - 0.5;
    ivec2 a = ivec2(floor(coord));
    vec2 f = clamp((fract(coord) - 0.5) * p.sharp + 0.5, 0.0, 1.0);
    if (p.sharp.y == 0.0)
        return mix(pixel(ivec2(a.x, nearest.y)).rgb, pixel(ivec2(a.x + 1, nearest.y)).rgb, f.x);
    if (p.sharp.x == 0.0)
        return mix(pixel(ivec2(nearest.x, a.y)).rgb, pixel(ivec2(nearest.x, a.y + 1)).rgb, f.y);
    return mix(mix(pixel(a).rgb, pixel(a + ivec2(1, 0)).rgb, f.x),
               mix(pixel(a + ivec2(0, 1)).rgb, pixel(a + ivec2(1, 1)).rgb, f.x), f.y);
}

// Based on Pete Bernert's Scale2x shader. The emulated alpha channel is
// private to the core and must not affect edge detection.
vec3 scale2x(vec2 pos)
{
    ivec2 a = ivec2(floor(pos));
    ivec2 side = ivec2(step(vec2(0.5), fract(pos))) * 2 - 1;
    vec3 b = pixel(a + ivec2(0, side.y)).rgb;
    vec3 d = pixel(a + ivec2(side.x, 0)).rgb;
    vec3 f = pixel(a - ivec2(side.x, 0)).rgb;
    vec3 h = pixel(a - ivec2(0, side.y)).rgb;
    return b == d && b != f && d != h ? d : pixel(a).rgb;
}

// SABR v3.0, Joshua Street, portions from Hyllian's 5xBR v3.7c.
// GPL version 2 or later, as in shader_sabr.inc. Operate on four corners
// at once. Offsets below refer to the 5x5 neighborhood centered at pixel 12.
bvec4 both(bvec4 a, bvec4 b)
{
    return bvec4(a.x && b.x, a.y && b.y, a.z && b.z, a.w && b.w);
}
bvec4 either(bvec4 a, bvec4 b)
{
    return bvec4(a.x || b.x, a.y || b.y, a.z || b.z, a.w || b.w);
}
vec4 luma(vec3 a, vec3 b, vec3 c, vec3 d)
{
    const vec3 l = vec3(0.21, 0.72, 0.07);
    return vec4(dot(a, l), dot(b, l), dot(c, l), dot(d, l));
}
bvec4 closeLuma(vec4 a, vec4 b) { return lessThan(abs(a - b), vec4(0.32)); }
vec4 weight(vec4 a, vec4 b, vec4 c, vec4 d, vec4 e, vec4 f, vec4 g, vec4 h)
{
    return abs(a - b) + abs(a - c) + abs(d - e) + abs(d - f) + 4.0 * abs(g - h);
}

vec3 sabr(vec2 pos)
{
    ivec2 at = ivec2(floor(pos));
    #define P(x,y) pixel(at + ivec2(x,y)).rgb
    vec3 c7 = P(0,-1), c11 = P(-1,0), c12 = P(0,0), c13 = P(1,0), c17 = P(0,1);
    vec4 p7  = luma(c7, c11, c17, c13);
    vec4 p8  = luma(P(1,-1), P(-1,-1), P(-1,1), P(1,1));
    vec4 p11 = p7.yzwx;
    vec4 p12 = luma(c12, c12, c12, c12);
    vec4 p13 = p7.wxyz;
    vec4 p14 = luma(P(2,0), P(0,-2), P(-2,0), P(0,2));
    vec4 p16 = p8.zwxy;
    vec4 p17 = p7.zwxy;
    vec4 p18 = p8.wxyz;
    vec4 p19 = luma(P(2,1), P(1,-2), P(-2,-1), P(-1,2));
    vec4 p22 = p14.wxyz;
    vec4 p23 = luma(P(1,2), P(2,-1), P(-1,-2), P(-2,1));
    #undef P

    const vec4 m30 = vec4(0.2, 0.4, 0.2, 0.4), m60 = m30.yxwz;
    vec2 f = fract(pos);
    vec4 y = vec4(1, -1, -1, 1) * f.y;
    vec4 d45 = y + vec4(1, 1, -1, -1) * f.x - vec4(1.5, 0.5, -0.5, 0.5);
    vec4 d30 = y + vec4(0.5, 2, -0.5, -2) * f.x - vec4(1, 1, -0.5, 0);
    vec4 d60 = y + vec4(2, 0.5, -2, -0.5) * f.x - vec4(2, 0, -1, 0.5);
    vec4 ma45 = smoothstep(-0.4, 0.4, d45);
    vec4 ma30 = smoothstep(-m30, m30, d30);
    vec4 ma60 = smoothstep(-m60, m60, d60);
    vec4 marn = smoothstep(-0.2, 0.6, d45);

    vec4 e45 = weight(p12, p8, p16, p18, p22, p14, p17, p13);
    vec4 cont = weight(p17, p11, p23, p13, p7, p19, p12, p18);
    vec4 e30 = abs(p13 - p16), e60 = abs(p8 - p17);
    bvec4 r1 = both(notEqual(p12, p13), notEqual(p12, p17));
    bvec4 r2 = not(either(closeLuma(p13, p7), closeLuma(p13, p8)));
    bvec4 r3 = not(either(closeLuma(p17, p11), closeLuma(p17, p16)));
    bvec4 r4a = not(either(closeLuma(p13, p14), closeLuma(p13, p19)));
    bvec4 r4b = not(either(closeLuma(p17, p22), closeLuma(p17, p23)));
    bvec4 r4 = both(closeLuma(p12, p18), either(r4a, r4b));
    bvec4 r5 = either(closeLuma(p12, p16), closeLuma(p12, p8));
    bvec4 r45 = both(r1, either(either(r2, r3), either(r4, r5)));
    bvec4 edge = both(lessThan(e45, cont), r45);
    bvec4 a30 = both(lessThanEqual(2.0 * e30, e60), both(notEqual(p12, p16), notEqual(p11, p16)));
    bvec4 a60 = both(lessThanEqual(2.0 * e60, e30), both(notEqual(p12, p8), notEqual(p7, p8)));
    vec4 amount = mix(vec4(0), marn, lessThanEqual(e45, cont));
    vec4 diagonal = mix(mix(ma45, ma30, a30), mix(ma60, max(ma30, ma60), a30), a60);
    amount = mix(amount, diagonal, edge);
    vec4 side = step(abs(p12 - p17), abs(p12 - p13));
    vec3 corners[4] = vec3[](mix(c13, c17, side.x), mix(c7, c13, side.y),
                             mix(c11, c7, side.z), mix(c17, c11, side.w));
    vec3 cw = c12, ccw = c12;
    for (int i = 0; i < 4; i++)
    {
        cw = mix(cw, corners[i], amount[i]);
        ccw = mix(ccw, corners[3 - i], amount[3 - i]);
    }
    return dot(abs(c12 - cw), vec3(1)) > dot(abs(c12 - ccw), vec3(1)) ? cw : ccw;
}

vec3 goatMask()
{
    // Convert Vulkan's top-left fragment origin to the pattern coordinates
    // used by OpenGL_Blitter_Shader::UpdateGoatMask().
    ivec2 xy = ivec2(gl_FragCoord.xy);
    int bottom = p.screenHeight - 1 - xy.y;
    ivec2 dim = p.pattern == 0 ? ivec2(8, 4) : p.pattern == 1 ? ivec2(3, 1) :
                p.pattern == 2 ? ivec2(4, 1) : ivec2(20, 10);
    if (p.rotation == 1)
        xy = ivec2(bottom, xy.x) % dim;
    else if (p.rotation == 3)
        xy = dim - 1 - ivec2(bottom, xy.x) % dim;
    else
        xy = ivec2(xy.x % dim.x, dim.y - 1 - bottom % dim.y);

    int channel = xy.x % (p.pattern == 1 ? 3 : 4);
    bool dark = p.pattern == 0 && xy.y == (xy.x < 4 ? 3 : 1);
    dark = dark || (p.pattern == 3 && (xy.y + (xy.x / 4) * 2) % 5 == 4);
    vec3 mask = vec3(p.goat.z);
    if (!dark && channel < 3)
        mask[channel] = 1.0;
    return mask;
}

vec3 goat(vec2 pos)
{
    vec3 offsets = vec3(-1.0, -0.5, 1.0) * p.goat.y;
    vec3 rgb = vec3(interpolate(pos + vec2(-p.goat.x, offsets.r)).r,
                    interpolate(pos + vec2(0, offsets.g)).g,
                    interpolate(pos + vec2(p.goat.x, offsets.b)).b);
    vec3 mask = goatMask();
    if (p.goat.w != 0.0)
        mask *= 0.6 + 0.8 * abs(fract(pos.y - 0.5 + offsets) - 0.5);
    return rgb * pow(mask, vec3(1.0 / 2.2));
}

void main()
{
    vec2 uv = (gl_FragCoord.xy - p.dest.xy) / p.dest.zw;
    if (p.rotation == 1) uv = vec2(1.0 - uv.y, uv.x);
    if (p.rotation == 2) uv = 1.0 - uv;
    if (p.rotation == 3) uv = vec2(uv.y, 1.0 - uv.x);
    vec2 pos = uv * vec2(p.size) + vec2(0.0, p.scan.w);

    // videoip=x/y uses the leading edge on the unfiltered axis, as in
    // OpenGL_Blitter::DrawLinearIP. The ipxnoty/ipynotx shaders use centers.
    if (effect == 0 && p.lineAxis != 0)
    {
        int a = p.lineAxis - 1;
        int span = int(p.dest[2 + (a ^ (p.rotation & 1))]);
        int line = int(uv[a] * float(span));
        pos[a] = float(line * p.size[a] / span) + 0.5;
    }

    if (effect == 4)
    {
        color = pixel(ivec2(pos));
        if (p.alpha == 0) color.a = 1.0;
    }
    else
    {
        vec3 rgb;
        if (effect == 1) rgb = scale2x(pos);
        else if (effect == 2) rgb = sabr(pos);
        else if (effect == 3) rgb = goat(pos);
        else rgb = interpolate(pos);
        if ((int(floor(uv.y * p.scan.x + p.scan.y)) & 1) != 0)
            rgb *= 1.0 - p.scan.z;
        color = vec4(rgb, 1.0);
    }

    // Source data is already display encoded. Undo the implicit conversion
    // if the window system only exposes sRGB color attachments.
    if (p.srgb != 0)
        color.rgb = mix(pow((color.rgb + 0.055) / 1.055, vec3(2.4)), color.rgb / 12.92,
                        lessThanEqual(color.rgb, vec3(0.04045)));
}
