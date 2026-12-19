#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiScreenStack.h"
#include "support/AllocationProbe.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <optional>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename Id> Id AuthoredId(const std::uint8_t marker) {
            SerializedUiId bytes{};
            bytes.back() = marker;
            return Id::Create(bytes).Value();
        }

        UiOwnershipGeneration Owner(const std::uint64_t value = 73) {
            return UiOwnershipGeneration::Create(value).Value();
        }

        UiRouteStackId Stack(const UiOwnershipGeneration owner = Owner()) {
            return {owner, 1, 1};
        }

        UiRouteMetadata Route(const std::uint8_t marker, const UiPresentationBand band = UiPresentationBand::Screen) {
            return {AuthoredId<UiRouteId>(marker), band, marker, marker == 3};
        }

        UiScreenStack MakeStack(const std::uint32_t capacity = 4) {
            const std::array definitions{Route(1), Route(2), Route(3, UiPresentationBand::Modal)};
            auto stack = UiScreenStack::Create({Owner(), Stack(), definitions, capacity});
            REQUIRE(stack.HasValue());
            return std::move(stack).Value();
        }

        UiActionRouter MakeRouteActions() {
            const auto owner = Owner();
            const UiActionOwnerContext context{{owner, 1, 1},
                                               {owner, 2, 1},
                                               AuthoredId<UiDocumentId>(1),
                                               UiDocumentRevision::Create(1).Value(),
                                               UiRuntimeTreeRevision::Create(2).Value(),
                                               UiInteractionRevision::Create(3).Value()};
            auto router = UiActionRouter::Create({context, 4});
            REQUIRE(router.HasValue());
            return std::move(router).Value();
        }

        void AttachTopActions(UiScreenStack &stack) {
            REQUIRE(stack.Top().has_value());
            REQUIRE(stack.AttachActions(stack.Top()->id, MakeRouteActions()).HasValue());
        }

        template <typename T> void ExpectError(const Result<T> &result, const ErrorCodeDescriptor &expected) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == expected.code.Value());
        }

        void RequireCommitted(const Result<UiRouteOperationResult> &result, const UiRouteOperationKind kind) {
            REQUIRE(result.HasValue());
            CHECK(result.Value().kind == kind);
            CHECK(result.Value().outcome == UiRouteOperationOutcome::Committed);
            CHECK(result.Value().IsTerminal());
            REQUIRE(result.Value().Validate().HasValue());
        }

        TEST_CASE("Route stack descriptors and guards remain owner-scoped and typed", "[runtime_ui][screen_stack][identity]") {
            const auto owner = Owner();
            const std::array definitions{Route(1)};
            auto stack = UiScreenStack::Create({owner, Stack(owner), definitions, 1});
            REQUIRE(stack.HasValue());
            auto screenStack = std::move(stack).Value();

            const auto emptyGuard = screenStack.Guard();
            REQUIRE(emptyGuard.HasValue());
            CHECK(emptyGuard.Value().IsValid());
            CHECK_FALSE(emptyGuard.Value().top.has_value());

            const auto malformed = UiRouteStackGuard::Create({}, UiRouteStackRevision::Create(1).Value());
            ExpectError(malformed, UiErrors::RouteOperationInvalid);

            const std::array duplicateDefinitions{Route(1), Route(1)};
            ExpectError(UiScreenStack::Create({owner, Stack(owner), duplicateDefinitions, 2}), UiErrors::RouteStackInvalid);
            ExpectError(UiScreenStack::Create({owner, Stack(Owner(74)), definitions, 1}), UiErrors::RouteStackInvalid);
        }

        TEST_CASE("Partial stack identities cannot silently disable guarded navigation", "[runtime_ui][screen_stack][identity]") {
            auto stack = MakeStack();
            RequireCommitted(stack.Push(Route(1).id), UiRouteOperationKind::Push);
            const auto prior = stack.Guard().Value();
            UiRouteStackGuard partial;
            partial.stack = Stack();
            SECTION("missing generation") {
                partial.stack.generation = 0;
            }
            SECTION("missing ownership") {
                partial.stack.ownership = {};
            }
            CHECK_FALSE(partial.IsEmpty());
            ExpectError(stack.Clear(partial), UiErrors::RouteOperationInvalid);
            CHECK(stack.Guard().Value() == prior);
            RequireCommitted(stack.Clear(), UiRouteOperationKind::Clear);
        }

        TEST_CASE("Push, pop, replace, back, clear, and guarded navigation commit atomically", "[runtime_ui][screen_stack][operations]") {
            auto stack = MakeStack();
            const auto first = stack.Push(AuthoredId<UiRouteId>(1));
            RequireCommitted(first, UiRouteOperationKind::Push);
            REQUIRE(stack.Top().has_value());
            const auto firstInstance = stack.Top()->id;
            CHECK(stack.Top()->metadata.id == AuthoredId<UiRouteId>(1));
            CHECK(stack.Top()->visibility == UiRouteVisibilityState::Visible);

            const auto second = stack.Push(AuthoredId<UiRouteId>(2));
            RequireCommitted(second, UiRouteOperationKind::Push);
            REQUIRE(stack.Size() == 2);
            CHECK(stack.Routes()[0].visibility == UiRouteVisibilityState::Covered);
            CHECK(stack.Routes()[1].visibility == UiRouteVisibilityState::Visible);

            const auto guarded = stack.Guard();
            REQUIRE(guarded.HasValue());
            const auto backed = stack.Back(guarded.Value());
            RequireCommitted(backed, UiRouteOperationKind::Back);
            REQUIRE(stack.Top().has_value());
            CHECK(stack.Top()->id == firstInstance);

            const auto replaced = stack.Replace(AuthoredId<UiRouteId>(3));
            RequireCommitted(replaced, UiRouteOperationKind::Replace);
            REQUIRE(stack.Top().has_value());
            CHECK(stack.Top()->metadata.id == AuthoredId<UiRouteId>(3));
            CHECK(stack.Top()->id != firstInstance);
            CHECK(stack.Top()->visibility == UiRouteVisibilityState::Visible);

            const auto popped = stack.Pop();
            RequireCommitted(popped, UiRouteOperationKind::Pop);
            CHECK(stack.Empty());

            const auto clearedEmpty = stack.Clear();
            RequireCommitted(clearedEmpty, UiRouteOperationKind::Clear);
            CHECK(stack.Empty());

            REQUIRE(stack.Push(AuthoredId<UiRouteId>(1)).HasValue());
            const auto cleared = stack.Clear();
            RequireCommitted(cleared, UiRouteOperationKind::Clear);
            CHECK(stack.Empty());
        }

        TEST_CASE("Stale guards reject without mutating the last-good stack", "[runtime_ui][screen_stack][stale]") {
            auto stack = MakeStack();
            REQUIRE(stack.Push(AuthoredId<UiRouteId>(1)).HasValue());
            const auto guard = stack.Guard();
            REQUIRE(guard.HasValue());
            const auto accepted = stack.Push(AuthoredId<UiRouteId>(2));
            RequireCommitted(accepted, UiRouteOperationKind::Push);

            const auto stale = stack.Push(AuthoredId<UiRouteId>(3), guard.Value());
            REQUIRE(stale.HasValue());
            CHECK(stale.Value().outcome == UiRouteOperationOutcome::Rejected);
            CHECK(stale.Value().rejection == UiRouteOperationRejection::GuardMismatch);
            CHECK(stale.Value().IsTerminal());
            REQUIRE(stale.Value().Validate().HasValue());
            CHECK(stack.Size() == 2);
            CHECK(stack.Top()->metadata.id == AuthoredId<UiRouteId>(2));
            CHECK(stack.Revision() == accepted.Value().revision);
        }

        TEST_CASE("Prepared transactions preserve state on cancel and reject reentrancy", "[runtime_ui][screen_stack][transaction]") {
            auto stack = MakeStack(2);
            auto prepared = stack.Prepare(UiRouteOperationRequest::Push(AuthoredId<UiRouteId>(1)));
            REQUIRE(prepared.HasValue());
            auto transaction = std::move(prepared).Value();
            CHECK(stack.Empty());
            ExpectError(stack.Push(AuthoredId<UiRouteId>(2)), UiErrors::RouteOperationReentrant);

            const auto cancelled = transaction.Cancel();
            REQUIRE(cancelled.HasValue());
            CHECK(cancelled.Value().outcome == UiRouteOperationOutcome::Rejected);
            CHECK(cancelled.Value().rejection == UiRouteOperationRejection::Cancelled);
            CHECK(stack.Empty());
            ExpectError(transaction.Commit(), UiErrors::RouteOperationAlreadyCompleted);

            auto committed = stack.Prepare(UiRouteOperationRequest::Push(AuthoredId<UiRouteId>(1)));
            REQUIRE(committed.HasValue());
            const auto result = std::move(committed).Value().Commit();
            RequireCommitted(result, UiRouteOperationKind::Push);
            CHECK(stack.Size() == 1);
        }

        TEST_CASE("Pending transactions remain fenced after owner shutdown", "[runtime_ui][screen_stack][lifetime]") {
            std::optional<UiScreenStack::Transaction> transaction;
            {
                auto stack = MakeStack();
                auto prepared = stack.Prepare(UiRouteOperationRequest::Push(AuthoredId<UiRouteId>(1)));
                REQUIRE(prepared.HasValue());
                transaction.emplace(std::move(prepared).Value());
            }

            REQUIRE(transaction.has_value());
            ExpectError(transaction->Commit(), UiErrors::RouteOperationLifecycleUnavailable);
            ExpectError(transaction->Cancel(), UiErrors::RouteOperationAlreadyCompleted);
        }

        TEST_CASE("Route stack steady-state operations do not allocate and lifecycle closes admission",
                  "[runtime_ui][screen_stack][lifecycle]") {
            auto stack = MakeStack(2);
            const auto before = ::Horo::Tests::AllocationProbe::Count();
            const auto pushed = stack.Push(AuthoredId<UiRouteId>(1));
            const auto after = ::Horo::Tests::AllocationProbe::Count();
            RequireCommitted(pushed, UiRouteOperationKind::Push);
            CHECK(after == before);
            REQUIRE(stack.Top().has_value());
            const auto retainedRoute = stack.Top()->metadata.id;

            REQUIRE(stack.BeginRetirement().HasValue());
            ExpectError(stack.Push(AuthoredId<UiRouteId>(2)), UiErrors::RouteOperationLifecycleUnavailable);
            CHECK(stack.Size() == 1);
            CHECK(stack.Top()->metadata.id == retainedRoute);
            stack.Shutdown();
            stack.Shutdown();
            CHECK(stack.State() == UiScreenStackState::Stopped);
            CHECK(stack.Empty());
            ExpectError(stack.Guard(), UiErrors::RouteOperationLifecycleUnavailable);
        }

        TEST_CASE("Unknown routes and capacity are terminal rejections", "[runtime_ui][screen_stack][failure]") {
            auto stack = MakeStack(1);
            const auto unknown = stack.Push(AuthoredId<UiRouteId>(99));
            REQUIRE(unknown.HasValue());
            CHECK(unknown.Value().rejection == UiRouteOperationRejection::NotFound);
            CHECK(stack.Empty());

            REQUIRE(stack.Push(AuthoredId<UiRouteId>(1)).HasValue());
            const auto full = stack.Push(AuthoredId<UiRouteId>(2));
            REQUIRE(full.HasValue());
            CHECK(full.Value().rejection == UiRouteOperationRejection::Capacity);
            CHECK(stack.Size() == 1);
        }

        TEST_CASE("Route removal publishes without allocating or reclaiming attached routers", "[runtime_ui][screen_stack][retirement]") {
            auto stack = MakeStack();
            REQUIRE(stack.Push(AuthoredId<UiRouteId>(1)).HasValue());
            const auto bottom = stack.Top()->id;
            REQUIRE(stack.Push(AuthoredId<UiRouteId>(2)).HasValue());
            const auto top = stack.Top()->id;
            // Attach in reverse route order so popping erases a non-final actions-vector entry.
            AttachTopActions(stack);
            REQUIRE(stack.AttachActions(bottom, MakeRouteActions()).HasValue());
            auto prepared = stack.Prepare(UiRouteOperationRequest::Pop());
            REQUIRE(prepared.HasValue());
            auto transaction = std::move(prepared).Value();
            const auto allocations = ::Horo::Tests::AllocationProbe::Count();
            const auto frees = ::Horo::Tests::AllocationProbe::FreeCount();
            const auto popped = transaction.Commit();
            const auto afterAllocations = ::Horo::Tests::AllocationProbe::Count();
            const auto afterFrees = ::Horo::Tests::AllocationProbe::FreeCount();
            RequireCommitted(popped, UiRouteOperationKind::Pop);
            CHECK(afterAllocations == allocations);
            CHECK(afterFrees == frees);
            CHECK(stack.Actions(top) == nullptr);
            REQUIRE(stack.Actions(bottom) != nullptr);
            CHECK(stack.Actions(bottom)->State() == UiActionRouterState::Active);
            const auto beforeDrain = ::Horo::Tests::AllocationProbe::FreeCount();
            const auto drained = stack.DrainRetiredActions();
            const auto afterDrain = ::Horo::Tests::AllocationProbe::FreeCount();
            REQUIRE(drained.HasValue());
            CHECK(drained.Value() == 1);
            CHECK(afterDrain > beforeDrain);
        }

        TEST_CASE("Deferred route retirement capacity rejects atomically and draining permits retry",
                  "[runtime_ui][screen_stack][retirement][capacity]") {
            const std::array definitions{Route(1), Route(2)};
            auto created = UiScreenStack::Create({Owner(), Stack(), definitions, 2, 0, 1});
            REQUIRE(created.HasValue());
            auto stack = std::move(created).Value();
            REQUIRE(stack.Push(AuthoredId<UiRouteId>(1)).HasValue());
            AttachTopActions(stack);
            RequireCommitted(stack.Replace(AuthoredId<UiRouteId>(2)), UiRouteOperationKind::Replace);
            AttachTopActions(stack);
            const auto revision = stack.Revision();
            const auto route = stack.Top()->id;
            const auto rejected = stack.Clear();
            REQUIRE(rejected.HasValue());
            CHECK(rejected.Value().rejection == UiRouteOperationRejection::Capacity);
            CHECK(stack.Revision() == revision);
            REQUIRE(stack.Top().has_value());
            CHECK(stack.Top()->id == route);
            REQUIRE(stack.Actions(route) != nullptr);
            CHECK(stack.Actions(route)->State() == UiActionRouterState::Active);
            const auto drained = stack.DrainRetiredActions();
            REQUIRE(drained.HasValue());
            CHECK(drained.Value() == 1);
            RequireCommitted(stack.Clear(), UiRouteOperationKind::Clear);
            CHECK(stack.Empty());
            const auto finalDrain = stack.DrainRetiredActions();
            REQUIRE(finalDrain.HasValue());
            CHECK(finalDrain.Value() == 1);
        }

        TEST_CASE("Replace and clear retain every retired router until quiescent drain",
                  "[runtime_ui][screen_stack][retirement][publication]") {
            auto stack = MakeStack();
            REQUIRE(stack.Push(AuthoredId<UiRouteId>(1)).HasValue());
            AttachTopActions(stack);
            REQUIRE(stack.Push(AuthoredId<UiRouteId>(2)).HasValue());
            AttachTopActions(stack);
            auto request = UiRouteOperationRequest::Clear();
            std::size_t expectedRetired = 2;
            SECTION("replace only the attached top") {
                request = UiRouteOperationRequest::Replace(AuthoredId<UiRouteId>(3));
                expectedRetired = 1;
            }
            SECTION("clear all attached routes") {}
            auto prepared = stack.Prepare(request);
            REQUIRE(prepared.HasValue());
            auto transaction = std::move(prepared).Value();
            ExpectError(stack.DrainRetiredActions(), UiErrors::RouteOperationReentrant);
            const auto allocations = ::Horo::Tests::AllocationProbe::Count();
            const auto frees = ::Horo::Tests::AllocationProbe::FreeCount();
            const auto committed = transaction.Commit();
            const auto afterAllocations = ::Horo::Tests::AllocationProbe::Count();
            const auto afterFrees = ::Horo::Tests::AllocationProbe::FreeCount();
            RequireCommitted(committed, request.kind);
            CHECK(afterAllocations == allocations);
            CHECK(afterFrees == frees);
            const auto drained = stack.DrainRetiredActions();
            REQUIRE(drained.HasValue());
            CHECK(drained.Value() == expectedRetired);
        }

        TEST_CASE("Shutdown closes held route transactions before router reclamation", "[runtime_ui][screen_stack][retirement][shutdown]") {
            auto stack = MakeStack();
            REQUIRE(stack.Push(AuthoredId<UiRouteId>(1)).HasValue());
            AttachTopActions(stack);
            auto prepared = stack.Prepare(UiRouteOperationRequest::Clear());
            REQUIRE(prepared.HasValue());
            auto transaction = std::move(prepared).Value();
            const auto allocations = ::Horo::Tests::AllocationProbe::Count();
            const auto frees = ::Horo::Tests::AllocationProbe::FreeCount();
            stack.Shutdown();
            const auto afterAllocations = ::Horo::Tests::AllocationProbe::Count();
            const auto afterFrees = ::Horo::Tests::AllocationProbe::FreeCount();
            CHECK(afterAllocations == allocations);
            CHECK(afterFrees == frees);
            CHECK(stack.Empty());
            ExpectError(transaction.Commit(), UiErrors::RouteOperationLifecycleUnavailable);
            const auto drained = stack.DrainRetiredActions();
            REQUIRE(drained.HasValue());
            CHECK(drained.Value() == 1);
            const auto again = stack.DrainRetiredActions();
            REQUIRE(again.HasValue());
            CHECK(again.Value() == 0);
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
