Texture2D<float4> source_image : register(t0);
SamplerState source_sampler : register(s0);

cbuffer SourceRegion : register(b0)
{
    float2 source_offset;
    float2 source_extent;
};

struct Vertex
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

Vertex vertex_main(uint id : SV_VertexID)
{
    float2 corner = float2((id << 1) & 2, id & 2);
    Vertex v;
    v.position = float4(corner.x * 2 - 1, 1 - corner.y * 2, 0, 1);
    v.uv = source_offset + corner * source_extent;
    return v;
}

float4 fragment_main(Vertex v) : SV_Target0
{
    return source_image.SampleLevel(source_sampler, v.uv, 0);
}
