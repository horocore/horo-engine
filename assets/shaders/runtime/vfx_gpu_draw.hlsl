// Canonical direct GPU-buffer billboard draw; simulation state never round-trips through CPU instances.
ByteAddressBuffer ParticleWords : register(t0, space0);

cbuffer ViewParameters : register(b1, space0) {
    row_major float4x4 ViewProjection;
    float4 CameraRightAndWidth;
    float4 CameraUpAndHeight;
    float4 OriginDelta;
    uint4 ParticleLayout;
};

struct VertexOutput {
    float4 position : SV_Position;
    [[vk::location(0)]] float4 color : COLOR0;
};

uint ParticleWord(uint stream, uint slot) {
    return ParticleWords.Load((stream * ParticleLayout.y + slot) * 4u);
}

// Direct draws admit at most 16 sorted slots. The network never mutates
// simulation storage. Slot order is stable ID order for the prepared seed.
uint SortedSlot(uint rank) {
    float depth[16];
    uint order[16];
    float3 forward = cross(CameraUpAndHeight.xyz, CameraRightAndWidth.xyz);
    [unroll] for (uint lane = 0; lane < 16; ++lane) {
        order[lane] = lane;
        depth[lane] = -3.402823466e+38f;
        if (lane < ParticleLayout.x) {
            if (ParticleWord(16u, lane) != 0u) {
                float3 center = float3(asfloat(ParticleWord(0u, lane)), asfloat(ParticleWord(1u, lane)), asfloat(ParticleWord(2u, lane)));
                depth[lane] = dot(center, forward);
            }
        }
    }
    [unroll] for (uint width = 2; width <= 16; width <<= 1) {
        [unroll] for (uint stride = width >> 1; stride > 0; stride >>= 1) {
            [unroll] for (uint a = 0; a < 16; ++a) {
                uint b = a ^ stride;
                if (b > a) {
                    bool before = depth[a] > depth[b] || (depth[a] == depth[b] && order[a] < order[b]);
                    if (before != ((a & width) == 0)) {
                        float tempDepth = depth[a];
                        depth[a] = depth[b];
                        depth[b] = tempDepth;
                        uint tempSlot = order[a];
                        order[a] = order[b];
                        order[b] = tempSlot;
                    }
                }
            }
        }
    }
    return order[rank];
}

VertexOutput BillboardVertex(uint vertex, uint slot) {
    VertexOutput output;
    bool active = false;
    if (slot < ParticleLayout.x)
        active = ParticleWord(16u, slot) != 0u;
    if (!active) {
        output.position = float4(2, 2, 2, 1);
        output.color = float4(0, 0, 0, 0);
        return output;
    }
    float3 center = float3(asfloat(ParticleWord(0u, slot)), asfloat(ParticleWord(1u, slot)), asfloat(ParticleWord(2u, slot)));
    float2 size = float2(asfloat(ParticleWord(6u, slot)), asfloat(ParticleWord(7u, slot)));
    float rotation = asfloat(ParticleWord(8u, slot));
    float sine = sin(rotation);
    float cosine = cos(rotation);
    const float2 corners[6] = {float2(-0.5f, -0.5f), float2(0.5f, -0.5f), float2(0.5f, 0.5f),
                               float2(-0.5f, -0.5f), float2(0.5f, 0.5f),  float2(-0.5f, 0.5f)};
    float2 corner = corners[vertex] * size;
    float2 rotated = float2(corner.x * cosine - corner.y * sine, corner.x * sine + corner.y * cosine);
    float3 world = center + OriginDelta.xyz + CameraRightAndWidth.xyz * rotated.x + CameraUpAndHeight.xyz * rotated.y;
    output.position = mul(float4(world, 1), ViewProjection);
    uint color = ParticleWord(12u, slot);
    output.color =
        float4(float((color >> 24u) & 255u), float((color >> 16u) & 255u), float((color >> 8u) & 255u), float(color & 255u)) / 255.0f;
    return output;
}

VertexOutput VfxGpuVSMain(uint vertex : SV_VertexID, uint slot : SV_InstanceID) {
    if (OriginDelta.w != 0 && slot < ParticleLayout.x && slot < 16)
        slot = SortedSlot(slot);
    return BillboardVertex(vertex, slot);
}

float4 VfxGpuPSMain(VertexOutput input) : SV_Target0 {
    return input.color;
}

// Consume the per-view permutation after the sort dispatch has completed.
StructuredBuffer<uint> OrderedSlots : register(t2, space0);

VertexOutput VfxGpuOrderedVSMain(uint vertex : SV_VertexID, uint rank : SV_InstanceID) {
    uint slot = 0xffffffffu;
    if (rank < ParticleLayout.x && ParticleLayout.x <= 2048u && ParticleLayout.x <= ParticleLayout.y)
        slot = OrderedSlots[rank];
    return BillboardVertex(vertex, slot);
}
