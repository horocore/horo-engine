#include "Horo/WorldStreaming/WorldLayerIdentity.h"
#include "WorldStreamingTestUtils.h"

#include <array>

namespace Horo::WorldStreaming {
    namespace {
        using namespace TestSupport;
        using namespace WorldStreamingErrors;
        using enum WorldLayerStateAuthorityState;

        WorldLayerInstance Instance(std::uint64_t id, StreamingRuntimeOwnerToken world = WorldOwner()) {
            WorldLayerOwnershipDescriptor ownership{.layer = Layer(),
                                                    .revision = IdentityFrom<WorldLayerRevision>(1),
                                                    .placement = WorldLayerPlacement::Spatial,
                                                    .residency = WorldLayerResidencyPolicy::Streamed,
                                                    .audience = WorldLayerAudience::Runtime,
                                                    .owner = {.world = world, .kind = WorldLayerControlOwnerKind::WorldStreaming}};
            const auto state =
                CreateWorldLayerStateRecord(ownership, {.expectedWorld = world, .layerCapacity = 1, .authorityState = Active});
            REQUIRE(state.HasValue());
            return {IdentityFrom<WorldLayerInstanceId>(id), IdentityFrom<WorldAuthoringRevision>(8), state.Value(), state.Value().Fence()};
        }

        TEST_CASE("Save and replication share layer identity but resolve only fresh local authority", "[world_streaming][layer]") {
            const std::array source{Instance(3), Instance(8)};
            std::array<WorldLayerIdentity, 2> keys{};
            REQUIRE(ProjectWorldLayerIdentities(source, WorldOwner(), Active, keys).Value() == keys.size());
            CHECK(keys[0].instance != keys[1].instance);
            const auto remount = WorldOwner(7, 9);
            auto fresh = Instance(3, remount);
            const auto resolved = ResolveWorldLayerIdentity(keys.front(), fresh, remount, Active);
            REQUIRE(resolved.HasValue());
            CHECK(resolved.Value() == fresh.current.Fence());
            CHECK(resolved.Value() != source.front().expected);
            RequireError(ResolveWorldLayerIdentity(keys.front(), source.front(), remount, Active), LayerStateStale);
            RequireError(ResolveWorldLayerIdentity(keys.back(), fresh, remount, Active), LayerStateStale);
            fresh.content = IdentityFrom<WorldAuthoringRevision>(9);
            RequireError(ResolveWorldLayerIdentity(keys.front(), fresh, remount, Active), LayerStateStale);
            RequireError(ResolveWorldLayerIdentity({}, fresh, remount, Active), LayerStateInvalid);
        }

        TEST_CASE("An invalid later layer never publishes an identity prefix", "[world_streaming][layer]") {
            std::array rows{Instance(3), Instance(8)};
            std::array<WorldLayerIdentity, 2> keys{};
            const auto before = keys;
            auto &last = rows.back();
            SECTION("duplicate instance") {
                last.instance = rows.front().instance;
                RequireError(ProjectWorldLayerIdentities(rows, WorldOwner(), Active, keys), LayerStateInvalid);
            }
            SECTION("replaced publication") {
                last.current.revision = IdentityFrom<WorldLayerStateRevision>(2);
                RequireError(ProjectWorldLayerIdentities(rows, WorldOwner(), Active, keys), LayerStateStale);
            }
            SECTION("mixed content generations") {
                last.content = IdentityFrom<WorldAuthoringRevision>(9);
                RequireError(ProjectWorldLayerIdentities(rows, WorldOwner(), Active, keys), LayerStateInvalid);
            }
            SECTION("editor layer") {
                auto &ownership = last.current.ownership;
                ownership.audience = WorldLayerAudience::EditorOnly;
                ownership.owner = {WorldOwner(), WorldLayerControlOwnerKind::EditorDocument, IdentityFrom<WorldLayerControlOwnerId>(1),
                                   IdentityFrom<WorldLayerControlOwnerGeneration>(1)};
                RequireError(ProjectWorldLayerIdentities(rows, WorldOwner(), Active, keys), LayerStateUnsupported);
            }
            SECTION("capacity") {
                RequireError(ProjectWorldLayerIdentities(rows, WorldOwner(), Active, std::span{keys}.first(1)), LayerStateCapacityExceeded);
            }
            CHECK(keys == before);
        }

        TEST_CASE("Layer identity operations reject retiring mounts", "[world_streaming][layer]") {
            const std::array rows{Instance(3)};
            std::array<WorldLayerIdentity, 1> keys{};
            REQUIRE(ProjectWorldLayerIdentities(rows, WorldOwner(), Active, keys).HasValue());
            for (const auto gate : {Cancelling, Closed}) {
                RequireError(ProjectWorldLayerIdentities(rows, WorldOwner(), gate, keys), LayerStateLifecycleUnavailable);
                RequireError(ResolveWorldLayerIdentity(keys.front(), rows.front(), WorldOwner(), gate), LayerStateLifecycleUnavailable);
            }
        }
    }  // namespace
}  // namespace Horo::WorldStreaming
