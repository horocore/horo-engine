#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiPointerInteraction.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <limits>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename Id> Id Identity() {
            return Id::Create(SerializedUiId{91}).Value();
        }

        template <typename Revision> Revision First() {
            return Revision::Create(1).Value();
        }

        class PointerLayout final : public UiLayoutEvaluator {
        public:
            Result<void> ResolveChildConstraints(const UiLayoutChildConstraintRequest &, std::span<UiLayoutConstraints>) const override {
                return Result<void>::Success();
            }

            Result<UiLayoutMeasurement> Measure(const UiLayoutMeasureRequest &) const override {
                return Result<UiLayoutMeasurement>::Success({{6400, 6400}, false, false});
            }

            Result<UiLayoutArrangement> Arrange(const UiLayoutArrangeRequest &request, std::span<UiLogicalRect>) const override {
                const auto rect = request.assignedContent;
                return Result<UiLayoutArrangement>::Success({rect, rect, rect, rect, rect, rect, NoUiBaseline});
            }
        };

        class GestureObserver final : public UiEventHandler {
        public:
            Result<UiEventResponse> Handle(UiElementHandle, const UiEventPhase phase, const UiRoutedEvent &event) override {
                if (phase != UiEventPhase::Target)
                    return Result<UiEventResponse>::Success({});
                const auto kind = event.gesture->kind;
                ++counts[static_cast<std::size_t>(kind)];
                if (kind == UiGestureKind::Press && pendingSample)
                    pendingSample->edge = UiPointerEdge::Release;
                if (kind == failure)
                    return Result<UiEventResponse>::Failure(MakeError(UiErrors::EventDispatchRouteInvalidated));
                if (interrupt == kind) {
                    if (shutdown)
                        interaction->Shutdown();
                    else if (retireTree)
                        tree->Shutdown();
                    else if (localCancel)
                        interaction->CancelTransient();
                    else {
                        const auto cancelled = captures->CancelContext(context, UiPointerCaptureCancellationReason::FocusLost);
                        REQUIRE(cancelled.HasValue());
                    }
                }
                return Result<UiEventResponse>::Success({false, false, prevented == kind});
            }

            Result<void> ApplyDefault(UiElementHandle, const UiRoutedEvent &) override {
                ++defaults;
                return Result<void>::Success();
            }

            std::array<std::uint32_t, static_cast<std::size_t>(UiGestureKind::Count)> counts{};
            std::uint32_t defaults{};
            UiGestureKind prevented{UiGestureKind::Count};
            UiGestureKind failure{UiGestureKind::Count};
            UiGestureKind interrupt{UiGestureKind::Count};
            UiPointerSample *pendingSample{};
            UiPointerInteraction *interaction{};
            UiPointerCaptureStore *captures{};
            UiElementTree *tree{};
            RuntimeUiInputContextId context;
            bool localCancel{};
            bool shutdown{};
            bool retireTree{};

            std::uint32_t Count(const UiGestureKind kind) const {
                return counts[static_cast<std::size_t>(kind)];
            }
        };

        struct PointerFixture {
            UiRenderMode mode;

            static UiLayoutEngine CreateLayout(const UiLayoutEngineDescriptor &descriptor) {
                auto created = UiLayoutEngine::Create(descriptor);
                if (created.HasError()) {
                    INFO("Pointer fixture layout admission: " << created.ErrorValue().code.Value() << ": " << created.ErrorValue().message);
                    REQUIRE(created.HasValue());
                }
                return std::move(created).Value();
            }

            UiOwnershipGeneration ownership{UiOwnershipGeneration::Create(91).Value()};
            UiElementTreeDescriptor descriptor{{ownership, 1, 1},
                                               {ownership, 2, 1},
                                               Identity<UiDocumentId>(),
                                               First<UiDocumentRevision>(),
                                               First<UiRuntimeTreeRevision>(),
                                               {1, 1, 1}};
            UiElementSlotAllocator slots{std::move(UiElementSlotAllocator::Create(ownership)).Value()};
            std::array<UiElementDescriptor, 1> elements{{{Identity<UiElementId>(), {}}}};
            UiElementTree tree{std::move(UiElementTree::Create(slots, descriptor, elements)).Value()};
            PointerLayout evaluator;
            UiLayoutEngine layoutOwner{
                CreateLayout({descriptor.instance, descriptor.canvas, descriptor.document, 1, 1, 2, First<UiInteractionRevision>()})};
            UiLayoutUpdateRequest request{{First<UiDocumentRevision>(), First<UiRuntimeTreeRevision>(), First<UiLayoutContentRevision>(),
                                           First<UiLayoutStyleRevision>(), First<UiLayoutIntrinsicRevision>(),
                                           First<UiLayoutCanvasRevision>(), First<UiLayoutPolicyRevision>()},
                                          {{0, 0}, {6400, 6400}},
                                          {{0, 0}, {6400, 6400}},
                                          &evaluator};
            UiLayoutSnapshot layout{std::move(layoutOwner.Update(tree, request)).Value()};
            UiElementHandle target{layout.Records().front().element};
            std::array<UiHitTestElement, 1> projection{{{target, {}, {}, {}, 0, false, true, true}}};
            UiHitTestStore hitOwner{
                std::move(UiHitTestStore::Create({descriptor.instance, descriptor.canvas, descriptor.document, mode, {6400, 6400}, 1, 2}))
                    .Value()};
            UiHitTestSnapshot hit{std::move(hitOwner.Publish(layout, projection)).Value()};
            UiRenderViewId view{ownership, 3, 1};
            RuntimeUiInputContextId context{ownership, 4, 1};
            UiPresentedInteractionState presented{std::move(UiPresentedInteractionState::Create(view, descriptor.canvas)).Value()};
            UiPointerCaptureStore captures{std::move(UiPointerCaptureStore::Create({ownership, MaximumUiInteractionPointers})).Value()};
            UiEventDispatcher dispatcher{
                std::move(UiEventDispatcher::Create({descriptor.instance, descriptor.canvas, descriptor.document, 1})).Value()};
            UiResolvedScreenCanvas canvas{{6400, 6400}, {100, 100}, {1, 1}};
            GestureObserver observer;
            std::optional<UiPointerInteraction> interaction;
            std::uint64_t sequence{1};

            explicit PointerFixture(const bool draggable = true, const UiRenderMode renderMode = UiRenderMode::ScreenSpaceOverlay)
                : mode(renderMode) {
                UiPresentationReceipt receipt{view,
                                              descriptor.canvas,
                                              layout.Descriptor().interaction,
                                              First<UiRenderSnapshotRevision>(),
                                              UiPresentationOutcome::Presented,
                                              UiPresentationReason::None};
                if (mode == UiRenderMode::WorldSpace)
                    receipt.worldProjection = UiWorldCanvasProjection{{}, {2, 0, 0}, {0, 2, 0}};
                REQUIRE(presented.Apply(receipt).HasValue());
                const UiPointerCaptureContext owner{context,
                                                    view,
                                                    descriptor.instance,
                                                    descriptor.canvas,
                                                    descriptor.document,
                                                    tree.Revision(),
                                                    layout.Descriptor().interaction};
                const std::array policies{UiPointerTargetPolicy{target, draggable, true}};
                interaction.emplace(std::move(UiPointerInteraction::Create({owner}, policies)).Value());
                observer.interaction = &*interaction;
                observer.captures = &captures;
                observer.tree = &tree;
                observer.context = context;
            }

            Result<UiPointerInteractionResult> Pump(const UiPointerEdge edge, const float x, const std::uint64_t time) {
                const std::array samples{
                    UiPointerSample{UiPointerId::Create(1).Value(), edge, UiPointerModality::Touch, UiPointerButton::Primary, x, 10.0F}};
                return interaction->Pump({tree, hit, presented, captures, dispatcher, observer}, canvas, samples, time, sequence);
            }

            Result<UiPointerInteractionResult> Tick(const std::uint64_t time) {
                return interaction->Pump({tree, hit, presented, captures, dispatcher, observer}, canvas, {}, time, sequence);
            }

            Result<UiPointerInteractionResult> PumpWorld(std::span<const UiPointerSample> samples, const std::uint64_t time) {
                return interaction->Pump({tree, hit, presented, captures, dispatcher, observer}, {}, samples, time, sequence);
            }

            Result<UiPointerInteractionResult> Accessible(const UiAccessibleGesture gesture) {
                return interaction->Accessible({tree, hit, presented, captures, dispatcher, observer}, target, gesture, sequence);
            }
        };

        UiPointerSample WorldSample(const UiPointerEdge edge, const float x = 0.5F) {
            return {.pointer = UiPointerId::Create(1).Value(),
                    .edge = edge,
                    .modality = UiPointerModality::WorldRay,
                    .worldRay = Math::Ray{{x, 0.5F, 1}, {0, 0, -1}, 0, 2}};
        }

        TEST_CASE("World rays use the presented canvas for capture movement and activation", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            const std::array press{WorldSample(UiPointerEdge::Press)};
            const auto held = fixture.PumpWorld(press, 1);
            REQUIRE(held.HasValue());
            CHECK(held.Value().activePointers == 1);

            SECTION("a release on the same target activates it") {
                const std::array release{WorldSample(UiPointerEdge::Release)};
                REQUIRE(fixture.PumpWorld(release, 2).HasValue());
                CHECK(fixture.observer.Count(UiGestureKind::Tap) == 1);
            }
            SECTION("a ray outside the canvas still moves the captured contact") {
                const std::array move{WorldSample(UiPointerEdge::Move, 3)};
                REQUIRE(fixture.PumpWorld(move, 2).HasValue());
                CHECK(fixture.observer.Count(UiGestureKind::DragBegin) == 1);
                const std::array release{WorldSample(UiPointerEdge::Release, 3)};
                const auto ended = fixture.PumpWorld(release, 3);
                REQUIRE(ended.HasValue());
                CHECK(ended.Value().activePointers == 0);
                CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            }
            SECTION("tracking loss cancels without requiring a ray") {
                auto cancelled = WorldSample(UiPointerEdge::Cancel);
                cancelled.worldRay.reset();
                const auto ended = fixture.PumpWorld(std::span{&cancelled, 1}, 2);
                REQUIRE(ended.HasValue());
                CHECK(ended.Value().activePointers == 0);
                CHECK(fixture.observer.Count(UiGestureKind::Cancel) == 1);
                const std::array release{WorldSample(UiPointerEdge::Release)};
                REQUIRE(fixture.PumpWorld(release, 3).HasValue());
                CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            }
        }

        TEST_CASE("World double taps require an uninterrupted controller and button", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            std::array tap{WorldSample(UiPointerEdge::Press), WorldSample(UiPointerEdge::Release)};
            REQUIRE(fixture.PumpWorld(tap, 1).HasValue());
            const auto other = UiPointerId::Create(2).Value();
            auto lost = WorldSample(UiPointerEdge::Cancel);
            lost.worldRay.reset();
            bool doubleTap{};
            SECTION("the same source can double tap") {
                doubleTap = true;
            }
            SECTION("two controllers cannot combine taps") {
                for (auto &edge : tap)
                    edge.pointer = other;
            }
            SECTION("a different button starts a new gesture") {
                for (auto &edge : tap)
                    edge.button = UiPointerButton::Secondary;
            }
            SECTION("a missed press breaks the tap sequence") {
                const std::array miss{WorldSample(UiPointerEdge::Press, 3), WorldSample(UiPointerEdge::Release, 3)};
                REQUIRE(fixture.PumpWorld(miss, 2).Value().activePointers == 0);
            }
            SECTION("a prevented press breaks the tap sequence") {
                fixture.observer.prevented = UiGestureKind::Press;
                REQUIRE(fixture.PumpWorld(tap, 2).Value().activePointers == 0);
                fixture.observer.prevented = UiGestureKind::Count;
            }
            SECTION("a drag breaks the tap sequence only on its own controller") {
                std::array drag{WorldSample(UiPointerEdge::Press), WorldSample(UiPointerEdge::Move, 1),
                                WorldSample(UiPointerEdge::Release, 1)};
                doubleTap = GENERATE(false, true);
                if (doubleTap)
                    for (auto &edge : drag)
                        edge.pointer = other;
                REQUIRE(fixture.PumpWorld(drag, 2).Value().activePointers == 0);
                CHECK(fixture.observer.Count(UiGestureKind::DragBegin) == 1);
            }
            SECTION("tracking loss after release disarms the previous source") {
                REQUIRE(fixture.PumpWorld({&lost, 1}, 2).HasValue());
            }
            SECTION("focus loss while pressed disarms the previous tap before a timer tick") {
                REQUIRE(fixture.PumpWorld({tap.data(), 1}, 2).HasValue());
                REQUIRE(fixture.captures.CancelContext(fixture.context, UiPointerCaptureCancellationReason::FocusLost).HasValue());
                REQUIRE(fixture.Tick(2).HasValue());
            }
            SECTION("tracking loss on another controller preserves the gesture") {
                lost.pointer = other;
                REQUIRE(fixture.PumpWorld({&lost, 1}, 2).HasValue());
                doubleTap = true;
            }
            REQUIRE(fixture.PumpWorld(tap, 3).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == (doubleTap ? 1U : 2U));
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == (doubleTap ? 1U : 0U));
        }

        TEST_CASE("A prevented world double tap cannot reuse the first tap", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            const std::array tap{WorldSample(UiPointerEdge::Press), WorldSample(UiPointerEdge::Release)};
            REQUIRE(fixture.PumpWorld(tap, 1).HasValue());
            fixture.observer.prevented = UiGestureKind::DoubleTap;
            REQUIRE(fixture.PumpWorld(tap, 2).Value().defaultPrevented);
            fixture.observer.prevented = UiGestureKind::Count;
            REQUIRE(fixture.PumpWorld(tap, 3).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 2);
        }

        TEST_CASE("World pointer capture recognizes angled movement on a distant canvas", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            constexpr float originX = 16'777'216.0F;
            const UiWorldCanvasProjection plane{{originX, 0, 0}, {2, 0, 0}, {0, 2, 0}};
            const UiPresentationReceipt placement{fixture.view,
                                                  fixture.descriptor.canvas,
                                                  fixture.layout.Descriptor().interaction,
                                                  UiRenderSnapshotRevision::Create(2).Value(),
                                                  UiPresentationOutcome::Presented,
                                                  UiPresentationReason::None,
                                                  plane};
            REQUIRE(fixture.presented.Apply(placement).HasValue());

            auto pointer = WorldSample(UiPointerEdge::Press, originX);
            pointer.worldRay->origin.z = 0.8F;
            const std::span samples{&pointer, 1};
            REQUIRE(fixture.PumpWorld(samples, 1).Value().activePointers == 1);
            pointer.edge = UiPointerEdge::Move;
            pointer.worldRay->direction = {0.6F, 0, -0.8F};
            REQUIRE(fixture.PumpWorld(samples, 2).Value().activePointers == 1);
            CHECK(fixture.observer.Count(UiGestureKind::DragBegin) == 1);

            pointer.edge = UiPointerEdge::Cancel;
            pointer.worldRay.reset();
            REQUIRE(fixture.PumpWorld(samples, 3).Value().activePointers == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Cancel) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
        }

        TEST_CASE("A world ray without a plane intersection cannot advance a gesture", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            const std::array press{WorldSample(UiPointerEdge::Press)};
            REQUIRE(fixture.PumpWorld(press, 1).Value().activePointers == 1);
            auto unlocated = WorldSample(UiPointerEdge::Move);
            unlocated.worldRay->direction = {1, 0, 0};
            const std::array uncertainMove{unlocated};

            SECTION("the last hit cannot trigger a long press") {
                REQUIRE(fixture.PumpWorld(uncertainMove, 600).Value().activePointers == 1);
                CHECK(fixture.observer.Count(UiGestureKind::LongPress) == 0);
            }
            SECTION("the interrupted press cannot turn into a tap when the ray returns") {
                REQUIRE(fixture.PumpWorld(uncertainMove, 2).Value().activePointers == 1);
                const std::array release{WorldSample(UiPointerEdge::Release)};
                REQUIRE(fixture.PumpWorld(release, 3).Value().activePointers == 0);
                CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            }
            SECTION("a ray reduced to an endpoint releases capture without tapping") {
                auto release = WorldSample(UiPointerEdge::Release);
                release.worldRay->maximumDistance = release.worldRay->minimumDistance;
                REQUIRE(fixture.PumpWorld(std::span{&release, 1}, 2).Value().activePointers == 0);
                CHECK(fixture.observer.Count(UiGestureKind::Release) == 1);
                CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            }
            SECTION("an active drag keeps capture without reusing its last position as an update") {
                const std::array drag{WorldSample(UiPointerEdge::Move, 0.9F)};
                REQUIRE(fixture.PumpWorld(drag, 2).Value().activePointers == 1);
                REQUIRE(fixture.observer.Count(UiGestureKind::DragBegin) == 1);
                REQUIRE(fixture.PumpWorld(uncertainMove, 3).Value().activePointers == 1);
                CHECK(fixture.observer.Count(UiGestureKind::DragUpdate) == 0);
                const std::array resumed{WorldSample(UiPointerEdge::Move, 1.1F)};
                REQUIRE(fixture.PumpWorld(resumed, 4).Value().activePointers == 1);
                CHECK(fixture.observer.Count(UiGestureKind::DragUpdate) == 1);
            }
        }

        TEST_CASE("World pointer cancellation survives input buffer reuse during press dispatch", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            std::array samples{WorldSample(UiPointerEdge::Press), WorldSample(UiPointerEdge::Cancel)};
            fixture.observer.pendingSample = &samples.back();
            const auto result = fixture.PumpWorld(samples, 1);
            REQUIRE(result.HasValue());
            CHECK(samples.back().edge == UiPointerEdge::Release);
            CHECK(result.Value().activePointers == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Cancel) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::Release) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
        }

        TEST_CASE("An invalid ray rejects its whole batch before any pointer default", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            std::array samples{WorldSample(UiPointerEdge::Press), WorldSample(UiPointerEdge::Release)};
            samples.back().worldRay->direction.z = -2;
            const auto rejected = fixture.PumpWorld(samples, 1);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == UiErrors::HitTestInvalid.code.Value());
            CHECK(fixture.observer.Count(UiGestureKind::Press) == 0);
            CHECK(fixture.sequence == 1);
        }

        TEST_CASE("An advanced world presentation drains obsolete pointer state on an empty tick", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            const std::array press{WorldSample(UiPointerEdge::Press)};
            REQUIRE(fixture.PumpWorld(press, 1).Value().activePointers == 1);
            const auto sequence = fixture.sequence;
            UiPresentationReceipt receipt{fixture.view,
                                          fixture.descriptor.canvas,
                                          fixture.layout.Descriptor().interaction.Next().Value(),
                                          UiRenderSnapshotRevision::Create(2).Value(),
                                          UiPresentationOutcome::Presented,
                                          UiPresentationReason::None};
            if (GENERATE(false, true))
                receipt.worldProjection = fixture.presented.WorldProjection();
            REQUIRE(fixture.presented.Apply(receipt).Value());
            const auto rejected = fixture.PumpWorld({}, 600);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == UiErrors::EventDispatchSourceStale.code.Value());
            CHECK(fixture.sequence == sequence);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("World presentation loss retires capture before physical or accessible defaults", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            const auto plane = *fixture.presented.WorldProjection();
            const std::array press{WorldSample(UiPointerEdge::Press)};
            REQUIRE(fixture.PumpWorld(press, 1).Value().activePointers == 1);

            const bool skipped = GENERATE(false, true);
            UiPresentationReceipt receipt{fixture.view,
                                          fixture.descriptor.canvas,
                                          fixture.layout.Descriptor().interaction,
                                          UiRenderSnapshotRevision::Create(2).Value(),
                                          skipped ? UiPresentationOutcome::Skipped : UiPresentationOutcome::Failed,
                                          skipped ? UiPresentationReason::Suppressed : UiPresentationReason::ExecutionFailure};
            REQUIRE(fixture.presented.Apply(receipt).HasValue());
            const auto sequenceBeforeLoss = fixture.sequence;
            SECTION("an empty tick cannot fire a pending long press") {
                const auto rejected = fixture.PumpWorld({}, 600);
                REQUIRE(rejected.HasError());
                CHECK(rejected.ErrorValue().code.Value() == UiErrors::HitTestNotPresented.code.Value());
                CHECK(fixture.observer.Count(UiGestureKind::LongPress) == 0);
            }
            SECTION("a retained focus target cannot activate through accessibility") {
                const auto rejected = fixture.Accessible(UiAccessibleGesture::Activate);
                REQUIRE(rejected.HasError());
                CHECK(rejected.ErrorValue().code.Value() == UiErrors::HitTestNotPresented.code.Value());
            }
            CHECK(fixture.captures.IsDrained());
            CHECK(fixture.sequence == sequenceBeforeLoss);

            receipt.snapshotRevision = UiRenderSnapshotRevision::Create(3).Value();
            receipt.outcome = UiPresentationOutcome::Presented;
            receipt.reason = UiPresentationReason::None;
            receipt.worldProjection = plane;
            REQUIRE(fixture.presented.Apply(receipt).HasValue());
            const std::array release{WorldSample(UiPointerEdge::Release)};
            REQUIRE(fixture.PumpWorld(release, 601).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            REQUIRE(fixture.PumpWorld(press, 602).HasValue());
            REQUIRE(fixture.PumpWorld(release, 603).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 1);
        }

        TEST_CASE("World gestures cannot cross a presentation gap between input pumps", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            const auto plane = *fixture.presented.WorldProjection();
            const std::array tap{WorldSample(UiPointerEdge::Press), WorldSample(UiPointerEdge::Release)};
            REQUIRE(fixture.PumpWorld(tap, 1).HasValue());
            REQUIRE(fixture.Accessible(UiAccessibleGesture::PickUp).HasValue());
            auto held = WorldSample(UiPointerEdge::Press);
            held.pointer = UiPointerId::Create(2).Value();
            REQUIRE(fixture.PumpWorld({&held, 1}, 1).Value().activePointers == 1);

            const bool skipped = GENERATE(false, true);
            UiPresentationReceipt receipt{fixture.view,
                                          fixture.descriptor.canvas,
                                          fixture.layout.Descriptor().interaction,
                                          UiRenderSnapshotRevision::Create(2).Value(),
                                          skipped ? UiPresentationOutcome::Skipped : UiPresentationOutcome::Failed,
                                          skipped ? UiPresentationReason::Suppressed : UiPresentationReason::ExecutionFailure};
            REQUIRE(fixture.presented.Apply(receipt).HasValue());
            const bool ownerCancelled = GENERATE(false, true);
            if (ownerCancelled)
                REQUIRE(fixture.captures.CancelView(fixture.view, UiPointerCaptureCancellationReason::Suspended).HasValue());
            receipt.snapshotRevision = UiRenderSnapshotRevision::Create(3).Value();
            receipt.outcome = UiPresentationOutcome::Presented;
            receipt.reason = UiPresentationReason::None;
            receipt.worldProjection = plane;
            REQUIRE(fixture.presented.Apply(receipt).HasValue());

            CHECK(fixture.Accessible(UiAccessibleGesture::Drop).HasError());
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == 0);
            REQUIRE(fixture.PumpWorld(tap, 2).Value().activePointers == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Cancel) == (ownerCancelled ? 1U : 0U));
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 2);
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 0);

            REQUIRE(fixture.Accessible(UiAccessibleGesture::PickUp).HasValue());
            receipt.snapshotRevision = UiRenderSnapshotRevision::Create(4).Value();
            REQUIRE(fixture.presented.Apply(receipt).HasValue());
            REQUIRE(fixture.Accessible(UiAccessibleGesture::Drop).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == 1);
            REQUIRE(fixture.PumpWorld(tap, 3).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 1);
        }

        TEST_CASE("World pointer timer failure retires an accessible drag before routing another default",
                  "[runtime_ui][pointer][world][qualification]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};
            REQUIRE(fixture.Accessible(UiAccessibleGesture::PickUp).HasValue());
            const std::array press{WorldSample(UiPointerEdge::Press)};
            REQUIRE(fixture.PumpWorld(press, 1).Value().activePointers == 1);

            fixture.observer.failure = UiGestureKind::LongPress;
            const auto failed = fixture.PumpWorld({}, 601);
            REQUIRE(failed.HasError());
            CHECK(failed.ErrorValue().code.Value() == UiErrors::EventDispatchRouteInvalidated.code.Value());
            CHECK(fixture.captures.IsDrained());
            CHECK(fixture.Accessible(UiAccessibleGesture::Drop).HasError());
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == 0);

            REQUIRE(fixture.Accessible(UiAccessibleGesture::PickUp).HasValue());
            REQUIRE(fixture.Accessible(UiAccessibleGesture::Drop).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == 1);
        }

        TEST_CASE("A world ray cannot apply a default after its presented plane is replaced", "[runtime_ui][pointer][world]") {
            PointerFixture fixture{true, UiRenderMode::WorldSpace};

            struct ReplaceWorldPlane final : UiEventHandler {
                UiPresentedInteractionState &presented;
                UiPresentationReceipt receipt;
                bool applied{};

                ReplaceWorldPlane(UiPresentedInteractionState &tracker, const UiPresentationReceipt &replacement)
                    : presented(tracker), receipt(replacement) {}

                Result<UiEventResponse> Handle(UiElementHandle, const UiEventPhase phase, const UiRoutedEvent &) override {
                    if (phase == UiEventPhase::Target)
                        REQUIRE(presented.Apply(receipt).HasValue());
                    return Result<UiEventResponse>::Success({});
                }

                Result<void> ApplyDefault(UiElementHandle, const UiRoutedEvent &) override {
                    applied = true;
                    return Result<void>::Success();
                }
            };

            ReplaceWorldPlane route{fixture.presented,
                                    {fixture.view, fixture.descriptor.canvas, fixture.layout.Descriptor().interaction,
                                     UiRenderSnapshotRevision::Create(2).Value(), UiPresentationOutcome::Presented,
                                     UiPresentationReason::None, UiWorldCanvasProjection{{10, 0, 0}, {2, 0, 0}, {0, 2, 0}}}};

            const std::array press{WorldSample(UiPointerEdge::Press)};
            const auto rejected =
                fixture.interaction->Pump({fixture.tree, fixture.hit, fixture.presented, fixture.captures, fixture.dispatcher, route}, {},
                                          press, 1, fixture.sequence);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == UiErrors::HitTestSourceStale.code.Value());
            CHECK_FALSE(route.applied);
            CHECK(fixture.Tick(2).Value().activePointers == 0);
        }

        TEST_CASE("Prevented gesture begin retries without update or drop", "[runtime_ui][pointer][prevention]") {
            const bool draggable = GENERATE(false, true);
            PointerFixture fixture{draggable};
            const auto begin = draggable ? UiGestureKind::DragBegin : UiGestureKind::PanBegin;
            fixture.observer.prevented = begin;
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Move, 30, 2).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Move, 40, 3).HasValue());
            CHECK(fixture.observer.Count(begin) == 2);
            CHECK(fixture.observer.Count(UiGestureKind::PanUpdate) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::DragUpdate) == 0);
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 40, 4).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::PanEnd) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Release) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 0);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Prevented movement cannot become a tap or long press after returning", "[runtime_ui][pointer][prevention]") {
            const bool draggable = GENERATE(false, true);
            PointerFixture fixture{draggable};
            const auto begin = draggable ? UiGestureKind::DragBegin : UiGestureKind::PanBegin;
            fixture.observer.prevented = begin;
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Move, 30, 2).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Move, 10, 3).HasValue());
            REQUIRE(fixture.Tick(501).HasValue());
            CHECK(fixture.observer.Count(begin) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::LongPress) == 0);
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 10, 502).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::PanEnd) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Release) == 1);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Release beyond slop without a move sample cannot activate a tap", "[runtime_ui][pointer][boundary]") {
            PointerFixture fixture;
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 30, 2).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::DragBegin) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Release) == 1);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Callbacks cannot revive revoked gesture contacts", "[runtime_ui][pointer][lifetime]") {
            const auto interrupted = GENERATE(UiGestureKind::Press, UiGestureKind::DragBegin, UiGestureKind::LongPress);
            const auto mode = GENERATE(0, 1, 2, 3);
            PointerFixture fixture;
            fixture.observer.interrupt = interrupted;
            fixture.observer.localCancel = mode == 1;
            fixture.observer.shutdown = mode == 2;
            fixture.observer.retireTree = mode == 3;
            if (interrupted == UiGestureKind::Press)
                REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasError());
            else {
                REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasValue());
                if (interrupted == UiGestureKind::DragBegin)
                    REQUIRE(fixture.Pump(UiPointerEdge::Move, 30, 2).HasError());
                else
                    REQUIRE(fixture.Tick(501).HasError());
            }
            CHECK(fixture.captures.IsDrained());
            CHECK_FALSE(fixture.interaction->HasAccessibleDrag());
            CHECK(fixture.observer.Count(UiGestureKind::DragUpdate) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == 0);
            CHECK(fixture.observer.defaults == (interrupted == UiGestureKind::Press ? 0 : 1));
        }

        TEST_CASE("Screen double taps require the same modality and button", "[runtime_ui][pointer][terminal]") {
            PointerFixture fixture;
            const auto click = [&](UiPointerModality modality, UiPointerButton button, std::uint64_t time) {
                const auto pointer = UiPointerId::Create(1).Value();
                const std::array samples{UiPointerSample{pointer, UiPointerEdge::Press, modality, button, 10, 10},
                                         UiPointerSample{pointer, UiPointerEdge::Release, modality, button, 10, 10}};
                REQUIRE(fixture.interaction
                            ->Pump({fixture.tree, fixture.hit, fixture.presented, fixture.captures, fixture.dispatcher, fixture.observer},
                                   fixture.canvas, samples, time, fixture.sequence)
                            .HasValue());
            };
            const auto modality = GENERATE(UiPointerModality::Mouse, UiPointerModality::Pen, UiPointerModality::Touch);
            const auto button = modality == UiPointerModality::Mouse ? UiPointerButton::Secondary : UiPointerButton::Primary;
            click(UiPointerModality::Mouse, UiPointerButton::Primary, 1);
            click(modality, button, 2);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 2);
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 0);
            click(modality, button, 3);
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 1);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Prevented taps do not seed a double tap and release is not cancellation", "[runtime_ui][pointer][terminal]") {
            PointerFixture fixture;
            fixture.observer.prevented = UiGestureKind::Tap;
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 10, 2).HasValue());
            fixture.observer.prevented = UiGestureKind::Count;
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 3).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 10, 4).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 2);
            CHECK(fixture.observer.Count(UiGestureKind::DoubleTap) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Release) == 2);
            CHECK(fixture.observer.Count(UiGestureKind::Cancel) == 0);
        }

        TEST_CASE("Normal admitted movement and long press have distinct terminal semantics", "[runtime_ui][pointer][gesture]") {
            const bool drag = GENERATE(false, true);
            PointerFixture fixture{drag};
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Move, 30, 2).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Move, 40, 3).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 40, 4).HasValue());
            CHECK(fixture.observer.Count(drag ? UiGestureKind::DragBegin : UiGestureKind::PanBegin) == 1);
            CHECK(fixture.observer.Count(drag ? UiGestureKind::DragUpdate : UiGestureKind::PanUpdate) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::Drop) == (drag ? 1 : 0));
            CHECK(fixture.observer.Count(UiGestureKind::PanEnd) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 10).HasValue());
            REQUIRE(fixture.Tick(510).HasValue());
            REQUIRE(fixture.Tick(900).HasValue());
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 10, 901).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::LongPress) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Two physical touches produce pinch but never hover or tap", "[runtime_ui][pointer][touch]") {
            PointerFixture fixture;
            const auto pump = [&](const std::uint32_t pointer, const UiPointerEdge edge, const float x, const std::uint64_t time) {
                const std::array samples{
                    UiPointerSample{UiPointerId::Create(pointer).Value(), edge, UiPointerModality::Touch, UiPointerButton::Primary, x, 10}};
                return fixture.interaction->Pump({fixture.tree, fixture.hit, fixture.presented, fixture.captures, fixture.dispatcher,
                                                  fixture.observer},
                                                 fixture.canvas, samples, time, fixture.sequence);
            };
            REQUIRE(pump(1, UiPointerEdge::Press, 10, 1).HasValue());
            REQUIRE(pump(2, UiPointerEdge::Press, 30, 2).HasValue());
            REQUIRE(pump(2, UiPointerEdge::Move, 50, 3).HasValue());
            REQUIRE(fixture.Tick(900).HasValue());
            REQUIRE(pump(2, UiPointerEdge::Release, 50, 901).HasValue());
            REQUIRE(pump(1, UiPointerEdge::Release, 10, 902).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::PinchRotate) == 1);
            CHECK(fixture.observer.Count(UiGestureKind::LongPress) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 0);
            CHECK(fixture.observer.Count(UiGestureKind::HoverEnter) == 0);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Mouse hover is routed without capture and prevention retries entry", "[runtime_ui][pointer][hover]") {
            PointerFixture fixture;
            const auto pump = [&](const float x, const std::uint64_t time) {
                const std::array samples{UiPointerSample{UiPointerId::Create(1).Value(), UiPointerEdge::Move, UiPointerModality::Mouse,
                                                         UiPointerButton::Primary, x, 10}};
                return fixture.interaction->Pump({fixture.tree, fixture.hit, fixture.presented, fixture.captures, fixture.dispatcher,
                                                  fixture.observer},
                                                 fixture.canvas, samples, time, fixture.sequence);
            };
            fixture.observer.prevented = UiGestureKind::HoverEnter;
            REQUIRE(pump(10, 1).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::HoverMove) == 0);
            fixture.observer.prevented = UiGestureKind::Count;
            REQUIRE(pump(10, 2).HasValue());
            REQUIRE(pump(20, 3).HasValue());
            REQUIRE(pump(120, 4).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::HoverEnter) == 2);
            CHECK(fixture.observer.Count(UiGestureKind::HoverMove) == 2);
            CHECK(fixture.observer.Count(UiGestureKind::HoverLeave) == 1);
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Malformed batches and clocks fail before defaults while capacity failure drains the admitted prefix",
                  "[runtime_ui][pointer][bounds]") {
            PointerFixture fixture;
            std::array<UiPointerSample, MaximumUiInteractionPointers + 1> samples{};
            for (std::size_t index = 0; index < samples.size(); ++index)
                samples[index] = {UiPointerId::Create(index + 1).Value(),
                                  UiPointerEdge::Press,
                                  UiPointerModality::Touch,
                                  UiPointerButton::Primary,
                                  10,
                                  10};
            const auto environment = UiPointerInteractionEnvironment{fixture.tree,     fixture.hit,        fixture.presented,
                                                                     fixture.captures, fixture.dispatcher, fixture.observer};
            auto malformed = samples;
            malformed.back().pixelX = std::numeric_limits<float>::infinity();
            REQUIRE(fixture.interaction->Pump(environment, fixture.canvas, malformed, 1, fixture.sequence).HasError());
            CHECK(fixture.observer.defaults == 0);
            CHECK(fixture.captures.IsDrained());
            REQUIRE(fixture.interaction->Pump(environment, fixture.canvas, samples, 2, fixture.sequence).HasError());
            CHECK(fixture.captures.IsDrained());
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 3).HasValue());
            const auto before = fixture.observer.defaults;
            REQUIRE(fixture.Tick(2).HasError());
            CHECK(fixture.observer.defaults == before);
            REQUIRE(fixture.Pump(UiPointerEdge::Cancel, 10, 4).HasValue());
            CHECK(fixture.captures.IsDrained());
        }

        TEST_CASE("Quiescent moves rebind live gesture ownership and moved-from recognizers reject input", "[runtime_ui][pointer][move]") {
            PointerFixture fixture;
            REQUIRE(fixture.Pump(UiPointerEdge::Press, 10, 1).HasValue());
            UiPointerInteraction moved{std::move(*fixture.interaction)};
            REQUIRE(fixture.Tick(2).HasError());
            fixture.interaction.emplace(std::move(moved));
            fixture.observer.interaction = &*fixture.interaction;
            REQUIRE(fixture.Pump(UiPointerEdge::Release, 10, 3).HasValue());
            CHECK(fixture.observer.Count(UiGestureKind::Tap) == 1);
            CHECK(fixture.captures.IsDrained());
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
