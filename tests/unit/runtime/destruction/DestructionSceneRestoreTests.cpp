#include "DestructionSaveFixture.h"
#include "Horo/Destruction/DestructionSceneRestore.h"

#include <catch2/catch_test_macros.hpp>

namespace Horo::Destruction {
    namespace {
        using namespace SaveTest;
        namespace WS = WorldStreaming;

        struct PhysicsOwner final {
            DestructionSceneTicket current;
            std::optional<DestructionPhysicsCaptureReceipt> motion;
            bool committed{};
            bool released{};
        };

        class Reservation final : public IDestructionRestorePhysics {
        public:
            explicit Reservation(PhysicsOwner &owner) : owner_(owner), ticket_(owner.current) {}

            ~Reservation() override {
                owner_.released = true;
            }

            const DestructionPhysicsCaptureReceipt *Motion() const noexcept override {
                return owner_.motion ? &*owner_.motion : nullptr;
            }

            const DestructionSceneTicket &Ticket() const noexcept override {
                return ticket_;
            }

            DestructionSceneRole Role() const noexcept override {
                return DestructionSceneRole::Physics;
            }

            Result<void> ValidatePublication() const override {
                if (ticket_ != owner_.current)
                    return Result<void>::Failure(MakeError(DestructionErrors::StaleGeneration));
                return Result<void>::Success();
            }

            void Publish() noexcept override {
                owner_.committed = true;
            }

            Result<void> AfterPublication() override {
                return Result<void>::Success();
            }

        private:
            PhysicsOwner &owner_;
            DestructionSceneTicket ticket_;
        };

        struct RestoreFixture final {
            Source source;
            PhysicsOwner physics;

            RestoreFixture() {
                source.Damage();
                source.candidate = source.State();
                auto &state = *source.candidate;
                state.masks.broken[0] = std::byte{1};
                state.masks.active[0] = std::byte{1};
                source.physics = DestructionPhysicsCaptureReceipt{Runtime::SaveParticipantId::Parse("horo.physics").Value(),
                                                                  SaveId<Runtime::SaveRecordId>(2),
                                                                  1,
                                                                  {10},
                                                                  state.target,
                                                                  {source.chunks.front()}};
                physics.motion = source.physics;
                std::array<std::uint8_t, 16> guid{};
                guid.back() = 1;
                physics.current = {.target = state.target,
                                   .content = state.content,
                                   .authority = state.authority,
                                   .revision = state.revision,
                                   .cell = {WS::WorldPartitionId::Create(guid).Value(),
                                            Id<WS::PartitionEpoch>(1),
                                            {0, 0, 0, 0, WS::StreamingLayerId::Create(0).Value()},
                                            Id<WS::StreamingGeneration>(1)},
                                   .attempt = 1,
                                   .profile = DestructionSceneProfile::Headless};
            }

            Result<PreparedDestructionSceneRestore> Prepare() {
                const auto captured = source.Capture(Context()).Value();
                const auto encoded = EncodeDestructionSaveState(captured).Value();
                const auto &snapshot = source.runtime.Snapshot();
                const DestructionCanonicalArtifactView artifact{Content(), source.chunks};
                DestructionRestoreInput input{.original = artifact,
                                              .installed = artifact,
                                              .expected = {captured.Fence(), snapshot.target, snapshot.revision,
                                                           snapshot.configurationRevision, snapshot.effectiveFeatures}};
                return PrepareDestructionSceneRestore(physics.current, Runtime::CanonicalValueReader::Create(encoded.Bytes()).Value(),
                                                      input, std::make_unique<Reservation>(physics), nullptr);
            }
        };
    }  // namespace

    TEST_CASE("Scene restore transfers active destruction exactly once with its Physics reservation", "[destruction][scene][restore]") {
        RestoreFixture f;
        auto staged = f.Prepare().Value();
        REQUIRE_FALSE(staged.root->Published());
        REQUIRE(staged.candidate->ValidatePublication().HasValue());
        REQUIRE_FALSE(staged.root->Published());
        staged.candidate->Publish();
        REQUIRE(f.physics.committed);
        REQUIRE(staged.candidate->AfterPublication().HasValue());
        staged.candidate.reset();
        REQUIRE(f.physics.released);
        const auto *published = staged.root->Published();
        REQUIRE(published);
        CHECK(published->state == *f.source.candidate);
        CHECK(published->physics == f.physics.motion);
    }

    TEST_CASE("Scene restore rejects a stale reservation without publishing either owner", "[destruction][scene][restore]") {
        RestoreFixture f;
        auto staged = f.Prepare().Value();
        REQUIRE(staged.candidate->ValidatePublication().HasValue());
        SECTION("Motion changes after admission") {
            ++f.physics.motion->epoch.value;
        }
        SECTION("Physics withdraws its reservation") {
            f.physics.motion.reset();
        }
        SECTION("Cell reload replaces the occurrence") {
            f.physics.current.cell.generation = Id<WS::StreamingGeneration>(2);
        }
        SECTION("Host cancels before publication") {
            f.source.cancellation.RequestCancellation();
        }
        CHECK(staged.candidate->ValidatePublication().HasError());
        staged.candidate->Publish();
        staged.candidate.reset();
        CHECK(f.physics.released);
        CHECK_FALSE(f.physics.committed);
        CHECK_FALSE(staged.root->Published());
    }

    TEST_CASE("Rejected restore admission releases private Physics state", "[destruction][scene][restore]") {
        RestoreFixture f;
        SECTION("Wrong semantic revision") {
            f.physics.current.revision = Id<DestructionStateRevision>(42);
        }
        SECTION("Missing required mesh reservation") {
            f.physics.current.profile = DestructionSceneProfile::Rendered;
        }
        SECTION("Wrong staged chunk") {
            f.physics.motion->activeChunks.front() = f.source.chunks.back();
        }
        CHECK(f.Prepare().HasError());
        CHECK(f.physics.released);
        CHECK_FALSE(f.physics.committed);
    }
}  // namespace Horo::Destruction
