#include "vfx_gpu_ordered_draw.hlsl"

RWStructuredBuffer<uint> Output : register(u3, space0);
[numthreads(128, 1, 1)]
void Check(uint3 id : SV_DispatchThreadID) {
    if (id.x < ParticleLayout.x) {
        VertexOutput value = VfxGpuOrderedVSMain(0, id.x);
        uint2 bytes = uint2(round(value.color.rg * 255));
        Output[id.x] = bytes.x * 256u + bytes.y;
    }
}
