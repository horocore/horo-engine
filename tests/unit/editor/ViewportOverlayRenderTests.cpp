#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/Localization/LocalizationService.h"
#include "ViewportRenderTestSupport.h"
#include "editor/core/project_model/EditorViewportAxisView.h"
#include "editor/screens/workspace/panels/viewport/ViewportOverlay.h"
#include "editor/screens/workspace/panels/viewport/ViewportSceneReview.h"
#include "editor/screens/workspace/panels/viewport/ViewportSurfacePresentation.h"
#include "editor_ui/HeadlessImGuiFixture.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <filesystem>
#include <imgui_internal.h>
#include <string>
#include <string_view>
#include <utility>

using TestLocalization = Horo::Tests::ViewportRenderLocalization;

namespace {
    /** @brief Uses the same catalog as the live viewport. */
    void LoadViewportCatalog(Horo::Editor::LocalizationService &localization, const char *locale) {
        using Horo::Editor::LocaleTag;
        REQUIRE(localization.LoadCatalogFile(std::filesystem::path{HORO_PROJECT_SOURCE_DIR} / "assets/localization/editor" /
                                             (std::string{locale} + ".json")));
        REQUIRE(localization.Prepare(LocaleTag{locale}));
        REQUIRE(localization.ActivatePrepared());
    }

    /** @brief Finds the stable scrolling region within a direct review presentation. */
    ImGuiWindow *FindSceneReviewChild(const char *parentName) {
        const auto *parent = ImGui::FindWindowByName(parentName);
        REQUIRE(parent);
        for (auto *window : ImGui::GetCurrentContext()->Windows)
            if (window->Active && window->ParentWindow == parent &&
                std::string_view{window->Name}.find("##SceneReview") != std::string_view::npos)
                return window;
        return nullptr;
    }
}  // namespace

TEST_CASE("Viewport compass selects both signed ends of each axis", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = {900.0F, 600.0F};
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());
    ImFont *font = io.Fonts->Fonts.front();
    const Theme::Fonts fonts{.sans = font, .sansCompact = font, .sansEmphasis = font};
    TestLocalization localization;
    ViewportOverlayState state;
    state.camera.position = {4.0F, 3.0F, 5.0F};
    const Horo::Math::Vec3 forward = Horo::Math::TryNormalize(state.camera.target - state.camera.position).Value();
    const Horo::Math::Vec3 right = Horo::Math::TryNormalize(Horo::Math::Cross(forward, state.camera.up)).Value();
    const Horo::Math::Vec3 up = Horo::Math::Cross(right, forward);
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({900.0F, 600.0F});
        ImGui::Begin("CompassTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const ViewportOverlayAction action = DrawViewportOverlay({0.0F, 0.0F}, {800.0F, 500.0F}, state, fonts, localization);
        ImGui::End();
        ImGui::Render();
        return action;
    };
    constexpr std::array endpoints{
        std::pair{Horo::Math::Vec3{1.0F, 0.0F, 0.0F}, EditorViewportAxisView::PositiveX},
        std::pair{Horo::Math::Vec3{-1.0F, 0.0F, 0.0F}, EditorViewportAxisView::NegativeX},
        std::pair{Horo::Math::Vec3{0.0F, 1.0F, 0.0F}, EditorViewportAxisView::PositiveY},
        std::pair{Horo::Math::Vec3{0.0F, -1.0F, 0.0F}, EditorViewportAxisView::NegativeY},
        std::pair{Horo::Math::Vec3{0.0F, 0.0F, 1.0F}, EditorViewportAxisView::PositiveZ},
        std::pair{Horo::Math::Vec3{0.0F, 0.0F, -1.0F}, EditorViewportAxisView::NegativeZ},
    };
    for (const auto &[axis, expected] : endpoints) {
        io.AddMousePosEvent(752.0F + Horo::Math::Dot(axis, right) * 29.0F, 64.0F - Horo::Math::Dot(axis, up) * 29.0F);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        static_cast<void>(draw());
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        static_cast<void>(draw());
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        REQUIRE(draw().axisView == expected);
    }
    ImGui::DestroyContext();
}

TEST_CASE("Viewport grid control follows shading control", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = {900.0F, 600.0F};
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());
    ImFont *font = io.Fonts->Fonts.front();
    const Theme::Fonts fonts{.sans = font, .sansCompact = font, .sansEmphasis = font};
    TestLocalization localization;
    ViewportOverlayState state;
    const auto draw = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({900.0F, 600.0F});
        ImGui::Begin("GridTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const ViewportOverlayAction action = DrawViewportOverlay({0.0F, 0.0F}, {800.0F, 500.0F}, state, fonts, localization);
        ImGui::End();
        ImGui::Render();
        return action;
    };

    io.AddMousePosEvent(299.0F, 34.0F);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    static_cast<void>(draw());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    static_cast<void>(draw());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    REQUIRE(draw().toggleGrid);
    // The same pointer gesture is inert until the workspace offers the local agent route.
    const auto row = ResolveViewportStatusRow({0.0F, 0.0F}, {800.0F, 500.0F}, state.objectCount, localization);
    io.AddMousePosEvent(row.actionsPosition.x + 20.0F, row.actionsPosition.y + row.height * 0.5F);
    static_cast<void>(draw());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    static_cast<void>(draw());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    CHECK_FALSE(draw().reviewWithAgent);
    state.canReviewWithAgent = true;
    static_cast<void>(draw());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    static_cast<void>(draw());
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    CHECK(draw().reviewWithAgent);
    ImGui::DestroyContext();
}

TEST_CASE("Viewport scene review returns the explicit decision for the displayed proposal", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    using Action = AgentSceneReviewDecision::Action;
    const auto *locale = GENERATE("en-US", "tr-TR");
    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    LocalizationService localization{LocaleTag{locale}};
    LoadViewportCatalog(localization, locale);
    AgentSceneReviewView review{.id = 42, .objectCount = 1, .workspaceIdentity = "workspace-one"};
    ViewportSceneReviewScrollState scrollState;
    const auto draw = [&] {
        gui.BeginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({review.requiresCameraWarning ? 420.0F : 228.0F, 400});
        ImGui::Begin("Scene review test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const auto decision = DrawViewportSceneReview(review, scrollState, gui.Fonts(), localization);
        ImGui::End();
        gui.EndFrame();
        return decision;
    };
    const auto activate = [&](const std::string_view key) {
        auto *window = FindSceneReviewChild("Scene review test");
        REQUIRE(window);
        const auto label = std::string{"###"}.append(key);
        const auto workspaceId = window->GetID(review.workspaceIdentity.c_str());
        const int high = static_cast<int>(review.id >> 32U);
        const int low = static_cast<int>(review.id & 0xffffffffU);
        const auto highId = ImHashData(&high, sizeof high, workspaceId);
        const auto reviewId = ImHashData(&low, sizeof low, highId);
        ImGui::FocusWindow(window);
        ImGui::ActivateItemByID(ImHashStr(label.c_str(), 0, reviewId));
    };

    SECTION("Discard keeps the displayed identity") {
        review.renames.push_back({12, "Original object name", "Proposed object name"});
        CHECK_FALSE(draw());
        activate("discard");
        const auto decision = draw();
        REQUIRE(decision);
        CHECK(decision->id == review.id);
        CHECK(decision->workspaceIdentity == review.workspaceIdentity);
        CHECK(decision->action == Action::Discard);
    }

    SECTION("Spatial impact confirmation leaves the apply decision to a later frame") {
        review.requiresSpatialWarning = true;
        review.requiresCameraWarning = GENERATE(false, true);
        review.transforms.push_back({12, "Camera and object position", {}, Horo::Math::Transform{.translation = {1, 0, 0}}});
        CHECK_FALSE(draw());
        activate(review.requiresCameraWarning ? "confirm_camera_impact" : "confirm_spatial_impact");
        const auto confirmation = draw();
        REQUIRE(confirmation);
        CHECK(confirmation->id == review.id);
        CHECK(confirmation->workspaceIdentity == review.workspaceIdentity);
        CHECK(confirmation->action == Action::ConfirmImpact);
        CHECK_FALSE(draw());

        review.impactConfirmed = true;
        CHECK_FALSE(draw());
        activate(review.requiresCameraWarning ? "apply_camera_changes" : "apply");
        const auto decision = draw();
        REQUIRE(decision);
        CHECK(decision->id == review.id);
        CHECK(decision->workspaceIdentity == review.workspaceIdentity);
        CHECK(decision->action == Action::Apply);
    }

    SECTION("Removal offers a separate confirmation") {
        review.requiresSpatialWarning = true;
        review.removals.push_back({12, "Object to remove"});
        CHECK_FALSE(draw());
        activate("confirm_removal_impact");
        const auto decision = draw();
        REQUIRE(decision);
        CHECK(decision->id == review.id);
        CHECK(decision->action == Action::ConfirmImpact);
    }

    SECTION("A queued impact confirmation cannot apply an already confirmed review") {
        review.requiresSpatialWarning = true;
        CHECK_FALSE(draw());
        activate("confirm_spatial_impact");
        review.impactConfirmed = true;
        CHECK_FALSE(draw());
        activate("apply");
        const auto decision = draw();
        REQUIRE(decision);
        CHECK(decision->action == Action::Apply);
    }

    SECTION("A queued keyboard activation cannot apply a replacement proposal") {
        CHECK_FALSE(draw());
        activate("apply");
        SECTION("A different proposal shares the low 32 bits of the serial") {
            review.id += std::uint64_t{1} << 32U;
        }
        SECTION("A different workspace uses the same review serial") {
            review.workspaceIdentity = "workspace-two";
        }
        CHECK_FALSE(draw());
        activate("apply");
        const auto fresh = draw();
        REQUIRE(fresh);
        CHECK(fresh->id == review.id);
        CHECK(fresh->action == Action::Apply);
    }
}

TEST_CASE("Viewport review details reset scroll only when their review owner changes", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    const bool changeWorkspace = GENERATE(false, true);
    CAPTURE(changeWorkspace);
    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    LocalizationService localization{LocaleTag{"tr-TR"}};
    LoadViewportCatalog(localization, "tr-TR");
    AgentSceneReviewView review{.id = 0x1'0000'002A, .objectCount = 8, .workspaceIdentity = "workspace-one"};
    ViewportSceneReviewScrollState scrollState;
    for (std::uint64_t object = 1; object <= review.objectCount; ++object)
        review.renames.push_back({object, "Uzun özgün sahne nesnesi adı", "Uzun önerilen sahne nesnesi adı"});

    const auto draw = [&] {
        gui.BeginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({185, 360});
        ImGui::Begin("Scene review scrolling test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        CHECK_FALSE(DrawViewportSceneReview(review, scrollState, gui.Fonts(), localization));
        ImGui::End();
        gui.EndFrame();
    };
    const auto detailsWindow = []() -> ImGuiWindow * {
        return FindSceneReviewChild("Scene review scrolling test");
    };

    draw();
    draw();
    auto *details = detailsWindow();
    REQUIRE(details);
    REQUIRE(details->ScrollMax.y > 0);
    CHECK(details->Scroll.y == 0);
    ImGui::SetScrollY(details, details->ScrollMax.y);
    draw();
    const auto scroll = details->Scroll.y;
    REQUIRE(scroll > 0);
    draw();
    CHECK(details->Scroll.y == scroll);

    if (changeWorkspace)
        review.workspaceIdentity = "workspace-two";
    else
        review.id += 0x1'0000'0000;
    draw();
    REQUIRE(detailsWindow() == details);
    CHECK(details->Scroll.y == 0);
}

TEST_CASE("Viewport scene review keeps localized approval labels legible at narrow widths", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    const auto *locale = GENERATE("en-US", "tr-TR");
    const bool removal = GENERATE(false, true);
    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    LocalizationService localization{LocaleTag{locale}};
    LoadViewportCatalog(localization, locale);
    AgentSceneReviewView review{.id = 41, .objectCount = 1, .requiresSpatialWarning = true, .workspaceIdentity = "workspace"};
    review.requiresCameraWarning = GENERATE(false, true);
    ViewportSceneReviewScrollState scrollState;
    if (removal)
        review.removals.push_back({12, "Review target"});

    const auto withoutLayoutWhitespace = [](std::string text) {
        std::erase_if(text, [](const char value) {
            return value == ' ' || value == '\n' || value == '\r';
        });
        return text;
    };
    const auto draw = [&](const float width, const bool narrow) {
        gui.BeginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({width, 500});
        ImGui::Begin("Scaled scene approval", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const auto available = ImGui::GetContentRegionAvail().x;
        const char *primary = review.impactConfirmed ? "apply" : (removal ? "confirm_removal_impact" : "confirm_spatial_impact");
        if (review.requiresCameraWarning)
            primary = review.impactConfirmed ? "apply_camera_changes" : "confirm_camera_impact";
        const std::array keys{primary, "discard"};
        ImGui::LogToBuffer();
        CHECK_FALSE(DrawViewportSceneReview(review, scrollState, gui.Fonts(), localization));
        const std::string output{ImGui::GetCurrentContext()->LogBuffer.c_str()};
        ImGui::LogFinish();
        for (const auto *key : keys) {
            CAPTURE(locale, key, width);
            const auto &label = localization.GetScoped("editor", "workspace.viewport.agent_review", key);
            const auto letters = withoutLayoutWhitespace(label);
            const auto &metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), DesignSystem::ComponentSize::Medium);
            const Theme::ScopedTextStyle font{nullptr, metrics.fontSize, Theme::FontPx::Sans};
            if (narrow)
                CHECK(ImGui::CalcTextSize(label.c_str()).x + 2.0F * metrics.paddingX > available);
            std::size_t matches = 0;
            for (auto begin = output.find('['); begin != std::string::npos; begin = output.find('[', begin + 1)) {
                const auto end = output.find(']', begin + 1);
                REQUIRE(end != std::string::npos);
                const auto button = std::string_view{output}.substr(begin + 1, end - begin - 1);
                if (withoutLayoutWhitespace(std::string{button}) == letters) {
                    ++matches;
                    CHECK((button.find('\n') != std::string_view::npos) == narrow);
                }
            }
            CHECK(matches == 1);
        }
        CHECK(ImGui::GetWindowWidth() == width);
        ImGui::End();
        gui.EndFrame();
    };
    Theme::ApplyUiScale(100, 1.0F, 2.0F);
    draw(134.0F, true);
    review.impactConfirmed = true;
    draw(134.0F, true);
    Theme::ApplyUiScale(100, 1.0F, 1.0F);
    draw(650.0F, false);
}

TEST_CASE("Short scaled viewport shows how to reach Scene review actions by keyboard", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    using Action = AgentSceneReviewDecision::Action;
    const auto *locale = GENERATE("tr-TR", "en-US");
    const bool removal = GENERATE(true, false);
    const bool discard = GENERATE(false, true);
    CAPTURE(locale, removal, discard);
    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    LocalizationService localization{LocaleTag{locale}};
    LoadViewportCatalog(localization, locale);
    Theme::ApplyUiScale(100, 1.0F, 2.0F);
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    AgentSceneReviewView review{.id = 0x1'0000'002A,
                                .objectCount = removal ? 2U : 1U,
                                .requiresSpatialWarning = true,
                                .hasSpatialPreview = true,
                                .workspaceIdentity = "workspace"};
    review.transforms.push_back({12, "Dünya uzayındaki sahne kamerası", {}, Horo::Math::Transform{.translation = {1, 0, 0}}});
    if (removal)
        review.removals.push_back({13, "Öneride kaldırılacak sahne nesnesi"});
    ViewportSceneReviewScrollState scrollState;
    float remainingHeight{};
    const auto draw = [&] {
        gui.BeginFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({228, 225});
        ImGui::Begin("Short Scene viewport", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        ViewportSurfaceFrame frame;
        {
            const ViewportSurfaceScope surface{{192, 190}};
            frame = surface.BeginContent(&review, scrollState, gui.Fonts(), localization);
            const auto &[origin, width, height] = frame.layout;
            remainingHeight = height;
            DrawViewportMissingRendererMessage(origin, {width, height}, localization);
        }
        ImGui::End();
        gui.EndFrame();
        return frame.reviewDecision;
    };

    CHECK_FALSE(draw());
    CHECK_FALSE(draw());
    CHECK_FALSE(draw());
    CHECK(remainingHeight == 0.0F);
    auto *host = ImGui::FindWindowByName("Short Scene viewport");
    REQUIRE(host);
    ImGuiWindow *owner{};
    for (auto *window : ImGui::GetCurrentContext()->Windows) {
        if (window->Active && window->RootWindow == host && window != host && window->ScrollMax.y > 0.0F) {
            REQUIRE(owner == nullptr);
            owner = window;
        }
    }
    REQUIRE(owner);
    CHECK(owner->ScrollbarY);
    const auto actionId = [&](const char *label) {
        const auto workspaceId = owner->GetID(review.workspaceIdentity.c_str());
        const int high = static_cast<int>(review.id >> 32U);
        const int low = static_cast<int>(review.id & 0xffffffffU);
        const auto highId = ImHashData(&high, sizeof high, workspaceId);
        const auto reviewId = ImHashData(&low, sizeof low, highId);
        return ImHashStr(label, 0, reviewId);
    };
    const auto press = [&](const ImGuiKey key) {
        io.AddKeyEvent(key, true);
        const auto decision = draw();
        io.AddKeyEvent(key, false);
        CHECK_FALSE(draw());
        return decision;
    };

    const auto confirmId = actionId(removal ? "###confirm_removal_impact" : "###confirm_spatial_impact");
    const auto discardId = actionId("###discard");
    const auto expected = discard ? discardId : confirmId;
    ImGui::FocusWindow(owner);
    ImGui::SetFocusID(discard ? confirmId : discardId, owner);
    ImGui::SetNavCursorVisible(true);
    CHECK_FALSE(draw());
    if (!discard)
        io.AddKeyEvent(ImGuiMod_Shift, true);
    CHECK_FALSE(press(ImGuiKey_Tab));
    if (!discard)
        io.AddKeyEvent(ImGuiMod_Shift, false);
    CHECK_FALSE(draw());

    const auto *context = ImGui::GetCurrentContext();
    REQUIRE(context->NavWindow == owner);
    REQUIRE(context->NavId == expected);
    const auto focused = ImGui::WindowRectRelToAbs(owner, owner->NavRectRel[ImGuiNavLayer_Main]);
    CHECK(focused.GetHeight() > 0.0F);
    CHECK(focused.Min.y >= owner->InnerClipRect.Min.y - 1.0F);
    CHECK(focused.Max.y <= owner->InnerClipRect.Max.y + 1.0F);
    const auto decision = press(ImGuiKey_Enter);
    REQUIRE(decision);
    CHECK(decision->id == review.id);
    CHECK(decision->workspaceIdentity == review.workspaceIdentity);
    CHECK(decision->action == (discard ? Action::Discard : Action::ConfirmImpact));
}

TEST_CASE("Viewport status keeps the object badge when a localized action cannot fit", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    LocalizationService localization{LocaleTag{"tr-TR"}};
    LoadViewportCatalog(localization, "tr-TR");
    constexpr ImVec2 origin{0, 0};
    constexpr ImVec2 size{140, 400};
    const ViewportOverlayState state{.objectCount = 1000000, .canReviewWithAgent = true};
    ImVec2 pointer;
    const auto draw = [&] {
        gui.BeginFrame();
        ImGui::SetNextWindowPos(origin);
        ImGui::SetNextWindowSize(size);
        ImGui::Begin("Narrow viewport test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        const auto row = ResolveViewportStatusRow(origin, size, state.objectCount, localization);
        CHECK(row.objectsWidth > 0);
        CHECK(row.actionsWidth < ImGui::CalcTextSize(localization.Get("editor", "workspace.viewport.review_with_agent").c_str()).x);
        pointer = {row.actionsPosition.x + row.actionsWidth * 0.5F, row.actionsPosition.y + row.height * 0.5F};
        const auto action = DrawViewportOverlay(origin, size, state, gui.Fonts(), localization);
        ImGui::End();
        gui.EndFrame();
        return action;
    };

    CHECK_FALSE(draw().reviewWithAgent);
    auto &io = ImGui::GetIO();
    io.AddMousePosEvent(pointer.x, pointer.y);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    CHECK_FALSE(draw().reviewWithAgent);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    CHECK_FALSE(draw().reviewWithAgent);
}

TEST_CASE("Viewport placeholder and status draw without a renderer", "[unit][editor][viewport]") {
    using namespace Horo::Editor;
    const Tests::HeadlessEditorGuiFixture gui{{900, 600}};
    LocalizationService localization{LocaleTag{"en-US"}};
    LoadViewportCatalog(localization, "en-US");
    constexpr ImVec2 origin{24, 40};
    constexpr ImVec2 size{600, 400};
    gui.BeginFrame();
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({900, 600});
    ImGui::Begin("Unavailable viewport test", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
    auto &draw = *ImGui::GetWindowDrawList();
    const int initial = draw.VtxBuffer.Size;
    DrawViewportPlaceholder(draw, origin, size);
    const int placeholder = draw.VtxBuffer.Size;
    CHECK(placeholder > initial);
    DrawViewportMissingRendererMessage(origin, size, localization);
    CHECK(draw.VtxBuffer.Size > placeholder);
    const auto minimum = ImGui::GetItemRectMin();
    const auto maximum = ImGui::GetItemRectMax();
    const float messageCenter = (minimum.x + maximum.x) * 0.5F;
    CHECK(messageCenter >= origin.x + size.x * 0.5F - 1.0F);
    CHECK(messageCenter <= origin.x + size.x * 0.5F + 1.0F);
    CHECK(minimum.y >= origin.y + size.y * 0.5F);
    ImGui::End();
    gui.EndFrame();
}
