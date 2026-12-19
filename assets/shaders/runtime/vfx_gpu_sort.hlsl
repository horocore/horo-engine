// Stable view-local order for one prepared particle source, at most 2,048 slots.
// Dispatch one group. Bind the same immutable SoA and view block as the direct draw.
ByteAddressBuffer ParticleWords : register(t0, space0);
cbuffer ViewParameters : register(b1, space0) {
    row_major float4x4 ViewProjection;
    float4 CameraRightAndWidth;
    float4 CameraUpAndHeight;
    float4 OriginDelta;
    uint4 ParticleLayout;
};
RWStructuredBuffer<uint> OrderedSlots : register(u2, space0);

static const uint Capacity = 2048;
static const uint Threads = 128;
static const uint Inactive = 0xffffffffu;
groupshared uint2 Keys[Capacity];

uint ParticleWord(uint stream, uint slot) {
    return ParticleWords.Load((stream * ParticleLayout.y + slot) * 4u);
}

uint2 ViewKey(uint slot, float3 forward) {
    if (slot >= ParticleLayout.x)
        return uint2(Inactive, Inactive);
    if (ParticleWord(16u, slot) == 0u)
        return uint2(Inactive, Inactive);
    float3 center = asfloat(uint3(ParticleWord(0u, slot), ParticleWord(1u, slot), ParticleWord(2u, slot)));
    float depth = dot(center, forward);
    // Map finite float32 depths to ascending unsigned keys, farthest first.
    // Equal depths (including signed zero) use the stable prepared slot.
    uint bits = depth == 0.0f ? 0u : asuint(depth);
    return uint2((bits & 0x80000000u) != 0u ? bits : bits ^ 0x7fffffffu, slot);
}

void ComparePair(uint index, uint width, uint stride) {
    uint a = (index / stride) * (stride * 2u) + index % stride;
    uint b = a + stride;
    uint2 left = Keys[a];
    uint2 right = Keys[b];
    bool after = left.x > right.x || (left.x == right.x && left.y > right.y);
    if (after == ((a & width) == 0u)) {
        Keys[a] = right;
        Keys[b] = left;
    }
}

[numthreads(128, 1, 1)]
void VfxGpuSortMain(uint lane : SV_GroupIndex) {
    if (ParticleLayout.x > Capacity || ParticleLayout.x > ParticleLayout.y)
        return;
    uint padded = 1u;
    while (padded < ParticleLayout.x)
        padded *= 2u;
    float3 forward = cross(CameraUpAndHeight.xyz, CameraRightAndWidth.xyz);
    for (uint slot = lane; slot < padded; slot += Threads)
        Keys[slot] = ViewKey(slot, forward);
    GroupMemoryBarrierWithGroupSync();
    for (uint width = 2u; width <= padded; width *= 2u) {
        for (uint stride = width / 2u; stride != 0u; stride /= 2u) {
            for (uint pair = lane; pair < padded / 2u; pair += Threads)
                ComparePair(pair, width, stride);
            GroupMemoryBarrierWithGroupSync();
        }
    }
    for (uint rank = lane; rank < ParticleLayout.x; rank += Threads)
        OrderedSlots[rank] = Keys[rank].y;
}
