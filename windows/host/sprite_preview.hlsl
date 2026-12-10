Texture2D<float4> sprite : register(t0);
SamplerState pointSampler : register(s0);

struct Vertex
{
    float4 pos : SV_Position;
    float2 uv : TEXCOORD0;
};

Vertex vertex_main(uint id : SV_VertexID)
{
    Vertex output;
    uint corner = id % 4;
    float2 uv = float2(corner % 2, corner / 2);
    float x = id < 4 ? -0.88 : 0.10;
    output.pos = float4(x + 0.78 * uv.x, 0.66 - 1.32 * uv.y, 0, 1);
    output.uv = uv;
    return output;
}

float4 fragment_main(Vertex input) : SV_Target
{
#ifdef SPIRV_TEST
    float4 color = sprite.Load(int3(min(uint2(4 * input.uv), 3), 0));
#else
    float4 color = sprite.Sample(pointSampler, input.uv);
#endif
    return float4(color.rg, 0, 0.5);
}
