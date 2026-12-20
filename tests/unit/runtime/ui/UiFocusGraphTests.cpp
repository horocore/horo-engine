#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiFocusGraph.h"
#include "support/AllocationProbe.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <span>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename Identity> Identity Stable(const std::uint8_t marker) {
            SerializedUiId bytes{};
            bytes.back() = marker;
            const auto result = Identity::Create(bytes);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        UiOwnershipGeneration Owner(const std::uint64_t value = 73) {
            const auto result = UiOwnershipGeneration::Create(value);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        template <typename Revision> Revision RevisionValue(const std::uint64_t value) {
            const auto result = Revision::Create(value);
            REQUIRE(result.HasValue());
            return result.Value();
        }

        UiFocusOwnerContext Context(const std::uint64_t ownerValue = 73, const std::uint64_t interaction = 3,
                                    const std::uint32_t layerSlot = 4) {
            const UiOwnershipGeneration owner = Owner(ownerValue);
            return {RuntimeUiInstanceId{owner, 1, 1},
                    UiCanvasInstanceId{owner, 2, 1},
                    Stable<UiDocumentId>(90),
                    RevisionValue<UiDocumentRevision>(1),
                    RevisionValue<UiRuntimeTreeRevision>(1),
                    RevisionValue<UiInteractionRevision>(interaction),
                    UiFocusScope{UiFocusPlayerId{owner, 3, 1}, UiFocusPresentationLayerId{owner, layerSlot, 1}}};
        }

        UiFocusGraphDescriptor Descriptor(const UiFocusOwnerContext &owner = Context(), const UiElementId defaultFocus = {}) {
            return {owner, defaultFocus, UiFocusRecoveryPolicy::AncestorThenDefaultThenFirst, 8, 4, 4};
        }

        UiFocusNodeDescriptor Node(const UiOwnershipGeneration owner, const std::uint32_t slot, const std::uint8_t id,
                                   const UiElementId parent = {}, const bool focusable = true) {
            return {UiElementHandle{owner, slot, 1},
                    Stable<UiElementId>(id),
                    parent,
                    {},
                    UiFocusBringIntoViewPolicy::Nearest,
                    focusable,
                    true,
                    true};
        }

        UiFocusGraph CreateGraph(const UiFocusGraphDescriptor &descriptor, const std::span<const UiFocusNodeDescriptor> nodes) {
            auto result = UiFocusGraph::Create(descriptor, nodes);
            REQUIRE(result.HasValue());
            return std::move(result).Value();
        }

        std::array<UiFocusNodeDescriptor, 3> BasicNodes(const UiOwnershipGeneration owner) {
            const UiElementId root = Stable<UiElementId>(1);
            const UiElementId first = Stable<UiElementId>(2);
            const UiElementId second = Stable<UiElementId>(3);
            std::array nodes{Node(owner, 10, 1, {}, false), Node(owner, 11, 2, root), Node(owner, 12, 3, root)};
            nodes[1].links.targets[0] = second;
            nodes[2].links.targets[1] = first;
            return nodes;
        }

        std::array<UiFocusNodeDescriptor, 6> ModalNodes(const UiOwnershipGeneration owner) {
            const UiElementId root = Stable<UiElementId>(1);
            const UiElementId modalRoot = Stable<UiElementId>(4);
            const UiElementId modalFirst = Stable<UiElementId>(5);
            const UiElementId modalSecond = Stable<UiElementId>(6);
            std::array nodes{Node(owner, 10, 1, {}, false),   Node(owner, 11, 2, root),      Node(owner, 12, 3, root),
                             Node(owner, 13, 4, root, false), Node(owner, 14, 5, modalRoot), Node(owner, 15, 6, modalRoot)};
            nodes[4].links.targets[0] = modalSecond;
            nodes[5].links.targets[1] = modalFirst;
            return nodes;
        }

        void ExpectError(const Result<void> &result, const ErrorCodeDescriptor &expected) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == expected.code.Value());
        }

        template <typename T> void ExpectError(const Result<T> &result, const ErrorCodeDescriptor &expected) {
            REQUIRE(result.HasError());
            CHECK(result.ErrorValue().code.Value() == expected.code.Value());
        }

        /** @brief Retain the authored nodes and their actual focused graph together for replacement/restoration tests. */
        struct RestorationRig final {
            std::array<UiFocusNodeDescriptor, 3> nodes{BasicNodes(Owner())};
            UiFocusGraph graph{CreateGraph(Descriptor(Context(), Stable<UiElementId>(2)), nodes)};

            RestorationRig() {
                REQUIRE(graph.SetFocus(nodes[2].element).HasValue());
            }
        };

        TEST_CASE("Stable focus restoration resolves new handles and rejects foreign or future evidence", "[runtime_ui][focus][restore]") {
            RestorationRig rig;
            auto &graph = rig.graph;
            auto &nodes = rig.nodes;
            const auto before = ::Horo::Tests::AllocationProbe::Count();
            const auto saved = graph.CaptureRestoration();
            const auto after = ::Horo::Tests::AllocationProbe::Count();
            REQUIRE(saved.HasValue());
            CHECK(after == before);
            REQUIRE(graph.ClearFocus().HasValue());
            for (auto &node : nodes)
                ++node.element.generation;
            REQUIRE(graph.Reload(Descriptor(Context(73, 4), Stable<UiElementId>(2)), nodes).HasValue());
            const auto restored = graph.Restore(saved.Value());
            REQUIRE(restored.HasValue());
            REQUIRE(restored.Value().current);
            CHECK(restored.Value().current->element == nodes[2].element);
            auto foreign = saved.Value();
            foreign.source.scope.presentationLayer.slot = 99;
            ExpectError(graph.Restore(foreign), UiErrors::FocusScopeMismatch);
            auto future = saved.Value();
            future.source.interaction = RevisionValue<UiInteractionRevision>(99);
            ExpectError(graph.Restore(future), UiErrors::FocusSourceStale);
            CHECK(graph.CurrentFocus().Value()->element == nodes[2].element);
        }

        TEST_CASE("Focus restoration rejects impossible ancestor paths without moving focus", "[runtime_ui][focus][restore]") {
            RestorationRig rig;
            auto path = rig.graph.CaptureRestoration().Value();
            REQUIRE(path.ancestorCount == 1);
            REQUIRE(rig.graph.SetFocus(rig.nodes[1].element).HasValue());
            SECTION("an unfocused capture cannot have a parent") {
                path.focused = {};
                path.ancestors[0] = rig.nodes[2].id;
            }
            SECTION("an ancestor identity cannot be empty") {
                path.ancestors[0] = {};
            }
            SECTION("the focused node cannot be its own ancestor") {
                path.ancestors[0] = path.focused;
            }
            SECTION("no ancestor can recur in the same path") {
                path.ancestors[1] = path.ancestors[0];
                path.ancestorCount = 2;
            }
            SECTION("the depth bound includes the focused node") {
                path.ancestorCount = MaximumUiFocusGraphDepth;
                for (std::uint32_t index = 0; index < path.ancestorCount; ++index)
                    path.ancestors[index] = Stable<UiElementId>(static_cast<std::uint8_t>(index + 10));
            }
            ExpectError(rig.graph.Restore(path), UiErrors::FocusInvalid);
            const auto current = rig.graph.CurrentFocus();
            REQUIRE(current.HasValue());
            REQUIRE(current.Value());
            CHECK(current.Value()->element == rig.nodes[1].element);
        }

        TEST_CASE("Stable focus restoration uses actual invalid-target fallback and fails closed after retirement",
                  "[runtime_ui][focus][restore]") {
            RestorationRig rig;
            auto &graph = rig.graph;
            auto &nodes = rig.nodes;
            const auto saved = graph.CaptureRestoration().Value();
            nodes[2].enabled = false;
            REQUIRE(graph.Reload(Descriptor(Context(73, 4), Stable<UiElementId>(2)), nodes).HasValue());
            const auto before = ::Horo::Tests::AllocationProbe::Count();
            const auto restored = graph.Restore(saved);
            const auto after = ::Horo::Tests::AllocationProbe::Count();
            REQUIRE(restored.HasValue());
            CHECK(after == before);
            CHECK(restored.Value().current->id == Stable<UiElementId>(2));
            auto malformed = saved;
            malformed.ancestorCount = MaximumUiFocusGraphDepth + 1;
            ExpectError(graph.Restore(malformed), UiErrors::FocusInvalid);
            REQUIRE(graph.BeginRetirement().HasValue());
            ExpectError(graph.Restore(saved), UiErrors::FocusLifecycleUnavailable);
            ExpectError(graph.CaptureRestoration(), UiErrors::FocusLifecycleUnavailable);
            graph.Shutdown();
            graph.Shutdown();
            ExpectError(graph.Restore(saved), UiErrors::FocusLifecycleUnavailable);
        }

        TEST_CASE("Focus graph scopes defaults and explicit links without frame-hot allocation", "[runtime_ui][focus]") {
            const UiOwnershipGeneration owner = Owner();
            auto nodes = BasicNodes(owner);
            auto graph = CreateGraph(Descriptor(Context(), Stable<UiElementId>(2)), nodes);

            const auto initial = graph.CurrentFocus();
            REQUIRE(initial.HasValue());
            REQUIRE(initial.Value().has_value());
            CHECK(initial.Value()->id == Stable<UiElementId>(2));
            CHECK(graph.Owner().scope.player.has_value());
            CHECK(graph.State() == UiFocusGraphState::Active);

            const auto allocationsBefore = ::Horo::Tests::AllocationProbe::Count();
            const auto moved = graph.Move(UiNavigationDirection::Next);
            const auto allocationsAfter = ::Horo::Tests::AllocationProbe::Count();
            REQUIRE(moved.HasValue());
            CHECK(allocationsAfter == allocationsBefore);
            CHECK(moved.Value().kind == UiFocusChangeKind::FocusMoved);
            CHECK(moved.Value().reason == UiFocusChangeReason::Link);
            REQUIRE(moved.Value().current.has_value());
            CHECK(moved.Value().current->id == Stable<UiElementId>(3));
            REQUIRE(moved.Value().bringIntoView.has_value());
            CHECK(moved.Value().bringIntoView->target == *moved.Value().current);
            CHECK(moved.Value().IsValid());

            const auto noTarget = graph.Move(UiNavigationDirection::Up);
            REQUIRE(noTarget.HasValue());
            CHECK(noTarget.Value().kind == UiFocusChangeKind::NoTarget);
            CHECK(noTarget.Value().current == moved.Value().current);
            CHECK(noTarget.Value().IsValid());

            ExpectError(graph.Move(UiNavigationDirection::Submit), UiErrors::FocusInvalid);
            ExpectError(graph.SetFocus(UiElementHandle{Owner(74), 11, 1}), UiErrors::FocusSourceStale);
        }

        TEST_CASE("Focus graph traps modal scopes and restores newest valid focus", "[runtime_ui][focus][modal]") {
            const UiOwnershipGeneration owner = Owner();
            auto nodes = ModalNodes(owner);
            auto graph = CreateGraph(Descriptor(Context(), Stable<UiElementId>(2)), nodes);

            const UiFocusModalDescriptor modalDescriptor{nodes[3].element, nodes[3].id, nodes[4].id};
            const auto opened = graph.PushModal(modalDescriptor);
            REQUIRE(opened.HasValue());
            CHECK(opened.Value().IsValid());
            CHECK(opened.Value().change.reason == UiFocusChangeReason::ModalOpened);
            REQUIRE(opened.Value().change.current.has_value());
            CHECK(opened.Value().change.current->id == nodes[4].id);

            const auto snapshot = graph.Snapshot();
            REQUIRE(snapshot.HasValue());
            REQUIRE(snapshot.Value().activeModal.has_value());
            CHECK(snapshot.Value().activeModal.value() == opened.Value().modal);
            CHECK(snapshot.Value().modalDepth == 1);

            ExpectError(graph.SetFocus(nodes[1].element), UiErrors::FocusModalBoundaryViolation);
            const auto nestedOutside = graph.PushModal({nodes[1].element, nodes[1].id, nodes[1].id});
            ExpectError(nestedOutside, UiErrors::FocusModalBoundaryViolation);

            const auto modalMove = graph.Move(UiNavigationDirection::Next);
            REQUIRE(modalMove.HasValue());
            REQUIRE(modalMove.Value().current.has_value());
            CHECK(modalMove.Value().current->id == nodes[5].id);

            const auto closed = graph.PopModal(opened.Value().modal);
            REQUIRE(closed.HasValue());
            CHECK(closed.Value().reason == UiFocusChangeReason::ModalClosed);
            CHECK(closed.Value().kind == UiFocusChangeKind::FocusRecovered);
            REQUIRE(closed.Value().current.has_value());
            CHECK(closed.Value().current->id == nodes[1].id);
            ExpectError(graph.PopModal(opened.Value().modal), UiErrors::FocusModalStale);
        }

        TEST_CASE("Runtime UI modal focus stays within its player presentation scope", "[runtime_ui][focus][modal]") {
            const UiOwnershipGeneration owner = Owner();
            auto nodes = ModalNodes(owner);
            auto first = CreateGraph(Descriptor(Context(73, 3, 1), Stable<UiElementId>(2)), nodes);
            auto second = CreateGraph(Descriptor(Context(73, 3, 2), Stable<UiElementId>(3)), nodes);

            const auto opened = first.PushModal({nodes[3].element, nodes[3].id, nodes[4].id});
            REQUIRE(opened.HasValue());
            REQUIRE(first.CurrentFocus().HasValue());
            CHECK(first.CurrentFocus().Value()->id == nodes[4].id);
            REQUIRE(second.CurrentFocus().HasValue());
            CHECK(second.CurrentFocus().Value()->id == nodes[2].id);
            CHECK_FALSE(second.Snapshot().Value().activeModal.has_value());

            REQUIRE(first.PopModal(opened.Value().modal).HasValue());
            CHECK(first.CurrentFocus().Value()->id == nodes[1].id);
            CHECK(second.CurrentFocus().Value()->id == nodes[2].id);
        }

        TEST_CASE("Reload honors recovery policy when modal focus becomes unavailable", "[runtime_ui][focus][modal][reload]") {
            const auto initial = ModalNodes(Owner());
            auto nodes = initial;
            auto descriptor = Descriptor(Context(), nodes[1].id);
            descriptor.recovery = UiFocusRecoveryPolicy::Clear;
            SECTION("a hidden target clears focus without activating the modal default") {
                nodes[4].visible = false;
            }
            SECTION("a disabled target recovers to the first eligible element inside the trap") {
                descriptor.recovery = UiFocusRecoveryPolicy::FirstFocusable;
                nodes[3].focusable = true;
                nodes[4].enabled = false;
            }
            auto graph = CreateGraph(descriptor, initial);
            const auto opened = graph.PushModal({nodes[3].element, nodes[3].id, nodes[5].id});
            REQUIRE(opened.HasValue());
            REQUIRE(graph.SetFocus(nodes[4].element).HasValue());

            descriptor.owner = Context(73, 4);
            const auto change = graph.Reload(descriptor, nodes);
            REQUIRE(change.HasValue());
            if (descriptor.recovery == UiFocusRecoveryPolicy::Clear) {
                CHECK(change.Value().kind == UiFocusChangeKind::FocusCleared);
                CHECK_FALSE(change.Value().current);
                CHECK_FALSE(change.Value().bringIntoView);
            } else {
                REQUIRE(change.Value().current);
                CHECK(change.Value().current->id == nodes[3].id);
            }
            ExpectError(graph.SetFocus(nodes[1].element), UiErrors::FocusModalBoundaryViolation);
            const auto closed = graph.PopModal(opened.Value().modal);
            REQUIRE(closed.HasValue());
            REQUIRE(closed.Value().current);
            CHECK(closed.Value().current->id == nodes[1].id);
        }

        TEST_CASE("Reload preserves only the nested modal chain still contained by its parents", "[runtime_ui][focus][modal][reload]") {
            auto nodes = ModalNodes(Owner());
            auto graph = CreateGraph(Descriptor(Context(), nodes[1].id), nodes);
            const auto outer = graph.PushModal({nodes[3].element, nodes[3].id, nodes[4].id});
            REQUIRE(outer.HasValue());
            const auto inner = graph.PushModal({nodes[5].element, nodes[5].id, nodes[5].id});
            REQUIRE(inner.HasValue());
            auto replacement = Descriptor(Context(73, 4), nodes[1].id);

            SECTION("Moving a nested root outside its parent retires the inner trap") {
                nodes[5].parent = nodes[0].id;
                const auto reload = graph.Reload(replacement, nodes);
                REQUIRE(reload.HasValue());
                REQUIRE(reload.Value().current.has_value());
                CHECK(reload.Value().current->id == nodes[4].id);
                ExpectError(graph.SetFocus(nodes[5].element), UiErrors::FocusModalBoundaryViolation);
                ExpectError(graph.PopModal(inner.Value().modal), UiErrors::FocusModalStale);
            }
            SECTION("An intact chain retains both activations") {
                REQUIRE(graph.Reload(replacement, nodes).HasValue());
                ExpectError(graph.SetFocus(nodes[4].element), UiErrors::FocusModalBoundaryViolation);
                REQUIRE(graph.PopModal(inner.Value().modal).HasValue());
            }
            SECTION("Capacity reductions must leave room for every active modal") {
                replacement.modalCapacity = 1;
                ExpectError(graph.Reload(replacement, nodes), UiErrors::FocusModalCapacityExceeded);
                REQUIRE(graph.PopModal(inner.Value().modal).HasValue());
                REQUIRE(graph.Reload(replacement, nodes).HasValue());
                ExpectError(graph.PushModal({nodes[5].element, nodes[5].id, nodes[5].id}), UiErrors::FocusModalCapacityExceeded);
            }
            const auto snapshot = graph.Snapshot();
            REQUIRE(snapshot.HasValue());
            CHECK(snapshot.Value().modalDepth == 1);
            CHECK(snapshot.Value().activeModal == outer.Value().modal);
            const auto closed = graph.PopModal(outer.Value().modal);
            REQUIRE(closed.HasValue());
            REQUIRE(closed.Value().current.has_value());
            CHECK(closed.Value().current->id == nodes[1].id);
        }

        TEST_CASE("Focus graph reload reconciles stable IDs transactionally and fences stale revisions", "[runtime_ui][focus][reload]") {
            const UiOwnershipGeneration owner = Owner();
            auto nodes = BasicNodes(owner);
            auto graph = CreateGraph(Descriptor(Context(), Stable<UiElementId>(2)), nodes);
            REQUIRE(graph.SetFocus(nodes[2].element).HasValue());

            auto replacement = BasicNodes(owner);
            replacement[2].element.slot = 22;
            replacement[1].element.slot = 21;
            auto reloadDescriptor = Descriptor(Context(73, 4), Stable<UiElementId>(2));
            const auto reloaded = graph.Reload(reloadDescriptor, replacement);
            REQUIRE(reloaded.HasValue());
            CHECK(reloaded.Value().reason == UiFocusChangeReason::Reload);
            CHECK(reloaded.Value().kind == UiFocusChangeKind::FocusRecovered);
            REQUIRE(reloaded.Value().current.has_value());
            CHECK(reloaded.Value().current->id == Stable<UiElementId>(3));
            CHECK(reloaded.Value().current->element.slot == 22);

            auto missing = BasicNodes(owner);
            missing[2].id = Stable<UiElementId>(7);
            missing[2].parent = missing[0].id;
            const auto recovered = graph.Reload(Descriptor(Context(73, 5), Stable<UiElementId>(2)), missing);
            REQUIRE(recovered.HasValue());
            REQUIRE(recovered.Value().current.has_value());
            CHECK(recovered.Value().current->id == Stable<UiElementId>(2));

            const auto beforeFailure = graph.CurrentFocus();
            REQUIRE(beforeFailure.HasValue());
            auto malformed = missing;
            malformed[2].id = malformed[1].id;
            ExpectError(graph.Reload(Descriptor(Context(73, 6), Stable<UiElementId>(2)), malformed), UiErrors::FocusInvalid);
            const auto afterFailure = graph.CurrentFocus();
            REQUIRE(afterFailure.HasValue());
            CHECK(afterFailure.Value() == beforeFailure.Value());

            ExpectError(graph.Reload(Descriptor(Context(73, 4), Stable<UiElementId>(2)), missing), UiErrors::FocusSourceStale);
        }

        TEST_CASE("Focus graph closes admission and releases retained candidate state", "[runtime_ui][focus][lifecycle]") {
            const UiOwnershipGeneration owner = Owner();
            auto nodes = BasicNodes(owner);
            auto graph = CreateGraph(Descriptor(Context(), Stable<UiElementId>(2)), nodes);
            REQUIRE(graph.BeginRetirement().HasValue());
            CHECK(graph.State() == UiFocusGraphState::Retiring);
            ExpectError(graph.CurrentFocus(), UiErrors::FocusLifecycleUnavailable);
            ExpectError(graph.SetFocus(nodes[1].element), UiErrors::FocusLifecycleUnavailable);
            graph.Shutdown();
            graph.Shutdown();
            CHECK(graph.State() == UiFocusGraphState::Stopped);
            ExpectError(graph.Snapshot(), UiErrors::FocusLifecycleUnavailable);
        }

        TEST_CASE("Focus graph rejects malformed and over-capacity candidates", "[runtime_ui][focus][validation]") {
            const UiOwnershipGeneration owner = Owner();
            auto nodes = BasicNodes(owner);
            auto descriptor = Descriptor(Context(), Stable<UiElementId>(2));
            descriptor.nodeCapacity = 2;
            ExpectError(UiFocusGraph::Create(descriptor, nodes), UiErrors::FocusCapacityExceeded);

            auto invalid = BasicNodes(owner);
            invalid[2].parent = Stable<UiElementId>(99);
            ExpectError(UiFocusGraph::Create(Descriptor(Context(), Stable<UiElementId>(2)), invalid), UiErrors::FocusInvalid);
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
