float4 vertex_main(uint id : SV_VertexID) : SV_Position
{
    const float2 positions[] = {
        float2(-0.65, -0.65), float2(0, 0.65), float2(0.65, -0.65)
    };
    return float4(positions[id], 0, 1);
}

float4 vertex_color(uint id : SV_VertexID, float4 color : TEXCOORD0) : SV_Position
{
    // Only the exact per-vertex byte pattern keeps this triangle visible.
    float4 expected = float4(50 + id, 80, 123, 255);
    bool normalized = all(round(color * 255) == expected);
    bool signedBytes = all(color == float4(50 + id, -128, 127, -1));
    bool unsignedBytes = all(color == float4(50 + id, 128, 127, 254));
    return normalized || signedBytes || unsignedBytes ? vertex_main(id) : float4(4, 4, 0, 1);
}

float4 fragment_main() : SV_Target
{
    return float4(1, 0, 0, 1);
}

Texture2DArray<float4> previous : register(t0);
Texture2DArray<float4> dimensions : register(t1);

float4 feedback_vertex(uint id : SV_VertexID) : SV_Position
{
    uint width, height, layers;
    dimensions.GetDimensions(width, height, layers);
    return width == 16 && height == 16 ? vertex_main(id) : float4(4, 4, 0, 1);
}

float4 feedback_main(float4 position : SV_Position) : SV_Target
{
    return previous.Load(int4(int2(position.xy), 0, 0)).brga;
}
