#version 440

// keep in sync with jiltv::emulateGpuFrame

layout(location = 0) in vec2 v_local;
layout(location = 1) flat in int v_job;
layout(location = 0) out vec4 fragColor;

layout(std140, binding = 0) uniform Frame {
    vec4 toNdc;
};
layout(binding = 1) uniform sampler2D statics;
layout(binding = 2) uniform sampler2D luts;
layout(binding = 3) uniform sampler2D params;

const int LUT_SIZE = 1024;
const int ROWS_TEXEL = 32;
const int MAX_ROWS = 320;

int div255(int x)
{
    return (x + (x >> 8) + 0x80) >> 8;
}

ivec4 byteMul(ivec4 c, int a)
{
    return ivec4(div255(c.r * a), div255(c.g * a), div255(c.b * a),
                 div255(c.a * a));
}

ivec4 sourceOver(ivec4 s, ivec4 d)
{
    return s + byteMul(d, 255 - s.a);
}

int multiplyOp(int d, int s, int da, int sa)
{
    return div255(s * d + s * (255 - da) + d * (255 - sa));
}

int screenOp(int d, int s)
{
    return 255 - div255((255 - d) * (255 - s));
}

ivec4 blendWith(int mode, ivec4 s, ivec4 d)
{
    if (mode == 1)
        return ivec4(multiplyOp(d.r, s.r, d.a, s.a),
                     multiplyOp(d.g, s.g, d.a, s.a),
                     multiplyOp(d.b, s.b, d.a, s.a),
                     255 - div255((255 - s.a) * (255 - d.a)));
    if (mode == 2)
        return ivec4(screenOp(d.r, s.r), screenOp(d.g, s.g),
                     screenOp(d.b, s.b), screenOp(d.a, s.a));
    return sourceOver(s, d);
}

ivec4 texel(sampler2D t, ivec2 p)
{
    return ivec4(round(texelFetch(t, p, 0) * 255.0));
}

vec4 param(int i)
{
    return texelFetch(params, ivec2(i, v_job), 0);
}

int clampIndex(int ipos, int spread)
{
    if (ipos >= 0 && ipos < LUT_SIZE)
        return ipos;
    if (spread == 1)
        return ipos & (LUT_SIZE - 1);
    if (spread == 2)
    {
        int m = ipos & (2 * LUT_SIZE - 1);
        return m >= LUT_SIZE ? 2 * LUT_SIZE - 1 - m : m;
    }
    return ipos < 0 ? 0 : LUT_SIZE - 1;
}

int floatIndex(float pos)
{
    return int(pos * float(LUT_SIZE - 1) + 0.5);
}

void main()
{
    vec4 h0 = param(0);  // statics origin, crop size
    vec4 h1 = param(1);  // fill origin in crop, fill size
    vec4 h2 = param(2);  // layer count, lut row base
    ivec2 origin = ivec2(h0.xy);
    ivec2 crop = ivec2(h0.zw);
    ivec2 fill = ivec2(h1.xy);
    ivec2 fillSize = ivec2(h1.zw);
    int layers = int(h2.x);
    int lutBase = int(h2.y);

    // padding repeats edge pixels for bilinear sampling
    ivec2 p = clamp(ivec2(floor(v_local)), ivec2(0), crop - 1);
    ivec2 f = p - fill;
    bool inFill = all(greaterThanEqual(f, ivec2(0))) &&
                  all(lessThan(f, fillSize));
    int yBase = origin.y + 2 * crop.y;
    int yMask = yBase + fillSize.y;
    int coverage = inFill ? texel(statics, ivec2(origin.x + f.x, yMask + f.y)).a : 0;
    if (coverage == 0)
    {
        fragColor = vec4(texel(statics, origin + p)) / 255.0;
        return;
    }
    ivec4 acc = texel(statics, ivec2(origin.x + f.x, yBase + f.y));
    for (int i = 0; i < layers; ++i)
    {
        vec4 a = param(3 + 4 * i);      // kind, blend, alpha, spread
        vec4 b = param(4 + 4 * i);      // lut, still, inc
        vec4 c = param(5 + 4 * i);      // solid rgba / geometry 0-3
        vec4 d = param(6 + 4 * i);      // geometry 4-5
        int kind = int(a.x);
        ivec4 src;
        if (kind == 0)
        {
            int y = yMask + fillSize.y * (1 + int(b.y));
            src = texel(statics, ivec2(origin.x + f.x, y + f.y));
        }
        else if (kind == 1)
        {
            src = ivec4(c);
        }
        else
        {
            int ipos;
            if (kind == 2)
            {
                int row = i * MAX_ROWS + f.y;
                vec4 starts = param(ROWS_TEXEL + row / 4);
                int start = int(starts[row % 4]);
                ipos = (start + f.x * int(b.z) + 128) >> 8;
            }
            else if (kind == 3)
            {
                vec2 g = (vec2(f) + 0.5 - c.zw) / c.xy;
                ipos = floatIndex((length(g) - d.y) / (d.x - d.y));
            }
            else
            {
                vec2 r = vec2(f) + 0.5 - c.xy;
                float angle = atan(r.y, r.x) + c.z;
                ipos = floatIndex(1.0 - angle * 0.15915494309189535);
            }
            src = texel(luts, ivec2(clampIndex(ipos, int(a.w)),
                                    lutBase + int(b.x)));
        }
        if (kind != 0)
        {
            int alpha = int(a.z);
            if (alpha != 255)
                src = byteMul(src, alpha);
            src = byteMul(src, coverage);
        }
        acc = blendWith(int(a.y), src, acc);
    }
    ivec4 under = texel(statics, ivec2(origin.x + p.x, origin.y + crop.y + p.y));
    fragColor = vec4(sourceOver(acc, under)) / 255.0;
}
