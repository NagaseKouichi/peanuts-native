RWByteAddressBuffer data : register(u0);
RWByteAddressBuffer watched : register(u1);

[numthreads(1, 1, 1)]
void read_storage()
{
    uint bytes;
    watched.GetDimensions(bytes);
    data.Store(0, watched.Load(0));
    data.Store(4, watched.Load(bytes - 4));
}

[numthreads(1, 1, 1)]
void main(uint3 thread : SV_DispatchThreadID)
{
    uint offset = 4 * thread.x;
    data.Store(offset, data.Load(offset) + 3);
}

cbuffer Input : register(b0)
{
    uint4 source[32];
};

cbuffer Neighbor : register(b1)
{
    uint4 witness;
};

Texture2DArray<float4> image : register(t0);

[numthreads(1, 1, 1)]
void bounded_constants(uint3 thread : SV_DispatchThreadID)
{
    int red = (int)round(image.Load(int4(0, 0, 0, 0)).r * 255.);
    data.Store(4 * thread.x, source[16 * thread.x].x + witness.x + asuint(red));
}

RWTexture2D<float4> output_image : register(u4);

[numthreads(1, 1, 1)]
void write_image()
{
    output_image[uint2(1, 0)] = float4(0, 1, 0, 1);
}
