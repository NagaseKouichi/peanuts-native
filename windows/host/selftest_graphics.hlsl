float4 vertex_main(uint id : SV_VertexID) : SV_Position
{
    const float2 positions[] = {
        float2(-0.65, -0.65), float2(0, 0.65), float2(0.65, -0.65)
    };
    return float4(positions[id], 0, 1);
}

float4 fragment_main() : SV_Target
{
    return float4(1, 0, 0, 1);
}
