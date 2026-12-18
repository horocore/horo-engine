#include "AllocationProbe.h"
#include "CharacterStateSaveContract.h"
#include "CharacterWorldTestHelpers.h"
#include "Horo/Network/PacketBuffer.h"
#include "Horo/Physics/CharacterStateProjection.h"
#include "Horo/Physics/PhysicsCollisionSchema.h"
#include "PhysicsStateSaveContract.h"
#include "PhysicsStateWorldTestSupport.h"
#include "SaveCaptureSnapshotTestUtils.h"
#include "internal/CharacterRestoreInput.h"
#include "internal/CharacterSceneFixedAccess.h"
#include "world/state/PhysicsWorldStateRestartAccess.h"

#include <algorithm>
#include <memory>
#include <thread>
#include <vector>

namespace Horo::Physics::StateTest {
    namespace {
        /** @brief Actual already captured native lease, copied verbatim through the existing canonical Save sink. */
        class NativePhysicsCapture final : public Runtime::ICanonicalStateAdapter {
        public:
            explicit NativePhysicsCapture(PhysicsStateSnapshotLease snapshot) : snapshot_(std::move(snapshot)) {}

            explicit NativePhysicsCapture(std::shared_ptr<const Detail::CharacterSaveCut> cut) : cut_(std::move(cut)) {}

            Result<Runtime::CanonicalCaptureDisposition> Capture(const Runtime::CanonicalCaptureContext &,
                                                                 Runtime::ICanonicalCaptureSink &sink) const override {
                using Outcome = Result<Runtime::CanonicalCaptureDisposition>;
                const auto &snapshot = cut_ ? cut_->physics : snapshot_;
                if (!snapshot.IsValid())
                    return Outcome::Failure(MakeError(PhysicsErrors::InvalidState));
                if (auto copied = sink.WriteCopied(Detail::PhysicsStateSaveRecord(), snapshot->Bytes()); copied.HasError())
                    return Outcome::Failure(copied.ErrorValue());
                return Outcome::Success(Runtime::CanonicalCaptureDisposition::Captured);
            }

        private:
            PhysicsStateSnapshotLease snapshot_;
            std::shared_ptr<const Detail::CharacterSaveCut> cut_;
        };

        struct ControllerFixture final {
            std::unique_ptr<Character::CharacterWorld> world;
            Character::CharacterControllerHandle handle;

            explicit ControllerFixture(WorldFixture &fixture) {
                Character::CharacterWorldSettingsDescriptor settings;
                settings.capacities.maximumControllers = 1;
                const auto publication = fixture.world->PublishedTick();
                world = Take(Character::CharacterWorld::Prepare({7, fixture.world->Identity(), 1, 1, publication.publicationRevision},
                                                                Take(Character::CharacterWorldSettings::Capture(settings))));
                auto descriptor = Character::TestDetail::ControllerDescriptor(world->Descriptor());
                descriptor.collisionProfile = fixture.schema->DefaultProfile();
                descriptor.queryChannel = fixture.schema->QueryChannels().front().id;
                descriptor.collisionRootPosition = {15, 20, 3};
                descriptor.gravity = {};
                handle = Take(world->CreateController(descriptor));
            }

            void Simulate(PhysicsWorld &physics) {
                Check(world->Activate());
                Character::CharacterPhysicsQueryAdapter adapter(physics);
                const auto &owner = world->Descriptor();
                const auto query = [&](std::uint64_t tick) {
                    return adapter.Context({owner.sceneGeneration, owner.identity, owner.physicsWorld, owner.collisionFilterGeneration,
                                            owner.originGeneration, tick, owner.physicsSnapshotRevision});
                };
                REQUIRE(world->SpawnController(handle, query(0)).HasValue());
                for (std::uint64_t tick = 1; tick <= physics.PublishedTick().completedTick; ++tick) {
                    REQUIRE(world->QueueMovementCommand(Character::TestDetail::Movement(handle, tick, tick)).HasValue());
                    auto input = Character::TestDetail::FixedTick(tick);
                    input.sceneGeneration = owner.sceneGeneration;
                    input.query = query(tick);
                    Check(world->AdvanceFixedTick(input));
                }
            }
        };

        Detail::CharacterSaveCut CaptureCut(WorldFixture &fixture, const Runtime::RuntimeSaveCaptureProvenance &provenance) {
            using Adapter = Detail::CharacterStateSaveAdapter;
            const Detail::CharacterSaveProfile profile{.sceneRevision = 2,
                                                       .worldIdentity = 7,
                                                       .originRevision = 1,
                                                       .collisionSchema = 1,
                                                       .profileRevision = 1};
            ControllerFixture actor(fixture);
            actor.Simulate(*fixture.world);
            Test::RequireError(Character::Detail::CharacterSceneFixedAccess::CaptureCheckpoint(*actor.world, *fixture.world),
                               Character::CharacterErrors::OperationUnsupported);
            const std::array sources{Character::CharacterStateSource{{12, 4, 8, 7}, actor.handle, {}, {}}};
            auto other = provenance;
            ++other.sceneIncarnation;
            Test::RequireError(Adapter::CaptureJoined(*actor.world, *fixture.world, other, profile, sources),
                               Runtime::SaveErrors::CaptureContextInvalid);
            auto stale = profile;
            ++stale.originRevision;
            for (int attempt = 0; attempt < 5; ++attempt)
                Test::RequireError(Adapter::CaptureJoined(*actor.world, *fixture.world, provenance, stale, sources),
                                   Character::CharacterErrors::QuerySnapshotStale);
            auto cut = Take(Adapter::CaptureJoined(*actor.world, *fixture.world, provenance, profile, sources));
            const auto future = cut.expected.committedTick + 1;
            REQUIRE(actor.world->QueueMovementCommand(Character::TestDetail::Movement(actor.handle, future, future)).HasValue());
            const auto repeated = Take(Character::CaptureCharacterState(*actor.world, *fixture.world, cut.expected, sources));
            CHECK(repeated == cut.bytes);
            CHECK(actor.world->TickStatistics().pendingCommands == 1);
            return cut;
        }

        /** @brief The first resumed frame must reject old input and accept one fresh placement against the restored solver. */
        void VerifyResumedFrame(Character::CharacterWorld &world, Character::CharacterControllerHandle handle, PhysicsWorld &physics) {
            Character::CharacterPhysicsQueryAdapter adapter(physics);
            const auto &owner = world.Descriptor();
            const auto tick = world.PublishedTick().completedTick + 1;
            auto input = Character::TestDetail::FixedTick(tick);
            input.sceneGeneration = owner.sceneGeneration;
            input.query = adapter.Context({owner.sceneGeneration, owner.identity, owner.physicsWorld, owner.collisionFilterGeneration,
                                           owner.originGeneration, tick, owner.physicsSnapshotRevision});
            const auto before = Take(world.ControllerTransform(handle));
            CHECK(world.QueueMovementCommand(Character::TestDetail::Movement(handle, tick, tick - 1)).HasError());
            auto destination = before.position;
            destination.x += 1.0F;
            const Character::CharacterTeleportRequest teleport{handle, tick, destination};
            REQUIRE(world.TeleportController(teleport, input.query).HasValue());
            CHECK(world.TeleportController(teleport, input.query).HasError());
            Check(world.AdvanceFixedTick(input));
            CHECK(world.PublishedTick().completedTick == tick);
            CHECK(Take(world.ControllerTransform(handle)).position == destination);
        }

        void VerifyJoinedRestore(WorldFixture &fixture, const Detail::CharacterSaveCut &cut, std::span<const std::byte> bytes,
                                 std::span<const std::byte> solverBytes) {
            Character::CharacterControllerHandle restoredHandle;
            const auto stage = [&](const Character::CharacterCheckpointHeaderV1 &expected) {
                ControllerFixture actor(fixture);
                restoredHandle = actor.handle;
                const std::array targets{Character::Detail::CharacterRestoreTarget{actor.handle, {}}};
                return Detail::CharacterStateSaveAdapter::PrepareRestore(std::move(actor.world), *fixture.world,
                                                                         {bytes, expected, cut.roster, targets});
            };
            fixture.Advance(2);
            Test::RequireError(stage(cut.expected), Character::CharacterErrors::QuerySnapshotStale);
            auto decoded = Take(fixture.world->DecodeStateSnapshot(solverBytes));
            auto candidate = Take(fixture.world->PrepareStateRestore(decoded));
            Check(candidate.ValidatePublication());
            candidate.Publish();
            auto mismatched = cut.expected;
            mismatched.physicsCheckpoint.bytes.front() ^= 1;
            Test::RequireError(stage(mismatched), Character::CharacterErrors::QuerySnapshotStale);
            mismatched = cut.expected;
            mismatched.determinismFingerprint.bytes.back() ^= 1;
            Test::RequireError(stage(mismatched), Character::CharacterErrors::QuerySnapshotStale);
            auto resumed = Take(stage(cut.expected));
            REQUIRE(resumed->State() == Character::CharacterWorldState::Prepared);
            Check(resumed->Activate());
            CHECK(resumed->ActiveControllerCount() == 1);
            CHECK(resumed->PublishedTick().completedTick == cut.expected.committedTick);
            VerifyResumedFrame(*resumed, restoredHandle, *fixture.world);
        }

        TEST_CASE("Character support identities must resolve to their own configured Physics handles", "[physics][save][character]") {
            using Access = Detail::PhysicsWorldStateRestartAccess;
            WorldFixture fixture;
            const auto shape = fixture.shapes.front();
            const auto body = fixture.bodies.front();
            CHECK_FALSE(Access::MatchesSupport(*fixture.world, shape, body));
            static_cast<void>(fixture.Configure());
            CHECK(Access::MatchesSupport(*fixture.world, shape, body));
            CHECK(Access::MatchesSupport(*fixture.world, shape, std::nullopt));
            auto wrongShape = shape;
            wrongShape.id = fixture.shapes.back().id;
            CHECK_FALSE(Access::MatchesSupport(*fixture.world, wrongShape, body));
            auto wrongBody = body;
            wrongBody.id = fixture.bodies.back().id;
            CHECK_FALSE(Access::MatchesSupport(*fixture.world, shape, wrongBody));
            CHECK_FALSE(Access::MatchesSupport(*fixture.world, {}, std::nullopt));
        }

        TEST_CASE("Character Save and Network share bytes paired to one exact native Physics lease",
                  "[physics][character][save][network]") {
            WorldFixture fixture;
            static_cast<void>(fixture.Configure());
            Runtime::CanonicalStateParticipantRegistry registry;
            auto cut = std::make_shared<Detail::CharacterSaveCut>();
            const auto descriptor = Detail::CharacterStateSaveDescriptor();
            REQUIRE(registry.Register(Detail::PhysicsStateSaveDescriptor(), std::make_shared<NativePhysicsCapture>(cut)).HasValue());
            auto adapter = std::make_shared<Detail::CharacterStateSaveAdapter>([cut] {
                return cut;
            });
            REQUIRE(registry.Register(descriptor, adapter).HasValue());
            const auto participants = Take(registry.Snapshot());
            auto provenance = Runtime::CaptureTestSupport::Provenance(participants);
            provenance.sceneIncarnation = 7;
            *cut = CaptureCut(fixture, provenance);
            auto builder = Take(Runtime::RuntimeSaveCaptureBuilder::Create(provenance, participants));
            SECTION("wrong barrier") {
                ++cut->provenance.sceneIncarnation;
                CHECK(builder.CaptureParticipants().HasError());
            }
            SECTION("different paired snapshot") {
                cut->expected.physicsCheckpoint.bytes.front() ^= 1;
                CHECK(builder.CaptureParticipants().HasError());
            }
            SECTION("verified packet") {
                Check(builder.CaptureParticipants());
                const auto snapshot = Take(builder.Seal());
                REQUIRE(snapshot.Records().size() == 2);
                const auto records = snapshot.Records();
                auto found = std::ranges::find_if(records, [&](const auto &row) {
                    return row.Record().record == descriptor.ownedRecords.front();
                });
                REQUIRE(found != records.end());
                auto pool = Take(Network::PacketBufferPool::Create({1, cut->bytes.size(), 256}));
                auto packet = Take(pool.Acquire(found->Segment(0)));
                CHECK(std::ranges::equal(packet.Bytes(), cut->bytes));
                CHECK(Character::CharacterStateCodecV1::Decode(packet.Bytes(), cut->expected, cut->roster).HasValue());
                const auto solver = std::ranges::find_if(records, [](const auto &row) {
                    return row.Record().record == Detail::PhysicsStateSaveRecord();
                });
                REQUIRE(solver != records.end());
                VerifyJoinedRestore(fixture, *cut, found->Segment(0), solver->Segment(0));
            }
        }

        TEST_CASE("Actual native Physics rollback lease Save record and Network packet share one exact canonical payload",
                  "[physics][native][state][consumer][save][network]") {
            WorldFixture fixture;
            static_cast<void>(fixture.Configure());
            auto checkpoint = fixture.Capture();
            const auto rollback = checkpoint;
            const std::vector<std::byte> original(checkpoint->Bytes().begin(), checkpoint->Bytes().end());
            auto packets = Take(Network::PacketBufferPool::Create({1, original.size(), 256}));
            Runtime::CanonicalStateParticipantRegistry registry;
            const auto registered =
                registry.Register(Detail::PhysicsStateSaveDescriptor(), std::make_shared<NativePhysicsCapture>(checkpoint));
            REQUIRE(registered.HasValue());
            const auto participants = Take(registry.Snapshot());
            const auto provenance = Runtime::CaptureTestSupport::Provenance(participants);
            auto builder = Take(Runtime::RuntimeSaveCaptureBuilder::Create(provenance, participants));
            Check(builder.CaptureParticipants());
            const auto saved = Take(builder.Seal());
            REQUIRE(saved.Records().size() == 1);
            CHECK(saved.Records()[0].Record().record == Detail::PhysicsStateSaveRecord());
            CHECK(std::ranges::equal(saved.Records()[0].Segment(0), original));
            Network::PacketBuffer packet;
            Tests::AllocationProbe::Measurement measured;
            bool retained{};
            {
                Tests::AllocationProbe::ScopedMeasurement scope;
                auto acquired = packets.Acquire(checkpoint->Bytes());
                retained = acquired.HasValue();
                if (retained)
                    packet = std::move(acquired).Value();
                measured = scope.Snapshot();
            }
            REQUIRE(retained);
            CHECK(measured.requests == 0);
            CHECK(packets.Outstanding() == 1);
            SECTION("Content mismatch survives Save and Network delivery even with every receiving slot leased") {
                fixture.content = std::make_shared<const std::string>("PhysicsStateWorldFixture.v2");
                static_cast<void>(fixture.Configure(1));
                auto current = fixture.Capture();
                REQUIRE(current->Compatibility().content != rollback->Compatibility().content);
                const auto before = fixture.world->PublishedTick();
                Test::RequireError(fixture.world->PrepareStateRestore(rollback), PhysicsErrors::ProfileUnsupported);
                Test::RequireError(fixture.world->DecodeStateSnapshot(saved.Records()[0].Segment(0)), PhysicsErrors::ProfileUnsupported);
                Test::RequireError(fixture.world->DecodeStateSnapshot(packet.Bytes()), PhysicsErrors::ProfileUnsupported);
                Test::RequireError(fixture.world->DecodeStateSnapshot(current->Bytes()), PhysicsErrors::CapacityExceeded);
                REQUIRE(SamePublication(fixture.world->PublishedTick(), before));
                const std::vector<std::byte> retry(current->Bytes().begin(), current->Bytes().end());
                current = {};
                PhysicsStateSnapshotLease decoded;
                {
                    Tests::AllocationProbe::ScopedMeasurement scope;
                    auto result = fixture.world->DecodeStateSnapshot(retry);
                    if (result.HasValue())
                        decoded = std::move(result).Value();
                    measured = scope.Snapshot();
                }
                REQUIRE(decoded.IsValid());
                CHECK(measured.requests == 0);
                CHECK(std::ranges::equal(decoded->Bytes(), retry));
                CHECK(std::ranges::equal(rollback->Bytes(), original));
            }
            SECTION("Same-content delivery and rollback retain the original publication") {
                checkpoint = {};
                fixture.Advance(2);
                CHECK(std::ranges::equal(rollback->Bytes(), original));
                bool unchanged{};
                std::thread consumer([payload = std::move(packet), &unchanged, &original]() mutable {
                    unchanged = std::ranges::equal(payload.Bytes(), original);
                    payload.Reset();
                });
                consumer.join();
                CHECK(unchanged);
                CHECK(packets.Outstanding() == 0);
                const auto lastGood = fixture.world->PublishedTick();
                auto candidate = Take(fixture.world->PrepareStateRestore(rollback));
                CHECK(SamePublication(fixture.world->PublishedTick(), lastGood));
                Check(candidate.ValidatePublication());
                candidate.Publish();
                CHECK(fixture.world->PublishedTick().completedTick == rollback->World().completedTick);
                CHECK(std::ranges::equal(Take(fixture.world->CaptureState())->Bytes(), original));
                // This is actual native same-topology rewind plus real Save/Network byte ownership.
                // It does not advertise a structural-history rollback driver, network authority or transport send capability.
            }
        }
    }  // namespace
}  // namespace Horo::Physics::StateTest
