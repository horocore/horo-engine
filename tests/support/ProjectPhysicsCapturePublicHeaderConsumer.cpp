#include "Horo/Application/ProjectPhysicsCapture.h"
#include "Horo/Foundation/Sha256.h"
#include "Horo/Physics/PhysicsErrors.h"

#include <cstdint>
#include <memory>
#include <utility>

#if __has_include("Horo/Application/PrefabSceneCookHost.h") ||                                                                             \
                  __has_include("Horo/Editor/EditorServiceRegistry.h") ||                                                                  \
                                __has_include("Horo/Physics/PhysicsWorld.h") ||                                                            \
                                              __has_include("Horo/Scene/SceneRuntimeConversion.h") ||                                      \
                                                            __has_include("Horo/Runtime/Save/SaveIdentity.h")
#error "Project Physics capture must expose only portable capture contracts."
#endif

namespace {
    using namespace Horo;

    /** @brief Validates the complete evidence value through the portable public API. */
    bool CheckAcceptedCapture(const Assets::AssetId id, const Physics::PhysicsMaterialAsset &material) {
        const auto layer = Physics::CollisionLayerId::FromBytes({1});
        const auto profile = Physics::CollisionProfileId::FromBytes({2});
        const auto channel = Physics::PhysicsQueryChannelId::FromBytes({3});
        const Physics::ProjectCollisionSchema
            authored{.defaultProfile = profile,
                     .layers = {{layer}},
                     .pairs = {{layer, layer, Physics::SimulationPairResponse::Overlap}},
                     .queryChannels = {{channel}},
                     .profiles = {{profile, layer, true, true, true, {{channel, Physics::CollisionQueryResponse::Overlap}}}}};
        auto schema = Physics::NormalizedCollisionSchema::Create(authored);
        const auto payload = Physics::EncodePhysicsMaterialAsset(material);
        const auto type = Assets::AssetTypeId::Parse(Physics::PhysicsMaterialAssetTypeName);
        if (schema.HasError() || payload.HasError() || type.HasError())
            return false;

        const auto *bytes = reinterpret_cast<const std::uint8_t *>(payload.Value().data());
        const auto digest = ComputeSha256(payload.Value());
        const Assets::AssetCookArtifact artifact{.id = id,
                                                 .type = type.Value(),
                                                 .sourceDigest = digest,
                                                 .payloadDigest = digest,
                                                 .payload = {bytes, bytes + payload.Value().size()}};
        const Physics::PhysicsWorldSimulationBinding simulation{std::make_shared<const Physics::NormalizedCollisionSchema>(
                                                                    std::move(schema).Value()),
                                                                7};
        const SceneSource::TriggerVolumeConversionContext
            expected{.binding = {simulation.schema->SemanticFingerprint(), profile, {id, type.Value()}, material.SourceRevision(), digest},
                     .collisionFilterGeneration = simulation.generation,
                     .materialSourceDigest = digest};
        const auto bound = Application::CaptureProjectTriggerVolumeBinding(simulation, profile, material, artifact);
        return bound.HasValue() && bound.Value() == expected;
    }
}  // namespace

int main() {
    using namespace Horo;
    const auto id = Assets::AssetId::Parse("12345678-1234-4234-8234-123456789abc");
    if (id.HasError())
        return 1;
    const auto material =
        Physics::PhysicsMaterialAsset::Create({.id = Physics::PhysicsMaterialAssetId::FromAssetId(id.Value()), .sourceRevision = 1});
    if (material.HasError())
        return 1;
    const auto captured = Application::CaptureProjectTriggerVolumeBinding({}, {}, material.Value(), {});
    if (!captured.HasError() || captured.ErrorValue().code.Value() != Physics::PhysicsErrors::DescriptorInvalid.code.Value())
        return 2;
    return CheckAcceptedCapture(id.Value(), material.Value()) ? 0 : 3;
}
