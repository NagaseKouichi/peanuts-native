// FidelityFX FSR 1 presentation shaders. AMD's implementation and MIT
// license are in dm/third_party/fidelityfx-fsr1.
Texture2D<float4> source_image : register(t0);
SamplerState source_sampler : register(s0);

cbuffer FsrRegion : register(b0)
{
    float2 source_offset;
    float2 source_extent;
    float2 output_offset;
    float2 output_extent;
    float2 texture_extent;
    float flip_vertical;
    float detail_mode;
};

#define A_GPU 1
#define A_HLSL 1
#include "../../third_party/fidelityfx-fsr1/ffx_a.h"

float4 gather_crop(float2 uv, uint channel)
{
    const int2 low = int2(source_offset);
    const int2 high = low + int2(source_extent) - 1;
    const int2 top_left = int2(floor(uv * texture_extent - 0.5));
    return float4(
        source_image.Load(int3(clamp(top_left + int2(0, 1), low, high), 0))[channel],
        source_image.Load(int3(clamp(top_left + 1, low, high), 0))[channel],
        source_image.Load(int3(clamp(top_left + int2(1, 0), low, high), 0))[channel],
        source_image.Load(int3(clamp(top_left, low, high), 0))[channel]);
}

#ifdef FSR_FULL_IMAGE
AF4 FsrEasuRF(AF2 p) { return source_image.GatherRed(source_sampler, p); }
AF4 FsrEasuGF(AF2 p) { return source_image.GatherGreen(source_sampler, p); }
AF4 FsrEasuBF(AF2 p) { return source_image.GatherBlue(source_sampler, p); }
#else
AF4 FsrEasuRF(AF2 p) {
    return all(source_offset == 0) && all(source_extent == texture_extent)
        ? source_image.GatherRed(source_sampler, p) : gather_crop(p, 0);
}
AF4 FsrEasuGF(AF2 p) {
    return all(source_offset == 0) && all(source_extent == texture_extent)
        ? source_image.GatherGreen(source_sampler, p) : gather_crop(p, 1);
}
AF4 FsrEasuBF(AF2 p) {
    return all(source_offset == 0) && all(source_extent == texture_extent)
        ? source_image.GatherBlue(source_sampler, p) : gather_crop(p, 2);
}

#endif

AF4 FsrRcasLoadF(ASU2 p) {
    return source_image.Load(int3(clamp(p, 0, int2(source_extent) - 1), 0));
}
void FsrRcasInputF(inout AF1 r, inout AF1 g, inout AF1 b) {}

#define FSR_EASU_F 1
#define FSR_RCAS_F 1
#include "../../third_party/fidelityfx-fsr1/ffx_fsr1.h"

float4 easu(float4 position : SV_Position) : SV_Target
{
    uint4 con0, con1, con2, con3;
    FsrEasuConOffset(con0, con1, con2, con3, source_extent.x, source_extent.y,
                     texture_extent.x, texture_extent.y, output_extent.x, output_extent.y,
                     source_offset.x, source_offset.y);
    uint2 pixel = uint2(position.xy - output_offset);
    if (flip_vertical != 0) pixel.y = uint(output_extent.y) - 1 - pixel.y;
    float3 color;
    FsrEasuF(color, pixel, con0, con1, con2, con3);
    return float4(color, 1);
}

float4 rcas(float4 position : SV_Position) : SV_Target
{
    // SGSR 2 resolves into a full-size linear HDR surface. Sharpen only
    // the final copy, never the history. Bound each channel by the local
    // signal so bright emissive edges cannot add an outline in the dark.
    [branch] if (detail_mode == 2) {
        int2 p = int2(position.xy - output_offset);
        int2 last = int2(source_extent) - 1;
        float3 c = source_image.Load(int3(p,0)).rgb;
        float3 l = source_image.Load(int3(max(p-int2(1,0),0),0)).rgb;
        float3 r = source_image.Load(int3(min(p+int2(1,0),last),0)).rgb;
        float3 t = source_image.Load(int3(max(p-int2(0,1),0),0)).rgb;
        float3 b = source_image.Load(int3(min(p+int2(0,1),last),0)).rgb;
        float3 near_min = min(min(l,r),min(t,b));
        float3 near_max = max(max(l,r),max(t,b));
        float3 lo = min(c,near_min);
        float3 hi = max(c,near_max);
        float3 span = hi - lo;
        float3 contrast = span / max(hi,0.002);
        float3 strength = 1.15 - 0.85 * smoothstep(0.40,0.95,contrast);
        float3 limit = min(0.30 * span, 0.14 * c);
        // Do not accentuate isolated extrema that disagree with every neighbor.
        float3 support = saturate((near_max - near_min) * 1.5 / max(span,0.0001));
        float3 correction = (c - 0.25 * (l+r+t+b)) * strength * support;
        return float4(c + clamp(correction,-limit,limit), 1);
    }
    uint4 constants;
    FsrRcasCon(constants, 1.0);
    float3 color;
    FsrRcasF(color.r, color.g, color.b, uint2(position.xy - output_offset), constants);
    return float4(color, 1);
}
