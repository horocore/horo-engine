#include "vfx_gpu_draw.hlsl"

// Consume the per-view permutation after the sort dispatch has completed.
StructuredBuffer<uint> OrderedSlots : register(t2, space0);

VertexOutput VfxGpuOrderedVSMain(uint vertex : SV_VertexID, uint rank : SV_InstanceID) {
    uint slot = 0xffffffffu;
    if (rank < ParticleLayout.x && ParticleLayout.x <= 2048u && ParticleLayout.x <= ParticleLayout.y)
        slot = OrderedSlots[rank];
    return BillboardVertex(vertex, slot);
}
