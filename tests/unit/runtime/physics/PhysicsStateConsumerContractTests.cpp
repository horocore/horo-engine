#include "AllocationProbe.h"
#include "CharacterStateSaveContract.h"
#include "Horo/Network/PacketBuffer.h"
#include "PhysicsStateSaveContract.h"
#include "PhysicsStateWorldTestSupport.h"
#include "SaveCaptureSnapshotTestUtils.h"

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

            Result<Runtime::CanonicalCaptureDisposition> Capture(const Runtime::CanonicalCaptureContext &,
                                                                 Runtime::ICanonicalCaptureSink &sink) const override {
                using Outcome = Result<Runtime::CanonicalCaptureDisposition>;
                if (!snapshot_.IsValid())
                    return Outcome::Failure(MakeError(PhysicsErrors::InvalidState));
                if (auto copied = sink.WriteCopied(Detail::PhysicsStateSaveRecord(), snapshot_->Bytes()); copied.HasError())
                    return Outcome::Failure(copied.ErrorValue());
                return Outcome::Success(Runtime::CanonicalCaptureDisposition::Captured);
            }

        private:
            PhysicsStateSnapshotLease snapshot_;
        };

        Detail::CharacterSaveCut CaptureCut(const Runtime::RuntimeSaveCaptureProvenance &provenance,
                                            const PhysicsStateSnapshotLease &physics) {
            Detail::CharacterSaveCut cut;
            cut.provenance = provenance;
            cut.physics = physics;
            cut.expected = {.committedTick = physics->World().completedTick,
                            .sceneRevision = 2,
                            .structuralRevision = provenance.sceneRevision,
                            .worldIdentity = 7,
                            .originRevision = 1,
                            .collisionSchema = 1,
                            .profileRevision = 1,
                            .physicsCheckpoint = ComputeSha256(physics->Bytes()),
                            .determinismFingerprint = physics->Compatibility().build};
            cut.roster.push_back({12, 4, 8, 7});
            cut.bytes = Take(Character::CharacterStateCodecV1::Encode({cut.expected, {{.binding = cut.roster.front(), .revision = 1}}}));
            return cut;
        }

        TEST_CASE("Character Save and Network share bytes paired to one exact native Physics lease",
                  "[physics][character][save][network]") {
            WorldFixture fixture;
            static_cast<void>(fixture.Configure());
            const auto physics = fixture.Capture();
            Runtime::CanonicalStateParticipantRegistry registry;
            auto cut = std::make_shared<Detail::CharacterSaveCut>();
            const auto descriptor = Detail::CharacterStateSaveDescriptor();
            REQUIRE(registry.Register(Detail::PhysicsStateSaveDescriptor(), std::make_shared<NativePhysicsCapture>(physics)).HasValue());
            auto adapter = std::make_shared<Detail::CharacterStateSaveAdapter>([cut] {
                return cut;
            });
            REQUIRE(registry.Register(descriptor, adapter).HasValue());
            const auto participants = Take(registry.Snapshot());
            const auto provenance = Runtime::CaptureTestSupport::Provenance(participants);
            *cut = CaptureCut(provenance, physics);
            auto builder = Take(Runtime::RuntimeSaveCaptureBuilder::Create(provenance, participants));
            SECTION("wrong barrier") {
                ++cut->provenance.sceneIncarnation;
                CHECK(builder.CaptureParticipants().HasError());
                return;
            }
            SECTION("different paired snapshot") {
                cut->expected.physicsCheckpoint.bytes.front() ^= 1;
                CHECK(builder.CaptureParticipants().HasError());
                return;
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
