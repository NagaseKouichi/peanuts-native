// Copyright (c) 2023, Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause. See LICENSE in this directory.
// Adapted from SnapdragonGameStudios/snapdragon-gsr, sgsr/v1/include/hlsl/
// sgsr1_mobile.h at d926f074bcb9d714e179f1ce0fcb9ee2eeb5074e.
// Directional RGBA variant with a brightness-dependent edge threshold.
// Keep the filter in source space to preserve scene highlights and alpha.
Texture2D<float4> source_image : register(t0);
SamplerState linear_sampler : register(s0);
cbuffer Region : register(b0)
{
    float2 source_offset;
    float2 source_extent;
    float2 output_offset;
    float2 output_extent;
    float2 texture_extent;
    float flip_vertical;
    float enhance_detail;
};

// Gather order is bottom-left, bottom-right, top-right, top-left.
// Replicate crop boundaries even when the allocation includes padding.
float4 gather_green(float2 corner)
{
    float2 edge = clamp(corner, 0, source_extent);
    float4 g = source_image.GatherGreen(linear_sampler, (source_offset + edge) / texture_extent);
    if (edge.x == 0) g.xw = g.yz;
    if (edge.x == source_extent.x) g.yz = g.xw;
    if (edge.y == 0) g.wz = g.xy;
    if (edge.y == source_extent.y) g.xy = g.wz;
    return g;
}

float2 tap(float2 offset, float contrast, float3 kernel)
{
    float tangent = dot(offset, kernel.yz);
    float stretch = 1.0 - 0.7 * saturate(contrast * contrast * kernel.x);
    float x = min(4.0, dot(offset, offset) - tangent * tangent * stretch);
    float a = x - 4.0;
    float weight = (x * a - a) * a * a;
    return float2(weight, weight * contrast);
}

float4 sgsr1(float4 position : SV_Position) : SV_Target
{
    float2 uv = (position.xy - output_offset) / output_extent;
    if (flip_vertical != 0) uv.y = 1 - uv.y;
    float2 pos = uv * source_extent;
    float2 center = clamp(pos, 0.5, source_extent - 0.5);
    float4 color = source_image.SampleLevel(linear_sampler, (source_offset + center) / texture_extent, 0);
    float2 coord = pos + float2(-0.5, 0.5);
    float2 corner = floor(coord);
    float2 p = frac(coord);
    float4 l = gather_green(corner);
    float4 r = gather_green(corner + float2(2, 0));
    // Use the same four samples throughout the footprint. Thresholding the
    // interpolated pixel made the filter switch on and off within one edge.
    float low = min(min(l.y, l.z), min(r.x, r.w));
    float high = max(max(l.y, l.z), max(r.x, r.w));
    float range = high - low;
    // A fixed display-space threshold misses most edges in dark float scenes.
    // Approximate the slope of a square-root transfer, with a floor near black.
    float threshold = (4.0 / 255.0) * sqrt(max(high, 0.001));
    [branch] if (range <= 0.25 * threshold) return color;
    float blend = smoothstep(0.25 * threshold, threshold, range);
    float4 v = float4(gather_green(corner + float2(1, -1)).wz,
                      gather_green(corner + float2(1, 1)).yx);
    float mean = (l.y + l.z + r.x + r.w) * 0.25;
    l -= mean;
    r -= mean;
    v -= mean;
    float scale = 10.14185 / max(dot(abs(l) + abs(r) + abs(v), float4(1,1,1,1)), 1e-6);
    scale *= scale;
    // SGSR edge direction from the diagonals of the central 2x2.
    float2 diagonal = float2(r.x - l.z, r.w - l.y);
    float2 tangent = float2(diagonal.x - diagonal.y, diagonal.x + diagonal.y);
    tangent *= rsqrt(dot(tangent, tangent) + threshold * threshold * 0.125);
    float3 kernel = float3(scale, tangent);
    float2 sum = tap(p + float2( 0, 1), v.x, kernel)
               + tap(p + float2(-1, 1), v.y, kernel)
               + tap(p + float2(-1,-2), v.z, kernel)
               + tap(p + float2( 0,-2), v.w, kernel)
               + tap(p + float2( 1,-1), l.x, kernel)
               + tap(p + float2( 0,-1), l.y, kernel)
               + tap(p,                 l.z, kernel)
               + tap(p + float2( 1, 0), l.w, kernel)
               + tap(p + float2(-1,-1), r.x, kernel)
               + tap(p + float2(-2,-1), r.y, kernel)
               + tap(p + float2(-2, 0), r.z, kernel)
               + tap(p + float2(-1, 0), r.w, kernel);
    if (sum.x <= 1e-6) return color;
    // Reduce overshoot at silhouettes. Bound the correction relative to
    // local brightness so a single bright texel cannot bleach a dark edge.
    float edge = saturate(range / max(high, 0.001));
    float sharpness = lerp(1.9, 1.0, edge * edge);
    float filtered = clamp(mean + sharpness * sum.y / sum.x, low, high);
    // The outer eight taps are already centered on the inner mean. Restore
    // mid-contrast texture without amplifying flat-field noise or silhouettes.
    float surround = (l.x + l.w + r.y + r.z + dot(v, float4(1,1,1,1))) * 0.125;
    float texture_mask = smoothstep(0.025, 0.10, edge) * (1.0 - smoothstep(0.36, 0.75, edge));
    // A range clamp on the original reconstruction already pins many detail
    // pixels to a local extremum. Allow a small, bounded extension on texture.
    float band = filtered - mean - 0.5 * surround;
    float bound = min(0.095 * range, 0.035 * color.g);
    filtered += enhance_detail * texture_mask * clamp(0.30 * band, -bound, bound);
    float limit = 0.40 * max(color.g, 0.001);
    float delta = blend * clamp(filtered - color.g, -limit, limit);
    return float4(max(color.rgb + delta, 0), color.a);
}
