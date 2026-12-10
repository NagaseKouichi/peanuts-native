RWByteAddressBuffer data : register(u0);

[numthreads(1, 1, 1)]
void main(uint3 thread : SV_DispatchThreadID)
{
    uint offset = 4 * thread.x;
    data.Store(offset, data.Load(offset) + 3);
}
