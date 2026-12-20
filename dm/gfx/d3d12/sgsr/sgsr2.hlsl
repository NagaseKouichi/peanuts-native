// Copyright (c) 2024, Qualcomm Innovation Center, Inc. All rights reserved.
// SPDX-License-Identifier: BSD-3-Clause. See LICENSE in this directory.
// D3D12 adaptation of SnapdragonGameStudios/snapdragon-gsr d926f074,
// sgsr/v2/include/glsl_2_pass_cs. Use signed half-float YCoCg to preserve
// dark gradients. Motion is a current-to-previous UV offset, with Y down.
SamplerState bilinear : register(s1001);
#ifdef SGSR_CONVERT
Texture2D<float4> scene : register(t0);
Texture2D<float> depth : register(t1);
RWTexture2D<float4> metadata : register(u2);
RWTexture2D<float4> converted : register(u3);
cbuffer Params : register(b4)
#else
Texture2D<float4> history : register(t0);
Texture2D<float4> metadata : register(t1);
Texture2D<float4> converted : register(t2);
RWTexture2D<float4> output_image : register(u3);
RWTexture2D<float4> next_history : register(u4);
cbuffer Params : register(b5)
#endif
{
    row_major float4x4 reprojection;
    uint2 render_size;
    uint2 display_size;
    float2 jitter;
    float2 depth_ndc;
    float separation;
    uint reset;
};

#ifdef SGSR_CONVERT
float nearest(float4 d) { return min(min(d.x, d.y), min(d.z, d.w)); }

[numthreads(8,8,1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    if (any(pixel >= render_size)) return;
    float2 step_uv = rcp(float2(render_size));
    float2 corner = pixel * step_uv;
    float4 tl = depth.GatherRed(bilinear, corner);
    float4 tr = depth.GatherRed(bilinear, corner + float2(2,0) * step_uv);
    float4 bl = depth.GatherRed(bilinear, corner + float2(0,2) * step_uv);
    float4 br = depth.GatherRed(bilinear, corner + 2 * step_uv);
    float z = min(min(tl.y, tr.x), min(bl.z, br.w));
    float4 near4 = float4(nearest(tl), nearest(tr), nearest(bl), nearest(br));
    float clip_weight = z >= 0.99999 ? 0 :
        1 - dot(saturate(separation * (1-z) / (abs(z - near4) + 1.19e-7)), 0.25.xxxx);
    float closest = min(min(z, near4.x), min(bl.w, tr.w));
    float2 uv = (pixel + 0.5 - jitter) * step_uv;
    float2 ndc = uv * float2(2,-2) + float2(-1,1);
    float4 prior = mul(reprojection, float4(ndc, closest * depth_ndc.x + depth_ndc.y, 1));
    float2 motion = prior.w > 1e-6 ? (prior.xy / prior.w - ndc) * float2(0.5,-0.5) : 2.0.xx;
    float3 rgb = max(scene.Load(int3(pixel,0)).rgb, 0);
    float peak = max(max(rgb.r, rgb.g), rgb.b) + 1;
    rgb /= peak;
    float y = dot(rgb, float3(0.25, 0.5, 0.25));
    converted[pixel] = float4(y, 0.5 * (rgb.r - rgb.b), rgb.g - y, 0);
    metadata[pixel] = float4(clamp(motion,-2,2), clip_weight, peak);
}
#else
[numthreads(8,8,1)]
void main(uint2 pixel : SV_DispatchThreadID)
{
    if (any(pixel >= display_size)) return;
    float2 uv = (pixel + 0.5) / display_size;
    float2 pos = uv * render_size + jitter;
    int2 center = clamp(int2(floor(pos)), 0, int2(render_size)-1);
    float4 md = metadata.SampleLevel(bilinear, pos / render_size, 0);
    float2 prev_uv = uv + md.xy;
    bool discard_history = reset || any(prev_uv < 0) || any(prev_uv > 1);
    float3 old = 0;
    [branch] if (!discard_history) old = history.SampleLevel(bilinear, prev_uv, 0).rgb;
    float speed = length(2 * md.xy * display_size);
    float2 ratio = float2(display_size) / render_size;
    // FastLanczos has its first zero at base=0.25. At the four-way
    // midpoint the nearest samples have base=bias^2/8, so a scale of
    // sqrt(2) or more can leave no positive tap. Keep a positive core.
    float2 phase = abs(center + 0.5 - pos);
    float core = lerp(1.30, 1.16, saturate(4 * phase.x * phase.y));
    float bias = discard_history ? 1 : lerp(min(core, min(ratio.x,ratio.y)), 1.06,
                                             saturate(0.25 * md.z + speed * 0.05));
    float curve = -2 - saturate(speed * 0.02);
    float3 low = 2, high = -2, mean = 0, moment = 0;
    float4 reconstruction = 0;
    // The center weight cancels during normalization. Factor the Gaussian
    // into its two axes, with the two opposite weights sharing a product.
    float2 delta = center + 0.5 - pos;
    float2 positive = exp((1 + 2 * delta) * curve);
    float2 negative = exp(2 * curve) / positive;
    float3 wx = float3(negative.x, 1, positive.x);
    float3 wy = float3(negative.y, 1, positive.y);
    float total = (1 + negative.x + positive.x) * (1 + negative.y + positive.y);
    [unroll] for (int j = -1; j <= 1; ++j) {
        [unroll] for (int i = -1; i <= 1; ++i) {
            int2 q = center + int2(i,j);
            float3 c = converted.Load(int3(clamp(q,0,int2(render_size)-1),0)).xyz;
            float2 dist = delta + float2(i,j);
            float d = dot(dist,dist);
            float x = saturate(d * 0.25 * bias * bias) - 1;
            float lanczos = (0.75 * x + x*x) * x*x;
            reconstruction += float4(c,1) * lanczos;
            float weight = wx[i+1] * wy[j+1];
            mean += c * weight;
            moment += c*c * weight;
            low = min(low,c);
            high = max(high,c);
        }
    }
    mean /= total;
    float3 sigma = sqrt(abs(moment / total - mean*mean));
    float3 current = reconstruction.w > 1e-5 ? reconstruction.rgb / reconstruction.w : mean;
    // A fixed expansion in compressed YCoCg can exceed the entire
    // signal in dark scenes. Enforce the sampled range before blending.
    current = clamp(current, low, high);
    float contribution = max(reconstruction.w / 3, 1e-4);
    float scale = ratio.x * ratio.y;
    float motion = saturate(speed * 0.05);
    float box = lerp(min(20,scale*scale*scale),1,max(md.z,motion));
    float3 clipped = clamp(old, max(low,mean - box*sigma), min(high,mean + box*sigma));
    // Reduce history persistence on disocclusion or local motion that
    // camera reprojection cannot explain. Preserve stable subpixel edges.
    float mismatch = smoothstep(1.0, 2.5, abs(old.x - mean.x) / (sigma.x + 0.002));
    float keep = (1 - md.z) * lerp(1.0, 0.12, mismatch);
    keep = min(keep, lerp(8.0, 0.65, saturate(speed * 0.2)) * contribution);
    // No independent mesh velocities in camera mode. Reject outliers
    // even with a stationary camera.
    if (any(clipped != old)) keep = min(keep,0.1);
    float3 result = lerp(clipped, current, discard_history ? 1 : contribution / (keep + contribution));
    next_history[pixel] = float4(result,0);
    float rb = result.x - result.z;
    float3 rgb = saturate(float3(rb + result.y, result.x + result.z, rb - result.y));
    float peak = max(max(rgb.x,rgb.y),rgb.z);
    output_image[pixel] = float4(rgb * (md.w > 4000 ? md.w : rcp(1.0 + 600.0/65504.0 - peak)),1);
}
#endif
