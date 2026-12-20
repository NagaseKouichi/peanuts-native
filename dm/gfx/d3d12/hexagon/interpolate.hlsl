// The input is the final SDR display image including bars and HUD.
Texture2D<float4> previous : register(t3);
SamplerState edge : register(s2);
#ifdef PACK_LUMA
RWTexture2D<float> luma : register(u4);
[numthreads(8,8,1)]
void pack(uint3 id : SV_DispatchThreadID) {
    float2 uv=(id.xy+.5)/float2(256,144);
    float2 d=.25/float2(256,144);
    float3 rgb=previous.SampleLevel(edge,uv-d,0).rgb + previous.SampleLevel(edge,uv+d,0).rgb
             + previous.SampleLevel(edge,uv+float2(d.x,-d.y),0).rgb
             + previous.SampleLevel(edge,uv+float2(-d.x,d.y),0).rgb;
    luma[id.xy]=dot(rgb,float3(.2126,.7152,.0722))*.25;
}
#else
Texture2D<float4> current : register(t4);
Texture2D<float4> vectors : register(t5);
RWTexture2D<float4> outputImage : register(u6);
cbuffer Parameters : register(b0) {
    uint2 extent;
    uint2 pad;
    float4 settings;
};
[numthreads(8,8,1)]
void interpolate(uint3 id : SV_DispatchThreadID) {
    uint2 base=id.xy*2;
    if (any(base>=extent)) return;
    float t=settings.w;
    // The 64 x 18 field varies slowly over a 2 x 2 output quad.
    float4 motion=vectors.SampleLevel(edge,(base+1.)*settings.xy,0)*255.-128.;
    // A forward/backward disagreement typically indicates a disocclusion.
    float2 diff=motion.xy+motion.zw;
    float trust=saturate(1.-dot(diff,diff)*.0625);
    float2 v=(motion.xy-motion.zw)*(.5*trust)/float2(256,144);
    [unroll] for (uint i=0;i<4;i++) {
        uint2 p=base+uint2(i&1,i>>1);
        if (any(p>=extent)) continue;
        float2 uv=(p+.5)*settings.xy;
        float3 a=previous.SampleLevel(edge,uv-t*v,0).rgb;
        float3 b=current.SampleLevel(edge,uv+(1.-t)*v,0).rgb;
        float3 delta=abs(a-b);
        float reject=saturate((max(delta.r,max(delta.g,delta.b))-.12)*4.);
        outputImage[p]=float4(lerp(a,b,lerp(t,step(.5,t),reject)),1.);
    }
}
#endif
