#include "vfx_gpu_draw.hlsl"

RWStructuredBuffer<uint> Output : register(u2, space0);
[numthreads(16, 1, 1)]
void Check(uint3 id : SV_DispatchThreadID) {
    if (id.x < ParticleLayout.x) {
        VertexOutput value = VfxGpuVSMain(0, id.x);
        Output[id.x] = uint(round(value.color.r * 255));
    }
}
