// Reproject opaque surfaces using the current depth and two unjittered
// cameras. Independent object motion requires a separate velocity source.
Texture2D<float> scene_depth : register(t0);
RWTexture2D<float2> camera_motion : register(u1);
RWTexture2D<float> inverted_depth : register(u2);

cbuffer Camera : register(b3)
{
    row_major float4x4 current_to_previous;
    float2 render_size;
    float2 pixel_jitter;
    float2 depth_to_ndc;
    float2 depth_to_reversed;
};

[numthreads(8, 8, 1)]
void main(uint3 thread : SV_DispatchThreadID)
{
    uint2 pixel = thread.xy;
    if (any(pixel >= uint2(render_size))) return;
    float z = scene_depth.Load(int3(pixel, 0));
    inverted_depth[pixel] = saturate(z * depth_to_reversed.x + depth_to_reversed.y);
    float2 uv = (float2(pixel) + 0.5 - pixel_jitter) / render_size;
    float2 ndc = uv * float2(2, -2) + float2(-1, 1);
    float4 previous = mul(current_to_previous, float4(ndc, z * depth_to_ndc.x + depth_to_ndc.y, 1));
    float2 velocity = 0;
    if (previous.w > 0.000001)
        velocity = (previous.xy / previous.w - ndc) * float2(0.5, -0.5);
    camera_motion[pixel] = velocity;
}
