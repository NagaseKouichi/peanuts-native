Texture2D<float4> source_image : register(t0);
Texture2D<float> super_luma : register(t1);
Texture2D<float> previous_luma : register(t2);
SamplerState linear_sampler : register(s0);
cbuffer Region : register(b0)
{
    float2 source_offset;
    float2 source_extent;
    float2 output_offset;
    float2 output_extent;
    float2 texture_extent;
    float flip_vertical;
};

float luma(float3 rgb) { return dot(rgb, float3(0.299, 0.587, 0.114)); }

// Extend the last column to the aligned copy pitch. Never sample the letterbox.
float pack_luma(float4 p : SV_Position) : SV_Target
{
    int2 pixel = min(int2(p.xy), int2(source_extent) - 1);
    // Spend more of the 8-bit transport range on dark scene colors.
    return sqrt(saturate(luma(source_image.Load(int3(int2(source_offset) + pixel, 0)).rgb)));
}

float4 compose(float4 p : SV_Position) : SV_Target
{
    float2 uv = (p.xy - output_offset) / output_extent;
    if (flip_vertical != 0) uv.y = 1 - uv.y;
    float2 src = clamp(uv * source_extent, 0.5, source_extent - 0.5);
    float4 color = source_image.SampleLevel(linear_sampler, (source_offset + src) / texture_extent, 0);
    uint w, h;
    super_luma.GetDimensions(w, h);
    float2 pos = clamp(uv * source_extent * 2, 0.5, source_extent * 2 - 0.5);
    float2 texel = 1.0 / float2(w, h);
    float predicted = super_luma.SampleLevel(linear_sampler, pos * texel, 0);
    float base = previous_luma.SampleLevel(linear_sampler, (2 * src) * texel, 0);
    // Preserve the current, full precision image. Only transfer a high-frequency
    // correction above the quantization noise floor. Reject it on disocclusion.
    float y = luma(color.rgb);
    float encoded = sqrt(saturate(y));
    float difference = predicted - base;
    float match = saturate(1.0 - abs(base - encoded) * 24.0);
    float detail = sign(difference) * max(abs(difference) - (1.5 / 255.0), 0.0);
    float change = clamp(detail * match, -0.06, 0.06);
    float gain = clamp(change * (2 * encoded + change) / max(y, 0.002), -0.25, 0.25);
    return float4(color.rgb * (1 + gain), color.a);
}
