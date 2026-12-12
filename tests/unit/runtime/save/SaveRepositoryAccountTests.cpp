#include "Horo/Foundation/Logging/LogContext.h"
#include "Horo/Runtime/Save/SaveRepositoryAccount.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace Horo::Runtime {
    namespace {
        using Plan = SaveRepositoryAccountPlan;
        using Action = SaveRepositoryCharacterAction;
        using Mode = SaveRepositoryAccountMode;
        using Status = SaveRepositoryStatus;

        template <class T> T Id(std::uint8_t suffix) {
            SaveIdentityDetail::Bytes bytes{};
            bytes.back() = suffix;
            return T::FromBytes(bytes).Value();
        }

        SaveRepositoryScope Scope(std::uint8_t partition) {
            return {Id<ProductStorageId>(1), Id<EnvironmentStorageId>(2),    Id<ServerStorageOwnerId>(3),
                    Id<SaveWorldId>(4),      Id<SavePartitionId>(partition), Id<SaveTimelineId>(6)};
        }

        class Host final : public ISaveRepositoryAccountHost {
        public:
            SaveRepositoryAccountBinding binding{Id<SaveRepositoryAccountId>(7), Scope(5), Scope(5), 1};
            SaveRepositoryStateSource origin{SaveRepositoryStateSource::ServerSimulation};
            std::array<std::byte, 1> shared{std::byte{10}};
            std::array<std::byte, 2> inventory{std::byte{20}, std::byte{30}};
            bool available{true};
            mutable bool suppressed{true};
            mutable std::size_t captures{};

            std::optional<SaveRepositoryAccountBinding> Current() const noexcept override {
                suppressed &= Log::DiagnosticsSuppressed();
                if (!available)
                    return {};
                return binding;
            }

            SaveRepositoryAccountCapture Capture(std::optional<SaveRepositoryCharacterId> character) const noexcept override {
                suppressed &= Log::DiagnosticsSuppressed();
                ++captures;
                return {origin, shared, character ? std::span<const std::byte>{inventory} : std::span<const std::byte>{}};
            }
        };

        SaveRepositoryResult Complete(ISaveRepository &store, Result<SaveRepositoryTicket> ticket) {
            REQUIRE(ticket.HasValue());
            REQUIRE(store.AdvanceOne());
            auto reply = store.Take(ticket.Value());
            REQUIRE(reply.HasValue());
            return std::move(reply).Value();
        }

        SaveRepositoryResult Page(ISaveRepository &store) {
            return Complete(store, store.Submit(store.Health().head, SaveRepositoryQuery{}));
        }

        SaveRepositoryCharacterRequest Request(const Host &host, Action action, std::uint8_t mutation, std::uint64_t generation = 0) {
            return {host.binding, Id<SaveRepositoryCharacterId>(8),      action, generation,
                    Mode::Atomic, Id<SaveRepositoryMutationId>(mutation)};
        }

        SaveRepositoryAccountCut Cut(const SaveRepositoryResult &page) {
            return {page.head, {}, page};
        }

        void Commit(ISaveRepository &store, const Host &host, const SaveRepositoryCharacterRequest &request) {
            const auto page = Page(store);
            const auto plan = Plan::Prepare(host, request, Cut(page), Cut(page));
            REQUIRE(plan.HasValue());
            const auto published = Complete(store, plan.Value().SubmitFirst(store, host));
            REQUIRE(published.status == Status::Published);
            CHECK(published.head.revision == page.head.revision + 1);
        }

        TEST_CASE("An atomic character publication binds inventory and shared progression to the mapped account",
                  "[save][repository][account]") {
            Host host;
            auto store = CreateMemorySaveRepository(host.binding.realm).Value();
            const auto create = Request(host, Action::Create, 1);
            Commit(*store, host, create);
            const auto page = Page(*store);
            REQUIRE(page.records.size() == 2);
            const auto state = ReadSaveRepositoryCharacter(host, host.binding, create.character, Cut(page), Cut(page));
            REQUIRE(state.HasValue());
            CHECK(state.Value().generation == 1);
            CHECK(std::ranges::equal(state.Value().progression, host.shared));
            CHECK(std::ranges::equal(state.Value().characterAndInventory, host.inventory));
            CHECK(Plan::Prepare(host, create, Cut(page), Cut(page)).HasError());
            const auto update = Request(host, Action::Update, 2, 1);
            const auto plan = Plan::Prepare(host, update, Cut(page), Cut(page));
            REQUIRE(plan.HasValue());
            ++host.binding.revision;
            CHECK(plan.Value().SubmitFirst(*store, host).HasError());
            CHECK(ReadSaveRepositoryCharacter(host, create.binding, create.character, Cut(page), Cut(page)).HasError());
            host.binding.account = Id<SaveRepositoryAccountId>(9);
            CHECK(ReadSaveRepositoryCharacter(host, host.binding, create.character, Cut(page), Cut(page)).HasError());
            CHECK(Plan::Prepare(host, Request(host, Action::Create, 3), Cut(page), Cut(page)).HasError());
            CHECK(store->Health().outstanding == 0);
            CHECK(store->Health().head == page.head);
            CHECK(host.suppressed);
            CHECK_FALSE(Log::DiagnosticsSuppressed());
        }

        TEST_CASE("Deleting and restoring a character retains its original inventory and fences the old incarnation",
                  "[save][repository][account]") {
            Host host;
            auto store = CreateMemorySaveRepository(host.binding.realm).Value();
            Commit(*store, host, Request(host, Action::Create, 1));
            const auto saved = host.inventory;
            host.inventory.front() = std::byte{99};
            Commit(*store, host, Request(host, Action::Delete, 2, 1));
            const auto deleted = Page(*store);
            const auto restore = Request(host, Action::Restore, 3, 1);
            CHECK(ReadSaveRepositoryCharacter(host, host.binding, restore.character, Cut(deleted), Cut(deleted)).HasError());
            for (const auto &invalid :
                 {Request(host, Action::Create, 4), Request(host, Action::Delete, 4, 1), Request(host, Action::Update, 4, 1)})
                CHECK(Plan::Prepare(host, invalid, Cut(deleted), Cut(deleted)).HasError());
            Commit(*store, host, restore);
            const auto next = Page(*store);
            const auto state = ReadSaveRepositoryCharacter(host, host.binding, restore.character, Cut(next), Cut(next));
            REQUIRE(state.HasValue());
            CHECK(state.Value().generation == 2);
            CHECK(std::ranges::equal(state.Value().characterAndInventory, saved));
            CHECK(Plan::Prepare(host, Request(host, Action::Update, 5, 1), Cut(next), Cut(next)).HasError());
            Commit(*store, host, Request(host, Action::Update, 6, 2));
            const auto final = Page(*store);
            const auto updated = ReadSaveRepositoryCharacter(host, host.binding, restore.character, Cut(final), Cut(final));
            REQUIRE(updated.HasValue());
            CHECK(std::ranges::equal(updated.Value().characterAndInventory, host.inventory));
        }

        TEST_CASE("Neither local progress nor incomplete repository evidence can create a server character",
                  "[save][repository][account]") {
            Host host;
            auto store = CreateMemorySaveRepository(host.binding.realm).Value();
            auto page = Page(*store);
            auto request = Request(host, Action::Create, 1);
            SECTION("Local save") {
                host.origin = SaveRepositoryStateSource::LocalSave;
            }
            SECTION("Unavailable mapping") {
                host.available = false;
            }
            SECTION("Conflicting realm") {
                request.binding.realm.world = Id<SaveWorldId>(77);
            }
            SECTION("Unknown transaction mode") {
                request.mode = Mode::Invalid;
            }
            SECTION("Stale mapping") {
                ++host.binding.revision;
            }
            SECTION("Partial scan") {
                page.next = SaveRepositoryCursor{page.head, {SaveRepositoryKind::World, Id<SaveRecordId>(1)}};
            }
            SECTION("Unknown outcome") {
                page.status = Status::UnknownMutation;
            }
            SECTION("Invalid epoch") {
                page.head.epoch = 0;
            }
            CHECK(Plan::Prepare(host, request, Cut(page), Cut(page)).HasError());
            CHECK(store->Health().head.revision == 1);
            CHECK(store->Health().outstanding == 0);
        }

        TEST_CASE("Server players cannot read each other's character records even with their own valid progression",
                  "[save][repository][account]") {
            Host host;
            auto store = CreateMemorySaveRepository(host.binding.realm).Value();
            const auto first = Request(host, Action::Create, 1);
            Commit(*store, host, first);
            host.binding.account = Id<SaveRepositoryAccountId>(99);
            ++host.binding.revision;
            auto second = Request(host, Action::Create, 2);
            second.character = Id<SaveRepositoryCharacterId>(10);
            host.inventory.front() = std::byte{88};
            Commit(*store, host, second);
            auto page = Page(*store);
            const auto state = ReadSaveRepositoryCharacter(host, host.binding, second.character, Cut(page), Cut(page));
            REQUIRE(state.HasValue());
            CHECK(std::ranges::equal(state.Value().characterAndInventory, host.inventory));
            const auto captures = host.captures;
            CHECK(ReadSaveRepositoryCharacter(host, host.binding, first.character, Cut(page), Cut(page)).HasError());
            CHECK(Plan::Prepare(host, Request(host, Action::Delete, 3, 1), Cut(page), Cut(page)).HasError());
            CHECK(host.captures == captures);
            page.records.back().bytes.back() ^= std::byte{1};
            CHECK(ReadSaveRepositoryCharacter(host, host.binding, second.character, Cut(page), Cut(page)).HasError());
            CHECK(store->Health().head == page.head);
        }

        TEST_CASE("A terminal continuation cannot prove absence and replace another account's character", "[save][repository][account]") {
            Host host;
            auto store = CreateMemorySaveRepository(host.binding.realm).Value();
            Commit(*store, host, Request(host, Action::Create, 1));
            const auto full = Page(*store);
            const SaveRepositoryQuery query{.maximumRecords = 1, .cursor = SaveRepositoryCursor{full.head, full.records.back().key}};
            const auto last = Complete(*store, store->Submit(full.head, query));
            REQUIRE(last.records.empty());
            REQUIRE_FALSE(last.next);
            const SaveRepositoryAccountCut partial{full.head, query, last};
            ++host.binding.revision;
            host.binding.account = Id<SaveRepositoryAccountId>(99);
            const auto request = Request(host, Action::Create, 2);
            CHECK(Plan::Prepare(host, request, partial, partial).HasError());
            CHECK(store->Health().head == full.head);
        }

        TEST_CASE("A successful split transaction cannot compensate committed inventory", "[save][repository][account]") {
            Host host;
            host.binding.realm = Scope(9);
            auto shared = CreateMemorySaveRepository(host.binding.progression).Value();
            auto realm = CreateMemorySaveRepository(host.binding.realm).Value();
            const auto initial = Page(*shared);
            REQUIRE(
                Complete(*shared, CreateSaveRepositoryAccount(*shared, host, host.binding, Cut(initial), Id<SaveRepositoryMutationId>(1)))
                    .status == Status::Published);
            const auto a = Page(*shared);
            const auto b = Page(*realm);
            auto request = Request(host, Action::Create, 2);
            request.mode = Mode::Compensating;
            request.second = Id<SaveRepositoryMutationId>(3);
            request.compensate = Id<SaveRepositoryMutationId>(4);
            host.shared.front() = std::byte{54};
            const auto plan = Plan::Prepare(host, request, Cut(a), Cut(b));
            REQUIRE(plan.HasValue());
            const auto first = Complete(*shared, plan.Value().SubmitFirst(*shared, host));
            const SaveRepositoryAccountReceipt receipt{request.first, first};
            const auto second = Complete(*realm, plan.Value().SubmitCharacter(*realm, *shared, host, receipt));
            REQUIRE(second.status == Status::Published);
            CHECK(plan.Value().Compensate(*shared, *realm, host, receipt, {request.second, second}).HasError());
            const auto current = Page(*shared);
            const auto characters = Page(*realm);
            const auto state = ReadSaveRepositoryCharacter(host, host.binding, request.character, Cut(current), Cut(characters));
            REQUIRE(state.HasValue());
            CHECK(std::ranges::equal(state.Value().progression, host.shared));
            CHECK(std::ranges::equal(state.Value().characterAndInventory, host.inventory));
        }

        TEST_CASE("Split updates compensate only a confirmed account write after a definitive character failure",
                  "[save][repository][account]") {
            Host host;
            host.binding.realm = Scope(9);
            auto shared = CreateMemorySaveRepository(host.binding.progression).Value();
            auto realm = CreateMemorySaveRepository(host.binding.realm, {.records = 1}).Value();
            const SaveRepositoryRecord world{{SaveRepositoryKind::World, Id<SaveRecordId>(22)},
                                             SaveSchemaVersion::Create(1).Value(),
                                             {std::byte{1}}};
            const SaveRepositoryTransaction preload{Id<SaveRepositoryMutationId>(33), {world}};
            REQUIRE(Complete(*realm, realm->Submit(realm->Health().head, preload)).status == Status::Published);
            const auto initial = Page(*shared);
            const auto linked =
                Complete(*shared, CreateSaveRepositoryAccount(*shared, host, host.binding, Cut(initial), Id<SaveRepositoryMutationId>(1)));
            REQUIRE(linked.status == Status::Published);
            const auto a = Page(*shared);
            const auto b = Page(*realm);
            auto request = Request(host, Action::Create, 2);
            CHECK(Plan::Prepare(host, request, Cut(a), Cut(b)).HasError());
            request.mode = Mode::Compensating;
            CHECK(Plan::Prepare(host, request, Cut(a), Cut(b)).HasError());
            request.second = Id<SaveRepositoryMutationId>(3);
            request.compensate = Id<SaveRepositoryMutationId>(4);
            host.shared.front() = std::byte{77};
            const auto plan = Plan::Prepare(host, request, Cut(a), Cut(b));
            REQUIRE(plan.HasValue());
            const auto first = Complete(*shared, plan.Value().SubmitFirst(*shared, host));
            REQUIRE(first.status == Status::Published);
            const SaveRepositoryAccountReceipt receipt{request.first, first};
            CHECK(plan.Value().SubmitCharacter(*realm, *shared, host, {request.second, first}).HasError());
            const auto second = Complete(*realm, plan.Value().SubmitCharacter(*realm, *shared, host, receipt));
            REQUIRE(second.status == Status::Capacity);
            auto uncertain = second;
            uncertain.commit = SaveOperationCommitOutcome::Unknown;
            CHECK(plan.Value().Compensate(*shared, *realm, host, receipt, {request.second, uncertain}).HasError());
            const auto undone = Complete(*shared, plan.Value().Compensate(*shared, *realm, host, receipt, {request.second, second}));
            REQUIRE(undone.status == Status::Published);
            const auto after = Page(*shared);
            REQUIRE(after.records.size() == 1);
            CHECK(after.records.front().bytes == a.records.front().bytes);
            const auto stillWorld = Page(*realm);
            REQUIRE(stillWorld.records.size() == 1);
            CHECK(stillWorld.records.front().key == world.key);
            // The first acknowledgement no longer proves current progression after compensation.
            CHECK(plan.Value().SubmitCharacter(*realm, *shared, host, receipt).HasError());
            CHECK(realm->Health().outstanding == 0);
        }
    }  // namespace
}  // namespace Horo::Runtime
