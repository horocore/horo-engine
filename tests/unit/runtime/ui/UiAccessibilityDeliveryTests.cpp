#include "UiAccessibilityTestUtils.h"

#include <algorithm>
#include <catch2/generators/catch_generators.hpp>

namespace Horo::Runtime::Ui {
    namespace {
        std::array<UiFocusNodeDescriptor, 5> FocusNodes(const UiElementTree &tree, const std::array<std::uint8_t, 5> order) {
            std::array<UiFocusNodeDescriptor, 5> nodes{};
            for (std::size_t index = 0; index < order.size(); ++index) {
                auto &node = nodes[index];
                node.id = Stable<UiElementId>(order[index]);
                node.element = tree.Find(node.id).Value();
                const auto parent = Stable<UiElementId>(order[index] == 4 ? 5 : 1);
                node.parent = order[index] == 1 ? UiElementId{} : parent;
                node.focusable = order[index] == 3 || order[index] == 4;
                if (order[index] == 4)
                    node.links.targets[0] = Stable<UiElementId>(3);
            }
            return nodes;
        }

        UiFocusGraphDescriptor GraphDescriptor(const UiFocusOwnerContext &owner) {
            return {owner, Stable<UiElementId>(4), UiFocusRecoveryPolicy::AncestorThenDefaultThenFirst, 8, 4, 4};
        }

        UiFocusGraph Focus(const UiElementTree &tree, const std::uint32_t layer = 3, const std::optional<UiFocusPlayerId> player = {}) {
            const auto semantic = Descriptor(tree);
            const UiFocusOwnerContext owner{semantic.instance,
                                            semantic.canvas,
                                            semantic.document,
                                            semantic.documentRevision,
                                            semantic.treeRevision,
                                            semantic.interactionRevision,
                                            {player, {Owner(), layer, 1}}};
            const auto nodes = FocusNodes(tree, {1, 5, 4, 3, 2});
            auto graph = UiFocusGraph::Create(GraphDescriptor(owner), nodes);
            REQUIRE(graph.HasValue());
            return std::move(graph).Value();
        }

        UiAccessibilityAnnouncementInput Status(const UiAccessibilitySnapshot &snapshot, const std::uint64_t occurrence,
                                                const std::string_view text = "Ready") {
            return {{occurrence},
                    snapshot.Find(Stable<UiElementId>(4)).Value(),
                    UiAccessibilityAnnouncementPolicy::Polite,
                    {text, UiAccessibilityTextSource::ResolvedMessage},
                    UiAccessibilityAnnouncementKind::Status};
        }

        TEST_CASE("Accessibility reading and focus orders use the actual retained tree and interaction graph",
                  "[runtime_ui][accessibility][focus]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            auto extractor = MakeExtractor(tree, 3);
            ProjectionFixture fixture;
            fixture.nodes[2].state = UiAccessibilityStateFlag::Focusable | UiAccessibilityStateFlag::Focused;
            accessibilityAllocations.store(0);
            const auto result = extractor.Extract(tree, Descriptor(tree), fixture.View(), graph);
            const auto allocations = accessibilityAllocations.load();
            REQUIRE(result.HasValue());
            REQUIRE(allocations == 0);
            const auto first = result.Value();
            REQUIRE(first.ReadingOrder().size() == 4);
            REQUIRE(first.FocusOrder().size() == 2);
            REQUIRE(first.FocusOrder()[0] == first.Find(Stable<UiElementId>(4)).Value());
            REQUIRE(first.FocusOrder()[1] == first.Find(Stable<UiElementId>(3)).Value());
            REQUIRE(first.Get(first.FocusOrder()[0]).Value().state.Has(UiAccessibilityStateFlag::Focused));
            REQUIRE_FALSE(first.Get(first.FocusOrder()[1]).Value().state.Has(UiAccessibilityStateFlag::Focused));
            REQUIRE(*first.FocusOwner() == graph.Owner());
            REQUIRE(graph.Move(UiNavigationDirection::Next).HasValue());
            const auto moved = extractor.Extract(tree, Descriptor(tree, 2), fixture.View(), graph).Value();
            REQUIRE(moved.Get(moved.FocusOrder()[1]).Value().state.Has(UiAccessibilityStateFlag::Focused));
            REQUIRE(first.Get(first.FocusOrder()[0]).Value().state.Has(UiAccessibilityStateFlag::Focused));

            const auto modal = graph.PushModal({tree.Find(Stable<UiElementId>(5)).Value(), Stable<UiElementId>(5), Stable<UiElementId>(4)});
            REQUIRE(modal.HasValue());
            const auto covered = extractor.Extract(tree, Descriptor(tree, 3), fixture.View(), graph).Value();
            REQUIRE(covered.FocusState()->activeModal == modal.Value().modal);
            REQUIRE(covered.ReadingOrder().size() == 1);
            REQUIRE(covered.FocusOrder().size() == 1);
            REQUIRE(covered.Get(covered.Find(Stable<UiElementId>(3)).Value()).Value().exposure == UiAccessibilityExposure::Covered);
            graph.Shutdown();
            extractor.Close();
            tree.Shutdown();
            REQUIRE(first.ReadingOrder().size() == 4);
            REQUIRE(first.FocusOrder().size() == 2);
            REQUIRE(covered.ReadingOrder().size() == 1);
        }

        TEST_CASE("Accessibility changes report sequential reordering without a focus move",
                  "[runtime_ui][accessibility][focus][reference]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            auto extractor = MakeExtractor(tree, 3);
            auto publisher = MakePublisher(tree);
            ProjectionFixture fixture;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View(), graph).Value();
            REQUIRE(publisher.Publish(first).HasValue());

            auto owner = graph.Owner();
            owner.interaction = UiInteractionRevision::Create(8).Value();
            const auto nodes = FocusNodes(tree, {1, 2, 3, 5, 4});
            REQUIRE(graph.Reload(GraphDescriptor(owner), nodes).HasValue());
            auto source = Descriptor(tree, 2);
            source.interactionRevision = owner.interaction;
            const auto next = extractor.Extract(tree, source, fixture.View(), graph).Value();
            REQUIRE(next.FocusOrder().size() == 2);
            REQUIRE(first.FocusOrder().size() == 2);
            CHECK(next.FocusOrder()[0] == first.FocusOrder()[1]);
            CHECK(next.FocusOrder()[1] == first.FocusOrder()[0]);
            CHECK(next.FocusState()->focused == first.FocusState()->focused);
            CHECK(std::ranges::equal(first.ReadingOrder(), next.ReadingOrder()));

            accessibilityAllocations.store(0);
            const auto published = publisher.Publish(next);
            const auto allocations = accessibilityAllocations.load();
            REQUIRE(published.HasValue());
            CHECK(allocations == 0);
            REQUIRE(publisher.Changes().size() == 2);
            for (std::size_t index = 0; index < publisher.Changes().size(); ++index) {
                const auto &change = publisher.Changes()[index];
                CHECK(change.kind == UiAccessibilityChangeKind::Properties);
                CHECK(change.node == next.FocusOrder()[index]);
                CHECK(change.properties == static_cast<std::uint32_t>(UiAccessibilityProperty::FocusOrder));
            }
            source.semanticRevision = UiAccessibilitySemanticRevision::Create(3).Value();
            const auto replay = extractor.Extract(tree, source, fixture.View(), graph).Value();
            REQUIRE(publisher.Publish(replay).HasValue());
            CHECK(publisher.Changes().empty());
        }

        TEST_CASE("Accessibility actions retain the presented player and layer across identical tree revisions",
                  "[runtime_ui][accessibility][platform][focus]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            auto first = MakeExtractor(tree);
            auto second = MakeExtractor(tree);
            ProjectionFixture fixture;
            const auto source = Descriptor(tree);
            const auto snapshot = first.Extract(tree, source, fixture.View(), graph).Value();
            const auto target = snapshot.Find(Stable<UiElementId>(3)).Value();
            UiAccessibilityActionRequest request{source.instance,
                                                 source.canvas,
                                                 source.document,
                                                 source.documentRevision,
                                                 source.treeRevision,
                                                 source.interactionRevision,
                                                 source.semanticRevision,
                                                 target,
                                                 Action(1),
                                                 {},
                                                 graph.Owner().scope};
            const auto before = accessibilityAllocations.load();
            const auto accepted = ValidateUiAccessibilityActionRequest(snapshot, request);
            const auto after = accessibilityAllocations.load();
            REQUIRE(accepted.HasValue());
            CHECK(after == before);

            SECTION("another presentation layer has the same element and semantic revision") {
                auto other = Focus(tree, 4);
                const auto alternate = second.Extract(tree, source, fixture.View(), other).Value();
                RequireError(ValidateUiAccessibilityActionRequest(alternate, request), UiErrors::AccessibilityActionStale);
                request.audience = alternate.FocusOwner()->scope;
                REQUIRE(ValidateUiAccessibilityActionRequest(alternate, request).HasValue());
            }
            SECTION("the shared layer cannot act for an individual player") {
                auto personal = Focus(tree, 3, UiFocusPlayerId{Owner(), 2, 1});
                const auto alternate = second.Extract(tree, source, fixture.View(), personal).Value();
                RequireError(ValidateUiAccessibilityActionRequest(alternate, request), UiErrors::AccessibilityActionStale);
                request.audience = personal.Owner().scope;
                REQUIRE(ValidateUiAccessibilityActionRequest(alternate, request).HasValue());
                RequireError(ValidateUiAccessibilityActionRequest(snapshot, request), UiErrors::AccessibilityActionStale);
                request.audience->player = UiFocusPlayerId{Owner(), 2, 2};
                RequireError(ValidateUiAccessibilityActionRequest(alternate, request), UiErrors::AccessibilityActionStale);
            }
            SECTION("graph scope cannot be omitted or carried into a graphless publication") {
                const auto plain = second.Extract(tree, source, fixture.View()).Value();
                RequireError(ValidateUiAccessibilityActionRequest(plain, request), UiErrors::AccessibilityActionStale);
                request.audience.reset();
                RequireError(ValidateUiAccessibilityActionRequest(snapshot, request), UiErrors::AccessibilityActionStale);
                REQUIRE(ValidateUiAccessibilityActionRequest(plain, request).HasValue());
            }
        }

        TEST_CASE("Accessibility actions retain the presented modal activation even across extractor replacement",
                  "[runtime_ui][accessibility][platform]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            ProjectionFixture fixture;
            const auto source = Descriptor(tree);
            const UiFocusModalDescriptor modal{tree.Find(Stable<UiElementId>(5)).Value(), Stable<UiElementId>(5), Stable<UiElementId>(4)};
            const auto opened = graph.PushModal(modal).Value();
            const auto first = MakeExtractor(tree).Extract(tree, source, fixture.View(), graph).Value();
            const auto target = first.Find(Stable<UiElementId>(4)).Value();
            UiAccessibilityActionRequest request{source.instance,
                                                 source.canvas,
                                                 source.document,
                                                 source.documentRevision,
                                                 source.treeRevision,
                                                 source.interactionRevision,
                                                 source.semanticRevision,
                                                 target,
                                                 Action(4),
                                                 {},
                                                 graph.Owner().scope};
            RequireError(ValidateUiAccessibilityActionRequest(first, request), UiErrors::AccessibilityActionStale);
            request.activeModal = first.FocusState()->activeModal;
            REQUIRE(ValidateUiAccessibilityActionRequest(first, request).HasValue());

            REQUIRE(graph.PopModal(opened.modal).HasValue());
            const auto closed = MakeExtractor(tree).Extract(tree, source, fixture.View(), graph).Value();
            RequireError(ValidateUiAccessibilityActionRequest(closed, request), UiErrors::AccessibilityActionStale);
            const auto reopened = graph.PushModal(modal).Value();
            REQUIRE(reopened.modal != opened.modal);
            const auto second = MakeExtractor(tree).Extract(tree, source, fixture.View(), graph).Value();
            REQUIRE(second.Find(Stable<UiElementId>(4)).Value() == target);
            RequireError(ValidateUiAccessibilityActionRequest(second, request), UiErrors::AccessibilityActionStale);
            request.activeModal = second.FocusState()->activeModal;
            const auto before = accessibilityAllocations.load();
            const auto accepted = ValidateUiAccessibilityActionRequest(second, request);
            const auto after = accessibilityAllocations.load();
            REQUIRE(accepted.HasValue());
            CHECK(after == before);
            RequireError(ValidateUiAccessibilityActionRequest(first, request), UiErrors::AccessibilityActionStale);
        }

        TEST_CASE("An invalid modal fence cannot expose background actions or announcements",
                  "[runtime_ui][accessibility][delivery][focus]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            auto graph = Focus(tree);
            auto publisher = MakePublisher(tree);
            ProjectionFixture fixture;
            const auto source = Descriptor(tree);
            const auto dialog = Stable<UiElementId>(5);
            const auto root = tree.Find(dialog).Value();
            const auto button = Stable<UiElementId>(4);

            const bool useGraph = GENERATE(true, false);
            if (useGraph) {
                // A stale graph associates the non-focusable dialog's authored identity with the whole screen.
                auto nodes = FocusNodes(tree, {1, 5, 4, 3, 2});
                std::swap(nodes[0].element, nodes[1].element);
                auto stale = UiFocusGraph::Create(GraphDescriptor(graph.Owner()), nodes).Value();
                REQUIRE(stale.PushModal({nodes[1].element, dialog, button}).HasValue());
                REQUIRE(stale.ValidateOwner(tree).HasError());
                RequireError(extractor.Extract(tree, source, fixture.View(), stale), UiErrors::AccessibilitySnapshotSourceStale);
            } else {
                auto projection = fixture.View();
                projection.modalRoot = root;
                projection.modalRoot.generation = 0;
                RequireError(extractor.Extract(tree, source, projection), UiErrors::AccessibilitySnapshotSourceStale);
            }

            // Retry the same revision with the actual retained dialog. Its sibling slider must remain covered.
            REQUIRE(graph.PushModal({root, dialog, button}).HasValue());
            const auto snapshot = useGraph ? extractor.Extract(tree, source, fixture.View(), graph).Value()
                                           : extractor.Extract(tree, source, {fixture.nodes, root}).Value();
            const auto slider = snapshot.Find(Stable<UiElementId>(3)).Value();
            REQUIRE(snapshot.Get(slider).Value().exposure == UiAccessibilityExposure::Covered);
            UiAccessibilityActionRequest request{source.instance,
                                                 source.canvas,
                                                 source.document,
                                                 source.documentRevision,
                                                 source.treeRevision,
                                                 source.interactionRevision,
                                                 source.semanticRevision,
                                                 slider,
                                                 Action(1),
                                                 {}};
            if (const auto *state = snapshot.FocusState()) {
                request.audience = state->owner.scope;
                request.activeModal = state->activeModal;
            }
            RequireError(ValidateUiAccessibilityActionRequest(snapshot, request), UiErrors::AccessibilityActionRejected);
            auto event = Status(snapshot, 1);
            event.node = slider;
            RequireError(publisher.Publish(snapshot, std::span{&event, 1}), UiErrors::AccessibilityActionRejected);
            CHECK(publisher.Announcements().empty());
        }

        TEST_CASE("Accessibility rejects stale audience and contradictory focus candidates before publication",
                  "[runtime_ui][accessibility][focus]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View(), graph).Value();
            SECTION("another player layer cannot replace the bound audience") {
                auto other = Focus(tree, 4);
                RequireError(extractor.Extract(tree, Descriptor(tree, 2), fixture.View(), other),
                             UiErrors::AccessibilitySnapshotSourceStale);
            }
            SECTION("old presented interaction revision") {
                auto descriptor = Descriptor(tree, 2);
                descriptor.interactionRevision = UiInteractionRevision::Create(6).Value();
                RequireError(extractor.Extract(tree, descriptor, fixture.View(), graph), UiErrors::AccessibilitySnapshotSourceStale);
            }
            SECTION("disabled actual focus target") {
                fixture.nodes[3].state = UiAccessibilityState{UiAccessibilityStateFlag::Disabled};
                RequireError(extractor.Extract(tree, Descriptor(tree, 2), fixture.View(), graph), UiErrors::AccessibilityStateInvalid);
            }
            SECTION("hidden actual focus target") {
                fixture.nodes[3].exposure = UiAccessibilityExposure::Hidden;
                RequireError(extractor.Extract(tree, Descriptor(tree, 2), fixture.View(), graph), UiErrors::AccessibilityStateInvalid);
            }
            SECTION("missing actual focus target") {
                RequireError(extractor.Extract(tree, Descriptor(tree, 2), {std::span{fixture.nodes}.first(3)}, graph),
                             UiErrors::AccessibilitySnapshotSourceStale);
            }
            SECTION("stopped graph") {
                graph.Shutdown();
                REQUIRE(extractor.Extract(tree, Descriptor(tree, 2), fixture.View(), graph).HasError());
            }
            REQUIRE(first.FocusOrder().size() == 2);
        }

        TEST_CASE("Graph extraction validates noncurrent targets in the final reading index", "[runtime_ui][accessibility][focus]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            auto extractor = MakeExtractor(tree, 2);
            ProjectionFixture fixture;
            // Put the focused button before the slider in input order but after it in retained reading order.
            std::swap(fixture.nodes[2], fixture.nodes[3]);
            auto &slider = fixture.nodes[3];
            slider.name = {};
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View(), graph);
            REQUIRE(first.HasValue());
            using enum UiAccessibilityExposure;
            for (const auto exposure : {Hidden, Covered, Suppressed, Suspended}) {
                CAPTURE(exposure);
                slider.exposure = exposure;
                RequireError(extractor.Extract(tree, Descriptor(tree, 2), fixture.View(), graph), UiErrors::AccessibilityStateInvalid);
            }
            slider.exposure = UiAccessibilityExposure::Offscreen;
            const auto next = Descriptor(tree, 2);
            accessibilityAllocations.store(0);
            const auto accepted = extractor.Extract(tree, next, fixture.View(), graph);
            const auto allocations = accessibilityAllocations.load();
            REQUIRE(accepted.HasValue());
            CHECK(allocations == 0);
            const auto &snapshot = accepted.Value();
            REQUIRE(snapshot.FocusOrder().size() == 2);
            const auto id = snapshot.Find(slider.element).Value();
            CHECK(snapshot.FocusOrder()[1] == id);
            const auto node = snapshot.Get(id).Value();
            CHECK(node.exposure == UiAccessibilityExposure::Offscreen);
            CHECK(snapshot.Text(node.name) == "Volume");
            CHECK(first.Value().Get(id).Value().exposure == UiAccessibilityExposure::Visible);
        }

        TEST_CASE("Focus order capacity failure leaves caller output unchanged", "[runtime_ui][accessibility][focus]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            std::array<UiFocusTarget, 1> output{UiFocusTarget{Stable<UiElementId>(1), tree.Root().Value().handle}};
            const auto previous = output[0];
            RequireError(graph.Order(output), UiErrors::FocusCapacityExceeded);
            REQUIRE(output[0] == previous);
            REQUIRE(graph.ClearFocus().HasValue());
            std::array<UiFocusTarget, 2> enough{};
            REQUIRE(graph.Order(enough).Value() == 2);
        }

        TEST_CASE("Accepted status occurrences remain FIFO across rapid updates and semantic resync",
                  "[runtime_ui][accessibility][delivery]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree, 4);
            auto publisher = MakePublisher(tree, {1, 2, 16, 0});
            ProjectionFixture fixture;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            auto event = Status(first, 1);
            REQUIRE(publisher.Publish(first, std::span{&event, 1}).HasValue());
            REQUIRE(publisher.Status() == UiAccessibilityChangeStatus::Resynchronize);
            const auto cursor = publisher.Announcements()[0].cursor;
            event.text.text = "Busy";
            const auto second = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
            REQUIRE(publisher.Publish(second, std::span{&event, 1}).HasValue());
            REQUIRE(publisher.Announcements().size() == 1);
            REQUIRE(publisher.AnnouncementText(cursor) == "Ready");
            event.id = {2};
            const auto third = extractor.Extract(tree, Descriptor(tree, 3), fixture.View()).Value();
            REQUIRE(publisher.Publish(third, std::span{&event, 1}).HasValue());
            REQUIRE(publisher.Announcements().size() == 2);
            const auto newest = publisher.Announcements()[1].cursor;
            REQUIRE(newest.sequence == cursor.sequence + 1);
            REQUIRE(publisher.AnnouncementText(newest) == "Busy");
            event.id = {3};
            const auto fourth = extractor.Extract(tree, Descriptor(tree, 4), fixture.View()).Value();
            RequireError(publisher.Publish(fourth, std::span{&event, 1}), UiErrors::CapacityExceeded);
            REQUIRE(publisher.Revision() == third.Descriptor().semanticRevision);
            REQUIRE(publisher.Announcements().size() == 2);
            auto future = newest;
            ++future.sequence;
            RequireError(publisher.Acknowledge(future), UiErrors::AccessibilitySnapshotSourceStale);
            auto foreign = newest;
            foreign.generation = UiAccessibilityAnnouncementGeneration::Create(newest.generation.Value() + 1).Value();
            RequireError(publisher.Acknowledge(foreign), UiErrors::AccessibilitySnapshotSourceStale);
            REQUIRE(publisher.Acknowledge(cursor).HasValue());
            REQUIRE(publisher.Acknowledge(cursor).HasValue());
            REQUIRE(publisher.AnnouncementText(cursor).empty());
            REQUIRE(publisher.AnnouncementText(newest) == "Busy");
            REQUIRE(publisher.Publish(fourth, std::span{&event, 1}).HasValue());
            REQUIRE(publisher.Announcements().back().id == event.id);
            REQUIRE(publisher.Acknowledge(publisher.Announcements().back().cursor).HasValue());
            REQUIRE(publisher.Announcements().empty());
        }

        TEST_CASE("Delivery byte capacity rejects publication atomically until acknowledgment", "[runtime_ui][accessibility][delivery]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            auto publisher = MakePublisher(tree, {16, 4, 5, 0});
            ProjectionFixture fixture;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            auto event = Status(first, 1);
            REQUIRE(publisher.Publish(first, std::span{&event, 1}).HasValue());
            const auto cursor = publisher.Announcements()[0].cursor;
            event.id = {2};
            const auto second = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
            RequireError(publisher.Publish(second, std::span{&event, 1}), UiErrors::CapacityExceeded);
            REQUIRE(publisher.Revision() == first.Descriptor().semanticRevision);
            REQUIRE(publisher.AnnouncementText(cursor) == "Ready");
            REQUIRE(publisher.Acknowledge(cursor).HasValue());
            REQUIRE(publisher.Publish(second, std::span{&event, 1}).HasValue());
        }

        TEST_CASE("Cancelled speech releases bytes without removing cursors or reordering pending speech",
                  "[runtime_ui][accessibility][delivery]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree, 3);
            auto publisher = MakePublisher(tree, {16, 3, 9, 0});
            ProjectionFixture fixture;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            std::array events{Status(first, 1, "Ready"), Status(first, 2, "Busy")};
            events[1].node = first.Find(Stable<UiElementId>(3)).Value();
            REQUIRE(publisher.Publish(first, events).HasValue());
            REQUIRE(publisher.Announcements().size() == 2);
            const auto cancelled = publisher.Announcements()[0].cursor;
            const auto retained = publisher.Announcements()[1].cursor;

            fixture.nodes[3].exposure = UiAccessibilityExposure::Suspended;
            const auto second = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
            fixture.nodes[3].exposure = UiAccessibilityExposure::Visible;
            const auto third = extractor.Extract(tree, Descriptor(tree, 3), fixture.View()).Value();
            const auto replacement = Status(third, 3, "Again");
            accessibilityAllocations.store(0);
            const auto suspended = publisher.Publish(second);
            const auto resumed = publisher.Publish(third, std::span{&replacement, 1});
            const auto allocations = accessibilityAllocations.load();
            REQUIRE(suspended.HasValue());
            REQUIRE(resumed.HasValue());
            CHECK(allocations == 0);
            const auto records = publisher.Announcements();
            REQUIRE(records.size() == 3);
            CHECK(records[0].cursor == cancelled);
            CHECK(records[0].cancellation == UiAccessibilityAnnouncementCancellation::NodeUnavailable);
            CHECK(publisher.AnnouncementText(cancelled).empty());
            CHECK(records[1].cursor == retained);
            CHECK(publisher.AnnouncementText(retained) == "Busy");
            CHECK(records[2].cursor.sequence == retained.sequence + 1);
            CHECK(publisher.AnnouncementText(records[2].cursor) == "Again");
        }

        TEST_CASE("Validation announcements use the published error and retain owned speech", "[runtime_ui][accessibility][delivery]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            auto publisher = MakePublisher(tree);
            ProjectionFixture fixture;
            fixture.nodes[3].state = UiAccessibilityState{UiAccessibilityStateFlag::Invalid};
            fixture.nodes[3].error = {UiAccessibilityErrorKind::Custom, {"Inventory is full", UiAccessibilityTextSource::ResolvedMessage}};
            const auto snapshot = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            auto event = Status(snapshot, 1, "Wrong message");
            event.kind = UiAccessibilityAnnouncementKind::Validation;
            RequireError(publisher.Publish(snapshot, std::span{&event, 1}), UiErrors::AccessibilitySchemaInvalid);
            event.text = fixture.nodes[3].error.message;
            REQUIRE(publisher.Publish(snapshot, std::span{&event, 1}).HasValue());
            const auto record = publisher.Announcements().front();
            REQUIRE(record.kind == UiAccessibilityAnnouncementKind::Validation);
            REQUIRE(publisher.AnnouncementText(record.cursor) == "Inventory is full");
            publisher.Retire();
            REQUIRE(publisher.Announcements().front().state == UiAccessibilityAnnouncementState::Cancelled);
            REQUIRE(publisher.Announcements().front().cancellation == UiAccessibilityAnnouncementCancellation::Retired);
            REQUIRE(publisher.AnnouncementText(record.cursor).empty());
            REQUIRE(publisher.Acknowledge(record.cursor).HasValue());
            REQUIRE(publisher.Announcements().empty());
        }

        TEST_CASE("Accessibility focus follows the current audience even when the element is unchanged",
                  "[runtime_ui][accessibility][focus]") {
            auto tree = MakeTree();
            auto publisher = MakePublisher(tree);
            auto graph = Focus(tree);
            ProjectionFixture fixture;
            const auto first = MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View(), graph).Value();
            REQUIRE(publisher.Publish(first).HasValue());
            auto other = Focus(tree, 4);
            const auto next = MakeExtractor(tree).Extract(tree, Descriptor(tree, 2), fixture.View(), other).Value();
            const auto focused = next.Find(Stable<UiElementId>(4)).Value();
            REQUIRE(publisher.Publish(next).HasValue());
            REQUIRE(publisher.Changes().size() == 1);
            const auto &change = publisher.Changes().front();
            CHECK(change.kind == UiAccessibilityChangeKind::Focus);
            CHECK(change.previous == focused);
            CHECK(change.node == focused);

            const auto same = MakeExtractor(tree).Extract(tree, Descriptor(tree, 3), fixture.View(), other).Value();
            REQUIRE(publisher.Publish(same).HasValue());
            CHECK(publisher.Changes().empty());
        }

        TEST_CASE("Modal reactivation cancels old speech by generation while retained snapshots stay immutable",
                  "[runtime_ui][accessibility][delivery]") {
            auto tree = MakeTree();
            auto graph = Focus(tree);
            auto extractor = MakeExtractor(tree, 3);
            auto publisher = MakePublisher(tree);
            ProjectionFixture fixture;
            const UiFocusModalDescriptor modal{tree.Find(Stable<UiElementId>(5)).Value(), Stable<UiElementId>(5), Stable<UiElementId>(4)};
            const auto opened = graph.PushModal(modal).Value();
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View(), graph).Value();
            auto event = Status(first, 1);
            REQUIRE(publisher.Publish(first, std::span{&event, 1}).HasValue());
            REQUIRE(graph.PopModal(opened.modal).HasValue());
            const auto reopened = graph.PushModal(modal).Value();
            REQUIRE(reopened.modal != opened.modal);
            const auto second = extractor.Extract(tree, Descriptor(tree, 2), fixture.View(), graph).Value();
            event.id = {2};
            accessibilityAllocations.store(0);
            const auto update = publisher.Publish(second, std::span{&event, 1});
            const auto allocations = accessibilityAllocations.load();
            REQUIRE(update.HasValue());
            REQUIRE(allocations == 0);
            REQUIRE(publisher.Announcements()[0].cancellation == UiAccessibilityAnnouncementCancellation::OwnerChanged);
            REQUIRE(publisher.AnnouncementText(publisher.Announcements()[0].cursor).empty());
            REQUIRE(publisher.Announcements()[1].state == UiAccessibilityAnnouncementState::Pending);
            REQUIRE(publisher.Changes().size() == 2);
            CHECK(publisher.Changes()[0].kind == UiAccessibilityChangeKind::Focus);
            CHECK(publisher.Changes()[0].node == first.FocusOrder().front());
            CHECK(publisher.Changes()[1].kind == UiAccessibilityChangeKind::Announcement);
            REQUIRE(first.FocusState()->activeModal == opened.modal);
            REQUIRE(second.FocusState()->activeModal == reopened.modal);
            const auto last = publisher.Announcements().back().cursor;
            accessibilityAllocations.store(0);
            publisher.Retire();
            const auto ack = publisher.Acknowledge(last);
            const auto retiredAllocations = accessibilityAllocations.load();
            REQUIRE(ack.HasValue());
            REQUIRE(retiredAllocations == 0);
        }

        TEST_CASE("Reload and inactive nodes terminate accepted occurrences with explicit cancellation",
                  "[runtime_ui][accessibility][delivery]") {
            auto slots = UiElementSlotAllocator::Create(Owner()).Value();
            auto tree = MakeTree(Owner(), 3, &slots);
            auto extractor = MakeExtractor(tree);
            auto publisher = MakePublisher(tree);
            ProjectionFixture fixture;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            auto event = Status(first, 1);
            REQUIRE(publisher.Publish(first, std::span{&event, 1}).HasValue());
            SECTION("new document and recycled element handles") {
                auto replacement = MakeTree(Owner(), 4, &slots);
                const auto next = extractor.Extract(replacement, Descriptor(replacement, 2), fixture.View()).Value();
                REQUIRE(publisher.Publish(next).HasValue());
                REQUIRE(publisher.Announcements()[0].cancellation == UiAccessibilityAnnouncementCancellation::OwnerChanged);
            }
            SECTION("suspended control") {
                fixture.nodes[3].exposure = UiAccessibilityExposure::Suspended;
                const auto next = extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).Value();
                REQUIRE(publisher.Publish(next).HasValue());
                REQUIRE(publisher.Announcements()[0].cancellation == UiAccessibilityAnnouncementCancellation::NodeUnavailable);
            }
            REQUIRE(publisher.Announcements().size() == 1);
            REQUIRE(publisher.Announcements()[0].state == UiAccessibilityAnnouncementState::Cancelled);
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
