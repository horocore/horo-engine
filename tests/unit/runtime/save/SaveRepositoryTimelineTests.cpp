#include "Horo/Runtime/Save/SaveRepositoryTimeline.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <limits>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Timeline = SaveRepositoryTimeline;
        using Kind = SaveRepositoryKind;

        template <class Identity> Identity Id(std::uint8_t suffix) {
            SaveIdentityDetail::Bytes bytes{};
            bytes.back() = suffix;
            return Identity::FromBytes(bytes).Value();
        }

        SaveRepositoryScope Scope(std::uint8_t timeline) {
            return {Id<ProductStorageId>(1), Id<EnvironmentStorageId>(2), Id<ServerStorageOwnerId>(3),
                    Id<SaveWorldId>(4),      Id<SavePartitionId>(5),      Id<SaveTimelineId>(timeline)};
        }

        SaveRepositoryResult Run(ISaveRepository &store, SaveRepositoryRequest request) {
            const auto admitted = store.Submit(store.Health().head, request);
            REQUIRE(admitted.HasValue());
            REQUIRE(store.AdvanceOne());
            auto reply = store.Take(admitted.Value());
            REQUIRE(reply.HasValue());
            return std::move(reply).Value();
        }

        /** @brief The product drill verifies the single canonical world record independently of the checkpoint marker. */
        struct Branch final {
            std::unique_ptr<ISaveRepository> store;
            SaveRepositoryResult publication;
            SaveRepositoryResult page;
            Sha256Digest state;

            explicit Branch(std::uint8_t timeline) : store(CreateMemorySaveRepository(Scope(timeline)).Value()) {
                const auto schema = SaveSchemaVersion::Create(1).Value();
                const SaveRepositoryRecord world{{Kind::World, Id<SaveRecordId>(1)}, schema, {std::byte{19}}};
                const SaveRepositoryRecord marker{{Kind::Checkpoint, Id<SaveRecordId>(2)}, schema, {std::byte{40}, std::byte{41}}};
                publication = Run(*store, SaveRepositoryTransaction{Id<SaveRepositoryMutationId>(1), {world, marker}});
                page = Run(*store, SaveRepositoryQuery{});
                REQUIRE(page.records.size() == 2);
                state = ComputeSha256(page.records.front().bytes);
            }

            SaveRepositoryRestoreEvidence Evidence() const {
                return {publication, page, state};
            }

            void AdvanceWorld() {
                const SaveRepositoryRecord changed{{Kind::World, Id<SaveRecordId>(1)},
                                                   SaveSchemaVersion::Create(1).Value(),
                                                   {std::byte{88}}};
                REQUIRE(Run(*store, SaveRepositoryTransaction{Id<SaveRepositoryMutationId>(2), {changed}}).status ==
                        SaveRepositoryStatus::Published);
            }
        };

        struct Rollback final {
            Branch source{6};
            Branch restored{7};
            SaveRecordId checkpoint = Id<SaveRecordId>(2);
            SaveRepositoryHead observed;
            std::array<SaveTimelineId, 1> retired{Id<SaveTimelineId>(8)};

            Rollback() {
                source.AdvanceWorld();
                observed = source.store->Health().head;
            }

            Result<Timeline> Prepare(std::string_view alias = "before-storm_01") const {
                return Timeline::Prepare(alias, checkpoint, observed, source.Evidence(), restored.Evidence(), retired);
            }

            SaveRepositoryRollbackDecision Decision() const {
                return {Id<SaveRepositoryMutationId>(9), Id<SaveRepositoryOperatorId>(10), checkpoint, observed, restored.publication.head};
            }

            SaveRepositoryHealth Quiesce() {
                REQUIRE(source.store->Fence(observed).HasValue());
                source.store->Close();
                return source.store->Health();
            }
        };

        TEST_CASE("A named rollback preserves its source and requires explicit client resynchronization", "[save][repository][timeline]") {
            Rollback cut;
            const auto original = cut.source.page.records.back();
            const auto plan = cut.Prepare();
            REQUIRE(plan.HasValue());
            CHECK(plan.Value().Name() == "before-storm_01");
            const auto sourceNow = Run(*cut.source.store, SaveRepositoryQuery{});
            CHECK(sourceNow.records.front().bytes != cut.source.page.records.front().bytes);
            CHECK(sourceNow.records.back().bytes == original.bytes);
            const auto decision = cut.Decision();
            const auto prior = cut.Quiesce();
            const auto promoted = plan.Value().PlanPromotion(decision, prior, cut.restored.store->Health());
            REQUIRE(promoted.HasValue());
            const auto &audit = promoted.Value();
            CHECK(audit.source == cut.source.publication.head);
            CHECK(audit.fenced == prior.head);
            CHECK(audit.decision.expected == cut.observed);
            CHECK(audit.decision.actor == decision.actor);
            CHECK(audit.decision.checkpoint == cut.checkpoint);
            CHECK(audit.markerDigest == ComputeSha256(original.bytes));
            CHECK(audit.canonicalState == cut.source.state);
            CHECK(cut.source.page.records.back().bytes == original.bytes);
            const auto active = audit.decision.replacement;
            CHECK_FALSE(cut.restored.store->Submit(cut.observed, SaveRepositoryQuery{}).HasValue());
            const SaveRepositoryResyncReceipt resync{decision.mutation, active};
            CHECK_FALSE(audit.AllowsCommands(active, active, {}));
            CHECK_FALSE(audit.AllowsCommands(active, cut.observed, resync));
            CHECK_FALSE(audit.AllowsCommands(active, active, {decision.mutation, cut.observed}));
            CHECK_FALSE(audit.AllowsCommands(active, active, {Id<SaveRepositoryMutationId>(99), active}));
            CHECK(audit.AllowsCommands(active, active, resync));
            cut.restored.AdvanceWorld();
            const auto later = cut.restored.store->Health().head;
            CHECK_FALSE(audit.AllowsCommands(later, active, resync));
            CHECK_FALSE(audit.AllowsCommands(active, active, {decision.mutation, later}));
            CHECK(audit.AllowsCommands(later, later, resync));
            const auto handedOff = cut.restored.store->Fence(later).Value();
            CHECK_FALSE(audit.AllowsCommands(handedOff, handedOff, resync));
            // A new host-confirmed synchronization restores access after a later writer handoff.
            CHECK(audit.AllowsCommands(handedOff, handedOff, {decision.mutation, handedOff}));
        }

        TEST_CASE("A real pending writer is fenced and its stale completion must drain before promotion", "[save][repository][timeline]") {
            Rollback cut;
            const auto plan = cut.Prepare().Value();
            const SaveRepositoryTransaction write{Id<SaveRepositoryMutationId>(20), {cut.source.page.records.front()}};
            const auto pending = cut.source.store->Submit(cut.observed, write);
            REQUIRE(pending.HasValue());
            const auto frozen = cut.Quiesce();
            REQUIRE(frozen.outstanding == 1);
            CHECK(plan.PlanPromotion(cut.Decision(), frozen, cut.restored.store->Health()).HasError());
            REQUIRE(cut.source.store->AdvanceOne());
            const auto stale = cut.source.store->Take(pending.Value());
            REQUIRE(stale.HasValue());
            CHECK(stale.Value().status == SaveRepositoryStatus::StaleHead);
            CHECK(stale.Value().commit == SaveOperationCommitOutcome::NotCommitted);
            CHECK(plan.PlanPromotion(cut.Decision(), cut.source.store->Health(), cut.restored.store->Health()).HasValue());
        }

        TEST_CASE("A concurrent commit wins over an outdated rollback plan without disturbing either branch",
                  "[save][repository][timeline]") {
            Rollback cut;
            const auto plan = cut.Prepare().Value();
            auto transaction = SaveRepositoryTransaction{Id<SaveRepositoryMutationId>(20), {cut.source.page.records.front()}};
            const auto advanced = Run(*cut.source.store, transaction);
            REQUIRE(advanced.status == SaveRepositoryStatus::Published);
            CHECK(cut.source.store->Fence(cut.observed).HasError());
            CHECK(plan.PlanPromotion(cut.Decision(), cut.source.store->Health(), cut.restored.store->Health()).HasError());
            CHECK(cut.source.store->Health().accepting);
            CHECK(cut.source.store->Health().head == advanced.head);
            CHECK(cut.restored.store->Health().head == cut.restored.publication.head);
            transaction.mutation = Id<SaveRepositoryMutationId>(21);
            transaction.records = {cut.source.page.records.back()};
            transaction.records.back().bytes = {std::byte{99}};
            const auto duplicate = Run(*cut.source.store, transaction);
            CHECK(duplicate.status == SaveRepositoryStatus::MarkerExists);
            const auto read = Run(*cut.source.store, SaveRepositoryQuery{});
            CHECK(read.records.back().bytes == cut.source.page.records.back().bytes);
        }

        TEST_CASE("Invalid restore evidence cannot disturb the active writer", "[save][repository][timeline]") {
            Rollback cut;
            SECTION("Unconfirmed publication") {
                cut.source.publication.commit = SaveOperationCommitOutcome::Unknown;
            }
            SECTION("Stale page") {
                ++cut.restored.page.head.revision;
            }
            SECTION("Missing marker") {
                cut.restored.page.records.pop_back();
            }
            SECTION("Marker tampering") {
                cut.restored.page.records.back().bytes.back() ^= std::byte{1};
            }
            SECTION("Oversized marker") {
                cut.source.page.records.back().bytes.resize(SaveRepositoryLimits{}.payloadBytes + 1);
            }
            SECTION("Wrong cursor") {
                cut.source.page.next = SaveRepositoryCursor{cut.observed, cut.source.page.records.back().key};
            }
            SECTION("Schema mismatch") {
                cut.restored.page.records.back().schema = SaveSchemaVersion::Create(2).Value();
            }
            SECTION("Marker collision") {
                cut.restored.page.records.push_back(cut.restored.page.records.back());
            }
            SECTION("State mismatch despite equal markers") {
                cut.restored.state.bytes.front() ^= 1;
            }
            SECTION("Missing product verification") {
                cut.source.state = cut.restored.state = {};
            }
            SECTION("Timeline reuse") {
                cut.retired.front() = cut.restored.page.head.scope.timeline;
            }
            SECTION("Same timeline") {
                cut.restored.page.head = cut.restored.publication.head = cut.source.page.head;
            }
            SECTION("Another partition") {
                cut.restored.page.head.scope.partition = cut.restored.publication.head.scope.partition = Id<SavePartitionId>(99);
            }
            SECTION("Future source") {
                cut.source.page.head.revision = cut.source.publication.head.revision = cut.observed.revision + 1;
            }
            REQUIRE(cut.Prepare().HasError());
            CHECK(cut.source.store->Health().head == cut.observed);
            CHECK(cut.source.store->Health().accepting);
            CHECK(cut.source.store->Health().outstanding == 0);
        }

        TEST_CASE("Rollback cannot silently reuse a name as authority or truncate ancestry", "[save][repository][timeline]") {
            Rollback cut;
            CHECK(cut.Prepare("").HasError());
            CHECK(cut.Prepare("../state").HasError());
            CHECK(cut.Prepare(std::string(65, 'a')).HasError());
            CHECK(cut.Prepare(std::string(64, 'a')).HasValue());
            std::array<SaveTimelineId, 65> history;
            for (std::size_t i = 0; i < history.size(); ++i)
                history[i] = Id<SaveTimelineId>(static_cast<std::uint8_t>(i + 15));
            const auto plan = [&](std::span<const SaveTimelineId> retired) {
                return Timeline::Prepare("restore", cut.checkpoint, cut.observed, cut.source.Evidence(), cut.restored.Evidence(), retired);
            };
            CHECK(plan(history).HasError());
            CHECK(plan(std::span{history}.first(64)).HasValue());
            history[0] = history[1];
            CHECK(plan(std::span{history}.first(64)).HasError());
            cut.observed.epoch = std::numeric_limits<std::uint64_t>::max();
            CHECK(cut.Prepare().HasError());
        }

        TEST_CASE("Promotion rechecks operator consent, quiescence and both heads at cutover", "[save][repository][timeline]") {
            Rollback cut;
            const auto plan = cut.Prepare().Value();
            auto decision = cut.Decision();
            auto prior = cut.Quiesce();
            auto candidate = cut.restored.store->Health();
            SECTION("Durability downgrade") {
                prior.capability = SaveRepositoryCapability::Durable;
            }
            SECTION("Unsupported replacement") {
                candidate.capability = SaveRepositoryCapability::Unsupported;
            }
            SECTION("Unfenced") {
                --prior.head.epoch;
            }
            SECTION("Wrong writer") {
                ++prior.head.epoch;
            }
            SECTION("Still accepting") {
                prior.accepting = true;
            }
            SECTION("Outstanding work") {
                prior.outstanding = 1;
            }
            SECTION("Old head advanced before fence") {
                ++prior.head.revision;
            }
            SECTION("Restore target changed") {
                cut.restored.AdvanceWorld();
                candidate = cut.restored.store->Health();
            }
            SECTION("Restore writer closed") {
                candidate.accepting = false;
            }
            SECTION("Pending branch mutation") {
                candidate.outstanding = 1;
            }
            SECTION("Wrong branch selected") {
                decision.replacement.scope.timeline = Id<SaveTimelineId>(99);
            }
            SECTION("Wrong checkpoint selected") {
                decision.checkpoint = Id<SaveRecordId>(99);
            }
            SECTION("Stale operator observation") {
                --decision.expected.revision;
            }
            SECTION("No operator") {
                decision.actor = {};
            }
            SECTION("No decision") {
                decision.mutation = {};
            }
            CHECK(plan.PlanPromotion(decision, prior, candidate).HasError());
            CHECK(cut.source.page.records.back().bytes == cut.restored.page.records.back().bytes);
        }
    }  // namespace
}  // namespace Horo::Runtime
