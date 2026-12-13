#include "UiAnimationOwnerIntegrationFixture.h"

#include <string>
#include <string_view>

namespace {
    using namespace Horo;
    using namespace Horo::Runtime;
    using namespace Horo::Runtime::Ui;
    using namespace Horo::Runtime::Ui::ReloadTests;
    using namespace Horo::Runtime::Ui::AnimationTests;
}  // namespace

TEST_CASE("Visual accessibility survives Runtime UI asset replacement with the same policy revision",
          "[runtime_ui][animation][integration][reload][accessibility]") {
    auto allocator = UiElementSlotAllocator::Create(ReloadTests::Owner()).Value();
    HostFixture fixture{{.allocator = &allocator, .decorativeMotion = true, .contrastVariants = true}};
    auto &participant = *fixture.participant;
    REQUIRE(participant.SetVisualAccessibility({20, true, true}).HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    const auto retained = Frame(participant);

    auto replacement = Generation(allocator, 100);
    auto resources = Resources(replacement.Canvases().front(), false, 1000000000, false, false, true);
    resources.definition.animations.front().motionIntent = UiAnimationMotionIntent::Decorative;
    const auto reloaded = participant.Reload(std::move(replacement), allocator, std::move(resources.registry), std::move(resources.styles),
                                             std::move(resources.definition),
                                             {UiAnimationReloadPolicy::Cancel, UiStructuralCommitPoint::ApplyQueuedOwnerThreadCommands});
    REQUIRE(reloaded.HasValue());
    CHECK(participant.SetVisualAccessibility({19, false, false}).HasError());
    CHECK(participant.SetVisualAccessibility({20, false, false}).HasError());
    REQUIRE(participant.Start(Stable<UiAnimationId>(1)).HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    const auto current = Frame(participant);
    REQUIRE(current.Timelines().size() == 1);
    CHECK(current.Timelines().front().playback.outcome == UiAnimationOutcome::Completed);
    CheckGeometry(current, 50);
    CHECK(current.Controls().front().source != retained.Controls().front().source);
    for (const auto *frame : {&retained, &current}) {
        const auto style = frame->Styles().Get(frame->Controls().front().source.element);
        REQUIRE(style.HasValue());
        const auto properties = frame->Styles().Properties(style.Value());
        const auto fill =
            std::ranges::find(properties, CoreUiStylePropertyId(UiCoreStyleProperty::Fill), &UiComputedStyleProperty::property);
        REQUIRE(fill != properties.end());
        CHECK(fill->provenance.origin == UiStyleOrigin::AccessibilityPolicy);
        CHECK(style.Value().state.Contains(UiVisualStateMask{UiVisualState::HighContrast}));
        const auto focused = style.Value().state.Contains(UiVisualStateMask{UiVisualState::Focused});
        CHECK(std::get<UiStyleColor>(fill->value).red == (focused ? 1.0F : 0.0F));
    }
    REQUIRE(participant.SetVisualAccessibility({21, false, false}).HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    const auto regular = Frame(participant);
    const auto regularStyle = regular.Styles().Get(regular.Controls().front().source.element);
    REQUIRE(regularStyle.HasValue());
    CHECK_FALSE(regularStyle.Value().state.Contains(UiVisualStateMask{UiVisualState::HighContrast}));
    const auto retainedStyle = current.Styles().Get(current.Controls().front().source.element);
    REQUIRE(retainedStyle.HasValue());
    CHECK(retainedStyle.Value().state.Contains(UiVisualStateMask{UiVisualState::HighContrast}));
    fixture.host->Shutdown();
    CHECK(participant.SetVisualAccessibility({22, true, true}).HasError());
}

TEST_CASE("Real asset generation re-admission uses the same canvas issuer and rejects old animation and input incarnations",
          "[runtime_ui][animation][integration][reload][identity]") {
    auto issued = UiElementSlotAllocator::Create(ReloadTests::Owner());
    REQUIRE(issued.HasValue());
    auto allocator = std::move(issued).Value();
    HostFixture firstHost{{.allocator = &allocator}};
    auto &original = *firstHost.participant;
    REQUIRE(firstHost.host->RunFrame().HasValue());
    auto retained = Frame(original);
    const auto oldSource = retained.Controls().front().source;
    auto oldTimeline = original.Start(Stable<UiAnimationId>(1));
    REQUIRE(oldTimeline.HasValue());
    const auto oldClock = retained.Clocks().domains[static_cast<std::size_t>(UiTimeDomain::PresentationUnscaled)].clock;
    firstHost.host->Shutdown();
    // Reload is an explicit application retirement/re-admission; this does not pretend a live host resumes after teardown.
    HostFixture replacement{{.allocator = &allocator, .version = 2}};
    auto &current = *replacement.participant;
    REQUIRE(replacement.host->RunFrame().HasValue());
    auto admitted = Frame(current);
    CHECK(admitted.Controls().front().source.element != oldSource.element);
    CHECK(admitted.Controls().front().source.owner.documentRevision == Revision<UiDocumentRevision>(2));
    CHECK(admitted.Clocks().domains[static_cast<std::size_t>(UiTimeDomain::PresentationUnscaled)].clock != oldClock);
    REQUIRE(current.ApplyPresentation(Receipt(admitted, 1)).HasValue());
    CHECK(current.HandleControl(Receipt(admitted, 1).view, Edge(oldSource, UiControlInputKind::FocusGained, 1)).HasError());
    CHECK(current.Cancel(oldTimeline.Value(), UiAnimationCancellation::Explicit).HasError());
    CHECK(retained.Controls().front().source == oldSource);
    CHECK(retained.Clocks().domains[static_cast<std::size_t>(UiTimeDomain::PresentationUnscaled)].clock == oldClock);
    auto fresh = current.Start(Stable<UiAnimationId>(1));
    REQUIRE(fresh.HasValue());
    CHECK(fresh.Value() != oldTimeline.Value());
    replacement.clock.Advance(Duration::FromMilliseconds(10));
    REQUIRE(replacement.host->RunFrame().HasValue());
}

TEST_CASE("Real animation reload reconciles compatible draft and invalidates source and controller handles",
          "[runtime_ui][animation][integration][reload]") {
    auto issued = UiElementSlotAllocator::Create(ReloadTests::Owner());
    REQUIRE(issued.HasValue());
    auto allocator = std::move(issued).Value();
    HostFixture fixture{{.allocator = &allocator, .application = UiAnimationApplication::Manual}};
    auto &participant = *fixture.participant;
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto retained = Frame(participant);
    auto receipt = Receipt(retained, 1);
    REQUIRE(participant.ApplyPresentation(receipt).HasValue());
    const auto source = retained.Controls().front().source;
    REQUIRE(participant.HandleControl(receipt.view, Edge(source, UiControlInputKind::FocusGained, 1)).HasValue());
    REQUIRE(participant.HandleControl(receipt.view, Edge(source, UiControlInputKind::TextInput, 2, "draft")).HasValue());
    const auto oldClock = fixture.controller.Clock(UiTimeDomain::Manual);
    REQUIRE(oldClock.HasValue());
    auto replacement = Generation(allocator, 100);
    auto resources = Resources(replacement.Canvases().front());
    auto reloaded = participant.Reload(std::move(replacement), allocator, std::move(resources.registry), std::move(resources.styles),
                                       std::move(resources.definition),
                                       {UiAnimationReloadPolicy::Cancel, UiStructuralCommitPoint::ApplyQueuedOwnerThreadCommands});
    REQUIRE(reloaded.HasValue());
    CHECK(reloaded.Value().result.state.preservedControls == 1);
    CHECK(fixture.controller.Step(oldClock.Value(), UiDuration{1}).HasError());
    CHECK(participant.Acquire().HasError());
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto current = Frame(participant);
    CHECK(current.Controls().front().source != source);
    CHECK(std::get<UiTextInputControlState>(current.Controls().front().state).text.View() == "basedraft");
    CHECK(std::get<UiTextInputControlState>(retained.Controls().front().state).text.View() == "base");
    REQUIRE(participant.ApplyPresentation(Receipt(current, 2)).HasValue());
    CHECK(participant.HandleControl(receipt.view, Edge(source, UiControlInputKind::Cancel, 3)).HasError());
    const auto cancelled = participant.HandleControl(receipt.view, Edge(current.Controls().front().source, UiControlInputKind::Cancel, 3));
    REQUIRE(cancelled.HasValue());
    CHECK(std::get<UiTextInputControlState>(cancelled.Value().state).text.View() == "base");
    const auto freshClock = reloaded.Value().controller.Clock(UiTimeDomain::Manual);
    REQUIRE(freshClock.HasValue());
    CHECK(freshClock.Value() != oldClock.Value());
}

TEST_CASE("Rejected and cancelled real animation reloads preserve the existing frame and cursor",
          "[runtime_ui][animation][integration][reload][rollback]") {
    auto issued = UiElementSlotAllocator::Create(ReloadTests::Owner());
    REQUIRE(issued.HasValue());
    auto allocator = std::move(issued).Value();
    HostFixture fixture{{.allocator = &allocator}};
    auto &participant = *fixture.participant;
    auto timeline = participant.Start(Stable<UiAnimationId>(1));
    REQUIRE(timeline.HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto retained = Frame(participant);
    auto replacement = Generation(allocator, 100);
    auto resources = Resources(replacement.Canvases().front());
    CancellationSource cancelled;
    SECTION("actual load ancestry cancelled") {
        cancelled.RequestCancellation();
    }
    SECTION("authored replacement missing actual element") {
        resources.definition.elements.pop_back();
    }
    auto result =
        participant.Reload(std::move(replacement), allocator, std::move(resources.registry), std::move(resources.styles),
                           std::move(resources.definition),
                           {UiAnimationReloadPolicy::Cancel, UiStructuralCommitPoint::ApplyQueuedOwnerThreadCommands}, cancelled.Token());
    REQUIRE(result.HasError());
    auto unchanged = Frame(participant);
    CHECK(unchanged.Timelines().front().timeline == timeline.Value());
    CHECK(unchanged.Clocks().updateSequence == retained.Clocks().updateSequence);
    CHECK(unchanged.Layout().Descriptor().interaction == retained.Layout().Descriptor().interaction);
    fixture.clock.Advance(Duration::FromMilliseconds(100));
    REQUIRE(fixture.host->RunFrame().HasValue());
    CHECK(Frame(participant).Timelines().front().playback.outcome == UiAnimationOutcome::Completed);
}

TEST_CASE("Invalid motion intent on reload preserves the pending accessibility update and the running animation",
          "[runtime_ui][animation][integration][reload][accessibility][rollback]") {
    auto allocator = UiElementSlotAllocator::Create(ReloadTests::Owner()).Value();
    HostFixture fixture{{.allocator = &allocator, .decorativeMotion = true, .contrastVariants = true}};
    auto &participant = *fixture.participant;
    const auto timeline = participant.Start(Stable<UiAnimationId>(1));
    REQUIRE(timeline.HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    const auto retained = Frame(participant);
    REQUIRE(retained.Timelines().size() == 1);
    REQUIRE(participant.SetVisualAccessibility({1, true, true}).HasValue());

    auto replacement = Generation(allocator, 100);
    auto resources = Resources(replacement.Canvases().front());
    auto &motion = resources.definition.animations.front();
    std::string_view diagnostic;
    SECTION("unknown intent") {
        motion.motionIntent = static_cast<UiAnimationMotionIntent>(255);
        diagnostic = "motion intent";
    }
    SECTION("semantic marker would be skipped by reduced motion") {
        motion.motionIntent = UiAnimationMotionIntent::Decorative;
        motion.markers.push_back({Stable<UiAnimationMarkerId>(1), 0});
        diagnostic = "semantic markers";
    }
    const auto rejected = participant.Reload(std::move(replacement), allocator, std::move(resources.registry), std::move(resources.styles),
                                              std::move(resources.definition),
                                              {UiAnimationReloadPolicy::Restart, UiStructuralCommitPoint::ApplyQueuedOwnerThreadCommands});
    REQUIRE(rejected.HasError());
    CHECK(rejected.ErrorValue().code.Value() == UiErrors::AnimationPolicyInvalid.code.Value());
    INFO(rejected.ErrorValue().message);
    CHECK(rejected.ErrorValue().message.find(diagnostic) != std::string::npos);
    CHECK(Frame(participant).Clocks().updateSequence == retained.Clocks().updateSequence);

    REQUIRE(fixture.host->RunFrame().HasValue());
    const auto current = Frame(participant);
    REQUIRE(current.Timelines().size() == 1);
    CHECK(current.Timelines().front().timeline == timeline.Value());
    const auto &playback = current.Timelines().front().playback;
    CHECK(playback.newTerminalOutcome);
    CHECK(playback.outcome == UiAnimationOutcome::Completed);
    CHECK(playback.elapsed == retained.Timelines().front().playback.elapsed);
    CHECK(current.Markers().empty());
    const auto style = current.Styles().Get(current.Controls().front().source.element);
    REQUIRE(style.HasValue());
    CHECK(style.Value().state.Contains(UiVisualStateMask{UiVisualState::HighContrast}));
    CheckGeometry(current, 50);
    CHECK(retained.Timelines().front().playback.outcome == UiAnimationOutcome::None);
    CheckGeometry(retained, 200);
}

TEST_CASE("Reload restart honors a queued accessibility cancellation before the next motion update",
          "[runtime_ui][animation][integration][reload][restart][accessibility]") {
    auto allocator = UiElementSlotAllocator::Create(ReloadTests::Owner()).Value();
    HostFixture fixture{{.allocator = &allocator, .decorativeMotion = true}};
    auto &participant = *fixture.participant;
    const auto motion = Stable<UiAnimationId>(1);
    const auto old = participant.Start(motion);
    REQUIRE(old.HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    const auto retained = Frame(participant);
    REQUIRE(retained.Timelines().size() == 1);
    REQUIRE(participant.SetVisualAccessibility({1, false, true}).HasValue());
    REQUIRE(participant.Cancel(old.Value(), UiAnimationCancellation::AccessibilityReplacement).HasValue());

    bool reissued{};
    SECTION("cancelled motion stays retired") {}
    SECTION("only an explicitly reissued motion can restart") {
        REQUIRE(participant.Start(motion).HasValue());
        reissued = true;
    }
    auto replacement = Generation(allocator, 100);
    auto resources = Resources(replacement.Canvases().front());
    resources.definition.animations.front().motionIntent = UiAnimationMotionIntent::Decorative;
    const auto result = participant.Reload(std::move(replacement), allocator, std::move(resources.registry), std::move(resources.styles),
                                           std::move(resources.definition),
                                           {UiAnimationReloadPolicy::Restart, UiStructuralCommitPoint::ApplyQueuedOwnerThreadCommands});
    REQUIRE(result.HasValue());
    const auto &reload = result.Value().result;
    REQUIRE(reload.terminal.size() == (reissued ? 2U : 1U));
    CHECK(reload.terminal.front().timeline == old.Value());
    CHECK(reload.terminal.front().playback.newTerminalOutcome);
    CHECK(reload.restartedTimelines == (reissued ? 1U : 0U));
    REQUIRE(fixture.host->RunFrame().HasValue());
    const auto published = Frame(participant);
    REQUIRE(published.Timelines().size() == (reissued ? 1U : 0U));
    if (reissued) {
        const auto &fresh = published.Timelines().front();
        CHECK(fresh.timeline != old.Value());
        CHECK(fresh.playback.outcome == UiAnimationOutcome::Completed);
        CHECK(fresh.playback.newTerminalOutcome);
    }
    CHECK(retained.Timelines().front().playback.outcome == UiAnimationOutcome::None);
}

TEST_CASE("Explicit real reload restart closes the old instance once and starts a fresh cursor",
          "[runtime_ui][animation][integration][reload][restart]") {
    auto issued = UiElementSlotAllocator::Create(ReloadTests::Owner());
    REQUIRE(issued.HasValue());
    auto allocator = std::move(issued).Value();
    HostFixture fixture{{.allocator = &allocator}};
    auto &participant = *fixture.participant;
    auto timeline = participant.Start(Stable<UiAnimationId>(1));
    REQUIRE(timeline.HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    fixture.clock.Advance(Duration::FromMilliseconds(40));
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto retained = Frame(participant);
    auto replacement = Generation(allocator, 100);
    auto resources = Resources(replacement.Canvases().front());
    auto result = participant.Reload(std::move(replacement), allocator, std::move(resources.registry), std::move(resources.styles),
                                     std::move(resources.definition),
                                     {UiAnimationReloadPolicy::Restart, UiStructuralCommitPoint::CommitDeferredLifecycleChanges});
    REQUIRE(result.HasValue());
    REQUIRE(result.Value().result.terminal.size() == 1);
    CHECK(result.Value().result.terminal.front().timeline == timeline.Value());
    CHECK(result.Value().result.terminal.front().playback.cancellation == UiAnimationCancellation::Reload);
    CHECK(result.Value().result.terminal.front().playback.newTerminalOutcome);
    CHECK(result.Value().result.restartedTimelines == 1);
    CHECK(participant.Cancel(timeline.Value(), UiAnimationCancellation::Explicit).HasError());
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto fresh = Frame(participant);
    REQUIRE(fresh.Timelines().size() == 1);
    CHECK(fresh.Timelines().front().timeline != timeline.Value());
    CHECK(fresh.Timelines().front().playback.elapsed == UiDuration{});
    CHECK(retained.Timelines().front().playback.elapsed == UiDuration{40000000});
    fixture.clock.Advance(Duration::FromMilliseconds(100));
    REQUIRE(fixture.host->RunFrame().HasValue());
    CHECK(Frame(participant).Timelines().front().playback.outcome == UiAnimationOutcome::Completed);
}

TEST_CASE("A pending actual route gate rejects reload without cancelling its admitted transition",
          "[runtime_ui][animation][integration][reload][routes]") {
    auto issued = UiElementSlotAllocator::Create(ReloadTests::Owner());
    REQUIRE(issued.HasValue());
    auto allocator = std::move(issued).Value();
    HostFixture fixture{{.routeMotion = true, .allocator = &allocator}};
    auto &participant = *fixture.participant;
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto operation = participant.Navigate(UiRouteOperationRequest::Push(Stable<UiRouteId>(9)));
    REQUIRE(operation.HasValue());
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto retained = Frame(participant);
    auto replacement = Generation(allocator, 100);
    auto resources = Resources(replacement.Canvases().front(), true);
    CHECK(participant
              .Reload(std::move(replacement), allocator, std::move(resources.registry), std::move(resources.styles),
                      std::move(resources.definition),
                      {UiAnimationReloadPolicy::Cancel, UiStructuralCommitPoint::ApplyQueuedOwnerThreadCommands})
              .HasError());
    fixture.clock.Advance(Duration::FromMilliseconds(100));
    REQUIRE(fixture.host->RunFrame().HasValue());
    auto completed = Frame(participant);
    REQUIRE(completed.RouteOperation());
    CHECK(completed.RouteOperation()->operation == operation.Value());
    CHECK(completed.RouteOperation()->phase == UiAnimationRoutePhase::Completed);
    REQUIRE(retained.RouteOperation());
    CHECK(retained.RouteOperation()->phase != UiAnimationRoutePhase::Completed);
}
