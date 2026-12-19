#include "Horo/Assets/AssetProvider.h"
#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Foundation/JobSystem.h"
#include "Horo/Network/ReplicationScheduler.h"
#include "Horo/Network/StreamingInterest.h"
#include "Horo/Runtime/Scene/RuntimeScene.h"
#include "NetworkTestUtils.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Network {
    namespace {
        using namespace Horo::WorldStreaming;
        using TestSupport::Id;
        using TestSupport::RequireError;

        /** @brief Server and peer deliberately mount the same partition under different local epochs. */
        struct StreamingFixture {
            InterestQuery cut{Id<NetworkSessionGeneration>(1), Id<ReplicationAuthorityEpoch>(2), Id<NetworkPeerId>(3), 9, 10};
            Runtime::SceneRuntimeId scene{8};
            ReplicationWorldLifecycle world = ReplicationWorldLifecycle::Create().Value();
            WorldPartitionId partition = WorldPartitionId::Create({1}).Value();
            StreamingRuntimeOwnerToken server{partition, Id<PartitionEpoch>(11), Id<StreamingRuntimeOwnerId>(12)};
            StreamingRuntimeOwnerToken client{partition, Id<PartitionEpoch>(21), Id<StreamingRuntimeOwnerId>(22)};
            NetworkStreamingPeerSessionId peer = Id<NetworkStreamingPeerSessionId>(42);
            NetworkStreamingAuthority projection = NetworkStreamingAuthority::Create({peer, client, 4}).Value();
            NetworkProjectSettings settings =
                NetworkProjectSettings::Create(DefaultNetworkProjectSettings(NetworkProjectSettingsId::Create(1).Value()).Value()).Value();
            std::array<StreamingObjectLocation, 3> locations{};
            std::array<InterestRoute, 3> routes{}, scratch{};
            std::array<NetworkStreamingCommandSequence, 3> expected{};
            std::array<Runtime::EntityRef, 3> entities{};
            ReplicationWorldCaptureRead pin;

            StreamingFixture() {
                REQUIRE(world
                            .Stage({scene, cut.session, cut.authority, ReplicationExecutionRole::AuthorityServer,
                                    ReplicationWorldPhaseSet::From(
                                        {Runtime::RuntimePhase::NetworkFlush, Runtime::RuntimePhase::CommitDeferredLifecycleChanges})})
                            .HasValue());
                REQUIRE(world.CommitAtSafePoint(scene, cut.session).HasValue());
                for (std::uint32_t i = 0; i < routes.size(); ++i) {
                    const auto object = NetworkObjectId::Create(cut.authority, i + 1, 1).Value();
                    locations[i] = {object, Fence(i == 0 ? -1 : 0)};
                    entities[i] = {scene, Runtime::EntityId{i + 1, 1}};
                    const auto schema = Id<ReplicationSchemaId>(7);
                    REQUIRE(world.RegisterObject(scene, cut.session, {object, entities[i], {schema, {1, 0}, {}, {}}, {}}).HasValue());
                    routes[i] = {{Id<ReplicationRoleRevision>(1),
                                  cut.session,
                                  object,
                                  schema,
                                  {1, 0},
                                  ReplicationExecutionRole::AuthorityServer,
                                  {},
                                  {}},
                                 InterestReason::Always,
                                 cut};
                }
                pin = Capture();
            }

            ReplicationWorldCaptureRead Capture() const {
                return world.AcquireCaptureRead({scene, cut.session, Runtime::RuntimePhase::NetworkFlush, cut.tick, {}}).Value();
            }

            StreamingFence Fence(std::int32_t x) const {
                return {partition, server.epoch, {x, -2, 1, 0, StreamingLayerId::Create(2).Value()}, Id<StreamingGeneration>(7)};
            }

            void Intent(std::uint64_t sequence, std::int32_t x,
                        NetworkStreamingServerIntent intent = NetworkStreamingServerIntent::RequireActive) {
                const auto cell = Fence(x).cell;
                const auto id = Id<NetworkStreamingCommandSequence>(sequence);
                REQUIRE(projection.ApplyServerIntent({peer, id, partition, cell, intent}).HasValue());
                for (std::size_t i = 0; i < locations.size(); ++i)
                    if (locations[i].source && locations[i].source->cell == cell)
                        expected[i] = id;
            }

            void Ready(std::uint64_t sequence, std::int32_t x) {
                const auto cell = Fence(x).cell;
                const StreamingFence local{partition, client.epoch, cell, Id<StreamingGeneration>(55)};
                REQUIRE(projection
                            .ApplyClientReadiness(client, {peer, Id<NetworkStreamingCommandSequence>(sequence), partition, cell,
                                                           NetworkStreamingClientReadiness::Ready, local, StreamingCellState::Active})
                            .HasValue());
            }

            StreamingInterestView View() const {
                return {cut, server, peer, locations, expected, projection.Lifecycle(), projection.Snapshot(), pin.MappingRevision()};
            }

            InterestPolicyResult Baseline() const {
                return {InterestStatus::Complete, cut, routes};
            }

            InterestPolicyResult Filter() {
                return FilterStreamingInterest(Baseline(), pin, View(), settings, scratch);
            }
        };
    }  // namespace

    TEST_CASE_METHOD(StreamingFixture, "Streaming readiness only restricts current baseline routes", "[network][streaming]") {
        REQUIRE(Baseline().routes.size() == 3);
        REQUIRE(Filter().status == InterestStatus::Complete);
        REQUIRE(Filter().routes.empty());
        Intent(1, -1);
        Intent(2, 0);
        Ready(1, -1);
        REQUIRE(Filter().routes.size() == 1);
        Ready(2, 0);
        REQUIRE(Filter().routes.size() == 3);
        Intent(3, -1, NetworkStreamingServerIntent::Release);
        REQUIRE(Filter().routes.size() == 2);
        locations[0].source = Fence(0);
        expected[0] = expected[1];
        REQUIRE(Filter().routes.size() == 3);
        Intent(4, 0);
        REQUIRE(Filter().routes.empty());
        Ready(4, 0);
        expected[0] = Id<NetworkStreamingCommandSequence>(2);
        REQUIRE(Filter().routes.size() == 2);
        REQUIRE(Filter().routes.front().authority.object == locations[1].object);
        REQUIRE(Baseline().routes.size() == 3);
    }

    TEST_CASE_METHOD(StreamingFixture, "Streaming rejects inconsistent peer proofs before publishing any route", "[network][streaming]") {
        Intent(1, -1);
        Intent(2, 0);
        Ready(1, -1);
        Ready(2, 0);
        auto view = View();
        REQUIRE(view.cells.size() == 2);
        std::array cells{view.cells[0], view.cells[1]};
        view.cells = cells;
        auto &row = cells.back();
        auto expectedStatus = InterestStatus::Invalid;
        SECTION("another peer mount epoch") {
            row.localFence->epoch = Id<PartitionEpoch>(22);
            expectedStatus = InterestStatus::Stale;
        }
        SECTION("another cell's proof") {
            row.localFence = cells.front().localFence;
            expectedStatus = InterestStatus::Stale;
        }
        SECTION("a failed response still carries a proof") {
            row.readiness = NetworkStreamingClientReadiness::Failed;
        }
        SECTION("active intent with only resident proof") {
            row.localState = StreamingCellState::Resident;
        }
        SECTION("unsupported readiness") {
            row.readiness = static_cast<NetworkStreamingClientReadiness>(255);
            row.localState.reset();
            row.localFence.reset();
        }
        SECTION("ready without a fence") {
            row.localFence.reset();
        }
        const auto result = FilterStreamingInterest(Baseline(), pin, view, settings, scratch);
        CHECK(result.status == expectedStatus);
        CHECK(result.routes.empty());
    }

    TEST_CASE_METHOD(StreamingFixture, "Valid peer responses without active proof suppress only dependent routes", "[network][streaming]") {
        Intent(1, -1);
        Ready(1, -1);
        Intent(2, 0);
        for (const auto readiness : {NetworkStreamingClientReadiness::Unavailable, NetworkStreamingClientReadiness::Failed}) {
            REQUIRE(projection.ApplyClientReadiness(client, {peer, expected[1], partition, Fence(0).cell, readiness, {}, {}}).HasValue());
            const auto result = Filter();
            REQUIRE(result.status == InterestStatus::Complete);
            REQUIRE(result.routes.size() == 1);
            CHECK(result.routes.front().authority.object == locations[0].object);
        }
        Intent(3, 0, NetworkStreamingServerIntent::RequireLoaded);
        const StreamingFence loaded{partition, client.epoch, Fence(0).cell, Id<StreamingGeneration>(7)};
        REQUIRE(projection
                    .ApplyClientReadiness(client, {peer, expected[1], partition, loaded.cell, NetworkStreamingClientReadiness::Ready,
                                                   loaded, StreamingCellState::Resident})
                    .HasValue());
        REQUIRE(Filter().routes.size() == 1);
    }

    TEST_CASE_METHOD(StreamingFixture, "A fresh mapping pin cannot revive a streaming view from an earlier same-tick publication",
                     "[network][streaming]") {
        Intent(1, 0);
        Ready(1, 0);
        const auto captured = View();
        REQUIRE(Filter().routes.size() == 2);
        auto missing = captured;
        missing.mappingRevision = 0;
        CHECK(FilterStreamingInterest(Baseline(), pin, missing, settings, scratch).status == InterestStatus::Stale);

        const ReplicationWorldWorkRequest work{scene, cut.session, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, cut.tick, {}};
        const StreamingCellRetirement retirement{Fence(0), captured.mappingRevision, locations, std::span{entities}.subspan(1)};
        std::array<NetworkObjectId, 2> workspace{};
        auto pending = PrepareStreamingRetirement(world, work, retirement, workspace).Value();
        REQUIRE(pending->ValidatePublication().HasValue());
        // Returning to the original live rows does not restore the original structural revision.
        const auto extra = NetworkObjectId::Create(cut.authority, 4, 1).Value();
        const Runtime::EntityRef entity{scene, Runtime::EntityId{4, 1}};
        REQUIRE(world.RegisterObject(scene, cut.session, {extra, entity, {Id<ReplicationSchemaId>(7), {1, 0}, {}, {}}, {}}).HasValue());
        REQUIRE(world.RetireObject(scene, cut.session, extra).HasValue());
        REQUIRE_FALSE(pin.IsCurrent());
        RequireError(pending->ValidatePublication(), NetworkErrors::ReplicationWorldStale);
        RequireError(PrepareStreamingRetirement(world, work, retirement, workspace), NetworkErrors::ReplicationWorldStale);
        pin = Capture();
        REQUIRE(pin.MappingRevision() != captured.mappingRevision);
        const auto stale = FilterStreamingInterest(Baseline(), pin, captured, settings, scratch);
        CHECK(stale.status == InterestStatus::Stale);
        CHECK(stale.routes.empty());
        CHECK(Filter().routes.size() == 2);
    }

    TEST_CASE_METHOD(StreamingFixture, "Streaming rejects baseline routes borrowed from another recipient", "[network][streaming]") {
        Intent(1, 0);
        Ready(1, 0);
        REQUIRE(Filter().routes.size() == 2);
        routes.back().cut.recipient = Id<NetworkPeerId>(8);
        const auto result = Filter();
        CHECK(result.status == InterestStatus::Stale);
        CHECK(result.routes.empty());
    }

    TEST_CASE_METHOD(StreamingFixture, "Streaming cannot mutate the pinned baseline or release a truncated route prefix",
                     "[network][streaming]") {
        Intent(1, 0);
        Ready(1, 0);
        const auto first = routes[0].authority;
        const auto aliased = FilterStreamingInterest(Baseline(), pin, View(), settings, routes);
        CHECK(aliased.status == InterestStatus::Invalid);
        CHECK(routes[0].authority == first);
        const auto shortBuffer = FilterStreamingInterest(Baseline(), pin, View(), settings, std::span{scratch}.first(1));
        CHECK(shortBuffer.status == InterestStatus::CandidateLimit);
        CHECK(shortBuffer.routes.empty());
        auto other = View();
        other.peer = Id<NetworkStreamingPeerSessionId>(43);
        CHECK(FilterStreamingInterest(Baseline(), pin, other, settings, scratch).status == InterestStatus::Stale);
        std::stop_source cancelled;
        cancelled.request_stop();
        CHECK(FilterStreamingInterest(Baseline(), pin, View(), settings, scratch, cancelled.get_token()).status ==
              InterestStatus::Cancelled);
        REQUIRE(projection.RequestCancellation(client).HasValue());
        CHECK(Filter().status == InterestStatus::Revoked);
    }

    TEST_CASE_METHOD(StreamingFixture, "Streaming suppresses unavailable cells and leaves global routes independent",
                     "[network][streaming]") {
        locations[0].source.reset();
        Intent(1, 0);
        REQUIRE(
            projection
                .ApplyClientReadiness(client,
                                      {peer, expected[1], partition, Fence(0).cell, NetworkStreamingClientReadiness::Unavailable, {}, {}})
                .HasValue());
        REQUIRE(Filter().routes.size() == 1);
        CHECK(Filter().routes.front().authority.object == locations[0].object);
        Intent(2, 0, NetworkStreamingServerIntent::RequireLoaded);
        Ready(2, 0);
        REQUIRE(Filter().routes.size() == 1);
        locations[2].source->epoch = client.epoch;
        REQUIRE(Filter().status == InterestStatus::Stale);
        REQUIRE(Filter().routes.empty());
        REQUIRE(projection.Shutdown(client).HasValue());
        CHECK(Filter().status == InterestStatus::Revoked);
    }

    TEST_CASE_METHOD(StreamingFixture, "Streaming preserves scheduler age fairness across one-slot admission cuts",
                     "[network][streaming]") {
        Intent(1, 0);
        Ready(1, 0);
        auto scheduler = ReplicationScheduler::Create(settings, cut, {1, 5, 1, 1}).Value();
        std::array<ReplicationCandidate, 2> candidates{};
        std::array<ReplicationDecision, 2> output{};
        const auto visible = Filter();
        REQUIRE(visible.routes.size() == 2);
        for (std::size_t i = 0; i < candidates.size(); ++i)
            candidates[i] = {visible.routes[i].authority.object, ReplicationTraffic::State, cut.tick, 1, 1, 5, 1, 1};
        REQUIRE(scheduler.Schedule(cut, candidates, output).Value().selected == 1);
        const auto first = output[0].object;
        ++cut.tick;
        candidates[output[0].sourceIndex].eligibleSince = cut.tick;
        REQUIRE(Filter().status == InterestStatus::Stale);
        pin = Capture();
        REQUIRE(Filter().status == InterestStatus::Stale);
        for (auto &route : routes)
            route.cut = cut;
        REQUIRE(Filter().routes.size() == 2);
        REQUIRE(scheduler.Schedule(cut, candidates, output).Value().selected == 1);
        CHECK(output[0].object != first);
    }

    TEST_CASE_METHOD(StreamingFixture, "Streaming retires exact Scene entities and preserves handoffs and newer generations",
                     "[network][streaming]") {
        const ReplicationWorldWorkRequest work{scene, cut.session, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, cut.tick, {}};
        locations[2].source = Fence(1);  // The handoff has already committed.
        std::array<NetworkObjectId, 2> workspace{};
        const StreamingCellRetirement retirement{Fence(0), world.ObjectMappingRevision(), locations, std::span{entities}.subspan(1, 1)};
        const auto previous = locations[1].object;
        auto candidate = PrepareStreamingRetirement(world, work, retirement, workspace).Value();
        REQUIRE(world.FindAuthorityObject(entities[1], cut.session).Value() == previous);
        REQUIRE(candidate->ValidatePublication().HasValue());
        candidate->Publish();
        REQUIRE(candidate->AfterPublication().HasValue());
        REQUIRE_FALSE(pin.IsCurrent());
        CHECK(Filter().status == InterestStatus::Revoked);
        RequireError(world.FindAuthorityObject(entities[1], cut.session), NetworkErrors::NetworkObjectMappingUnknown);
        REQUIRE(world.FindAuthorityObject(entities[2], cut.session).Value() == locations[2].object);
        const auto next = previous.NextGeneration().Value();
        const Runtime::EntityRef replacement{scene, Runtime::EntityId{2, 2}};
        REQUIRE(world.RegisterObject(scene, cut.session, {next, replacement, {Id<ReplicationSchemaId>(7), {1, 0}, {}, {}}, {}}).HasValue());
        RequireError(PrepareStreamingRetirement(world, work, retirement, workspace), NetworkErrors::ReplicationWorldStale);
        pin = Capture();
        CHECK(Filter().status == InterestStatus::Stale);
        locations[1].object = next;
        locations[1].source->generation = Id<StreamingGeneration>(8);
        routes[1].authority.object = next;
        Intent(1, 0);
        REQUIRE(Filter().routes.empty());
        Ready(1, 0);
        REQUIRE(Filter().routes.size() == 1);
        CHECK(Filter().routes.front().authority.object == next);
        CHECK(world.FindAuthorityObject(replacement, cut.session).Value() == next);
    }

    TEST_CASE_METHOD(StreamingFixture, "Streaming rejects partial or revoked destruction without changing either mapping index",
                     "[network][streaming]") {
        CancellationSource cancel;
        const ReplicationWorldWorkRequest work{scene, cut.session, Runtime::RuntimePhase::CommitDeferredLifecycleChanges, cut.tick,
                                               cancel.Token()};
        std::array<NetworkObjectId, 2> workspace{};
        std::array destroyed{entities[2], entities[1]};
        StreamingCellRetirement retirement{Fence(0), world.ObjectMappingRevision(), locations, destroyed};
        SECTION("one source member omitted") {
            retirement.destroyed = std::span{destroyed}.first(1);
            RequireError(PrepareStreamingRetirement(world, work, retirement, workspace), NetworkErrors::NetworkObjectMappingConflict);
        }
        SECTION("a different cell's entity appears in the suffix") {
            destroyed[1] = entities[0];
            RequireError(PrepareStreamingRetirement(world, work, retirement, workspace), NetworkErrors::ReplicationWorldStale);
        }
        SECTION("a generation was replaced during handoff") {
            retirement.source.generation = Id<StreamingGeneration>(8);
            RequireError(PrepareStreamingRetirement(world, work, retirement, workspace), NetworkErrors::NetworkObjectMappingConflict);
        }
        SECTION("a duplicate would leave a different member live") {
            destroyed[1] = destroyed[0];
            REQUIRE(PrepareStreamingRetirement(world, work, retirement, workspace).HasError());
        }
        SECTION("scratch capacity denies the whole group") {
            RequireError(PrepareStreamingRetirement(world, work, retirement, std::span{workspace}.first(1)),
                         NetworkErrors::ReplicationWorldCapacityExceeded);
        }
        SECTION("cancellation after preparation") {
            auto candidate = PrepareStreamingRetirement(world, work, retirement, workspace).Value();
            cancel.RequestCancellation();
            RequireError(candidate->ValidatePublication(), NetworkErrors::ReplicationWorldCancelled);
        }
        REQUIRE(pin.IsCurrent());
        REQUIRE(world.CommittedObjectCount() == 3);
        for (std::size_t i = 0; i < locations.size(); ++i) {
            REQUIRE(world.FindAuthorityObject(entities[i], cut.session).Value() == locations[i].object);
            CHECK(pin.Resolve(locations[i].object).Value().entity == entities[i]);
        }
    }

    namespace {
        /** @brief Headless host binding at the existing Scene retirement safe point. */
        class RetireCell final : public Runtime::SceneGroupPublication {
        public:
            RetireCell(const ReplicationWorldLifecycle &world, ReplicationWorldWorkRequest work, StreamingObjectLocation location)
                : world_(world), work_(work), location_(location), revision_(world.ObjectMappingRevision()) {}

            Result<std::unique_ptr<Runtime::SceneStructuralCandidate>> Prepare(const Runtime::RuntimeSceneView &active,
                                                                               std::span<const Runtime::EntityRef> members,
                                                                               bool creating) const override {
                REQUIRE_FALSE(creating);
                REQUIRE(active.RuntimeId() == work_.scene);
                std::array<NetworkObjectId, 1> scratch;
                return PrepareStreamingRetirement(world_, work_, {*location_.source, revision_, std::span{&location_, 1}, members},
                                                  scratch);
            }

        private:
            const ReplicationWorldLifecycle &world_;
            ReplicationWorldWorkRequest work_;
            StreamingObjectLocation location_;
            std::uint64_t revision_{};
        };
    }  // namespace

    TEST_CASE("Cell unload and Scene destruction publish together or preserve both owners", "[network][streaming][scene]") {
        using namespace Runtime;
        const SceneRuntimeId scene{16};
        const auto session = Id<NetworkSessionGeneration>(41);
        const auto epoch = Id<ReplicationAuthorityEpoch>(31);
        auto world = ReplicationWorldLifecycle::Create().Value();
        REQUIRE(world
                    .Stage({scene, session, epoch, ReplicationExecutionRole::AuthorityServer,
                            ReplicationWorldPhaseSet::From({RuntimePhase::NetworkFlush, RuntimePhase::CommitDeferredLifecycleChanges})})
                    .HasValue());
        REQUIRE(world.CommitAtSafePoint(scene, session).HasValue());

        Assets::AssetRegistry registry;
        Assets::MemoryAssetProvider bytes;
        JobSystem jobs{{1, 4}};
        Assets::AssetLoadService loads{jobs, bytes};
        RuntimeSceneService scenes{registry, loads, {}, scene};
        REQUIRE(registry.Publish(std::vector<Assets::AssetRecord>{}).status == Assets::AssetRegistryBuildStatus::Complete);
        REQUIRE(scenes.Startup({}).HasValue());
        std::uint64_t frame{};
        const auto commit = [&] {
            REQUIRE(scenes.OnPhase(RuntimePhase::CommitDeferredLifecycleChanges, {.frameNumber = ++frame, .cancellation = {}}).HasValue());
        };
        SceneDefinitionBuilder builder{{91}, {1}};
        REQUIRE(scenes.QueuePreparation(std::move(builder).Build().Value()).HasValue());
        commit();

        SceneCommandBuffer create;
        const SceneStructuralAdmission admission{scene, registry.Snapshot().Revision(), {}};
        REQUIRE(create.CreateGroup({{}}, {}, admission).HasValue());
        const auto receipt = scenes.QueueTrackedStructuralCommands(std::move(create)).Value();
        commit();
        REQUIRE(receipt->ResultValue());
        REQUIRE(receipt->ResultValue()->created.size() == 1);
        const auto entity = receipt->ResultValue()->created.front().entity;
        const auto object = NetworkObjectId::Create(epoch, 1, 1).Value();
        REQUIRE(world.RegisterObject(scene, session, {object, entity, {Id<ReplicationSchemaId>(7), {1, 0}, {}, {}}, {}}).HasValue());
        const StreamingFence source{WorldPartitionId::Create({1}).Value(),
                                    Id<PartitionEpoch>(11),
                                    {-4, 2, 1, 0, StreamingLayerId::Create(2).Value()},
                                    Id<StreamingGeneration>(7)};
        CancellationSource cancel;
        const ReplicationWorldWorkRequest work{scene, session, RuntimePhase::CommitDeferredLifecycleChanges, 1, cancel.Token()};
        SceneCommandBuffer destroy;
        REQUIRE(destroy.DestroyGroup({entity}, admission).HasValue());
        REQUIRE(
            destroy.BindGroupPublication(std::make_shared<RetireCell>(world, work, StreamingObjectLocation{object, source})).HasValue());
        const auto removal = scenes.QueueTrackedStructuralCommands(std::move(destroy)).Value();
        REQUIRE(world.FindAuthorityObject(entity, session).HasValue());
        REQUIRE(scenes.ActiveScene()->Get(entity).HasValue());
        SECTION("cancellation rolls back the complete Scene group") {
            cancel.RequestCancellation();
            commit();
            REQUIRE(removal->Failure());
            REQUIRE(scenes.ActiveScene()->Get(entity).HasValue());
            CHECK(world.FindAuthorityObject(entity, session).Value() == object);
        }
        SECTION("publication removes the entity and both mapping directions") {
            commit();
            REQUIRE(removal->ResultValue());
            CHECK(scenes.ActiveScene()->Get(entity).HasError());
            CHECK(world.FindAuthorityObject(entity, session).HasError());
            CHECK(world.CommittedObjectCount() == 0);
        }
    }
}  // namespace Horo::Network
