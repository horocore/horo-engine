#include "Horo/Runtime/Ui/UiAccessibility.h"
#include "Horo/Runtime/Ui/UiCanvasSpace.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiLayout.h"
#include "UiAccessibilityTestUtils.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <catch2/catch_test_macros.hpp>
#include <cstdlib>
#include <limits>
#include <new>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

void *operator new(const std::size_t size) {
    accessibilityAllocations.fetch_add(1, std::memory_order_relaxed);
    void *memory = std::malloc(size);
    if (memory == nullptr)
        throw std::bad_alloc{};
    return memory;
}

void operator delete(void *memory) noexcept {
    std::free(memory);
}

void operator delete(void *memory, const std::size_t) noexcept {
    operator delete(memory);
}

namespace Horo::Runtime::Ui {
    namespace {
        TEST_CASE("Runtime UI accessibility snapshots own typed core and contributed semantics", "[runtime_ui][accessibility]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            const auto projection = fixture.View();
            const auto snapshotResult = extractor.Extract(tree, Descriptor(tree), projection);
            REQUIRE(snapshotResult.HasValue());
            auto snapshot = std::move(snapshotResult).Value();

            REQUIRE(snapshot.Nodes().size() == 4);
            REQUIRE(snapshot.Nodes()[2].role == UiAccessibilityRole::Slider);
            REQUIRE(snapshot.Nodes()[2].source == UiAccessibilityControlSource::Core);
            REQUIRE(snapshot.Nodes()[3].source == UiAccessibilityControlSource::Contributed);
            REQUIRE(snapshot.Nodes()[3].contributor == Contributor(9));
            REQUIRE(snapshot.Text(snapshot.Nodes()[0].name) == "Main menu");
            REQUIRE(snapshot.Text(snapshot.Nodes()[2].description).empty());
            REQUIRE(snapshot.Nodes()[2].value.kind == UiAccessibilityValueKind::Number);
            REQUIRE(snapshot.Nodes()[2].range.current == 0.5);
            REQUIRE(snapshot.Nodes()[2].relationCount == 1);
            REQUIRE(snapshot.Nodes()[2].actionCount == 3);
            REQUIRE(snapshot.Relations(snapshot.Nodes()[2])[0].target == snapshot.Nodes()[1].id);
            REQUIRE(snapshot.Actions(snapshot.Nodes()[2])[2].argumentKind == UiAccessibilityActionValueKind::Number);
            REQUIRE(snapshot.Nodes()[2].parent == snapshot.Nodes()[0].id);
            REQUIRE(snapshot.Nodes()[3].parent == snapshot.Nodes()[0].id);

            const auto slider = snapshot.Find(Stable<UiElementId>(3));
            REQUIRE(slider.HasValue());
            REQUIRE(slider.Value() == snapshot.Nodes()[2].id);
            REQUIRE(snapshot.Get(slider.Value()).Value().elementId == Stable<UiElementId>(3));

            fixture.nodes[0].name = {"Mutated source", UiAccessibilityTextSource::ResolvedMessage};
            fixture.nodes[2].value.number = 0.9;
            REQUIRE(snapshot.Text(snapshot.Nodes()[0].name) == "Main menu");
            REQUIRE(snapshot.Nodes()[2].value.number == 0.5);
        }

        /** @brief Fixed text metrics isolate layout and wrapping from native fonts and platform shaping. */
        struct ReferenceLabelMetrics final : UiLayoutIntrinsicProvider {
            Result<UiLayoutIntrinsicMeasurement> MeasureText(const UiLayoutIntrinsicRequest &request) const override {
                const auto scaled = [&](const std::uint32_t dips) {
                    return static_cast<UiScalar>(dips * UiScalarUnitsPerDip * request.fontScale.numerator / request.fontScale.denominator);
                };
                const auto width = scaled(256);
                const auto lines = width > request.available.width ? 2 : 1;
                return Result<UiLayoutIntrinsicMeasurement>::Success(
                    {{std::min(width, request.available.width), scaled(16) * lines}, NoUiBaseline, true, false});
            }

            Result<UiLayoutIntrinsicMeasurement> MeasureImage(const UiLayoutIntrinsicRequest &) const override {
                return Result<UiLayoutIntrinsicMeasurement>::Failure(MakeError(UiErrors::LayoutInvalid));
            }
        };

        struct SemanticReference final {
            UiCanvasViewportEvidence viewport;
            std::string_view label;
            std::string_view volume;
            UiCanvasLogicalExtent logicalExtent;
            UiCanvasScaleFactor fontScale;
            UiLayoutInlineDirection direction;
            UiLogicalRect slider;
        };

        /** @brief Checks semantic replay, failure recovery and retained evidence for one arranged screen. */
        void CheckSemanticReference(const UiElementTree &tree, const UiLayoutSnapshot &layout, const SemanticReference &entry) {
            ProjectionFixture source;
            source.nodes.front().name = {entry.label, UiAccessibilityTextSource::ResolvedMessage};
            source.nodes[1].name = {entry.volume, UiAccessibilityTextSource::ResolvedMessage};
            source.nodes[2].name = {};
            for (auto &node : source.nodes) {
                const auto handle = tree.Find(node.element);
                REQUIRE(handle.HasValue());
                const auto record = layout.Get(handle.Value());
                REQUIRE(record.HasValue());
                node.bounds = record.Value().arrangement.hitTest;
            }
            const auto &hit = source.nodes[2].bounds;
            CAPTURE(hit.origin.x, hit.origin.y, hit.extent.width, hit.extent.height);
            REQUIRE(hit == entry.slider);
            auto extractor = MakeExtractor(tree);
            const auto first = extractor.Extract(tree, Descriptor(tree), source.View());
            REQUIRE(first.HasValue());
            auto publisher = MakePublisher(tree);
            REQUIRE(publisher.Publish(first.Value()).HasValue());
            source.nodes[1].name.text = "\xC3";
            RequireError(extractor.Extract(tree, Descriptor(tree, 2), source.View()), UiErrors::AccessibilityTextInvalid);
            CHECK(publisher.IsCurrentSnapshot(first.Value()));
            source.nodes[1].name.text = entry.volume;
            const auto second = extractor.Extract(tree, Descriptor(tree, 2), source.View());
            REQUIRE(second.HasValue());
            REQUIRE(publisher.Publish(second.Value()).HasValue());
            CHECK(publisher.Changes().empty());
            publisher.Retire();
            extractor.Close();
            REQUIRE(second.Value().ReadingOrder().size() == 4);
            const auto &slider = second.Value().Nodes()[2];
            CHECK(slider.bounds == entry.slider);
            CHECK(second.Value().ReadingOrder()[2] == slider.id);
            const auto relations = second.Value().Relations(slider);
            REQUIRE(relations.size() == 1);
            REQUIRE(relations.front().kind == UiAccessibilityRelationKind::LabelledBy);
            const auto label = second.Value().Get(relations.front().target);
            REQUIRE(label.HasValue());
            CHECK(second.Value().Text(label.Value().name) == entry.volume);
            const auto &initial = first.Value().Nodes().front();
            const auto &refreshed = second.Value().Nodes().front();
            CHECK(initial.elementId == refreshed.elementId);
            CHECK(initial.role == UiAccessibilityRole::Screen);
            CHECK(initial.role == refreshed.role);
            CHECK(initial.bounds == source.nodes.front().bounds);
            CHECK(initial.bounds == refreshed.bounds);
            CHECK(first.Value().Text(initial.name) == entry.label);
            CHECK(second.Value().Text(refreshed.name) == entry.label);
        }

        TEST_CASE("Semantic reference snapshots preserve accessible labels across viewport evidence",
                  "[runtime_ui][accessibility][reference]") {
            using enum UiLayoutInlineDirection;
            using Case = SemanticReference;
            constexpr std::array cases{
                Case{{{1280, 720}, {192, 96}, {}},
                     "Main menu",
                     "Volume",
                     {640 * 64, 360 * 64},
                     {1, 1},
                     LeftToRight,
                     {{0, 16 * 64}, {120 * 64, 12 * 64}}},
                Case{{{900, 1600}, {144, 96}, {30, 90, 30, 70}, {1, 1}, 24},
                     "Ana menü",
                     "Ses",
                     {560 * 64, 960 * 64},
                     {3, 2},
                     LeftToRight,
                     {{0, 24 * 64}, {120 * 64, 24 * 64}}},
                Case{{{1200, 1920}, {192, 96}, {24, 36, 24, 84}, {3, 2}, 64},
                     "القائمة",
                     "الصوت",
                     {384 * 64, 600 * 64},
                     {2, 1},
                     RightToLeft,
                     {{264 * 64, 64 * 64}, {120 * 64, 64 * 64}}},
            };
            UiCanvasDescriptor canvas{.id = Stable<UiCanvasId>(2),
                                      .rootElement = Stable<UiElementId>(1),
                                      .renderMode = UiRenderMode::ScreenSpaceOverlay,
                                      .referenceResolution = {640, 360},
                                      .scaleMode = UiScaleMode::ConstantPhysicalSize,
                                      .presentation = {.safeArea = UiSafeAreaMode::Inset}};
            auto tree = MakeTree();
            std::array<UiElementHandle, 8> handles{};
            const auto traversed = tree.Preorder(handles);
            REQUIRE(traversed.HasValue());
            REQUIRE(traversed.Value() == 5);
            std::array<UiLayoutElementDescriptor, 5> descriptors{};
            for (std::size_t index = 0; index < descriptors.size(); ++index)
                descriptors[index].element = handles[index];
            const ReferenceLabelMetrics metrics;
            descriptors[1].intrinsic = {UiLayoutIntrinsicKind::Text, true, {}};
            descriptors[2].style.width = UiLength::Dip(120 * UiScalarUnitsPerDip);
            descriptors[2].style.height = UiLength::Dip(12 * UiScalarUnitsPerDip);
            const auto interaction = UiInteractionRevision::Create(7).Value();
            const UiLayoutSourceRevisions revisions{tree.SourceDocumentRevision(),
                                                    tree.Revision(),
                                                    UiLayoutContentRevision::Create(1).Value(),
                                                    UiLayoutStyleRevision::Create(1).Value(),
                                                    UiLayoutIntrinsicRevision::Create(1).Value(),
                                                    UiLayoutCanvasRevision::Create(1).Value(),
                                                    UiLayoutPolicyRevision::Create(1).Value()};
            for (const auto &entry : cases) {
                CAPTURE(entry.label, entry.viewport.pixelExtent.width, entry.viewport.minimumControlTargetDips);
                canvas.presentation.fontScale = entry.fontScale;
                const auto resolved = ResolveUiScreenCanvasWithEvidence(canvas, entry.viewport);
                REQUIRE(resolved.HasValue());
                REQUIRE(resolved.Value().logicalExtent == entry.logicalExtent);
                descriptors[2].minimumInteractiveExtent =
                    static_cast<UiScalar>(entry.viewport.minimumControlTargetDips) * UiScalarUnitsPerDip;
                const auto evaluator = UiDeclarativeLayoutEvaluator::Create(descriptors, &metrics);
                REQUIRE(evaluator.HasValue());
                const auto &extent = resolved.Value().logicalExtent;
                const UiLogicalExtent logical{extent.width, extent.height};
                const auto layout = UiLayoutEngine::Create({tree.Instance(), tree.Canvas(), tree.SourceDocument(), 8, 8, 2, interaction});
                REQUIRE(layout.HasValue());
                const auto arranged =
                    layout.Value()
                        .Update(tree,
                                {revisions, {{}, logical}, {{}, logical}, &evaluator.Value(), resolved.Value().fontScale, entry.direction});
                REQUIRE(arranged.HasValue());
                REQUIRE(arranged.Value().Descriptor().interaction == interaction);
                const auto root = arranged.Value().Get(handles.front());
                REQUIRE(root.HasValue());
                CHECK(root.Value().arrangement.borderBox == UiLogicalRect{{}, logical});
                CheckSemanticReference(tree, arranged.Value(), entry);
            }
        }

        TEST_CASE("Runtime UI accessibility validation rejects malformed role state relations and actions",
                  "[runtime_ui][accessibility][validation]") {
            auto tree = MakeTree();
            ProjectionFixture fixture;

            SECTION("a declared error must convey more than whitespace and formatting") {
                auto &node = fixture.nodes[3];
                node.state = UiAccessibilityState{UiAccessibilityStateFlag::Invalid};
                node.error = {UiAccessibilityErrorKind::Custom, {" \t\xE2\x80\x8B", {}}};
                auto extractor = MakeExtractor(tree);
                RequireError(extractor.Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityTextInvalid);
                node.error.message.text = "Choose a location";
                CHECK(extractor.Extract(tree, Descriptor(tree), fixture.View()).HasValue());
            }

            SECTION("missing name and invalid role state") {
                fixture.nodes[3].name = {};
                fixture.nodes[3].relations = {};
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityNameMissing);

                fixture.nodes[3].name = {"Button", {}};
                fixture.nodes[3].state = UiAccessibilityState{UiAccessibilityStateFlag::Checked};
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityStateInvalid);
            }

            SECTION("invalid range selection and contributor ownership") {
                fixture.nodes[2].range.maximum = -1.0;
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityRangeInvalid);

                fixture.nodes[2].range = {0.0, 1.0, 0.5, 0.1};
                fixture.nodes[2].hasSelection = true;
                fixture.nodes[2].selection = {UiAccessibilitySelectionMode::Single, true, 3, 2};
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilitySelectionInvalid);

                fixture.nodes[2].hasSelection = false;
                fixture.nodes[3].contributor = {};
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()),
                             UiErrors::AccessibilityContributorInvalid);
            }

            SECTION("dangling duplicate and cyclic relationships") {
                const std::array dangling{UiAccessibilityRelationInput{UiAccessibilityRelationKind::DescribedBy, Stable<UiElementId>(99)}};
                fixture.nodes[2].relations = dangling;
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityRelationInvalid);

                const std::array duplicate{UiAccessibilityRelationInput{UiAccessibilityRelationKind::LabelledBy, Stable<UiElementId>(2)},
                                           UiAccessibilityRelationInput{UiAccessibilityRelationKind::LabelledBy, Stable<UiElementId>(2)}};
                fixture.nodes[2].relations = duplicate;
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityRelationInvalid);

                std::array<UiAccessibilityRelationInput, 1> cycleToSlider{
                    UiAccessibilityRelationInput{UiAccessibilityRelationKind::DescribedBy, Stable<UiElementId>(3)}};
                fixture.nodes[1].relations = cycleToSlider;
                const std::array cycleToLabel{
                    UiAccessibilityRelationInput{UiAccessibilityRelationKind::DescribedBy, Stable<UiElementId>(2)}};
                fixture.nodes[2].relations = cycleToLabel;
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityRelationInvalid);
            }

            SECTION("conflicting focus and action declaration") {
                fixture.nodes[0].state = UiAccessibilityState{UiAccessibilityStateFlag::Focusable | UiAccessibilityStateFlag::Focused};
                fixture.nodes[2].state = UiAccessibilityState{UiAccessibilityStateFlag::Focusable | UiAccessibilityStateFlag::Focused};
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityFocusConflict);

                fixture.nodes[0].state = {};
                fixture.nodes[2].state = UiAccessibilityState{UiAccessibilityStateFlag::Focusable};
                fixture.sliderActions[0].id = Action(2);
                RequireError(MakeExtractor(tree).Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityActionInvalid);
            }
        }

        TEST_CASE("Semantic focus cannot be assigned to disabled or inactive controls", "[runtime_ui][accessibility][validation][focus]") {
            using enum UiAccessibilityStateFlag;
            using enum UiAccessibilityExposure;
            ProjectionFixture fixture;
            auto &slider = fixture.nodes[2];
            slider.state = Focusable | Focused | Disabled;
            RequireError(ValidateUiAccessibilityNodeInput(slider), UiErrors::AccessibilityStateInvalid);
            slider.state = Focusable | Focused;
            for (const auto exposure : {Hidden, Covered, Suppressed, Suspended}) {
                CAPTURE(exposure);
                slider.exposure = exposure;
                RequireError(ValidateUiAccessibilityNodeInput(slider), UiErrors::AccessibilityStateInvalid);
            }
            slider.exposure = Offscreen;
            CHECK(ValidateUiAccessibilityNodeInput(slider).HasValue());
        }

        TEST_CASE("Hidden focus is rejected before filtering and the corrected projection can reuse its revision",
                  "[runtime_ui][accessibility][validation][focus]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            const auto prior = extractor.Extract(tree, Descriptor(tree), fixture.View());
            REQUIRE(prior.HasValue());
            auto &slider = fixture.nodes[2];
            slider.state = UiAccessibilityStateFlag::Focusable | UiAccessibilityStateFlag::Focused;
            SECTION("the focused control itself is hidden") {
                slider.exposure = UiAccessibilityExposure::Hidden;
            }
            SECTION("a hidden ancestor conceals the focused control") {
                fixture.nodes[0].exposure = UiAccessibilityExposure::Hidden;
            }
            const auto descriptor = Descriptor(tree, 2);
            RequireError(extractor.Extract(tree, descriptor, fixture.View()), UiErrors::AccessibilityStateInvalid);
            fixture.nodes[0].exposure = UiAccessibilityExposure::Visible;
            slider.exposure = UiAccessibilityExposure::Offscreen;
            const auto corrected = extractor.Extract(tree, descriptor, fixture.View());
            REQUIRE(corrected.HasValue());
            CHECK(corrected.Value().Nodes()[2].state.Has(UiAccessibilityStateFlag::Focused));
            CHECK_FALSE(prior.Value().Nodes()[2].state.Has(UiAccessibilityStateFlag::Focused));
        }

        TEST_CASE("Single node accessibility validation rejects malformed label declarations before projection",
                  "[runtime_ui][accessibility][validation][labels]") {
            ProjectionFixture fixture;
            auto &slider = fixture.nodes[2];
            slider.name = {};
            const UiAccessibilityRelationInput label{UiAccessibilityRelationKind::LabelledBy, fixture.nodes[1].element};
            const std::array valid{label, UiAccessibilityRelationInput{UiAccessibilityRelationKind::DescribedBy, label.target}};
            auto links = valid;
            slider.relations = links;
            REQUIRE(ValidateUiAccessibilityNodeInput(slider).HasValue());

            SECTION("An unnamed control cannot label itself") {
                links[0].target = slider.element;
            }
            SECTION("A valid label cannot mask an invalid target") {
                links[1].target = {};
            }
            SECTION("Unknown relation kinds are rejected") {
                links[1].kind = static_cast<UiAccessibilityRelationKind>(255);
            }
            SECTION("Repeating the same relation and target is invalid") {
                links[1] = label;
            }
            RequireError(ValidateUiAccessibilityNodeInput(slider), UiErrors::AccessibilityRelationInvalid);
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            RequireError(extractor.Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityRelationInvalid);
            links = valid;
            REQUIRE(ValidateUiAccessibilityNodeInput(slider).HasValue());
            REQUIRE(extractor.Extract(tree, Descriptor(tree), fixture.View()).HasValue());
        }

        TEST_CASE("Standalone accessibility checks the full node budget before inspecting entries",
                  "[runtime_ui][accessibility][validation][capacity]") {
            ProjectionFixture fixture;
            auto &node = fixture.nodes[2];
            SECTION("relations") {
                const std::vector<UiAccessibilityRelationInput> oversized(MaximumUiAccessibilityRelations + 1);
                node.relations = oversized;
                RequireError(ValidateUiAccessibilityNodeInput(node), UiErrors::CapacityExceeded);
            }
            SECTION("actions") {
                const std::vector<UiAccessibilityActionInput> oversized(MaximumUiAccessibilityActions + 1);
                node.actions = oversized;
                RequireError(ValidateUiAccessibilityNodeInput(node), UiErrors::CapacityExceeded);
            }
            SECTION("combined name and description") {
                const std::string text(MaximumUiAccessibilityTextBytes / 2, 'x');
                node.actions = {};
                node.name.text = text;
                node.description.text = text;
                REQUIRE(ValidateUiAccessibilityNodeInput(node).HasValue());
                node.actions = fixture.sliderActions;
                RequireError(ValidateUiAccessibilityNodeInput(node), UiErrors::CapacityExceeded);
            }
        }

        TEST_CASE("Required accessible names need content in the name or its label chain",
                  "[runtime_ui][accessibility][validation][labels]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View());
            REQUIRE(first.HasValue());
            const auto next = Descriptor(tree, 2);

            SECTION("A blank presentation string cannot name a contributed button") {
                for (const auto blank : {" \t\r\n", "\u00A0\u3000\u2028", "\u2068\u2069\u200B", "\uFE0F"}) {
                    fixture.nodes[3].name = {blank, UiAccessibilityTextSource::UserContent};
                    RequireError(ValidateUiAccessibilityNodeInput(fixture.nodes[3]), UiErrors::AccessibilityNameMissing);
                    RequireError(extractor.Extract(tree, next, fixture.View()), UiErrors::AccessibilityNameMissing);
                }
                fixture.nodes[3].name = {"\u2068Aç\u2069", UiAccessibilityTextSource::UserContent};
                const auto repaired = extractor.Extract(tree, next, fixture.View());
                REQUIRE(repaired.HasValue());
                CHECK(repaired.Value().Text(repaired.Value().Nodes()[3].name) == fixture.nodes[3].name.text);
            }

            SECTION("A named description cannot substitute for a label on an unnamed group") {
                fixture.nodes[2].name = {};
                REQUIRE(ValidateUiAccessibilityNodeInput(fixture.nodes[2]).HasValue());
                fixture.nodes[1].role = UiAccessibilityRole::Group;
                fixture.nodes[1].name = {};
                std::array links{UiAccessibilityRelationInput{UiAccessibilityRelationKind::DescribedBy, fixture.nodes[3].element}};
                fixture.nodes[1].relations = links;
                RequireError(extractor.Extract(tree, next, fixture.View()), UiErrors::AccessibilityNameMissing);
                links.front().kind = UiAccessibilityRelationKind::LabelledBy;
                fixture.nodes[3].name = {"\u00A0", UiAccessibilityTextSource::ResolvedMessage};
                RequireError(extractor.Extract(tree, next, fixture.View()), UiErrors::AccessibilityNameMissing);
                fixture.nodes[3].name = {"Ses", UiAccessibilityTextSource::ResolvedMessage};
                const auto repaired = extractor.Extract(tree, next, fixture.View());
                REQUIRE(repaired.HasValue());
                const auto labels = repaired.Value().Relations(repaired.Value().Nodes()[2]);
                REQUIRE(labels.size() == 1);
                CHECK(labels.front().target == repaired.Value().Nodes()[1].id);
            }
            CHECK(first.Value().Text(first.Value().Nodes()[3].name) == "Open inventory");
        }

        TEST_CASE("Runtime UI accessibility action requests are revision checked and typed", "[runtime_ui][accessibility][actions]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            const auto snapshot = std::move(extractor.Extract(tree, Descriptor(tree), fixture.View())).Value();
            const auto slider = snapshot.Find(Stable<UiElementId>(3)).Value();

            const UiAccessibilityActionRequest increment{snapshot.Descriptor().instance,
                                                         snapshot.Descriptor().canvas,
                                                         snapshot.Descriptor().document,
                                                         snapshot.Descriptor().documentRevision,
                                                         snapshot.Descriptor().treeRevision,
                                                         snapshot.Descriptor().interactionRevision,
                                                         snapshot.Descriptor().semanticRevision,
                                                         slider,
                                                         Action(1),
                                                         {}};
            REQUIRE(ValidateUiAccessibilityActionRequest(snapshot, increment).HasValue());

            auto setValue = increment;
            setValue.action = Action(3);
            setValue.argument = {UiAccessibilityValueKind::Number, false, 0, 0.75, {}};
            REQUIRE(ValidateUiAccessibilityActionRequest(snapshot, setValue).HasValue());

            setValue.argument = {UiAccessibilityValueKind::Text, false, 0, 0.0, {"wrong", {}}};
            RequireError(ValidateUiAccessibilityActionRequest(snapshot, setValue), UiErrors::AccessibilityActionRejected);

            auto stale = increment;
            stale.semanticRevision = UiAccessibilitySemanticRevision::Create(99).Value();
            RequireError(ValidateUiAccessibilityActionRequest(snapshot, stale), UiErrors::AccessibilityActionStale);

            stale.semanticRevision = snapshot.Descriptor().semanticRevision;
            stale.action = Action(99);
            RequireError(ValidateUiAccessibilityActionRequest(snapshot, stale), UiErrors::AccessibilityActionStale);
        }

        TEST_CASE("Accessible selection actions require coherent state and an active selection model",
                  "[runtime_ui][accessibility][selection]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            auto &item = fixture.nodes[3];
            item.role = UiAccessibilityRole::TabItem;
            item.hasSelection = true;
            item.selection = {UiAccessibilitySelectionMode::Single, false, 0, 2};
            auto &action = fixture.contributedActions.front();
            action.kind = UiAccessibilityActionKind::Select;
            const auto first = extractor.Extract(tree, Descriptor(tree), fixture.View());
            REQUIRE(first.HasValue());

            const auto *error = &UiErrors::AccessibilitySelectionInvalid;
            SECTION("selected flag without a selected item") {
                item.state = UiAccessibilityStateFlag::Selected;
            }
            SECTION("selected item without its state flag") {
                item.selection.selected = true;
            }
            SECTION("selection model explicitly disabled") {
                item.selection = {};
                error = &UiErrors::AccessibilityActionInvalid;
            }
            SECTION("clear selection with no model") {
                item.selection = {};
                action.kind = UiAccessibilityActionKind::ClearSelection;
                error = &UiErrors::AccessibilityActionInvalid;
            }
            RequireError(ValidateUiAccessibilityNodeInput(item), *error);
            RequireError(extractor.Extract(tree, Descriptor(tree, 2), fixture.View()), *error);
            item.state = UiAccessibilityStateFlag::Selected;
            item.selection = {UiAccessibilitySelectionMode::Multiple, true, 1, 2};
            action.kind = UiAccessibilityActionKind::ClearSelection;
            const auto next = extractor.Extract(tree, Descriptor(tree, 2), fixture.View());
            REQUIRE(next.HasValue());
            CHECK(next.Value().Nodes().back().selection.selected);
            CHECK_FALSE(first.Value().Nodes().back().selection.selected);
        }

        TEST_CASE("Accessibility slider requests respect the published inclusive range", "[runtime_ui][accessibility][actions]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            auto &slider = fixture.nodes[2];
            slider.range = {-1.25, 2.75, 0.5, 0.0};
            UiAccessibilityValueInput low, high, below, above;
            SECTION("finite numbers at either end") {
                low = {.kind = UiAccessibilityValueKind::Number, .number = -1.25};
                high = {.kind = UiAccessibilityValueKind::Number, .number = 2.75};
                below = {.kind = UiAccessibilityValueKind::Number, .number = -1.26};
                above = {.kind = UiAccessibilityValueKind::Number, .number = 2.76};
            }
            SECTION("integer bounds round inward") {
                fixture.sliderActions[2].argumentKind = UiAccessibilityActionValueKind::Integer;
                low = {.kind = UiAccessibilityValueKind::Integer, .integer = -1};
                high = {.kind = UiAccessibilityValueKind::Integer, .integer = 2};
                below = {.kind = UiAccessibilityValueKind::Integer, .integer = -2};
                above = {.kind = UiAccessibilityValueKind::Integer, .integer = 3};
            }
            SECTION("adjacent integers beyond the exact precision of a double") {
                fixture.sliderActions[2].argumentKind = UiAccessibilityActionValueKind::Integer;
                constexpr std::int64_t bound = std::int64_t{1} << 53;
                slider.range = {-static_cast<double>(bound), static_cast<double>(bound), 0.5, 0.0};
                low = {.kind = UiAccessibilityValueKind::Integer, .integer = -bound};
                high = {.kind = UiAccessibilityValueKind::Integer, .integer = bound};
                below = {.kind = UiAccessibilityValueKind::Integer, .integer = -bound - 1};
                above = {.kind = UiAccessibilityValueKind::Integer, .integer = bound + 1};
            }
            const auto snapshot = extractor.Extract(tree, Descriptor(tree), fixture.View()).Value();
            const auto &owner = snapshot.Descriptor();
            const auto validate = [&](const UiAccessibilityValueInput &argument) {
                return ValidateUiAccessibilityActionRequest(snapshot,
                                                            {owner.instance, owner.canvas, owner.document, owner.documentRevision,
                                                             owner.treeRevision, owner.interactionRevision, owner.semanticRevision,
                                                             snapshot.Find(slider.element).Value(), Action(3), argument});
            };
            CHECK(validate(low).HasValue());
            CHECK(validate(high).HasValue());
            RequireError(validate(below), UiErrors::AccessibilityActionRejected);
            RequireError(validate(above), UiErrors::AccessibilityActionRejected);
        }

        TEST_CASE("Runtime UI accessibility reload and shutdown retain last-good leases", "[runtime_ui][accessibility][lifecycle]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree, 2);
            ProjectionFixture fixture;
            auto firstResult = extractor.Extract(tree, Descriptor(tree, 1), fixture.View());
            REQUIRE(firstResult.HasValue());
            std::optional<UiAccessibilitySnapshot> first{std::move(firstResult).Value()};

            auto stale = extractor.Extract(tree, Descriptor(tree, 1), fixture.View());
            RequireError(stale, UiErrors::AccessibilitySnapshotSourceStale);

            auto commandsResult =
                UiStructuralCommandBuffer::Create(tree.Instance(), tree.Canvas(), tree.SourceDocumentRevision(), tree.Revision(), 2);
            REQUIRE(commandsResult.HasValue());
            auto commands = std::move(commandsResult).Value();
            REQUIRE(commands.Add(UiInsertElementCommand{Stable<UiElementId>(6), tree.Root().Value().handle, 0}).HasValue());
            REQUIRE(tree.CommitDeferred(commands, UiStructuralCommitPoint::ApplyQueuedOwnerThreadCommands).HasValue());
            auto reloadedResult = extractor.Extract(tree, Descriptor(tree, 2), fixture.View());
            REQUIRE(reloadedResult.HasValue());
            std::optional<UiAccessibilitySnapshot> reloaded{std::move(reloadedResult).Value()};
            REQUIRE(reloaded->Descriptor().treeRevision == tree.Revision());
            REQUIRE(first->Descriptor().treeRevision != reloaded->Descriptor().treeRevision);

            extractor.Close();
            REQUIRE(extractor.State() == UiAccessibilityExtractorState::Closed);
            RequireError(extractor.Extract(tree, Descriptor(tree, 3), fixture.View()), UiErrors::AccessibilityLifecycleUnavailable);
            REQUIRE(!extractor.IsDrained());
            reloaded.reset();
            first.reset();
            REQUIRE(extractor.IsDrained());
            extractor.Close();
        }

        TEST_CASE("Runtime UI accessibility extraction uses only preallocated frame-hot storage",
                  "[runtime_ui][accessibility][performance]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            accessibilityAllocations.store(0, std::memory_order_relaxed);
            const auto snapshot = extractor.Extract(tree, Descriptor(tree), fixture.View());
            const auto allocations = accessibilityAllocations.load(std::memory_order_relaxed);
            REQUIRE(snapshot.HasValue());
            REQUIRE(allocations == 0);
        }

        TEST_CASE("Runtime UI rejects contradictory range and scalar readings before publication", "[runtime_ui][accessibility][range]") {
            auto tree = MakeTree();
            auto extractor = MakeExtractor(tree);
            ProjectionFixture fixture;
            auto &node = fixture.nodes[2];
            SECTION("a slider has two different in-range readings") {
                node.value.number = 0.75;
            }
            SECTION("an integer cannot equal a fractional progress reading") {
                node.role = UiAccessibilityRole::Progress;
                node.actions = {};
                node.value = {.kind = UiAccessibilityValueKind::Integer, .integer = 0};
            }
            SECTION("rounding cannot turn an adjacent integer into the current value") {
                constexpr std::int64_t current = std::int64_t{1} << 53;
                node.range = {0, static_cast<double>(current + 2), static_cast<double>(current), 1};
                node.value = {.kind = UiAccessibilityValueKind::Integer, .integer = current + 1};
            }
            RequireError(ValidateUiAccessibilityNodeInput(node), UiErrors::AccessibilityValueInvalid);
            RequireError(extractor.Extract(tree, Descriptor(tree), fixture.View()), UiErrors::AccessibilityValueInvalid);
            node.range.current = 1;
            node.value = {.kind = UiAccessibilityValueKind::Integer, .integer = 1};
            REQUIRE(ValidateUiAccessibilityNodeInput(node).HasValue());
            REQUIRE(extractor.Extract(tree, Descriptor(tree), fixture.View()).HasValue());
            node.value = {};
            REQUIRE(extractor.Extract(tree, Descriptor(tree, 2), fixture.View()).HasValue());
        }

    }  // namespace
}  // namespace Horo::Runtime::Ui
