#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiLayoutClipping.h"
#include "UiTestUtils.h"
#include "support/AllocationProbe.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        using Test::Stable;

        UiOwnershipGeneration Owner() {
            return UiOwnershipGeneration::Create(41).Value();
        }

        template <typename Revision> Revision RevisionValue(const std::uint64_t value) {
            return Revision::Create(value).Value();
        }

        struct LayoutEvaluator final : UiLayoutEvaluator {
            UiLogicalRect target;
            UiLogicalExtent inner;
            UiLogicalExtent outer;
            UiLayoutHorizontalPlacement targetPlacement{UiLayoutHorizontalPlacement::FollowDirection};

            Result<void> ResolveChildConstraints(const UiLayoutChildConstraintRequest &request,
                                                 const std::span<UiLayoutConstraints> output) const override {
                if (output.size() != request.children.size())
                    return Result<void>::Failure(MakeError(UiErrors::LayoutInvalid));
                for (auto &constraint : output)
                    constraint = request.constraints;
                return Result<void>::Success();
            }

            Result<UiLayoutMeasurement> Measure(const UiLayoutMeasureRequest &request) const override {
                return Result<UiLayoutMeasurement>::Success({request.constraints.maximum, false, false});
            }

            Result<UiLayoutArrangement> Arrange(const UiLayoutArrangeRequest &request,
                                                const std::span<UiLogicalRect> childContent) const override {
                const auto place = [&](UiLogicalRect box) {
                    if (request.inlineDirection == UiLayoutInlineDirection::RightToLeft)
                        box.origin.x = 200 - box.origin.x - box.extent.width;
                    return box;
                };
                for (std::uint32_t index = 0; index < childContent.size(); ++index) {
                    switch (request.element.slot) {
                        case 1:
                            childContent[index] = place({{10, 10}, outer});
                            break;
                        case 2:
                            childContent[index] = place({{80, 80}, inner});
                            break;
                        case 3:
                            childContent[index] = targetPlacement == UiLayoutHorizontalPlacement::Physical ? target : place(target);
                            break;
                        default:
                            return Result<UiLayoutArrangement>::Failure(MakeError(UiErrors::LayoutInvalid));
                    }
                }

                auto overflow = request.assignedContent;
                if (request.element.slot == 2)
                    overflow = place({{10, 10}, {400, 400}});
                else if (request.element.slot == 3)
                    overflow = place({{80, 80}, {300, 300}});
                const auto placement = request.element.slot == 4 ? targetPlacement : UiLayoutHorizontalPlacement::FollowDirection;
                return Result<UiLayoutArrangement>::Success({request.assignedContent, request.assignedContent, request.assignedContent,
                                                             request.assignedContent, overflow, request.assignedContent, NoUiBaseline,
                                                             placement});
            }
        };

        struct Fixture final {
            UiElementTree tree;
            UiLayoutEngine layout;
            UiLayoutClipEngine clipping;
            UiLayoutSnapshot snapshot;

            static Fixture Create(const UiLogicalRect target = {{300, 300}, {20, 20}}, const UiLogicalExtent inner = {80, 80},
                                  const UiLogicalExtent outer = {100, 100},
                                  const UiLayoutInlineDirection direction = UiLayoutInlineDirection::LeftToRight,
                                  const UiLayoutHorizontalPlacement placement = UiLayoutHorizontalPlacement::FollowDirection) {
                auto allocatorResult = UiElementSlotAllocator::Create(Owner());
                REQUIRE(allocatorResult.HasValue());
                auto allocator = std::move(allocatorResult).Value();
                const std::array elements{
                    UiElementDescriptor{Stable<UiElementId>(1), {}},
                    UiElementDescriptor{Stable<UiElementId>(2), Stable<UiElementId>(1)},
                    UiElementDescriptor{Stable<UiElementId>(3), Stable<UiElementId>(2)},
                    UiElementDescriptor{Stable<UiElementId>(4), Stable<UiElementId>(3)},
                };
                const UiElementTreeDescriptor treeDescriptor{
                    {Owner(), 1, 1},
                    {Owner(), 2, 1},
                    Stable<UiDocumentId>(1),
                    RevisionValue<UiDocumentRevision>(2),
                    RevisionValue<UiRuntimeTreeRevision>(3),
                    {4, 8, 8},
                };
                auto treeResult = UiElementTree::Create(allocator, treeDescriptor, elements);
                REQUIRE(treeResult.HasValue());

                const auto layoutDescriptor = UiLayoutEngineDescriptor{
                    treeDescriptor.instance,
                    treeDescriptor.canvas,
                    treeDescriptor.document,
                    4,
                    8,
                    3,
                    RevisionValue<UiInteractionRevision>(1),
                };
                auto layoutResult = UiLayoutEngine::Create(layoutDescriptor);
                REQUIRE(layoutResult.HasValue());

                const auto clippingDescriptor = UiLayoutClipEngineDescriptor{
                    treeDescriptor.instance, treeDescriptor.canvas, treeDescriptor.document, 4, 4, 2, 3,
                };
                auto clippingResult = UiLayoutClipEngine::Create(clippingDescriptor);
                REQUIRE(clippingResult.HasValue());

                auto tree = std::move(treeResult).Value();
                auto layout = std::move(layoutResult).Value();
                auto clipping = std::move(clippingResult).Value();
                LayoutEvaluator evaluator;
                evaluator.target = target;
                evaluator.targetPlacement = placement;
                evaluator.inner = inner;
                evaluator.outer = outer;
                auto request = LayoutRequest(evaluator);
                request.inlineDirection = direction;
                const auto layoutResultValue = layout.Update(tree, request);
                REQUIRE(layoutResultValue.HasValue());
                return Fixture{std::move(tree), std::move(layout), std::move(clipping), std::move(layoutResultValue).Value()};
            }

            static UiLayoutSourceRevisions Sources() {
                return {RevisionValue<UiDocumentRevision>(2),        RevisionValue<UiRuntimeTreeRevision>(3),
                        RevisionValue<UiLayoutContentRevision>(1),   RevisionValue<UiLayoutStyleRevision>(1),
                        RevisionValue<UiLayoutIntrinsicRevision>(1), RevisionValue<UiLayoutCanvasRevision>(1),
                        RevisionValue<UiLayoutPolicyRevision>(1)};
            }

            static UiLayoutUpdateRequest LayoutRequest(const UiLayoutEvaluator &evaluator) {
                return {Sources(), {{0, 0}, {200, 200}}, {{0, 0}, {200, 200}}, &evaluator};
            }

            std::array<UiLayoutClipDescriptor, 4> Descriptors(
                const UiLayoutOverflowPolicy targetPolicy = UiLayoutOverflowPolicy::Clip) const {
                const auto records = snapshot.Records();
                return {UiLayoutClipDescriptor{records[0].element, UiLayoutOverflowPolicy::Visible, {}},
                        UiLayoutClipDescriptor{records[1].element, UiLayoutOverflowPolicy::Scroll, {999, 999}},
                        UiLayoutClipDescriptor{records[2].element, UiLayoutOverflowPolicy::Scroll, {-999, -999}},
                        UiLayoutClipDescriptor{records[3].element, targetPolicy, {}}};
            }

            UiFocusBringIntoViewRequest Bring(const UiFocusBringIntoViewPolicy policy) const {
                const auto &descriptor = snapshot.Descriptor();
                const auto owner = UiFocusOwnerContext{descriptor.instance,
                                                       descriptor.canvas,
                                                       descriptor.document,
                                                       descriptor.sources.document,
                                                       descriptor.sources.tree,
                                                       descriptor.interaction,
                                                       {std::nullopt, UiFocusPresentationLayerId{Owner(), 1, 1}}};
                return {owner, {Stable<UiElementId>(4), snapshot.Records().back().element}, policy};
            }
        };

        TEST_CASE("Clip projection clamps scroll extents and composes nested clip chains", "[runtime_ui][layout][clipping]") {
            auto fixture = Fixture::Create();
            auto descriptors = fixture.Descriptors();
            auto projection = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            REQUIRE(projection.HasValue());

            const auto snapshot = std::move(projection).Value();
            REQUIRE(snapshot.Records().size() == 4);
            REQUIRE(snapshot.Clips().size() == 3);
            REQUIRE(snapshot.Scrolls().size() == 2);
            REQUIRE(snapshot.Scrolls()[0].content.extent == UiLogicalExtent{400, 400});
            REQUIRE(snapshot.Scrolls()[0].maximumOffset == UiLogicalPoint{300, 300});
            REQUIRE(snapshot.Scrolls()[0].offset == UiLogicalPoint{300, 300});
            REQUIRE(snapshot.Scrolls()[1].offset == UiLogicalPoint{0, 0});
            REQUIRE(snapshot.Records()[1].ownClip == 0);
            REQUIRE(snapshot.Records()[2].clip == 0);
            REQUIRE(snapshot.Records()[2].ownClip == 1);
            REQUIRE(snapshot.Records()[3].clip == 1);
            REQUIRE(snapshot.Clips()[1].parent == 0);
            REQUIRE(snapshot.Records()[3].scrollTranslation == UiLogicalPoint{-300, -300});
        }

        TEST_CASE("Clip snapshots keep leases during copy assignment and expose empty moved-from views",
                  "[runtime_ui][layout][clipping][lifecycle]") {
            auto fixture = Fixture::Create();
            const auto descriptors = fixture.Descriptors();
            auto first = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            auto second = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            REQUIRE(first.HasValue());
            REQUIRE(second.HasValue());

            auto source = std::move(first).Value();
            auto destination = std::move(second).Value();
            destination = source;
            REQUIRE(destination.Records().size() == 4);
            REQUIRE(source.Scrolls().size() == 2);

            auto moved = std::move(destination);
            REQUIRE(destination.Records().empty());
            REQUIRE(destination.Clips().empty());
            REQUIRE(destination.Scrolls().empty());
            REQUIRE_FALSE(destination.Descriptor().IsValid());
            REQUIRE(moved.Records().size() == 4);
        }

        TEST_CASE("Bring-into-view updates nested scroll state inner-to-outer", "[runtime_ui][layout][scroll]") {
            auto fixture = Fixture::Create();
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].scrollOffset = {};
            descriptors[2].scrollOffset = {};
            auto projection =
                fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, fixture.Bring(UiFocusBringIntoViewPolicy::Nearest)});
            REQUIRE(projection.HasValue());

            const auto snapshot = std::move(projection).Value();
            REQUIRE(snapshot.Scrolls().size() == 2);
            REQUIRE(snapshot.Scrolls()[0].offset == UiLogicalPoint{50, 50});
            REQUIRE(snapshot.Scrolls()[1].offset == UiLogicalPoint{160, 160});
            REQUIRE(snapshot.Records()[3].scrollTranslation == UiLogicalPoint{-210, -210});
        }

        TEST_CASE("Nearest reveal keeps reflowed controls stable within nested scroll viewports",
                  "[runtime_ui][layout][scroll][accessibility]") {
            auto fixture = Fixture::Create({{180, 160}, {160, 160}});
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].scrollOffset = {};
            UiLogicalPoint expectedInner;
            SECTION("the leading edge is closest to the viewport") {
                descriptors[2].scrollOffset = {};
                expectedInner = {100, 80};
            }
            SECTION("the focused control already covers the viewport") {
                descriptors[2].scrollOffset = {145, 160};
                expectedInner = descriptors[2].scrollOffset;
            }
            SECTION("the trailing edge is closest to the viewport") {
                descriptors[2].scrollOffset = {220, 220};
                expectedInner = {180, 160};
            }
            const auto bring = fixture.Bring(UiFocusBringIntoViewPolicy::Nearest);
            for (int pass = 0; pass < 2; ++pass) {
                const auto before = Horo::Tests::AllocationProbe::Count();
                const auto projection = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, bring});
                CHECK(Horo::Tests::AllocationProbe::Count() == before);
                REQUIRE(projection.HasValue());
                const auto scrolls = projection.Value().Scrolls();
                REQUIRE(scrolls.size() == 2);
                CHECK(scrolls[1].offset == expectedInner);
                CHECK(scrolls[0].offset == UiLogicalPoint{50, 50});
                descriptors[1].scrollOffset = scrolls[0].offset;
                descriptors[2].scrollOffset = scrolls[1].offset;
            }
        }

        TEST_CASE("Outer reveal aligns only the part of a focused control visible through a fixed clip",
                  "[runtime_ui][layout][scroll][accessibility]") {
            UiLogicalRect target{{120, 130}, {180, 200}};
            UiLogicalPoint expected{50, 50};
            SECTION("a partial target reveals its remaining interactive portion") {}
            SECTION("a fully clipped target cannot be recovered by scrolling its ancestor") {
                target.origin = {180, 180};
                expected = {};
            }
            auto fixture = Fixture::Create(target);
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].scrollOffset = {};
            descriptors[2].overflow = UiLayoutOverflowPolicy::Clip;
            descriptors[2].scrollOffset = {};
            const auto projection =
                fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, fixture.Bring(UiFocusBringIntoViewPolicy::Nearest)});
            REQUIRE(projection.HasValue());
            REQUIRE(projection.Value().Scrolls().size() == 1);
            CHECK(projection.Value().Scrolls()[0].offset == expected);
        }

        TEST_CASE("Inner scroll reveal accounts for fixed ancestors clipping the viewport", "[runtime_ui][layout][scroll][accessibility]") {
            using enum UiFocusBringIntoViewPolicy;
            auto policy = Nearest;
            UiLogicalExtent outer{100, 100};
            UiLogicalPoint expected{30, 30};
            SECTION("nearest moves an apparently visible control inside the exposed area") {}
            SECTION("center aligns with the exposed area") {
                policy = Center;
                expected = {35, 35};
            }
            SECTION("start aligns with the exposed area") {
                policy = Start;
                expected = {40, 40};
            }
            SECTION("end aligns with the exposed area") {
                policy = End;
            }
            SECTION("touching clips expose no area and preserve the offset") {
                outer.width = 70;
                policy = Start;
                expected = {5, 11};
            }
            auto fixture = Fixture::Create({{120, 120}, {20, 20}}, {80, 80}, outer);
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].overflow = UiLayoutOverflowPolicy::Clip;
            descriptors[1].scrollOffset = {};
            descriptors[2].scrollOffset = {5, 11};
            const auto bring = fixture.Bring(policy);
            for (int pass = 0; pass < 2; ++pass) {
                const auto before = Horo::Tests::AllocationProbe::Count();
                const auto projection = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, bring});
                CHECK(Horo::Tests::AllocationProbe::Count() == before);
                REQUIRE(projection.HasValue());
                const auto scrolls = projection.Value().Scrolls();
                REQUIRE(scrolls.size() == 1);
                CHECK(scrolls[0].offset == expected);
                CHECK(scrolls[0].viewport == UiLogicalRect{{80, 80}, {80, 80}});
                CHECK(scrolls[0].maximumOffset == UiLogicalPoint{220, 220});
                descriptors[2].scrollOffset = scrolls[0].offset;
            }
        }

        TEST_CASE("Focus reveal follows the target's inline direction without changing vertical alignment",
                  "[runtime_ui][layout][scroll][direction]") {
            using enum UiFocusBringIntoViewPolicy;
            auto direction = UiLayoutInlineDirection::RightToLeft;
            auto placement = UiLayoutHorizontalPlacement::FollowDirection;
            UiLogicalRect target{{180, 180}, {20, 20}};
            UiLogicalPoint start{-100, 100};
            UiLogicalPoint end{-40, 40};
            SECTION("logical edges follow the mirrored target") {}
            SECTION("a physical target keeps its edges inside a mirrored scroll container") {
                placement = UiLayoutHorizontalPlacement::Physical;
                target.origin.x = 0;
                start.x = -40;
                end.x = -100;
            }
            SECTION("left to right retains the original alignment") {
                direction = UiLayoutInlineDirection::LeftToRight;
                start.x = 100;
                end.x = 40;
            }
            auto fixture = Fixture::Create(target, {80, 80}, {100, 100}, direction, placement);
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].overflow = UiLayoutOverflowPolicy::Visible;
            descriptors[1].scrollOffset = {};
            const auto check = [&](const UiFocusBringIntoViewPolicy policy, const UiLogicalPoint expected) {
                const auto projection = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, fixture.Bring(policy)});
                REQUIRE(projection.HasValue());
                REQUIRE(projection.Value().Scrolls().size() == 1);
                CHECK(projection.Value().Scrolls()[0].offset == expected);
            };
            check(Start, start);
            check(End, end);
            check(Center, {(start.x + end.x) / 2, 70});
        }

        TEST_CASE("Nested focus reveal accounts for the remaining travel of a clipped outer scroll viewport",
                  "[runtime_ui][layout][scroll][accessibility]") {
            UiLogicalExtent outer{360, 260};
            auto direction = UiLayoutInlineDirection::LeftToRight;
            UiLogicalPoint translation{-75, -75};
            UiLogicalPoint origin{10, 10};
            UiLogicalPoint expectedOuter{40, 75};
            UiLogicalPoint expectedInner{35, 0};
            SECTION("the outer viewport can reveal only part of the horizontal distance") {}
            SECTION("the outer viewport has no horizontal travel after reflow") {
                outer.width = 400;
                expectedOuter.x = 0;
                expectedInner.x = 75;
            }
            SECTION("the outer viewport can reveal the target by itself") {
                outer.width = 300;
                expectedOuter.x = 75;
                expectedInner.x = 0;
            }
            SECTION("mirrored layout shares negative horizontal travel") {
                direction = UiLayoutInlineDirection::RightToLeft;
                expectedOuter.x = -40;
                expectedInner.x = -35;
                origin.x = -170;
                translation.x = 75;
            }
            auto fixture = Fixture::Create({{255, 255}, {20, 20}}, {220, 220}, outer, direction);
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[0].overflow = UiLayoutOverflowPolicy::Clip;
            descriptors[1].scrollOffset = {};
            descriptors[2].scrollOffset = {};
            const auto bring = fixture.Bring(UiFocusBringIntoViewPolicy::Nearest);
            for (int pass = 0; pass < 2; ++pass) {
                const auto before = Horo::Tests::AllocationProbe::Count();
                const auto projection = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, bring});
                CHECK(Horo::Tests::AllocationProbe::Count() == before);
                REQUIRE(projection.HasValue());
                const auto scrolls = projection.Value().Scrolls();
                REQUIRE(scrolls.size() == 2);
                CHECK(scrolls[0].viewport == UiLogicalRect{origin, outer});
                CHECK(scrolls[0].offset == expectedOuter);
                CHECK(scrolls[1].offset == expectedInner);
                CHECK(projection.Value().Records().back().scrollTranslation == translation);
                descriptors[1].scrollOffset = scrolls[0].offset;
                descriptors[2].scrollOffset = scrolls[1].offset;
            }
        }

        TEST_CASE("Focus reveal preserves scroll offsets when reflow leaves no visible area",
                  "[runtime_ui][layout][scroll][accessibility]") {
            UiLogicalRect target{{300, 300}, {20, 20}};
            UiLogicalExtent inner{80, 80};
            UiLogicalExtent outer{100, 100};
            SECTION("target width collapsed") {
                target.extent.width = 0;
            }
            SECTION("target height collapsed") {
                target.extent.height = 0;
            }
            SECTION("inner scroll viewport collapsed") {
                inner.height = 0;
            }
            SECTION("outer scroll viewport collapsed") {
                outer.width = 0;
            }
            auto fixture = Fixture::Create(target, inner, outer);
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].scrollOffset = {5, 11};
            descriptors[2].scrollOffset = {17, 23};
            using enum UiFocusBringIntoViewPolicy;
            for (const auto policy : {Nearest, Start, Center, End}) {
                CAPTURE(policy);
                const auto request = fixture.Bring(policy);
                const auto before = Horo::Tests::AllocationProbe::Count();
                const auto projection = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, request});
                CHECK(Horo::Tests::AllocationProbe::Count() == before);
                REQUIRE(projection.HasValue());
                const auto scrolls = projection.Value().Scrolls();
                REQUIRE(scrolls.size() == 2);
                CHECK(scrolls[0].offset == descriptors[1].scrollOffset);
                CHECK(scrolls[1].offset == descriptors[2].scrollOffset);
            }
        }

        TEST_CASE("A collapsed fixed clip prevents inner scrolling without suppressing ordinary offset clamping",
                  "[runtime_ui][layout][scroll][accessibility]") {
            auto fixture = Fixture::Create({{300, 300}, {20, 20}}, {80, 80}, {0, 100});
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].overflow = UiLayoutOverflowPolicy::Clip;
            descriptors[1].scrollOffset = {};
            const auto projection =
                fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, fixture.Bring(UiFocusBringIntoViewPolicy::Nearest)});
            REQUIRE(projection.HasValue());
            REQUIRE(projection.Value().Scrolls().size() == 1);
            CHECK(projection.Value().Scrolls()[0].offset == UiLogicalPoint{});
        }

        TEST_CASE("A collapsed non-clipping ancestor still allows focused descendants to scroll into view",
                  "[runtime_ui][layout][scroll][accessibility]") {
            auto fixture = Fixture::Create({{300, 300}, {20, 20}}, {0, 0});
            auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
            descriptors[1].scrollOffset = {};
            descriptors[2].overflow = UiLayoutOverflowPolicy::Visible;
            descriptors[2].scrollOffset = {};
            const auto projection =
                fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, fixture.Bring(UiFocusBringIntoViewPolicy::Nearest)});
            REQUIRE(projection.HasValue());
            REQUIRE(projection.Value().Scrolls().size() == 1);
            CHECK(projection.Value().Scrolls()[0].offset == UiLogicalPoint{210, 210});
        }

        TEST_CASE("Bring-into-view alignment policies resolve deterministically", "[runtime_ui][layout][scroll]") {
            struct AlignmentCase final {
                UiFocusBringIntoViewPolicy policy;
                UiLogicalPoint outer;
                UiLogicalPoint inner;
            };

            const std::array cases{AlignmentCase{UiFocusBringIntoViewPolicy::Start, {70, 70}, {220, 220}},
                                   AlignmentCase{UiFocusBringIntoViewPolicy::Center, {60, 60}, {190, 190}},
                                   AlignmentCase{UiFocusBringIntoViewPolicy::End, {50, 50}, {160, 160}}};
            for (const auto &alignment : cases) {
                auto fixture = Fixture::Create();
                auto descriptors = fixture.Descriptors(UiLayoutOverflowPolicy::Visible);
                descriptors[1].scrollOffset = {};
                descriptors[2].scrollOffset = {};
                const auto projection =
                    fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, fixture.Bring(alignment.policy)});
                REQUIRE(projection.HasValue());
                const auto snapshot = std::move(projection).Value();
                REQUIRE(snapshot.Scrolls()[0].offset == alignment.outer);
                REQUIRE(snapshot.Scrolls()[1].offset == alignment.inner);
            }
        }

        TEST_CASE("Stale reveal requests preserve the prior immutable generation", "[runtime_ui][layout][scroll][lifecycle]") {
            auto fixture = Fixture::Create();
            auto descriptors = fixture.Descriptors();
            auto first = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            REQUIRE(first.HasValue());
            std::optional<UiLayoutClipSnapshot> retained{std::move(first).Value()};

            auto stale = fixture.Bring(UiFocusBringIntoViewPolicy::Start);
            stale.owner.interaction = RevisionValue<UiInteractionRevision>(99);
            const auto rejected = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, stale});
            REQUIRE_FALSE(rejected.HasValue());
            REQUIRE(rejected.ErrorValue().code.Value() == UiErrors::LayoutClipSourceStale.code.Value());
            REQUIRE(retained->Scrolls()[0].offset == UiLogicalPoint{300, 300});

            REQUIRE(fixture.clipping.BeginRetirement().HasValue());
            const auto unavailable = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            REQUIRE_FALSE(unavailable.HasValue());
            REQUIRE(unavailable.ErrorValue().code.Value() == UiErrors::LayoutClipLifecycleUnavailable.code.Value());
            fixture.clipping.Shutdown();
            fixture.clipping.Shutdown();
            REQUIRE(fixture.clipping.IsDrained() == false);
            retained.reset();
            REQUIRE(fixture.clipping.IsDrained());
        }

        TEST_CASE("Clip projection rejects publication while every snapshot slot is leased", "[runtime_ui][layout][capacity]") {
            auto fixture = Fixture::Create();
            auto descriptors = fixture.Descriptors();
            auto firstResult = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            auto secondResult = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            auto thirdResult = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            REQUIRE(firstResult.HasValue());
            REQUIRE(secondResult.HasValue());
            REQUIRE(thirdResult.HasValue());
            std::optional<UiLayoutClipSnapshot> first{std::move(firstResult).Value()};
            auto second = std::move(secondResult).Value();
            auto third = std::move(thirdResult).Value();

            const auto exhausted = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            REQUIRE_FALSE(exhausted.HasValue());
            REQUIRE(exhausted.ErrorValue().code.Value() == UiErrors::LayoutClipSnapshotStorageExhausted.code.Value());
            REQUIRE(third.Scrolls()[0].offset == UiLogicalPoint{300, 300});

            first.reset();
            const auto recovered = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
            REQUIRE(recovered.HasValue());
            REQUIRE(second.Scrolls()[0].offset == UiLogicalPoint{300, 300});
        }

        TEST_CASE("Clip projection frame-hot updates use reserved storage", "[runtime_ui][layout][clipping][allocation]") {
            auto fixture = Fixture::Create();
            auto descriptors = fixture.Descriptors();
            REQUIRE(fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt}).HasValue());
            for (std::uint32_t iteration = 0; iteration < 4; ++iteration) {
                const auto before = Horo::Tests::AllocationProbe::Count();
                auto projection = fixture.clipping.Update(fixture.tree, fixture.snapshot, {descriptors, std::nullopt});
                const auto after = Horo::Tests::AllocationProbe::Count();
                REQUIRE(projection.HasValue());
                REQUIRE(after == before);
            }
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
