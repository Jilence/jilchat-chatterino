// instanced chat quads: solid fills, glyph masks, atlas images and JilTV
// decorations. decoration math must stay in sync with jiltv::emulateGpuFrame.

struct Frame {
    size: vec2<f32>,
    flip: f32,
    _pad: f32,
};

@group(0) @binding(0) var<uniform> frame: Frame;
@group(0) @binding(1) var glyphs: texture_2d<f32>;
@group(0) @binding(2) var images: texture_2d<f32>;
@group(0) @binding(3) var frames: texture_2d<f32>;
@group(0) @binding(4) var statics: texture_2d<f32>;
@group(0) @binding(5) var luts: texture_2d<f32>;
@group(0) @binding(6) var<storage, read> params: array<vec4<f32>>;
@group(0) @binding(7) var<storage, read> clips: array<vec4<f32>>;
@group(0) @binding(8) var smooth_sampler: sampler;

const KIND_SOLID: u32 = 0u;
const KIND_GLYPH: u32 = 1u;
const KIND_IMAGE: u32 = 2u;
const KIND_FRAME: u32 = 3u;
const KIND_DECORATION: u32 = 4u;

const LUT_SIZE: i32 = 1024;
const PARAM_WIDTH: i32 = 512;
const ROWS_TEXEL: i32 = 32;
const MAX_ROWS: i32 = 320;

struct Instance {
    @location(0) rect: vec4<f32>,
    @location(1) uv: vec4<u32>,
    @location(2) color: vec4<f32>,
    @location(3) flags: u32,
};

struct Varyings {
    @builtin(position) position: vec4<f32>,
    @location(0) uv: vec2<f32>,
    @location(1) @interpolate(flat) color: vec4<f32>,
    @location(2) @interpolate(flat) flags: u32,
    @location(3) @interpolate(flat) uv_box: vec4<f32>,
    @location(4) @interpolate(flat) origin: vec2<f32>,
};

@vertex
fn vs(@builtin(vertex_index) vertex: u32, inst: Instance) -> Varyings {
    let corner = vec2<f32>(f32(vertex & 1u), f32(vertex >> 1u));
    let p = mix(inst.rect.xy, inst.rect.zw, corner);
    let uv_box = vec4<f32>(inst.uv);
    var out: Varyings;
    let ndc = p / frame.size * 2.0 - 1.0;
    out.position = vec4<f32>(ndc.x, -ndc.y * frame.flip, 0.0, 1.0);
    out.uv = mix(uv_box.xy, uv_box.zw, corner);
    out.color = inst.color;
    out.flags = inst.flags;
    out.uv_box = uv_box;
    out.origin = inst.rect.xy;
    return out;
}

fn div255(x: i32) -> i32 {
    return (x + (x >> 8u) + 0x80) >> 8u;
}

fn byte_mul(c: vec4<i32>, a: i32) -> vec4<i32> {
    return vec4<i32>(div255(c.r * a), div255(c.g * a), div255(c.b * a), div255(c.a * a));
}

fn source_over(s: vec4<i32>, d: vec4<i32>) -> vec4<i32> {
    return s + byte_mul(d, 255 - s.a);
}

fn multiply_op(d: i32, s: i32, da: i32, sa: i32) -> i32 {
    return div255(s * d + s * (255 - da) + d * (255 - sa));
}

fn screen_op(d: i32, s: i32) -> i32 {
    return 255 - div255((255 - d) * (255 - s));
}

fn blend_with(mode: i32, s: vec4<i32>, d: vec4<i32>) -> vec4<i32> {
    if (mode == 1) {
        return vec4<i32>(multiply_op(d.r, s.r, d.a, s.a),
                         multiply_op(d.g, s.g, d.a, s.a),
                         multiply_op(d.b, s.b, d.a, s.a),
                         255 - div255((255 - s.a) * (255 - d.a)));
    }
    if (mode == 2) {
        return vec4<i32>(screen_op(d.r, s.r), screen_op(d.g, s.g),
                         screen_op(d.b, s.b), screen_op(d.a, s.a));
    }
    return source_over(s, d);
}

fn texel_statics(p: vec2<i32>) -> vec4<i32> {
    return vec4<i32>(round(textureLoad(statics, p, 0) * 255.0));
}

fn texel_lut(p: vec2<i32>) -> vec4<i32> {
    return vec4<i32>(round(textureLoad(luts, p, 0) * 255.0));
}

fn clamp_index(ipos: i32, spread: i32) -> i32 {
    if (ipos >= 0 && ipos < LUT_SIZE) {
        return ipos;
    }
    if (spread == 1) {
        return ipos & (LUT_SIZE - 1);
    }
    if (spread == 2) {
        let m = ipos & (2 * LUT_SIZE - 1);
        return select(m, 2 * LUT_SIZE - 1 - m, m >= LUT_SIZE);
    }
    return select(LUT_SIZE - 1, 0, ipos < 0);
}

fn float_index(pos: f32) -> i32 {
    return i32(pos * f32(LUT_SIZE - 1) + 0.5);
}

fn decoration(job: i32, p_in: vec2<i32>) -> vec4<f32> {
    let base = job * PARAM_WIDTH;
    let h0 = params[base + 0];
    let h1 = params[base + 1];
    let h2 = params[base + 2];
    let origin = vec2<i32>(h0.xy);
    let crop = vec2<i32>(h0.zw);
    let fill = vec2<i32>(h1.xy);
    let fill_size = vec2<i32>(h1.zw);
    let layers = i32(h2.x);
    let lut_base = i32(h2.y);

    let p = clamp(p_in, vec2<i32>(0), crop - 1);
    let f = p - fill;
    let in_fill = all(f >= vec2<i32>(0)) && all(f < fill_size);
    let y_base = origin.y + 2 * crop.y;
    let y_mask = y_base + fill_size.y;
    var coverage = 0;
    if (in_fill) {
        coverage = texel_statics(vec2<i32>(origin.x + f.x, y_mask + f.y)).a;
    }
    if (coverage == 0) {
        return vec4<f32>(texel_statics(origin + p)) / 255.0;
    }
    var acc = texel_statics(vec2<i32>(origin.x + f.x, y_base + f.y));
    for (var i = 0; i < layers; i = i + 1) {
        let a = params[base + 3 + 4 * i];
        let b = params[base + 4 + 4 * i];
        let c = params[base + 5 + 4 * i];
        let d = params[base + 6 + 4 * i];
        let kind = i32(a.x);
        var src: vec4<i32>;
        if (kind == 0) {
            let y = y_mask + fill_size.y * (1 + i32(b.y));
            src = texel_statics(vec2<i32>(origin.x + f.x, y + f.y));
        } else if (kind == 1) {
            src = vec4<i32>(c);
        } else {
            var ipos: i32;
            if (kind == 2) {
                let row = i * MAX_ROWS + f.y;
                let starts = params[base + ROWS_TEXEL + row / 4];
                let start = i32(starts[row % 4]);
                ipos = (start + f.x * i32(b.z) + 128) >> 8u;
            } else if (kind == 3) {
                let g = (vec2<f32>(f) + 0.5 - c.zw) / c.xy;
                ipos = float_index((length(g) - d.y) / (d.x - d.y));
            } else {
                let r = vec2<f32>(f) + 0.5 - c.xy;
                let angle = atan2(r.y, r.x) + c.z;
                ipos = float_index(1.0 - angle * 0.15915494309189535);
            }
            src = texel_lut(vec2<i32>(clamp_index(ipos, i32(a.w)), lut_base + i32(b.x)));
        }
        if (kind != 0) {
            let alpha = i32(a.z);
            if (alpha != 255) {
                src = byte_mul(src, alpha);
            }
            src = byte_mul(src, coverage);
        }
        acc = blend_with(i32(a.y), src, acc);
    }
    let under = texel_statics(vec2<i32>(origin.x + p.x, origin.y + crop.y + p.y));
    return vec4<f32>(source_over(acc, under)) / 255.0;
}

fn sample_smooth(t: texture_2d<f32>, v: Varyings) -> vec4<f32> {
    if (((v.flags >> 7u) & 1u) != 0u) {
        let lo = vec2<i32>(v.uv_box.xy);
        let hi = max(vec2<i32>(v.uv_box.zw) - 1, lo);
        return textureLoad(t, clamp(vec2<i32>(floor(v.uv)), lo, hi), 0);
    }
    let lo = v.uv_box.xy + 0.5;
    let hi = max(v.uv_box.zw - 0.5, lo);
    let uv = clamp(v.uv, lo, hi) / vec2<f32>(textureDimensions(t));
    return textureSampleLevel(t, smooth_sampler, uv, 0.0);
}

// premultiplied color and per-channel coverage weight (component alpha)
fn shade(v: Varyings) -> array<vec4<f32>, 2> {
    let clip_index = v.flags >> 8u;
    if (clip_index != 0u) {
        let c = clips[clip_index];
        if (v.position.x < c.x || v.position.y < c.y || v.position.x >= c.z ||
            v.position.y >= c.w) {
            discard;
        }
    }
    let kind = v.flags & 0xFu;
    var c = v.color;
    if (kind == KIND_GLYPH) {
        let coverage = textureLoad(glyphs, vec2<i32>(floor(v.uv)), 0);
        if (frame._pad > 0.5) {
            let rgb = coverage.rgb * v.color.a;
            return array<vec4<f32>, 2>(vec4<f32>(v.color.rgb * coverage.rgb, v.color.a * coverage.a),
                                       vec4<f32>(rgb, v.color.a * coverage.a));
        }
        c = v.color * coverage.a;
    } else if (kind == KIND_IMAGE) {
        c = sample_smooth(images, v) * v.color;
    } else if (kind == KIND_FRAME) {
        c = sample_smooth(frames, v) * v.color;
    } else if (kind == KIND_DECORATION) {
        let p = vec2<i32>(floor(v.position.xy - v.origin));
        c = decoration(i32(v.uv_box.x), p) * v.color.a;
    }
    return array<vec4<f32>, 2>(c, vec4<f32>(c.a));
}

//DUAL_BEGIN
struct Out {
    @location(0) @blend_src(0) color: vec4<f32>,
    @location(0) @blend_src(1) weight: vec4<f32>,
};

@fragment
fn fs(v: Varyings) -> Out {
    let r = shade(v);
    return Out(r[0], r[1]);
}
//DUAL_END
//SINGLE_BEGIN
@fragment
fn fs(v: Varyings) -> @location(0) vec4<f32> {
    return shade(v)[0];
}
//SINGLE_END
