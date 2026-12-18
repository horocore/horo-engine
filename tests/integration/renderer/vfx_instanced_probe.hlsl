#define HORO_VFX_PLANAR_ATLAS 1
#include "vfx_instanced.hlsl"

RWStructuredBuffer<float4> Output : register(u2, space0);
[numthreads(8, 1, 1)]
void Check(uint3 id : SV_DispatchThreadID) {
    VertexInput v = (VertexInput)0;
    v.position = float3(0.5, 0.5, 0);
    v.uv = float2(0.5, 0.5);
    VertexOutput value = VSMain(v, id.x);
    Output[3 * id.x] = float4(value.uv, 0, 0);
    Output[3 * id.x + 1] = value.position;
    Output[3 * id.x + 2] = value.color;
}
