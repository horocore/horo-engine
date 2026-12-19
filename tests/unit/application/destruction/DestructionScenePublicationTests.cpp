#include "Horo/Destruction/DestructionScenePublication.h"

#include <array>
#include <catch2/catch_test_macros.hpp>

namespace Horo::Destruction {
    namespace {
        using Role = DestructionSceneRole;
        namespace WS = WorldStreaming;

        DestructionSceneTicket Ticket() {
            std::array<std::uint8_t, 16> guid{};
            guid.back() = 1;
            Sha256Digest digest{};
            digest.bytes[0] = 4;
            const auto asset = FractureAssetId::Create(Assets::AssetId::FromBytes(guid)).Value();
            return {.target = {DestructionWorldId::Create(1).Value(), DestructibleId::Create(1).Value(),
                               DestructionGeneration::Create(2).Value()},
                    .content = FractureArtifactContentIdentity::Create(asset, FractureContentRevision::Create(1).Value(), digest).Value(),
                    .authority = DestructionAuthorityEpoch::Create(1).Value(),
                    .revision = DestructionStateRevision::Create(2).Value(),
                    .cell = {WS::WorldPartitionId::Create(guid).Value(),
                             WS::PartitionEpoch::Create(1).Value(),
                             {0, 0, 0, 0, WS::StreamingLayerId::Create(0).Value()},
                             WS::StreamingGeneration::Create(1).Value()},
                    .attempt = 1};
        }

        struct Owners final {
            DestructionSceneTicket current{Ticket()};
            std::array<Role, 4> order{};
            std::size_t published{};
            std::size_t retired{};
            std::size_t notified{};
            std::optional<Role> failed;
        };

        class Receipt final : public IDestructionSceneReceipt {
        public:
            Receipt(Owners &owners, DestructionSceneRole role) : owners_(owners), ticket_(owners.current), role_(role) {}

            ~Receipt() override {
                if (!committed_)
                    ++owners_.retired;
            }

            const DestructionSceneTicket &Ticket() const noexcept override {
                return ticket_;
            }

            DestructionSceneRole Role() const noexcept override {
                return role_;
            }

            Result<void> ValidatePublication() const override {
                if (ticket_ != owners_.current || owners_.failed == role_)
                    return Result<void>::Failure(MakeError(DestructionErrors::StaleGeneration));
                return Result<void>::Success();
            }

            void Publish() noexcept override {
                owners_.order.at(owners_.published++) = role_;
                committed_ = true;
            }

            Result<void> AfterPublication() override {
                ++owners_.notified;
                return Result<void>::Success();
            }

        private:
            Owners &owners_;
            DestructionSceneTicket ticket_;
            DestructionSceneRole role_;
            bool committed_{};
        };

        DestructionSceneReceipts Prepare(Owners &owners) {
            DestructionSceneReceipts receipts;
            if (owners.current.action == DestructionSceneAction::Retire)
                receipts.persistence = std::make_unique<Receipt>(owners, Role::Persistence);
            receipts.physics = std::make_unique<Receipt>(owners, Role::Physics);
            if (owners.current.profile == DestructionSceneProfile::Rendered)
                receipts.render = std::make_unique<Receipt>(owners, Role::Render);
            receipts.semantics = std::make_unique<Receipt>(owners, Role::Semantics);
            return receipts;
        }
    }  // namespace

    TEST_CASE("Chunk activation publishes bodies and rendering before the semantic switch", "[destruction][scene]") {
        Owners owners;
        auto candidate = PrepareDestructionScenePublication(owners.current, Prepare(owners)).Value();
        REQUIRE(candidate->ValidatePublication().HasValue());
        REQUIRE(owners.published == 0);
        candidate->Publish();
        candidate->Publish();
        REQUIRE(owners.published == 3);
        CHECK(owners.order[0] == Role::Physics);
        CHECK(owners.order[1] == Role::Render);
        CHECK(owners.order[2] == Role::Semantics);
        REQUIRE(candidate->AfterPublication().HasValue());
        CHECK(candidate->AfterPublication().HasError());
        CHECK(owners.notified == 3);
        candidate.reset();
        CHECK(owners.retired == 0);
    }

    TEST_CASE("A rejected chunk transition retains the intact world and retires only private receipts", "[destruction][scene]") {
        Owners owners;
        CancellationSource cancellation;
        auto candidate = PrepareDestructionScenePublication(owners.current, Prepare(owners), cancellation.Token()).Value();
        REQUIRE(candidate->ValidatePublication().HasValue());
        SECTION("Physics rejected preparation") {
            owners.failed = Role::Physics;
        }
        SECTION("Render rejected preparation") {
            owners.failed = Role::Render;
        }
        SECTION("Cell reloaded") {
            owners.current.cell.generation = WS::StreamingGeneration::Create(2).Value();
        }
        SECTION("World replaced") {
            owners.current.cell.epoch = WS::PartitionEpoch::Create(2).Value();
        }
        SECTION("Cancelled") {
            cancellation.RequestCancellation();
        }
        REQUIRE(candidate->ValidatePublication().HasError());
        candidate->Publish();
        candidate.reset();
        CHECK(owners.retired == 3);
        CHECK(owners.published == 0);
    }

    TEST_CASE("Retirement requires a durable ledger handoff even on a headless server", "[destruction][scene]") {
        Owners owners;
        owners.current.action = DestructionSceneAction::Retire;
        owners.current.profile = DestructionSceneProfile::Headless;
        auto incomplete = Prepare(owners);
        incomplete.persistence.reset();
        REQUIRE(PrepareDestructionScenePublication(owners.current, std::move(incomplete)).HasError());
        auto receipts = Prepare(owners);
        ++owners.current.attempt;
        auto stale = PrepareDestructionScenePublication(owners.current, std::move(receipts)).Value();
        REQUIRE(stale->ValidatePublication().HasError());
        REQUIRE(owners.published == 0);
        auto current = PrepareDestructionScenePublication(owners.current, Prepare(owners)).Value();
        REQUIRE(current->ValidatePublication().HasValue());
        current->Publish();
        REQUIRE(owners.published == 3);
        CHECK(owners.order[0] == Role::Persistence);
        CHECK(owners.order[1] == Role::Physics);
        CHECK(owners.order[2] == Role::Semantics);
    }
}  // namespace Horo::Destruction
