#include "GuardCover.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "Horo/Runtime/Scene/RuntimeSceneDefinition.h"

#if HORO_GUARD_COVER_NATIVE_PHYSICS
#include "Horo/AI/EnvironmentQueryPhysics.h"
#include "Horo/Physics/PhysicsWorld.h"
#endif

#include <array>
#include <iostream>
#include <optional>
#include <span>

namespace {
    using namespace Horo;
    using namespace Horo::AI;
    using namespace Horo::Gameplay;

    constexpr Runtime::SceneObjectId Guard{1};
    constexpr Runtime::SceneObjectId ExposedAnchor{2};
    constexpr Runtime::SceneObjectId ProtectedAnchor{3};

#if HORO_GUARD_COVER_NATIVE_PHYSICS
    /** @brief Measures the synthetic level's cover in its explicitly selected canonical Physics world. */
    std::optional<std::array<QueryTestSample, 2>> MeasureFixtureVisibility(const std::span<const TacticalCoverCandidate> points,
                                                                           const QueryStageId stage) {
        using namespace Physics;
        const auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical);
        PhysicsWorldSettingsDescriptor settings;
        settings.world.capacity = {64, 128, 16, 4096};
        settings.budgets.scratchBytes = 1024 * 1024;
        const auto captured = PhysicsWorldSettings::Capture(settings);
        if (runtime.HasError() || captured.HasError())
            return std::nullopt;
        const auto world = runtime.Value()->PrepareWorld(captured.Value());
        if (world.HasError() || world.Value()->Activate(PhysicsWorldId::Create(1).Value()).HasError())
            return std::nullopt;
        const auto channel = PhysicsQueryChannelId::Parse("12345678-1234-4234-8234-123456789abc").Value();
        const auto blocker =
            world.Value()->CreateQueryFixture({.shape = PhysicsBoxShape{{0.25F, 0.25F, 0.25F}},
                                               .pose = {.translation = {4, 0.25F, 5}, .rotation = Math::Quaternion::Identity()},
                                               .layer = CollisionLayerId::Parse("12345678-1234-4234-8234-123456789abc").Value(),
                                               .profile = CollisionProfileId::Parse("12345678-1234-4234-8234-123456789abd").Value(),
                                               .channel = channel,
                                               .response = PhysicsQueryFixtureResponse::Block});
        const auto capability = world.Value()->IssueQueryEventCapability();
        if (blocker.HasError() || capability.HasError() ||
            world.Value()
                ->AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 1, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                .HasError())
            return std::nullopt;
        const auto tick = world.Value()->PublishedTick();
        const QueryPhysicsPublication publication{capability.Value().Identity(), 1, tick.publicationRevision, tick.completedTick};
        std::array<QueryTestSample, 2> samples;
        for (std::size_t index = 0; index < samples.size(); ++index) {
            // These authored positions use the small synthetic world's zero origin.
            const auto position = points[index].point.position.Millimeters();
            const Math::Vec3 local{static_cast<float>(position[0]) / 1000.0F, static_cast<float>(position[1]) / 1000.0F,
                                   static_cast<float>(position[2]) / 1000.0F};
            const auto ray = Examples::BuildGuardCoverExposure(points[index].point, local, {0.25F, 0.75F, 8.0F});
            if (ray.HasError())
                return std::nullopt;
            QueryPhysicsProbe probe;
            const auto queued =
                probe.StartExposure(capability.Value(), publication, stage, std::span{&ray.Value(), 1}, {.channel = channel});
            if (queued.HasError() || !queued.Value() || world.Value()->ProcessQueryBatch().HasError())
                return std::nullopt;
            const auto exposure = probe.Poll(publication);
            if (exposure.HasError() || !exposure.Value())
                return std::nullopt;
            samples[index] = *exposure.Value();
        }
        return samples;
    }
#endif

    /** @brief Creates a standalone deterministic fixture with a guard and two authored cover anchors. */
    Result<std::unique_ptr<Runtime::RuntimeScene>> CreateScene() {
        Runtime::SceneDefinitionBuilder builder{Runtime::SceneDefinitionId{1}, Runtime::SceneDefinitionRevision{1}};
        builder.Add({Guard});
        builder.Add({ExposedAnchor});
        builder.Add({ProtectedAnchor});
        const auto scene = std::move(builder).Build();
        if (scene.HasError())
            return Result<std::unique_ptr<Runtime::RuntimeScene>>::Failure(scene.ErrorValue());
        return Runtime::RuntimeScene::Create(scene.Value(), Runtime::SceneRuntimeId{1});
    }

    /** @brief Runs cover selection with detached fixture reachability and releases the exact receipt. */
    bool Run(const Runtime::RuntimeSceneView &scene) {
        const auto guard = scene.Find(Guard);
        const auto exposed = scene.Find(ExposedAnchor);
        const auto protectedAnchor = scene.Find(ProtectedAnchor);
        if (!guard || !exposed || !protectedAnchor)
            return false;
        const std::array points{TacticalCoverPoint{TacticalCoverId::Create(1).Value(),
                                                   *exposed,
                                                   Math::WorldCoordinate64::FromMillimeters(2'000, 0, 0),
                                                   {0, 0, 1},
                                                   TacticalCoverStance::Crouched},
                                TacticalCoverPoint{TacticalCoverId::Create(2).Value(),
                                                   *protectedAnchor,
                                                   Math::WorldCoordinate64::FromMillimeters(4'000, 0, 0),
                                                   {0, 0, 1},
                                                   TacticalCoverStance::Crouched}};
        TacticalCoverRegistry cover;
        if (cover.Publish(scene, 1, points).HasError())
            return false;
        const auto captured = cover.Capture(scene, points.size());
        if (captured.HasError() || captured.Value().size() != points.size())
            return false;
        const auto route = QueryStageId::Create(1).Value();
        const auto sight = QueryStageId::Create(2).Value();
        const auto contention = QueryStageId::Create(3).Value();
#if HORO_GUARD_COVER_NATIVE_PHYSICS
        const auto exposure = MeasureFixtureVisibility(captured.Value(), sight);
        if (!exposure)
            return false;
        const auto &visibility = *exposure;
#else
        const std::array visibility{QueryTestSample{.stage = sight, .filter = true}, QueryTestSample{.stage = sight, .filter = false}};
#endif
        const std::array observations{Examples::GuardCoverObservation{captured.Value()[0].handle,
                                                                      {.stage = route, .filter = true, .metric = 2.0},
                                                                      visibility[0]},
                                      Examples::GuardCoverObservation{captured.Value()[1].handle,
                                                                      {.stage = route, .filter = true, .metric = 4.0},
                                                                      visibility[1]}};
        const auto selected = Examples::TrySelectGuardCover(cover, scene, *guard, observations, contention);
        if (selected.HasError() || !selected.Value() || selected.Value()->destination != points[1].position)
            return false;
        const auto position = selected.Value()->destination.Millimeters();
        std::cout << "Reserved cover " << selected.Value()->reservation.cover.id.Value() << " at " << position[0] << ", " << position[1]
                  << ", " << position[2] << " mm\n";
        return cover.Release(selected.Value()->reservation);
    }
}  // namespace

int main() {
    const auto scene = CreateScene();
    if (scene.HasError() || !Run(scene.Value()->View())) {
        std::cerr << "The guard cover fixture could not select and release its protected point.\n";
        return 1;
    }
    return 0;
}
