#include "Horo/Editor/Localization/LocalizationService.h"
#include "editor/core/project_model/EditorViewportCamera.h"
#include "editor/screens/workspace/panels/viewport/interaction/ViewportInteractionController.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <variant>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using Horo::Editor::Tests::ImGuiTestContext;
    using Horo::Editor::Tests::RenderImGuiFrame;

    template <typename T>
    concept CompleteType = requires { sizeof(T); };

    /** @brief Drives the captured collider gesture using logical pointer coordinates and detached authored evidence. */
    class ColliderGestureFixture final {
    public:
        explicit ColliderGestureFixture(float scale, Math::ClipDepthRange depthRange) : depthRange_(depthRange) {
            imgui_.io->IniFilename = nullptr;
            imgui_.io->DisplayFramebufferScale = {scale, scale};
            interaction_.Attach(router_, workspace_);
        }

        ~ColliderGestureFixture() {
            interaction_.Detach();
        }

        [[nodiscard]] ViewportInteractionIntent Frame(float x, bool held, bool escape = false) {
            collector_.BeginFrame(frame_++);
            collector_.SetPointerPosition(x, 140.0F);
            collector_.SetPointerButton(Input::PointerButton::Primary, held);
            collector_.SetKey(Input::Key::Escape, escape);
            router_.BeginFrame(collector_.Commit());
            ViewportInteractionIntent intent;
            RenderImGuiFrame([&] {
                ImGui::Begin("DetachedColliderGesture");
                intent = interaction_.Draw({.drawList = *ImGui::GetWindowDrawList(),
                                            .width = 400.0F,
                                            .height = 280.0F,
                                            .hovered = true,
                                            .view = view_,
                                            .localization = localization_,
                                            .depthRange = depthRange_});
                ImGui::End();
            });
            router_.EndFrame();
            return intent;
        }

        void Drag() {
            CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(Frame(222.0F, false)));
            CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(Frame(222.0F, true)));
            CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(Frame(242.0F, true)));
            REQUIRE(router_.HasCapture());
        }

        void CoverWithModal() {
            modal_.emplace(router_.PushContext(Input::InputContextId{"modal"}, Input::InputContextKind::ModalRoot));
            CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(Frame(242.0F, true)));
        }

        void ReplaceDocument() {
            ++view_.physicsContext.session.generation;
            CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(Frame(242.0F, true)));
        }

        void LoseSurface() {
            CHECK(interaction_.CancelForUnavailableSurface() == ViewportInteractionCancellation::ColliderPreview);
        }

        [[nodiscard]] const ViewportInteractionView &View() const noexcept {
            return view_;
        }

        [[nodiscard]] bool HasCapture() const noexcept {
            return router_.HasCapture();
        }

    private:
        ImGuiTestContext imgui_{{640.0F, 480.0F}};
        LocalizationService localization_{LocaleTag{"en-US"}};
        EditorViewportCamera camera_;
        const std::array<ColliderEditTarget, 1> selection_{ColliderEditTarget{{1}, {2}}};
        const std::array<ColliderPresentation, 1> colliders_{ColliderPresentation{.target = selection_.front(),
                                                                                  .generation = 5,
                                                                                  .shape = Runtime::PhysicsSphereCollider{},
                                                                                  .editable = true,
                                                                                  .visible = true}};
        ViewportInteractionView view_{.transform = {.viewportCamera = camera_, .activeTransformTool = EditorTransformTool::Move},
                                      .viewportColliders = colliders_,
                                      .selectedColliders = selection_,
                                      .physicsContext = {.session = {Assets::AssetId::FromBytes({1}), 4},
                                                         .revision = 9,
                                                         .state = 12,
                                                         .canEdit = true},
                                      .colliderSelectionRevision = 19,
                                      .sceneEditMode = true};
        Input::RawInputCollector collector_;
        Input::InputRouter router_;
        Input::InputContextToken workspace_{
            router_.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace)};
        std::optional<Input::InputContextToken> modal_;
        ViewportInteractionController interaction_;
        Input::FrameNumber frame_{1};
        Math::ClipDepthRange depthRange_;
    };

    enum class CaptureLoss {
        Modal,
        ReplacedDocument,
        Escape,
        UnavailableSurface
    };
}  // namespace

namespace Horo::Editor {
    struct SceneTransactionSnapshot;
    struct SceneObjectReplacement;
}  // namespace Horo::Editor

static_assert(!CompleteType<SceneTransactionSnapshot>);
static_assert(!CompleteType<SceneObjectReplacement>);

TEST_CASE("Viewport interaction routes a collider pick before a scene pick and retains the admitted fence", "[unit][editor][viewport]") {
    ImGuiTestContext imgui({400.0F, 400.0F});
    imgui.io->IniFilename = nullptr;
    const LocalizationService localization{LocaleTag{"en-US"}};
    const EditorViewportCamera camera;
    const ColliderEditTarget target{{1}, {2}};
    const std::array selection{target};
    const std::array colliders{ColliderPresentation{.target = target,
                                                    .generation = 1,
                                                    .shape = Runtime::PhysicsSphereCollider{},
                                                    .editable = true,
                                                    .visible = true}};
    constexpr auto depthRange = Math::ClipDepthRange::ZeroToOne;
    const bool canEdit = GENERATE(true, false);
    CAPTURE(canEdit);

    Input::RawInputCollector collector;
    collector.BeginFrame(1);
    collector.SetPointerPosition(200.0F, 200.0F);
    collector.SetPointerButton(Input::PointerButton::Primary, true);
    Input::InputRouter router;
    auto workspace = router.PushContext(Input::InputContextId{"workspace"}, Input::InputContextKind::EditorWorkspace);
    router.BeginFrame(collector.Commit());
    ViewportInteractionController interaction;
    interaction.Attach(router, workspace);
    const ViewportInteractionView view{.transform = {.viewportCamera = camera, .activeTransformTool = EditorTransformTool::Select},
                                       .viewportColliders = colliders,
                                       .selectedColliders = selection,
                                       .physicsContext = {.session = {.generation = 4}, .revision = 9, .state = 12, .canEdit = canEdit},
                                       .colliderSelectionRevision = 19,
                                       .sceneEditMode = true};
    ViewportInteractionIntent intent;
    RenderImGuiFrame([&] {
        ImGui::Begin("DetachedViewportInput");
        intent = interaction.Draw({.drawList = *ImGui::GetWindowDrawList(),
                                   .origin = {},
                                   .width = 400.0F,
                                   .height = 400.0F,
                                   .hovered = true,
                                   .view = view,
                                   .localization = localization,
                                   .depthRange = depthRange});
        ImGui::End();
    });
    interaction.Detach();
    router.EndFrame();

    if (canEdit) {
        const auto *selected = std::get_if<ColliderViewportIntent>(&intent);
        REQUIRE(selected);
        CHECK(selected->action == ColliderViewportAction::Select);
        CHECK(selected->request.context.session == view.physicsContext.session);
        CHECK(selected->request.context.revision == view.physicsContext.revision);
        CHECK(selected->request.context.state == view.physicsContext.state);
        CHECK(selected->request.selectionRevision == view.colliderSelectionRevision);
        REQUIRE(selected->request.selection.size() == 1);
        CHECK(selected->request.selection.front() == target);
        CHECK(selected->request.edits.empty());
    } else {
        const auto *navigation = std::get_if<ViewportNavigationIntent>(&intent);
        REQUIRE(navigation);
        const auto *pick = std::get_if<ViewportPickRequest>(navigation);
        REQUIRE(pick);
        CHECK(pick->normalizedX == 0.5F);
        CHECK(pick->normalizedY == 0.5F);
        CHECK(pick->depthRange == depthRange);
    }
}

TEST_CASE("Viewport interaction commits one fenced collider edit in logical pixels", "[unit][editor][viewport][collider]") {
    std::array<float, 2> translations{};
    const std::array depthRanges{Math::ClipDepthRange::NegativeOneToOne, Math::ClipDepthRange::ZeroToOne};
    for (std::size_t index = 0; index < translations.size(); ++index) {
        ColliderGestureFixture fixture{static_cast<float>(index + 1), depthRanges[index]};
        fixture.Drag();
        const auto intent = fixture.Frame(242.0F, false);
        const auto *commit = std::get_if<ColliderViewportIntent>(&intent);
        REQUIRE(commit);
        CHECK(commit->action == ColliderViewportAction::Commit);
        CHECK(commit->request.context.session == fixture.View().physicsContext.session);
        CHECK(commit->request.context.revision == fixture.View().physicsContext.revision);
        CHECK(commit->request.context.state == fixture.View().physicsContext.state);
        CHECK(commit->request.selectionRevision == fixture.View().colliderSelectionRevision);
        REQUIRE(commit->request.edits.size() == 1);
        const auto &edit = commit->request.edits.front();
        CHECK(edit.target == fixture.View().selectedColliders.front());
        CHECK(edit.generation == fixture.View().viewportColliders.front().generation);
        translations[index] = edit.transform.translation.x;
        CHECK(translations[index] > 0.0F);
        CHECK_FALSE(fixture.HasCapture());
        CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(fixture.Frame(242.0F, false)));
    }
    CHECK(Math::NearlyEqual(translations[0], translations[1], 1.0e-5F));
}

TEST_CASE("Viewport interaction drops a collider preview when its capture or evidence is lost", "[unit][editor][viewport][collider]") {
    const auto loss = GENERATE(CaptureLoss::Modal, CaptureLoss::ReplacedDocument, CaptureLoss::Escape, CaptureLoss::UnavailableSurface);
    ColliderGestureFixture fixture{1.0F, Math::ClipDepthRange::NegativeOneToOne};
    fixture.Drag();
    switch (loss) {
        case CaptureLoss::Modal:
            fixture.CoverWithModal();
            break;
        case CaptureLoss::ReplacedDocument:
            fixture.ReplaceDocument();
            break;
        case CaptureLoss::Escape:
            CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(fixture.Frame(242.0F, true, true)));
            break;
        case CaptureLoss::UnavailableSurface:
            fixture.LoseSurface();
            break;
    }
    CHECK_FALSE(fixture.HasCapture());
    CHECK_FALSE(std::holds_alternative<ColliderViewportIntent>(fixture.Frame(242.0F, false)));
}
