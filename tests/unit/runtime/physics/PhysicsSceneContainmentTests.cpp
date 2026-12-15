#include "PhysicsSceneActivationTestSupport.h"
#include "PhysicsSceneWorldTestAccess.h"
#include "PhysicsWorldInternal.h"

#include <limits>
#include <thread>

namespace Horo::Physics {
#if HORO_TEST_PHYSICS_NATIVE
    namespace {
        TEST_CASE("Scene shutdown preserves the aggregate until Physics can retire", "[physics][scene][shutdown]") {
            auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
            AssetSceneFixture assets;
            const auto definition = PhysicsDefinition(assets.material, assets.materialType);
            const auto view = assets.Prepare(definition);
            PhysicsSceneActivationAuthority authority;
            PhysicsSceneActivationParticipant participant{*runtime, authority, Settings()};
            auto prepared = participant.Prepare(definition, view).Value();
            auto *candidate = dynamic_cast<PhysicsSceneActivationCandidate *>(prepared.get());
            REQUIRE(candidate != nullptr);
            auto &world = PhysicsSceneContainmentTestAccess::World(*candidate);
            const auto body = candidate->FindBody({1}, {100}).value();
            const auto shape = candidate->FindShape({1}, {200}).value();
            const auto joint = candidate->FindConstraint({1}, {500}).value();
            const auto checkIntact = [&] {
                CHECK(candidate->ValidatePublication().HasValue());
                CHECK(candidate->FindBody({1}, {100}) == body);
                CHECK(candidate->FindShape({1}, {200}) == shape);
                CHECK(candidate->FindConstraint({1}, {500}) == joint);
                CHECK(world.ReadSceneBodyReconciliation(body).HasValue());
            };
            REQUIRE(candidate->ValidatePublication().HasValue());
            SECTION("Unpublished rollback after process shutdown") {
                runtime->Shutdown();
                REQUIRE(candidate->ValidatePublication().HasError());
            }
            SECTION("A foreign shutdown cannot clear binding tables") {
                candidate->Publish();
                std::thread foreign([candidate] {
                    candidate->Shutdown();
                });
                foreign.join();
                checkIntact();
            }
            SECTION("Owner observer cannot close the aggregate while the solver is stepping") {
                candidate->Publish();

                struct Probe {
                    PhysicsSceneActivationCandidate &candidate;
                    bool called{};
                } probe{*candidate};

                const auto observe = [](void *context, PhysicsTickPhase phase, std::uint64_t) noexcept {
                    if (phase == PhysicsTickPhase::ApplyDeferredPreStep) {
                        auto &request = *static_cast<Probe *>(context);
                        request.called = true;
                        request.candidate.Shutdown();
                    }
                };
                REQUIRE(world
                            .AdvanceFixedTick({.simulationTick = 1,
                                               .sceneGeneration = view.RuntimeId().value,
                                               .fixedDelta = Duration::FromNanoseconds(16'666'667),
                                               .observer = {.context = &probe, .phase = observe}})
                            .HasValue());
                REQUIRE(probe.called);
                REQUIRE(world.PublishedTick().completedTick == 1);
                checkIntact();
            }
            SECTION("Fatal solver failure") {
                candidate->Publish();
                REQUIRE(PhysicsWorldContainmentTestAccess::Inject(world, body, std::numeric_limits<float>::infinity()));
                Test::RequireError(world.AdvanceFixedTick({.simulationTick = 1,
                                                           .sceneGeneration = view.RuntimeId().value,
                                                           .fixedDelta = Duration::FromNanoseconds(16'666'667)}),
                                   PhysicsErrors::BodyStateNonFinite);
                REQUIRE(world.State() == PhysicsWorldState::Failed);
            }
            candidate->Shutdown();
            candidate->Shutdown();
            CHECK(candidate->BodyBindings().empty());
            CHECK(candidate->ShapeBindings().empty());
            CHECK(candidate->ConstraintBindings().empty());
            CHECK(world.State() == PhysicsWorldState::Destroyed);
        }

        TEST_CASE("Scene quarantine retires authored bindings while preserving the finite aggregate", "[physics][scene][nonfinite]") {
            auto runtime = PhysicsRuntime::Create(PhysicsRuntimeMode::Canonical).Value();
            AssetSceneFixture assets;
            const auto definition = PhysicsDefinition(assets.material, assets.materialType);
            const auto view = assets.Prepare(definition);
            PhysicsSceneActivationAuthority authority;
            PhysicsSceneActivationParticipant participant{*runtime, authority, Settings(16, PhysicsNonFinitePolicy::QuarantineBody)};
            auto prepared = participant.Prepare(definition, view).Value();
            auto *candidate = dynamic_cast<PhysicsSceneActivationCandidate *>(prepared.get());
            REQUIRE(candidate != nullptr);
            auto &world = PhysicsSceneContainmentTestAccess::World(*candidate);
            const auto retired = candidate->FindBody({1}, {100}).value();
            const auto survivor = candidate->FindBody({2}, {101}).value();
            REQUIRE(PhysicsWorldContainmentTestAccess::Inject(world, retired, std::numeric_limits<float>::infinity()));
            REQUIRE(world.AdvanceFixedTick({.simulationTick = 1, .sceneGeneration = 7, .fixedDelta = Duration::FromNanoseconds(16'666'667)})
                        .HasValue());
            REQUIRE_FALSE(candidate->FindBody({1}, {100}).has_value());
            REQUIRE_FALSE(candidate->FindShape({1}, {200}).has_value());
            REQUIRE_FALSE(candidate->FindConstraint({1}, {500}).has_value());
            REQUIRE(candidate->ConstraintBindings().empty());
            const auto bodies = candidate->BodyBindings();
            REQUIRE(bodies.size() == 1);
            REQUIRE(bodies.front().handle == survivor);
            REQUIRE(candidate->ShapeBindings().size() == bodies.size());
            REQUIRE(candidate->FindBody({2}, {101}) == survivor);
            REQUIRE(world.ReadSceneBodyReconciliation(survivor).HasValue());
            REQUIRE(candidate->ValidatePublication().HasValue());
        }

    }  // namespace
#endif
}  // namespace Horo::Physics
