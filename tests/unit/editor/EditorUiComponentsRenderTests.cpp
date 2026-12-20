#include "EditorControlMetadata.h"
#include "Horo/Editor/EditorIcons.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/EditorUiModal.h"
#include "Horo/Editor/EditorUiModalSplitPane.h"
#include "Horo/Editor/EditorUiStack.h"
#include "helpers/editor_ui/ComponentImGuiFixture.h"
#include "support/AllocationProbe.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <imgui.h>
#include <imgui_internal.h>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace Metadata = Horo::Editor::Detail;

namespace {
    using Horo::Editor::Tests::ImGuiTestContext;
    using Horo::Editor::Tests::RenderImGuiFrame;

    std::string gClipboardText;

    void CaptureClipboardText(ImGuiContext *, const char *text) {
        gClipboardText = text;
    }

    struct SiblingSubmenuHoverState {
        ImVec2 firstRowCenter{};
        ImVec2 secondRowCenter{};
        bool firstOpen{false};
        bool secondOpen{false};
        bool openRoot{true};
    };

    void DrawSiblingSubmenuHoverFrame(ImGuiTestContext &imgui, SiblingSubmenuHoverState &state) {
        using namespace Horo::Editor::Ui;
        ImGui::SetNextWindowPos({20.0F, 20.0F});
        ImGui::SetNextWindowSize({240.0F, 200.0F});
        ImGui::Begin("SubmenuHoverTest");
        if (state.openRoot) {
            ImGui::OpenPopup("##root");
            state.openRoot = false;
        }
        if (BeginMenuPopup("##root")) {
            state.firstOpen = BeginContextSubmenu("Cameras###cameras", imgui.fonts);
            if (state.firstOpen) {
                static_cast<void>(ContextMenuItem("Perspective", nullptr, imgui.fonts));
                EndContextSubmenu();
            } else {
                const ImVec2 minimum = ImGui::GetItemRectMin();
                const ImVec2 maximum = ImGui::GetItemRectMax();
                state.firstRowCenter = {(minimum.x + maximum.x) * 0.5F, (minimum.y + maximum.y) * 0.5F};
            }
            state.secondOpen = BeginContextSubmenu("Lights###lights", imgui.fonts);
            if (state.secondOpen) {
                static_cast<void>(ContextMenuItem("Point Light", nullptr, imgui.fonts));
                EndContextSubmenu();
            } else {
                const ImVec2 minimum = ImGui::GetItemRectMin();
                const ImVec2 maximum = ImGui::GetItemRectMax();
                state.secondRowCenter = {(minimum.x + maximum.x) * 0.5F, (minimum.y + maximum.y) * 0.5F};
            }
            EndMenuPopup();
        }
        ImGui::End();
    }

    /** @brief Runs actual shared controls inside one fixed test window and the framework's normal frame lifecycle. */
    template <typename DrawFrame> void RenderMetadataFrame(DrawFrame &&drawFrame) {
        RenderImGuiFrame([&] {
            ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
            ImGui::Begin("Metadata observations");
            drawFrame();
            ImGui::End();
        });
    }

    /** @brief Checks actual rendered glyphs against the arrow geometry and field bounds, including inherited disablement. */
    void CheckComboPreviewBounds(const ImDrawList &draw, const int firstVertex, const ImRect bounds) {
        using namespace Horo::Editor;
        const auto textColor = Theme::U32(Theme::Text()), arrowColor = Theme::U32(Theme::Muted());
        const auto whitePixel = ImGui::GetFontTexUvWhitePixel();
        float arrowLeft = bounds.Max.x;
        int arrowVertices = 0;
        for (int index = firstVertex; index < draw.VtxBuffer.Size; ++index) {
            const auto &vertex = draw.VtxBuffer[index];
            if (vertex.col != arrowColor || vertex.uv.x != whitePixel.x || vertex.uv.y != whitePixel.y)
                continue;
            ++arrowVertices;
            arrowLeft = std::min(arrowLeft, vertex.pos.x);
        }
        REQUIRE(arrowVertices > 0);
        int textVertices = 0;
        for (int index = firstVertex; index < draw.VtxBuffer.Size; ++index) {
            const auto &vertex = draw.VtxBuffer[index];
            if (vertex.col != textColor || (vertex.uv.x == whitePixel.x && vertex.uv.y == whitePixel.y))
                continue;
            ++textVertices;
            CHECK(vertex.pos.x >= bounds.Min.x);
            CHECK(vertex.pos.x < arrowLeft);
            CHECK(vertex.pos.y >= bounds.Min.y);
            CHECK(vertex.pos.y <= bounds.Max.y);
        }
        CHECK(textVertices > 0);
    }

    /** @brief Sends one keyboard press and release through the actual Dear ImGui navigation input. */
    template <typename DrawFrame> void PressImGuiKey(ImGuiIO &io, const ImGuiKey key, DrawFrame &&drawFrame) {
        io.AddKeyEvent(key, true);
        RenderImGuiFrame(drawFrame);
        io.AddKeyEvent(key, false);
        RenderImGuiFrame(drawFrame);
        RenderImGuiFrame(drawFrame);
    }

    /** @brief Sends a complete pointer click sequence while rendering each interaction state. */
    template <typename DrawFrame> void ClickImGuiItem(ImGuiIO &io, const ImVec2 position, DrawFrame &&drawFrame) {
        io.AddMousePosEvent(position.x, position.y);
        RenderImGuiFrame(drawFrame);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
        RenderImGuiFrame(drawFrame);
        io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
        RenderImGuiFrame(drawFrame);
    }

    struct TooltipStyleSnapshot {
        ImVec2 originalPadding;
        ImVec2 tooltipPadding;
        ImVec2 restoredPadding;
        float originalRounding;
        float originalBorderSize;
        float tooltipRounding;
        float tooltipBorderSize;
        float restoredRounding;
        float restoredBorderSize;
        ImVec4 tooltipSurface;
        ImVec4 tooltipBorder;
    };

    [[nodiscard]] TooltipStyleSnapshot CaptureTooltipStyle() {
        using namespace Horo::Editor;
        ImGuiTestContext imgui{{320.0F, 180.0F}};
        ImGuiStyle &style = ImGui::GetStyle();
        style.WindowPadding = {1.0F, 2.0F};
        style.WindowRounding = 1.0F;
        style.PopupBorderSize = 0.0F;
        TooltipStyleSnapshot snapshot{.originalPadding = style.WindowPadding,
                                      .originalRounding = style.WindowRounding,
                                      .originalBorderSize = style.PopupBorderSize};
        RenderImGuiFrame([&] {
            ImGui::Begin("TooltipStyleTest");
            {
                Ui::ScopedTooltip tooltip(&imgui.fonts);
                snapshot.tooltipPadding = style.WindowPadding;
                snapshot.tooltipRounding = style.WindowRounding;
                snapshot.tooltipBorderSize = style.PopupBorderSize;
                snapshot.tooltipSurface = style.Colors[ImGuiCol_PopupBg];
                snapshot.tooltipBorder = style.Colors[ImGuiCol_Border];
                ImGui::TextUnformatted("Dependencies");
            }
            snapshot.restoredPadding = style.WindowPadding;
            snapshot.restoredRounding = style.WindowRounding;
            snapshot.restoredBorderSize = style.PopupBorderSize;
            ImGui::End();
        });
        return snapshot;
    }
}  // namespace

TEST_CASE("Vertical stack centers and fits its fields with automatic padding and spacing", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor::Ui;
    ImGuiTestContext imgui{{640.0F, 480.0F}};
    char first[16]{};
    char second[16]{};
    const bool narrow = GENERATE(false, true);
    for (int frame = 0; frame < 2; ++frame) {
        RenderImGuiFrame([&] {
            ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
            ImGui::SetNextWindowSize({narrow ? 180.0F : 600.0F, 450.0F}, ImGuiCond_Always);
            ImGui::Begin("Stack");
            const auto start = ImGui::GetCursorScreenPos();
            const float availableWidth = ImGui::GetContentRegionAvail().x;
            ImRect firstField{}, secondField{};
            VerticalStack({.id = "form",
                           .padding = {12.0F, 8.0F},
                           .spacing = 17.0F,
                           .alignment = StackAlignment::Center,
                           .maxWidth = 240.0F},
                          [&] {
                static_cast<void>(InputTextControl("##first", first, sizeof(first), imgui.fonts));
                firstField = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            }, [&] {
                static_cast<void>(InputTextControl("##second", second, sizeof(second), imgui.fonts));
                secondField = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
            });
            if (frame == 1) {
                const float stackWidth = std::min(availableWidth, 240.0F);
                const float inset = (availableWidth - stackWidth) * 0.5F;
                CHECK(firstField.Min.x == Catch::Approx(start.x + inset + 12.0F).margin(1.0F));
                CHECK(firstField.Min.y == Catch::Approx(start.y + 8.0F));
                CHECK(secondField.Min.x == firstField.Min.x);
                CHECK(secondField.Min.y - firstField.Max.y == Catch::Approx(17.0F));
                CHECK(secondField.GetWidth() == Catch::Approx(stackWidth - 24.0F).margin(1.0F));
                CHECK(ImGui::GetItemRectMax().y - secondField.Max.y == Catch::Approx(8.0F).margin(1.0F));
            }
            ImGui::End();
        });
    }
}

TEST_CASE("Editor icon registry resolves canonical and catalog tokens", "[unit][editor][gui][design-system]") {
    using Horo::Editor::Ui::UiIcon;
    using Horo::Editor::Ui::UiIconRegistry;

    REQUIRE(UiIconRegistry::Resolve("action.delete") == UiIcon::Delete);
    REQUIRE(UiIconRegistry::Resolve("status.info") == UiIcon::Info);
    REQUIRE(UiIconRegistry::Resolve("status.warning") == UiIcon::Warning);
    REQUIRE(UiIconRegistry::Resolve("status.error") == UiIcon::Error);
    REQUIRE(UiIconRegistry::Resolve("action.more_vertical") == UiIcon::MoreVertical);
    REQUIRE(UiIconRegistry::Resolve("action.checkbox_unchecked") == UiIcon::CheckboxUnchecked);
    REQUIRE(UiIconRegistry::Resolve("primitive.light.directional") == UiIcon::DirectionalLight);
    REQUIRE(UiIconRegistry::Resolve("primitive.collider.sphere") == UiIcon::Sphere);
    REQUIRE(UiIconRegistry::Resolve("primitive.box") == UiIcon::SceneObject);
    REQUIRE(UiIconRegistry::Resolve("asset.folder") == UiIcon::Folder);
    REQUIRE(UiIconRegistry::Resolve("location.package") == UiIcon::Package);
    REQUIRE(UiIconRegistry::Resolve("navigation.arrow_back") == UiIcon::ArrowBack);
    REQUIRE_FALSE(UiIconRegistry::Resolve("unknown.icon").has_value());
    REQUIRE(std::string(UiIconRegistry::Token(UiIcon::VisibilityOff)) == "action.visibility_off");
    REQUIRE(UiIconRegistry::Token(UiIcon::SceneObject) == "scene.object");
    REQUIRE(UiIconRegistry::Token(UiIcon::None).empty());
    for (std::uint8_t value = 1; value < static_cast<std::uint8_t>(UiIcon::Count); ++value) {
        const UiIcon icon = static_cast<UiIcon>(value);
        const std::string_view token = UiIconRegistry::Token(icon);
        REQUIRE_FALSE(token.empty());
        REQUIRE(UiIconRegistry::Resolve(token) == icon);
    }

    const std::span glyphRanges = UiIconRegistry::MaterialSymbolGlyphRanges();
    REQUIRE(glyphRanges.size() >= 3U);
    REQUIRE(glyphRanges.back() == 0);
    const auto containsGlyph = [glyphRanges](const ImWchar glyph) {
        for (std::size_t index = 0; index + 1U < glyphRanges.size() && glyphRanges[index] != 0; index += 2U) {
            if (glyph >= glyphRanges[index] && glyph <= glyphRanges[index + 1U])
                return true;
        }
        return false;
    };
    REQUIRE(containsGlyph(0xE834));
    REQUIRE(containsGlyph(0xE8B8));
    REQUIRE(containsGlyph(0xE2C7));
    REQUIRE(containsGlyph(0xE5C4));
    REQUIRE(containsGlyph(0xE5C9));
    REQUIRE(containsGlyph(0xE9B0));
    REQUIRE(containsGlyph(0xEF4A));
    REQUIRE(containsGlyph(0xE145));
    REQUIRE(containsGlyph(0xE1A1));
    REQUIRE(containsGlyph(0xE88E));
    REQUIRE(containsGlyph(0xE002));
    REQUIRE(containsGlyph(0xE000));
    REQUIRE(containsGlyph(0xE872));
    REQUIRE(containsGlyph(0xF053));
}

TEST_CASE("Shared tooltip applies theme chrome and restores caller style", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    const TooltipStyleSnapshot snapshot = CaptureTooltipStyle();
    const auto &tokens = Theme::GetActiveTokens();
    REQUIRE(snapshot.tooltipPadding.x == Catch::Approx(DesignSystem::SpacingFor(tokens, DesignSystem::SpacingSize::Medium)));
    REQUIRE(snapshot.tooltipPadding.y == Catch::Approx(DesignSystem::SpacingFor(tokens, DesignSystem::SpacingSize::Small)));
    REQUIRE(snapshot.tooltipRounding == Catch::Approx(tokens.radii.card));
    REQUIRE(snapshot.tooltipBorderSize >= 1.0F);
    REQUIRE(snapshot.tooltipSurface.x == Catch::Approx(Theme::TooltipSurface().x));
    REQUIRE(snapshot.tooltipBorder.z == Catch::Approx(Theme::TooltipBorder().z));
    REQUIRE(snapshot.restoredPadding.x == Catch::Approx(snapshot.originalPadding.x));
    REQUIRE(snapshot.restoredPadding.y == Catch::Approx(snapshot.originalPadding.y));
    REQUIRE(snapshot.restoredRounding == Catch::Approx(snapshot.originalRounding));
    REQUIRE(snapshot.restoredBorderSize == Catch::Approx(snapshot.originalBorderSize));
}

TEST_CASE("Tooltips resolve label size inside a scaled heading with or without a font override",
          "[unit][editor][gui][design-system][accessibility]") {
    using namespace Horo::Editor;
    ImGuiTestContext imgui{{640.0F, 480.0F}};
    imgui.io->FontDefault = imgui.fonts.sans;
    Theme::Apply(ImGui::GetStyle());
    Theme::ApplyUiScale(GENERATE(75, 150), 1.0F);
    const Theme::Fonts emptyFonts{};
    const Theme::Fonts *fonts = nullptr;
    SECTION("Implicit current font") {}
    SECTION("No available font override") {
        fonts = &emptyFonts;
    }
    SECTION("Explicit font override") {
        imgui.fonts.sansCompact = imgui.io->Fonts->AddFontDefault();
        REQUIRE(imgui.io->Fonts->Build());
        fonts = &imgui.fonts;
    }
    RenderMetadataFrame([&] {
        const Theme::ScopedTextStyle heading{imgui.fonts.sans, Theme::TextPx::Heading(), Theme::FontPx::Sans};
        auto *const callerFont = ImGui::GetFont();
        {
            Ui::ScopedTooltip tooltip{fonts};
            CHECK(ImGui::GetFont() == (fonts && fonts->sansCompact ? fonts->sansCompact : callerFont));
            CHECK(ImGui::GetFontSize() == Catch::Approx(Theme::TextPx::Label()));
            ImGui::TextUnformatted("Details");
        }
        CHECK(ImGui::GetFont() == callerFont);
        CHECK(ImGui::GetFontSize() == Catch::Approx(Theme::TextPx::Heading()));
    });
}

TEST_CASE("Generic card title actions invoke caller-owned callbacks", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 480.0F}};

    bool invoked = false;
    ImVec2 actionCenter{};
    const auto drawFrame = [&] {
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({320.0F, 180.0F});
        ImGui::Begin("CardActionTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        {
            Card card(CardProps{.id = "##card"});
            const std::array actions{
                CardTitleBarAction{
                    .id = "reset",
                    .icon = UiIcon::Reset,
                    .title = "Reset",
                    .onInvoke =
                        [&invoked] {
                invoked = true;
            },
                },
            };
            card.DrawTitleBar({.id = "title", .title = "Component", .fonts = imgui.fonts, .actions = actions});
            const ImVec2 actionMinimum = ImGui::GetItemRectMin();
            const ImVec2 actionMaximum = ImGui::GetItemRectMax();
            actionCenter = {(actionMinimum.x + actionMaximum.x) * 0.5F, (actionMinimum.y + actionMaximum.y) * 0.5F};
            if (card.BeginBody())
                ImGui::TextUnformatted("Body");
        }
        ImGui::End();
    };

    RenderImGuiFrame(drawFrame);
    ClickImGuiItem(*imgui.io, actionCenter, drawFrame);

    REQUIRE(invoked);
}

TEST_CASE("Generic card disclosure persists and suppresses collapsed body content", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{400.0F, 240.0F}};

    bool bodyVisible = false;
    ImVec2 disclosureCenter{};
    const auto drawFrame = [&] {
        bodyVisible = false;
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({320.0F, 180.0F});
        ImGui::Begin("CardDisclosureTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        {
            Card card(CardProps{.id = "##card"});
            card.DrawTitleBar({.id = "title", .title = "Camera", .fonts = imgui.fonts});
            const ImVec2 disclosureMinimum = ImGui::GetItemRectMin();
            const ImVec2 disclosureMaximum = ImGui::GetItemRectMax();
            disclosureCenter = {(disclosureMinimum.x + disclosureMaximum.x) * 0.5F, (disclosureMinimum.y + disclosureMaximum.y) * 0.5F};
            bodyVisible = card.BeginBody();
            if (bodyVisible)
                ImGui::TextUnformatted("Projection");
        }
        ImGui::End();
    };

    RenderImGuiFrame(drawFrame);
    REQUIRE(bodyVisible);

    ClickImGuiItem(*imgui.io, disclosureCenter, drawFrame);
    REQUIRE_FALSE(bodyVisible);

    RenderImGuiFrame(drawFrame);
    REQUIRE_FALSE(bodyVisible);
}

TEST_CASE("Side dock tabs preserve reference padding height and interaction", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    Theme::SetUiScalePercent(100);
    ImGuiTestContext imgui{{400.0F, 200.0F}};
    ImFont *defaultFont = imgui.fonts.sans;
    const std::array<const char *, 2> tabs{"Inspector", "Scene"};

    int activeTab = 0;
    float startY = 0.0F;
    float endY = 0.0F;
    ImVec2 sceneTabCenter{};
    const auto drawFrame = [&] {
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({300.0F, 160.0F});
        ImGui::Begin("SideDockTabsTest", nullptr, ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings);
        startY = ImGui::GetCursorScreenPos().y;
        activeTab = DrawSideDockTabs(tabs, activeTab, imgui.fonts);
        endY = ImGui::GetCursorScreenPos().y;
        const float tabFontSize = Theme::TextPx::Label();
        const float inspectorWidth = defaultFont->CalcTextSizeA(tabFontSize, 100000.0F, 0.0F, tabs.front()).x + 20.0F;
        const float sceneWidth = defaultFont->CalcTextSizeA(tabFontSize, 100000.0F, 0.0F, tabs.back()).x + 20.0F;
        sceneTabCenter = {ImGui::GetWindowPos().x + ImGui::GetStyle().WindowPadding.x + 10.0F + inspectorWidth + sceneWidth * 0.5F,
                          startY + 18.0F};
        ImGui::End();
    };

    RenderImGuiFrame(drawFrame);
    REQUIRE(endY - startY == Catch::Approx(36.0F));

    ClickImGuiItem(*imgui.io, sceneTabCenter, drawFrame);
    REQUIRE(activeTab == 1);
}

TEST_CASE("Side dock tabs expose localized selection and support keyboard activation", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    const std::array tabs{"Özellikler", "Sahne##2"};
    int active = 0;
    bool disabled = false;
    bool sceneFocused = false;
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Keyboard dock");
        ImGui::BeginDisabled(disabled);
        active = Ui::DrawSideDockTabs(tabs, active, gui.fonts);
        sceneFocused = ImGui::IsItemFocused();
        ImGui::EndDisabled();
        ImGui::End();
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    for (int attempt = 0; attempt < 2 && !sceneFocused; ++attempt)
        PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    CHECK(sceneFocused);
    const auto before = capture.Frame();
    REQUIRE(before.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(before.controls.size() == tabs.size());
    CHECK(before.controls[0].item != before.controls[1].item);
    for (std::size_t i = 0; i < tabs.size(); ++i) {
        CHECK(before.controls[i].role == UiAccessibilityRole::TabItem);
        CHECK(before.Text(before.controls[i].name) == tabs[i]);
        CHECK(before.controls[i].state.Has(UiAccessibilityStateFlag::Focusable));
        CHECK(before.controls[i].state.Has(UiAccessibilityStateFlag::Selected) == (i == 0));
        CHECK(before.controls[i].state.Has(UiAccessibilityStateFlag::Focused) == (i == 1));
    }
    REQUIRE(active == 0);
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    REQUIRE(active == 1);
    disabled = true;
    RenderImGuiFrame(draw);
    const auto after = capture.Frame();
    REQUIRE(after.controls.size() == tabs.size());
    CHECK_FALSE(after.controls[0].state.Has(UiAccessibilityStateFlag::Selected));
    CHECK(after.controls[1].state.Has(UiAccessibilityStateFlag::Selected));
    CHECK(after.controls[1].state.Has(UiAccessibilityStateFlag::Disabled));
    CHECK_FALSE(after.controls[1].state.Has(UiAccessibilityStateFlag::Focusable));
}

TEST_CASE("Workspace popup rows keep the design-system menu geometry", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 480.0F}};

    ImGui::NewFrame();
    ImGui::Begin("PopupGeometryTest");
    ImGui::OpenPopup("##popup");
    REQUIRE(BeginMenuPopup("##popup"));
    static_cast<void>(ContextMenuItem("Create", nullptr, imgui.fonts));
    const float rowHeight = ImGui::GetItemRectSize().y;
    const float popupWidth = ImGui::GetWindowWidth();
    ImGui::OpenPopup("##submenu_popup_GameObject###submenu");
    REQUIRE(BeginContextSubmenu("GameObject###submenu", imgui.fonts));
    static_cast<void>(ContextMenuItem("Box", nullptr, imgui.fonts));
    EndContextSubmenu();
    EndMenuPopup();
    ImGui::End();
    ImGui::Render();

    REQUIRE(rowHeight == Catch::Approx(30.0F));
    REQUIRE(popupWidth >= 176.0F);
    REQUIRE(popupWidth < 224.0F);
}

TEST_CASE("Hovering a sibling context submenu switches its children without clicking", "[unit][editor][gui][design-system]") {
    ImGuiTestContext imgui{{640.0F, 480.0F}};
    SiblingSubmenuHoverState state;

    const auto drawFrame = [&] {
        DrawSiblingSubmenuHoverFrame(imgui, state);
    };

    RenderImGuiFrame(drawFrame);
    imgui.io->AddMousePosEvent(state.firstRowCenter.x, state.firstRowCenter.y);
    RenderImGuiFrame(drawFrame);
    RenderImGuiFrame(drawFrame);
    REQUIRE(state.firstOpen);

    imgui.io->AddMousePosEvent(state.secondRowCenter.x, state.secondRowCenter.y);
    RenderImGuiFrame(drawFrame);
    REQUIRE(state.secondOpen);
    RenderImGuiFrame(drawFrame);
    REQUIRE_FALSE(state.firstOpen);
}

TEST_CASE("Menu-bar dropdowns reuse workspace popup rows", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 480.0F}};

    ImGui::NewFrame();
    ImGui::Begin("MenuBarDropdownTest", nullptr, ImGuiWindowFlags_MenuBar);
    REQUIRE(ImGui::BeginMenuBar());
    ImGui::OpenPopup("Window");
    REQUIRE(BeginMenuDropdown("Window", imgui.fonts));
    static_cast<void>(ContextMenuItem("Workspace", nullptr, imgui.fonts));
    const float rowHeight = ImGui::GetItemRectSize().y;
    const float popupWidth = ImGui::GetWindowWidth();
    EndMenuDropdown();
    ImGui::EndMenuBar();
    ImGui::End();
    ImGui::Render();

    REQUIRE(rowHeight == Catch::Approx(30.0F));
    REQUIRE(popupWidth >= 176.0F);
    REQUIRE(popupWidth < 224.0F);
}

TEST_CASE("Component metrics use theme overrides while global scaling is disabled", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::DesignSystem;

    const std::filesystem::path path = std::filesystem::temp_directory_path() / "horo-component-token-theme.json";
    {
        std::ofstream output(path, std::ios::binary | std::ios::trunc);
        output << R"({
            "name": "Component token test",
            "tokens": {
                "typography": {"sansCompactBase": 12, "caption": 12, "label": 12},
                "componentSizes": {
                    "xs": {
                        "fontSize": 11,
                        "paddingX": 6,
                        "paddingY": 2,
                        "minimumHeight": 20,
                        "iconSize": 10
                    }
                },
                "styleSpacing": {"xs": 3, "s": 7, "m": 13, "l": 19, "xl": 29}
            }
        })";
    }

    Theme::ThemeEntry entry;
    REQUIRE(Theme::LoadThemeFromJson(path.string().c_str(), entry));
    REQUIRE(entry.designTokens.typography.sansCompactBase == 16.0F);
    REQUIRE(entry.designTokens.typography.caption == 16.0F);
    REQUIRE(entry.designTokens.typography.label == 16.0F);
    const ComponentSizeMetrics &xs = MetricsFor(entry.designTokens, ComponentSize::XS);
    REQUIRE(xs.fontSize == 16.0F);
    REQUIRE(xs.minimumHeight == 20.0F);
    REQUIRE(SpacingFor(entry.designTokens, SpacingSize::Medium) == 13.0F);
    std::error_code removeError;
    std::filesystem::remove(path, removeError);

    Theme::SetUiScalePercent(120);
    REQUIRE(MetricsFor(Theme::GetActiveTokens(), ComponentSize::XS).minimumHeight == Catch::Approx(28.8F));
    Theme::SetUiScalePercent(130);
    REQUIRE(MetricsFor(Theme::GetActiveTokens(), ComponentSize::XS).minimumHeight == Catch::Approx(31.2F));
    Theme::SetUiScalePercent(100);
}

TEST_CASE("Small toolbar primitives share height and fixed action width", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    Theme::SetUiScalePercent(100);
    ImGuiTestContext imgui{{800.0F, 240.0F}};
    ImFont *defaultFont = imgui.fonts.sans;

    ImVec2 inputSize{};
    ImVec2 buttonSize{};
    ImVec2 comboSize{};
    ImVec2 multiSelectSize{};
    std::array<char, 32> search{};
    int status = 0;
    std::array<bool, 3> visible{true, true, true};
    const std::array<const char *, 4> statuses{"All Status", "OK", "Failed", "Cached"};
    const std::array<const char *, 3> columns{"Status", "Operation", "Message"};

    ImGui::NewFrame();
    ImGui::Begin("ToolbarPrimitiveGeometry");
    static_cast<void>(InputTextControl("##Search", search.data(), search.size(), imgui.fonts,
                                       InputTextOptions{.width = 180.0F, .hint = "Filter...", .componentSize = ComponentSize::Small}));
    inputSize = ImGui::GetItemRectSize();
    ImGui::SameLine();
    static_cast<void>(Button({.label = "Clear",
                              .size = {104.0F, 0.0F},
                              .variant = ButtonVariant::Secondary,
                              .font = defaultFont,
                              .baseFontSize = Theme::FontPx::SansCompact,
                              .componentSize = ComponentSize::Small}));
    buttonSize = ImGui::GetItemRectSize();
    ImGui::SameLine();
    ImGui::SetNextItemWidth(104.0F);
    static_cast<void>(ComboControl("##Status", &status, statuses.data(), static_cast<int>(statuses.size()), imgui.fonts,
                                   ComboControlOptions{.componentSize = ComponentSize::Small}));
    comboSize = ImGui::GetItemRectSize();
    ImGui::SameLine();
    static_cast<void>(MultiSelectField("##Columns", "Columns", columns, visible, imgui.fonts, 104.0F, ComponentSize::Small));
    multiSelectSize = ImGui::GetItemRectSize();
    ImGui::End();
    ImGui::Render();

    REQUIRE(buttonSize.x == Catch::Approx(104.0F));
    REQUIRE(comboSize.x == Catch::Approx(buttonSize.x));
    REQUIRE(multiSelectSize.x == Catch::Approx(buttonSize.x));
    REQUIRE(inputSize.y == Catch::Approx(buttonSize.y).margin(0.1F));
    REQUIRE(comboSize.y == Catch::Approx(buttonSize.y).margin(0.1F));
    REQUIRE(multiSelectSize.y == Catch::Approx(buttonSize.y).margin(0.1F));
}

TEST_CASE("Modal text input matches the requested combo height", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    Theme::SetUiScalePercent(100);
    ImGuiTestContext imgui{{800.0F, 240.0F}};
    std::array<char, 32> filter{};
    const std::array<const char *, 1> choices{"Project"};
    int selection = 0;
    ImVec2 inputSize{};
    ImVec2 comboSize{};

    ImGui::NewFrame();
    ImGui::Begin("ModalFieldGeometry");
    static_cast<void>(InputTextControl("##Filter", filter.data(), filter.size(), imgui.fonts,
                                       {.width = 250.0F, .height = 36.0F, .componentSize = ComponentSize::Medium}));
    inputSize = ImGui::GetItemRectSize();
    static_cast<void>(ComboControl("##Source", &selection, choices.data(), static_cast<int>(choices.size()), imgui.fonts,
                                   {.height = 36.0F, .componentSize = ComponentSize::Medium}));
    comboSize = ImGui::GetItemRectSize();
    ImGui::End();
    ImGui::Render();

    REQUIRE(inputSize.y == Catch::Approx(comboSize.y).margin(0.1F));
}

TEST_CASE("Shared modal shell composes badge split panes and fixed footer", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{1280.0F, 720.0F}};

    ImGui::NewFrame();
    bool drewLeading = false;
    bool drewContent = false;
    bool preservedContentSpacing = false;
    float leadingHeight = 0.0F;
    float contentHeight = 0.0F;
    ImGui::GetStyle().ItemSpacing = {13.0F, 9.0F};
    {
        ScopedModalShell modal(
            {
                .id = "ComponentModalShellTest",
                .title = "Component Modal",
                .requestedSize = {900.0F, 640.0F},
                .headerHeight = 56.0F,
                .footerHeight = 64.0F,
            },
            imgui.fonts);
        REQUIRE((modal.BodyHeight() > 0.0F));
        REQUIRE((modal.FooterStartY() > modal.BodyHeight()));
        REQUIRE_FALSE(modal.CloseRequested());

        const BadgeProps smallBadge{
            .label = "Stable",
            .tone = BadgeTone::Success,
        };
        const BadgeProps statusPill{
            .label = "Installing",
            .tone = BadgeTone::Accent,
            .size = BadgeSize::Medium,
            .leadingIndicator = true,
        };
        REQUIRE((BadgeWidth(statusPill, imgui.fonts) > BadgeWidth(smallBadge, imgui.fonts)));

        ModalBodySplitPane(modal,
                           {
                               .id = "ComponentModalSplitTest",
                               .leadingWidth = 280.0F,
                           },
                           [&] {
            drewLeading = true;
            leadingHeight = ImGui::GetWindowHeight();
            Badge(smallBadge, imgui.fonts);
        }, [&] {
            drewContent = true;
            contentHeight = ImGui::GetWindowHeight();
            const ImVec2 spacing = ImGui::GetStyle().ItemSpacing;
            preservedContentSpacing = spacing.x == 13.0F && spacing.y == 9.0F;
            Badge(statusPill, imgui.fonts);
        });
        CHECK(leadingHeight == Catch::Approx(modal.BodyHeight()).margin(1.0F));
        CHECK(contentHeight == Catch::Approx(modal.BodyHeight()).margin(1.0F));
        modal.BeginFooter({20.0F, 12.0F});
        ImGui::TextUnformatted("Footer");
        modal.EndFooter();
    }
    ImGui::Render();

    REQUIRE(drewLeading);
    REQUIRE(drewContent);
    REQUIRE(preservedContentSpacing);
}

TEST_CASE("Shared modal shell keeps its actual children inside narrow and resized placement regions",
          "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{1280.0F, 720.0F}};
    std::optional<ModalPlacementRegion> region;
    const auto draw = [&] {
        ScopedModalShell modal({.id = "NarrowModalShellTest",
                                .title = "Long localized navigation operation confirmation title",
                                .requestedSize = {640.0F, 480.0F},
                                .placementRegion = region},
                               imgui.fonts);
        ImGui::BeginChild("##Body", {0.0F, modal.BodyHeight()}, false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        Hint("Long modal content remains readable and scrolls inside its own body.", imgui.fonts);
        ImGui::EndChild();
        modal.BeginFooter({8.0F, 8.0F});
        static_cast<void>(Button({.label = "Confirm", .font = imgui.fonts.sans, .style = {.width = StyleWidth::FillAvailable}}));
        modal.EndFooter();
    };
    RenderImGuiFrame(draw);
    imgui.io->DisplaySize = {320.0F, 600.0F};
    for (int placement = 0; placement < 2; ++placement) {
        if (placement != 0)
            region = ModalPlacementRegion{{10.0F, 20.0F}, {300.0F, 450.0F}};
        RenderImGuiFrame(draw);
        RenderImGuiFrame(draw);
        const ImVec2 minimum = region ? region->position : ImGui::GetMainViewport()->WorkPos;
        const ImVec2 size = region ? region->size : ImGui::GetMainViewport()->WorkSize;
        int children{};
        for (const auto *window : ImGui::GetCurrentContext()->Windows) {
            if (!window->Active || std::string_view{window->Name}.find("NarrowModalShellTest") != 0)
                continue;
            INFO(window->Name);
            CHECK(window->Pos.x >= minimum.x);
            CHECK(window->Pos.y >= minimum.y);
            CHECK(window->Pos.x + window->Size.x <= minimum.x + size.x);
            CHECK(window->Pos.y + window->Size.y <= minimum.y + size.y);
            CHECK(window->ScrollMax.x == 0.0F);
            if (std::string_view{window->Name}.find("##ModalHeader") != std::string_view::npos)
                CHECK(window->ScrollMax.y == 0.0F);
            ++children;
        }
        CHECK(children == 4);
    }
}

TEST_CASE("Shared text controls keep long opaque and localized text inside narrow scrolling content",
          "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{320.0F, 600.0F}};
    const std::array<std::string, 2> samples{
        std::string(180, 'W'),
        "Kaynak sinirlari: eszamanli isler / yerlesik bayt / gecici bayt ve uzun profil bilgileri",
    };
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0.0F, 0.0F});
        ImGui::SetNextWindowSize({320.0F, 600.0F});
        ImGui::Begin("NarrowTextTest", nullptr, ImGuiWindowFlags_NoDecoration);
        ImGui::BeginChild("##Text", {280.0F, 180.0F}, false, ImGuiWindowFlags_AlwaysVerticalScrollbar);
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        for (const auto &text : samples) {
            Hint(text.c_str(), imgui.fonts);
            CHECK(ImGui::GetItemRectMax().x <= right);
            ErrorText(text.c_str(), imgui.fonts);
            CHECK(ImGui::GetItemRectMax().x <= right);
            WrappedText(ImGui::GetContentRegionAvail().x, text, Theme::Text(), imgui.fonts);
            CHECK(ImGui::GetItemRectMax().x <= right);
        }
        ImGui::EndChild();
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    for (const auto *window : ImGui::GetCurrentContext()->Windows) {
        if (window->Active) {
            INFO(window->Name);
            CHECK(window->ScrollMax.x == 0.0F);
        }
    }
}

TEST_CASE("Selectable text block copies a selection spanning multiple lines", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{640.0F, 360.0F}};
    ImGuiIO &io = *imgui.io;
    ImGui::GetPlatformIO().Platform_SetClipboardTextFn = CaptureClipboardText;

    std::string text{"first line\nsecond line\nthird line"};
    const std::array lineLayouts{
        SelectableTextLineLayout{
            .color = {1.0F, 0.2F, 0.2F, 1.0F},
            .alignedColumnByteOffset = 6U,
        },
        SelectableTextLineLayout{
            .color = {0.2F, 1.0F, 0.2F, 1.0F},
            .alignedColumnByteOffset = 7U,
        },
        SelectableTextLineLayout{
            .color = {0.2F, 0.2F, 1.0F, 1.0F},
            .alignedColumnByteOffset = 6U,
        },
    };
    ImVec2 textOrigin{};
    bool textBlockActive = false;
    const auto drawBlock = [&]() {
        ImGui::SetNextWindowPos({20.0F, 20.0F});
        ImGui::SetNextWindowSize({500.0F, 240.0F});
        ImGui::Begin("SelectableTextBlockTest");
        textBlockActive = SelectableTextBlock("##LogText", text.data(), text.size() + 1U, lineLayouts, 100.0F);
        textOrigin = ImGui::GetItemRectMin();
        ImGui::End();
    };

    ImGui::NewFrame();
    drawBlock();
    ImGui::Render();

    io.AddMousePosEvent(textOrigin.x + 1.0F, textOrigin.y + 3.0F);
    io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    ImGui::NewFrame();
    drawBlock();
    ImGui::Render();
    REQUIRE(textBlockActive);

    io.AddMousePosEvent(textOrigin.x + ImGui::CalcTextSize("third line").x, textOrigin.y + ImGui::GetFontSize() * 2.0F + 3.0F);
    ImGui::NewFrame();
    drawBlock();
    ImGui::Render();

    io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    ImGui::NewFrame();
    drawBlock();
    ImGui::Render();

    gClipboardText.clear();
    io.AddKeyEvent(io.ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl, true);
    io.AddKeyEvent(ImGuiKey_C, true);
    ImGui::NewFrame();
    drawBlock();
    ImGui::Render();

    REQUIRE(gClipboardText == text);
}

TEST_CASE("Editable object title keeps its compact input vertically centered", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    ImGuiTestContext imgui{{480.0F, 240.0F}};

    ImGui::NewFrame();
    ImGui::SetNextWindowPos({20.0F, 20.0F});
    ImGui::SetNextWindowSize({320.0F, 160.0F});
    ImGui::Begin("EditableObjectTitleTest");
    const ImVec2 titleOrigin = ImGui::GetCursorScreenPos();
    std::string value{"Box"};
    static_cast<void>(
        DrawEditableTitle("object_name", value, 128U, imgui.fonts, {.leadingIcon = UiIcon::HierarchyMesh, .trailingWidth = 88.0F}));
    const ImVec2 inputMinimum = ImGui::GetItemRectMin();
    const ImVec2 inputMaximum = ImGui::GetItemRectMax();
    ImGui::End();
    ImGui::Render();

    constexpr float titleHeight = 38.0F;
    const float topPadding = inputMinimum.y - titleOrigin.y;
    const float bottomPadding = titleOrigin.y + titleHeight - inputMaximum.y;
    INFO("top padding: " << topPadding << ", bottom padding: " << bottomPadding);
    REQUIRE((inputMaximum.y - inputMinimum.y == Catch::Approx(30.0F).margin(1.0F)));
    REQUIRE((std::fabs(topPadding - bottomPadding) <= 1.0F));
}

TEST_CASE("Inspector property rows use the theme vertical gap", "[unit][editor][gui][design-system]") {
    using namespace Horo::Editor;
    using namespace Horo::Editor::Ui;

    Theme::SetUiScalePercent(100);
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO &io = ImGui::GetIO();
    io.DisplaySize = {480.0F, 240.0F};
    io.DeltaTime = 1.0F / 60.0F;
    io.Fonts->AddFontDefault();
    static_cast<void>(io.Fonts->Build());
    ImFont *defaultFont = io.Fonts->Fonts.front();
    const Theme::Fonts fonts{
        .sans = defaultFont,
        .sansCompact = defaultFont,
        .sansEmphasis = defaultFont,
    };

    ImGui::NewFrame();
    ImGui::SetNextWindowPos({20.0F, 20.0F});
    ImGui::SetNextWindowSize({360.0F, 180.0F});
    ImGui::Begin("InspectorPropertyRowGapTest");
    float firstValue = 1.0F;
    float secondValue = 2.0F;
    static_cast<void>(DrawFloatPropRow("First", "first", firstValue, fonts));
    const float firstControlBottom = ImGui::GetItemRectMax().y;
    static_cast<void>(DrawFloatPropRow("Second", "second", secondValue, fonts));
    const float secondControlTop = ImGui::GetItemRectMin().y;
    ImGui::End();
    ImGui::Render();

    const float controlGap = secondControlTop - firstControlBottom;
    REQUIRE(controlGap == Catch::Approx(Theme::GetActiveTokens().spacing.propertyRowGap).margin(1.0F));

    ImGui::DestroyContext();
}

TEST_CASE("Document tabs reserve trailing close padding and distinguish focus from close",
          "[unit][editor][gui][design-system][source-tab]") {
    using namespace Horo::Editor;
    Theme::SetUiScalePercent(100);
    ImGuiTestContext gui{{800, 260}};
    Ui::DocumentTabAction action{};
    ImRect bounds;
    ImGuiWindow *window{};
    const auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({780, 240});
        ImGui::Begin("Document tab geometry");
        action = Ui::DocumentTabButton("document-1", "LongLocalizedDocumentName.horo_script *", "Close", true, gui.fonts);
        bounds = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
        window = ImGui::GetCurrentWindow();
        ImGui::End();
        ImGui::Render();
    };
    frame();
    frame();
    const auto &tokens = Theme::GetActiveTokens();
    const float padding = DesignSystem::SpacingFor(tokens, DesignSystem::SpacingSize::XS);
    const float height = Ui::DocumentTabHeight();
    const auto scope = window->GetID("document-1");
    const auto closeScope = ImHashStr("##close", 0, scope);
    const auto closeId = ImHashStr("##close", 0, closeScope);
    ImGui::SetFocusID(closeId, window);
    frame();
    CHECK(bounds.GetWidth() == Catch::Approx(160.0F));
    CHECK(bounds.GetHeight() == Catch::Approx(height));
    const ImVec2 closeCenter{bounds.Max.x - padding - 12.0F, (bounds.Min.y + bounds.Max.y) * 0.5F};
    gui.io->AddMousePosEvent(closeCenter.x, closeCenter.y);
    frame();
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    CHECK(action == Ui::DocumentTabAction::Close);
    gui.io->AddMousePosEvent(bounds.Min.x + padding + 5, closeCenter.y);
    frame();
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    CHECK(action == Ui::DocumentTabAction::Focus);
}

TEST_CASE("Custom buttons publish resolved names independently of their hidden IDs", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    RenderMetadataFrame([] {
        static_cast<void>(Ui::CustomButton("##CaptionAction", {32, 24}, "Kapat"));
        static_cast<void>(Ui::CustomButton("##HierarchyProjectRoot", {128, 24}, "A##B"));
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 2);
    CHECK(frame.controls[0].role == Horo::Runtime::Ui::UiAccessibilityRole::Button);
    CHECK(frame.Text(frame.controls[0].name) == "Kapat");
    CHECK(frame.Text(frame.controls[1].name) == "A##B");
    CHECK(frame.controls[0].item != frame.controls[1].item);
}

TEST_CASE("Document tab metadata separates resolved captions from the close action and private identities",
          "[unit][editor][gui][source-tab][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    std::string rendered;
    RenderMetadataFrame([&] {
        ImGui::LogToBuffer();
        static_cast<void>(Ui::DocumentTabButton("##pinned", "Viewport", "Unused", false, gui.fonts, false));
        ImGui::SameLine();
        ImGui::BeginDisabled();
        const std::string title = "A##B.ui *";
        const std::string close = "Kapat###sekme";
        static_cast<void>(Ui::DocumentTabButton("private/root/document", title.c_str(), close.c_str(), true, gui.fonts));
        ImGui::EndDisabled();
        rendered = ImGui::GetCurrentContext()->LogBuffer.c_str();
        ImGui::LogFinish();
    });
    CHECK(rendered.find("A##B.ui *") != std::string::npos);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 3);
    CHECK(frame.missingNames == 0);
    const auto &pinned = frame.controls[0];
    const auto &body = frame.controls[1];
    const auto &close = frame.controls[2];
    CHECK(pinned.role == UiAccessibilityRole::TabItem);
    CHECK(frame.Text(pinned.name) == "Viewport");
    CHECK_FALSE(pinned.state.Has(UiAccessibilityStateFlag::Selected));
    CHECK(body.role == UiAccessibilityRole::TabItem);
    CHECK(frame.Text(body.name) == "A##B.ui *");
    CHECK(body.state.Has(UiAccessibilityStateFlag::Selected));
    CHECK(close.role == UiAccessibilityRole::Button);
    CHECK(frame.Text(close.name) == "Kapat###sekme");
    CHECK_FALSE(close.state.Has(UiAccessibilityStateFlag::Selected));
    CHECK(body.item != close.item);
    CHECK(body.bounds[2] <= close.bounds[0]);
    CHECK(body.state.Has(UiAccessibilityStateFlag::Disabled));
    CHECK(close.state.Has(UiAccessibilityStateFlag::Disabled));
    CHECK(std::string_view(frame.text.data(), frame.text.size()).find("private/root") == std::string_view::npos);
}

TEST_CASE("Document tab metadata follows actual keyboard focus across caption changes",
          "[unit][editor][gui][source-tab][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    bool selected = false;
    auto action = Ui::DocumentTabAction::None;
    const auto draw = [&] {
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Document tab");
        const auto result = Ui::DocumentTabButton("stable", selected ? "Main.ui *" : "Main.ui", "Close", selected, gui.fonts);
        if (result != Ui::DocumentTabAction::None)
            action = result;
        ImGui::End();
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    const auto before = capture.Frame();
    REQUIRE(before.controls.size() == 2);
    const auto bodyId = before.controls[0].item;
    const auto closeId = before.controls[1].item;
    CHECK(before.controls[0].state.Has(UiAccessibilityStateFlag::Focused));
    CHECK_FALSE(before.controls[1].state.Has(UiAccessibilityStateFlag::Focused));
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    CHECK(action == Ui::DocumentTabAction::Focus);
    selected = true;
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    const auto after = capture.Frame();
    REQUIRE(after.controls.size() == 2);
    CHECK(after.controls[0].item == bodyId);
    CHECK(after.controls[1].item == closeId);
    CHECK(after.Text(after.controls[0].name) == "Main.ui *");
    CHECK(after.controls[0].state.Has(UiAccessibilityStateFlag::Selected));
    CHECK_FALSE(after.controls[0].state.Has(UiAccessibilityStateFlag::Focused));
    CHECK(after.controls[1].state.Has(UiAccessibilityStateFlag::Focused));
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    CHECK(action == Ui::DocumentTabAction::Close);
}

TEST_CASE("Pinned Viewport and closable source tabs share height typography and active chrome",
          "[unit][editor][gui][design-system][source-tab]") {
    using namespace Horo::Editor;
    Theme::SetUiScalePercent(100);
    ImGuiTestContext gui{{850, 260}};
    ImVec2 pinnedSize{}, sourceSize{};
    ImVec2 pinnedMin{}, pinnedMax{};
    Ui::DocumentTabAction pinnedAction{};
    const auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({830, 240});
        ImGui::Begin("Unified document tabs");
        pinnedAction = Ui::DocumentTabButton("viewport", "Viewport", "Close", true, gui.fonts, false);
        pinnedMin = ImGui::GetItemRectMin();
        pinnedMax = ImGui::GetItemRectMax();
        pinnedSize = ImGui::GetItemRectSize();
        ImGui::SameLine(0, 0);
        static_cast<void>(Ui::DocumentTabButton("source", "Jump.horo_script", "Close", false, gui.fonts));
        sourceSize = ImGui::GetItemRectSize();
        ImGui::End();
        ImGui::Render();
    };
    frame();
    frame();
    REQUIRE(pinnedSize.x == sourceSize.x);
    REQUIRE(pinnedSize.y == sourceSize.y);
    REQUIRE(sourceSize.y == Ui::DocumentTabHeight());
    gui.io->AddMousePosEvent(pinnedMax.x - 5, (pinnedMin.y + pinnedMax.y) * 0.5F);
    frame();
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    frame();
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    frame();
    REQUIRE(pinnedAction == Ui::DocumentTabAction::Focus);
}

TEST_CASE("Package theme identities survive list growth and withdraw without retaining active provider data",
          "[editor][theme][extensions]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{800, 260}};
    Theme::RefreshThemeList();
    Theme::ThemeEntry theme;
    theme.id = "example.editor.theme";
    theme.name = "Example";
    theme.isBuiltIn = false;
    REQUIRE(Theme::RegisterPackageTheme(theme));
    CHECK_FALSE(Theme::RegisterPackageTheme(theme));
    REQUIRE(Theme::SelectThemeById(theme.id));
    CHECK(Theme::GetThemeList()[static_cast<std::size_t>(Theme::GetActiveThemeIndex())].id == theme.id);
    auto refreshed = theme;
    refreshed.id.clear();
    REQUIRE(Theme::ApplyReloadedTheme(std::move(refreshed)));
    CHECK(Theme::GetThemeList()[static_cast<std::size_t>(Theme::GetActiveThemeIndex())].id == theme.id);
    Theme::UnregisterPackageTheme(theme.id);
    CHECK_FALSE(Theme::SelectThemeById(theme.id));
    CHECK(Theme::GetActiveThemeIndex() == 0);
}

TEST_CASE("Descriptionless settings rows center labels and controls with even vertical padding", "[editor][gui][settings][layout]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{1000, 650}};
    Theme::RefreshThemeList();
    for (const int theme : {0, 2}) {
        Theme::SelectThemeByIndex(theme);
        for (const float width : {440.0F, 940.0F}) {
            std::array<ImRect, 2> rows{}, controls{};
            const auto frame = [&] {
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({width, 620});
                ImGui::Begin("Settings row geometry", nullptr, ImGuiWindowFlags_NoSavedSettings);
                for (std::size_t index = 0; index < rows.size(); ++index) {
                    ImGui::PushID(static_cast<int>(index));
                    Ui::SettingRow("Save", index == 0 ? "" : nullptr, gui.fonts, [&] {
                        static_cast<void>(Ui::Button(
                            {.label = "Cmd + S", .variant = Ui::ButtonVariant::Secondary, .enabled = index == 0, .font = gui.fonts.sans}));
                        controls[index] = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                        ImGui::SameLine();
                        static_cast<void>(Ui::Button(
                            {.label = "Reset", .variant = Ui::ButtonVariant::Secondary, .enabled = index == 0, .font = gui.fonts.sans}));
                    });
                    rows[index] = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                    ImGui::PopID();
                }
                ImGui::End();
                ImGui::Render();
            };
            frame();
            frame();
            for (std::size_t index = 0; index < rows.size(); ++index) {
                CHECK(rows[index].GetCenter().y == Catch::Approx(controls[index].GetCenter().y).margin(0.5F));
                CHECK(controls[index].Min.y - rows[index].Min.y == Catch::Approx(rows[index].Max.y - controls[index].Max.y).margin(0.5F));
            }
            CHECK(rows[0].Max.y == Catch::Approx(rows[1].Min.y).margin(0.5F));
            const auto color = Theme::U32(Theme::Text());
            ImRect labelInk{{10000, 10000}, {-10000, -10000}}, buttonInk = labelInk;
            const auto *data = ImGui::GetDrawData();
            for (int list = 0; list < data->CmdListsCount; ++list)
                for (const auto &vertex : data->CmdLists[list]->VtxBuffer) {
                    if (vertex.col != color || vertex.pos.y < rows[0].Min.y || vertex.pos.y > rows[0].Max.y)
                        continue;
                    if (vertex.pos.x >= rows[0].Min.x && vertex.pos.x < controls[0].Min.x)
                        labelInk.Add(vertex.pos);
                    else if (controls[0].Contains(vertex.pos))
                        buttonInk.Add(vertex.pos);
                }
            REQUIRE(labelInk.GetHeight() > 0);
            REQUIRE(buttonInk.GetHeight() > 0);
            CHECK(labelInk.GetCenter().y == Catch::Approx(buttonInk.GetCenter().y).margin(1.0F));
        }
    }
    Theme::SelectThemeByIndex(0);
}

TEST_CASE("Settings descriptions remain smaller than labels with compact bounded row spacing", "[editor][gui][settings][layout]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{1100, 700}};
    Theme::RefreshThemeList();
    for (const int theme : {0, 2}) {
        Theme::SelectThemeByIndex(theme);
        for (const int scale : {100, 150}) {
            Theme::SetUiScalePercent(scale);
            for (const float width : {640.0F, 1000.0F}) {
                ImRect row, control;
                const auto frame = [&] {
                    ImGui::NewFrame();
                    ImGui::SetNextWindowPos({0, 0});
                    ImGui::SetNextWindowSize({width, 650});
                    ImGui::Begin("Compact settings", nullptr, ImGuiWindowFlags_NoSavedSettings);
                    Ui::SettingRow("Setting label", "Supporting hint", gui.fonts, [&] {
                        static_cast<void>(Ui::Button({.label = "Value", .variant = Ui::ButtonVariant::Secondary, .font = gui.fonts.sans}));
                        control = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                    });
                    row = {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()};
                    ImGui::End();
                    ImGui::Render();
                };
                frame();
                frame();
                ImRect label{{10000, 10000}, {-10000, -10000}}, hint = label;
                const auto *data = ImGui::GetDrawData();
                for (int list = 0; list < data->CmdListsCount; ++list)
                    for (const auto &vertex : data->CmdLists[list]->VtxBuffer) {
                        if (vertex.pos.x >= control.Min.x || vertex.pos.y < row.Min.y || vertex.pos.y > row.Max.y)
                            continue;
                        if (vertex.col == Theme::U32(Theme::Text()))
                            label.Add(vertex.pos);
                        if (vertex.col == Theme::U32(Theme::Dim()))
                            hint.Add(vertex.pos);
                    }
                REQUIRE(label.GetHeight() > 0);
                REQUIRE(hint.GetHeight() > 0);
                CHECK(hint.GetHeight() < label.GetHeight());
                CHECK(hint.Min.y > label.Max.y);
                CHECK(hint.Max.x < control.Min.x);
                const auto metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Small);
                CHECK(control.GetHeight() >= metrics.minimumHeight);
                // One label and one hint stay compact; narrow scaled columns may wrap.
                if (width == 1000.0F)
                    CHECK(row.GetHeight() <= 60.0F * static_cast<float>(scale) / 100.0F);
            }
        }
    }
    Theme::SetUiScalePercent(100);
    Theme::SelectThemeByIndex(0);
}

TEST_CASE("Context menus measure visible labels and bound long component names to the popup", "[editor][gui][context-menu]") {
    using namespace Horo::Editor;
    for (const float width : {320.0F, 900.0F}) {
        ImGuiTestContext gui{{width, 600}};
        for (const char *label : {"A reasonably long component name###stable",
                                  "An extremely long module supplied behavior name that cannot fit on one row###stable"}) {
            ImRect popup;
            ImDrawList *draw{};
            for (int frame = 0; frame < 3; ++frame) {
                ImGui::NewFrame();
                ImGui::SetNextWindowPos({0, 0});
                ImGui::SetNextWindowSize({width, 580});
                ImGui::Begin("Component menu bounds", nullptr, ImGuiWindowFlags_NoSavedSettings);
                if (frame == 0)
                    ImGui::OpenPopup("##component-bounds");
                REQUIRE(Ui::BeginMenuPopup("##component-bounds"));
                static_cast<void>(Ui::ContextMenuItem(label, nullptr, gui.fonts));
                popup = {ImGui::GetWindowPos(),
                         {ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), ImGui::GetWindowPos().y + ImGui::GetWindowHeight()}};
                draw = ImGui::GetWindowDrawList();
                CHECK(ImGui::GetCurrentWindow()->ScrollMax.x == 0);
                Ui::EndMenuPopup();
                ImGui::End();
                ImGui::Render();
            }
            REQUIRE(draw);
            CHECK(popup.GetWidth() > 176);
            CHECK(popup.GetWidth() <= std::min(width - 16.0F, 340.0F));
            for (const auto &vertex : draw->VtxBuffer)
                if (vertex.col == Theme::U32(Theme::Text())) {
                    CHECK(vertex.pos.x >= popup.Min.x);
                    CHECK(vertex.pos.x <= popup.Max.x - 5.0F);
                }
        }
    }
}

TEST_CASE("Context submenus flip at the right edge and remain inside the viewport", "[editor][gui][context-menu][submenu-placement]") {
    using namespace Horo::Editor;
    for (const bool rightEdge : {false, true}) {
        for (const float y : {40.0F, 480.0F}) {
            ImGuiTestContext gui{{900, 600}};
            ImRect parent;
            ImRect child;
            for (int frame = 0; frame < 4; ++frame) {
                ImGui::NewFrame();
                ImGui::Begin("SubmenuPlacementHost");
                if (frame == 0)
                    ImGui::OpenPopup("placement-root");
                ImGui::SetNextWindowPos({rightEdge ? 700.0F : 8.0F, y});
                REQUIRE(Ui::BeginMenuPopup("placement-root"));
                parent = {ImGui::GetWindowPos(),
                          ImVec2{ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), ImGui::GetWindowPos().y + ImGui::GetWindowHeight()}};
                if (frame == 0)
                    ImGui::OpenPopup("##submenu_popup_Scripts");
                REQUIRE(Ui::BeginContextSubmenu("Scripts", gui.fonts));
                for (int item = 0; item < 6; ++item) {
                    ImGui::PushID(item);
                    static_cast<void>(Ui::ContextMenuItem("A long localized script component name###script", nullptr, gui.fonts));
                    ImGui::PopID();
                }
                child = {ImGui::GetWindowPos(),
                         ImVec2{ImGui::GetWindowPos().x + ImGui::GetWindowWidth(), ImGui::GetWindowPos().y + ImGui::GetWindowHeight()}};
                Ui::EndContextSubmenu();
                Ui::EndMenuPopup();
                ImGui::End();
                ImGui::Render();
                if (frame < 2)
                    continue;
                CHECK(child.Min.x >= 0);
                CHECK(child.Max.x <= 900);
                CHECK(child.Min.y >= 0);
                CHECK(child.Max.y <= 600);
                if (rightEdge)
                    CHECK(child.Max.x == Catch::Approx(parent.Min.x).margin(1));
                else
                    CHECK(child.Min.x == Catch::Approx(parent.Max.x).margin(1));
            }
        }
    }
}

TEST_CASE("Shared combo keyboard navigation skips disabled rows and preserves no-op selection with wrapped labels",
          "[unit][editor][gui][input][accessibility]") {
    using namespace Horo::Editor;
    ImGuiTestContext imgui{{400, 700}};
    imgui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const std::array labels{"First", "Unavailable",
                            "A deliberately long localized option that must wrap without shrinking the shared label typography"};
    const Ui::ComboItemSource source{.label = [&](const int index) {
        return labels[index];
    }, .enabled = [](const int index) {
        return index != 1;
    }};
    int selected = 0;
    bool changed = false, focus = true, fieldFocused = false;
    const auto draw = [&] {
        ImGui::SetNextWindowPos({10, 10}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({260, 600}, ImGuiCond_Always);
        if (focus)
            ImGui::SetNextWindowFocus();
        ImGui::Begin("Keyboard combo interaction");
        focus = false;
        ImGui::SetNextItemWidth(180);
        changed = Ui::ComboControl("KeyboardChoice", &selected, static_cast<int>(labels.size()), source, imgui.fonts) || changed;
        fieldFocused = ImGui::IsItemFocused();
        ImGui::End();
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    PressImGuiKey(*imgui.io, ImGuiKey_Tab, draw);
    REQUIRE(fieldFocused);
    REQUIRE(GImGui->NavCursorVisible);
    PressImGuiKey(*imgui.io, ImGuiKey_Enter, draw);
    REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
    CHECK(selected == 0);
    CHECK_FALSE(changed);
    REQUIRE(GImGui->OpenPopupStack.back().Window != nullptr);
    CHECK(GImGui->OpenPopupStack.back().Window->Size.y > 3 * 28.0F);
    CHECK(GImGui->OpenPopupStack.back().Window->ScrollMax.x == 0);
    PressImGuiKey(*imgui.io, ImGuiKey_Enter, draw);
    CHECK(GImGui->OpenPopupStack.empty());
    CHECK_FALSE(changed);
    PressImGuiKey(*imgui.io, ImGuiKey_Enter, draw);
    REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
    PressImGuiKey(*imgui.io, ImGuiKey_DownArrow, draw);
    PressImGuiKey(*imgui.io, ImGuiKey_Enter, draw);
    CHECK(selected == 2);
    CHECK(changed);
    CHECK(GImGui->OpenPopupStack.empty());
}

TEST_CASE("Disabled shared combo rejects pointer and keyboard activation", "[unit][editor][gui][input][accessibility]") {
    using namespace Horo::Editor;
    ImGuiTestContext imgui{{400, 500}};
    imgui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    const std::array labels{"First", "Second"};
    int selected = 0;
    bool changed = false;
    ImVec2 center;
    const auto draw = [&] {
        ImGui::SetNextWindowPos({10, 10}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({300, 400}, ImGuiCond_Always);
        ImGui::Begin("Disabled combo interaction");
        ImGui::BeginDisabled();
        ImGui::SetNextItemWidth(180);
        changed = Ui::ComboControl("DisabledChoice", &selected, labels.data(), static_cast<int>(labels.size()), imgui.fonts) || changed;
        const auto minimum = ImGui::GetItemRectMin(), maximum = ImGui::GetItemRectMax();
        center = {(minimum.x + maximum.x) * 0.5F, (minimum.y + maximum.y) * 0.5F};
        ImGui::EndDisabled();
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    ClickImGuiItem(*imgui.io, center, draw);
    PressImGuiKey(*imgui.io, ImGuiKey_Enter, draw);
    CHECK(selected == 0);
    CHECK_FALSE(changed);
    CHECK(GImGui->OpenPopupStack.empty());
}

TEST_CASE("Shared command input retains native completion and Enter submission semantics", "[editor][gui][console][design-system]") {
    using namespace Horo::Editor::Ui;
    ImGuiTestContext imgui{{640, 400}};
    std::array<char, 64> value{};
    std::string completion = "version";
    InputTextNavigation navigation{&completion,
                                   [](void *context, InputTextNavigationAction action, std::string_view current,
                                      std::size_t cursor) -> std::optional<std::string_view> {
        if (action == InputTextNavigationAction::Complete && cursor == current.size())
            return *static_cast<std::string *>(context);
        if (action == InputTextNavigationAction::Previous && current.size() >= 3)
            return current.substr(0, 3);
        return {};
    }};
    bool focus = true;
    bool submitted{};
    const auto draw = [&] {
        ImGui::SetNextWindowSize({500, 250});
        ImGui::Begin("CommandInputGallery");
        if (focus) {
            ImGui::SetKeyboardFocusHere();
            focus = false;
        }
        submitted = InputTextControl("##command", value.data(), value.size(), imgui.fonts,
                                     {.componentSize = ComponentSize::Medium, .submitOnEnter = true, .navigation = &navigation});
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    RenderImGuiFrame(draw);
    imgui.io->AddInputCharactersUTF8("ver");
    RenderImGuiFrame(draw);
    CHECK(std::string_view(value.data()) == "ver");
    CHECK_FALSE(submitted);
    imgui.io->AddKeyEvent(ImGuiKey_Tab, true);
    RenderImGuiFrame(draw);
    CHECK(std::string_view(value.data()) == "version");
    imgui.io->AddKeyEvent(ImGuiKey_Tab, false);
    RenderImGuiFrame(draw);
    CHECK(std::string_view(value.data()) == "version");
    CHECK_FALSE(submitted);
    imgui.io->AddKeyEvent(ImGuiKey_UpArrow, true);
    RenderImGuiFrame(draw);
    CHECK(std::string_view(value.data()) == "ver");
    imgui.io->AddKeyEvent(ImGuiKey_UpArrow, false);
    RenderImGuiFrame(draw);
    CHECK(std::string_view(value.data()) == "ver");
    imgui.io->AddKeyEvent(ImGuiKey_Tab, true);
    RenderImGuiFrame(draw);
    imgui.io->AddKeyEvent(ImGuiKey_Tab, false);
    RenderImGuiFrame(draw);
    CHECK(std::string_view(value.data()) == "version");
    imgui.io->AddKeyEvent(ImGuiKey_Enter, true);
    RenderImGuiFrame(draw);
    CHECK(submitted);
    imgui.io->AddKeyEvent(ImGuiKey_Enter, false);
    RenderImGuiFrame(draw);
    CHECK_FALSE(submitted);
}

TEST_CASE("Shared combo selected text stays inside the label area for long localized values", "[unit][editor][gui][input][accessibility]") {
    using namespace Horo::Editor;
    for (const float width : {80.0F, 180.0F, 320.0F}) {
        for (const bool disabled : {false, true}) {
            ImGuiTestContext imgui{{800, 500}};
            const std::array labels{"Uzun yerelleştirilmiş denetleyici hareket kaynağı seçimi / long localized controller motion source"};
            int selected = 0;
            for (int frame = 0; frame < 2; ++frame) {
                RenderImGuiFrame([&] {
                    ImGui::SetNextWindowPos({10, 10}, ImGuiCond_Always);
                    ImGui::SetNextWindowSize({780, 480}, ImGuiCond_Always);
                    ImGui::Begin("Localized combo label bounds");
                    ImGui::BeginDisabled(disabled);
                    auto *const draw = ImGui::GetWindowDrawList();
                    const int firstVertex = draw->VtxBuffer.Size;
                    ImGui::SetNextItemWidth(width);
                    CHECK_FALSE(
                        Ui::ComboControl("LocalizedChoice", &selected, labels.data(), static_cast<int>(labels.size()), imgui.fonts));
                    CheckComboPreviewBounds(*draw, firstVertex, {ImGui::GetItemRectMin(), ImGui::GetItemRectMax()});
                    ImGui::EndDisabled();
                    ImGui::End();
                });
            }
            CHECK(selected == 0);
        }
    }
}

TEST_CASE("Shared controls produce owned versioned observations without retaining editable content",
          "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    std::string label{"Save###stable-save"}, secret{"private-value"};
    bool checked = true;
    int selected = 1;
    const std::array choices{"One", "Two"};
    RenderMetadataFrame([&] {
        static_cast<void>(Ui::Button({.label = label.c_str()}));
        label.assign("Changed after submission");
        static_cast<void>(Ui::CheckboxControl("Enabled", &checked, gui.fonts));
        static_cast<void>(Ui::InputTextControl("Password", secret, 64, gui.fonts));
        static_cast<void>(Ui::ComboControl("##Choice", &selected, choices.data(), static_cast<int>(choices.size()), gui.fonts));
        ImGui::BeginDisabled();
        static_cast<void>(Ui::Button({.label = "Disabled"}));
        ImGui::EndDisabled();
        static_cast<void>(Ui::IconButton({.id = "literal-label", .tooltip = "Literal##help"}));
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 6);
    CHECK(frame.schemaVersion == CurrentUiAccessibilitySchemaVersion);
    CHECK(frame.Text(frame.controls[0].name) == "Save");
    CHECK(frame.controls[1].role == UiAccessibilityRole::Checkbox);
    CHECK(frame.controls[1].state.Has(UiAccessibilityStateFlag::Checked));
    CHECK(frame.controls[1].value.boolean);
    CHECK(frame.controls[2].valueRedacted);
    CHECK(frame.controls[2].value.kind == UiAccessibilityValueKind::None);
    CHECK(std::string_view(frame.text.data(), frame.text.size()).find("private-value") == std::string_view::npos);
    CHECK(frame.controls[3].value.integer == 1);
    CHECK(frame.missingNames == 1);
    CHECK(frame.controls[4].state.Has(UiAccessibilityStateFlag::Disabled));
    CHECK_FALSE(frame.controls[4].state.Has(UiAccessibilityStateFlag::Focusable));
    CHECK(frame.Text(frame.controls[5].name) == "Literal##help");
    CHECK(frame.Text({.offset = 128'000, .size = 2}).empty());
    CHECK(Metadata::EditorControlMetadataFrame{}.Text({.offset = 0, .size = 0}).empty());
}

TEST_CASE("Settings rows name dropdowns and toggles without changing their identities", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    const auto layout = GENERATE(Ui::SettingRowLayout::Columns, Ui::SettingRowLayout::Stacked);
    const std::array items{"First", "Second"};
    const Ui::ComboItemSource source{.label = [&items](const int index) {
        return items[index];
    }};
    int selected = 1;
    bool enabled = true;
    const auto draw = [&](const bool resolved) {
        RenderMetadataFrame([&] {
            std::string choice{"Dil##seçimi"}, model{"Yazı tipi###adı"}, toggle{"Izgara##görünümü"};
            Ui::SettingRow(choice.c_str(), "Details", gui.fonts, [&] {
                if (resolved)
                    static_cast<void>(Ui::ComboControl(choice.c_str(), "##choice", &selected, items.data(), 2, gui.fonts));
                else
                    static_cast<void>(Ui::ComboControl("##choice", &selected, items.data(), 2, gui.fonts));
            }, "language-row", layout);
            Ui::SettingRow(model.c_str(), "", gui.fonts, [&] {
                if (resolved)
                    static_cast<void>(Ui::ComboControl(model.c_str(), "Font##id", &selected, 2, source, gui.fonts));
                else
                    static_cast<void>(Ui::ComboControl("Font##id", &selected, 2, source, gui.fonts));
            }, "font-row", layout);
            Ui::SettingRow(toggle.c_str(), nullptr, gui.fonts, [&] {
                if (resolved)
                    static_cast<void>(Ui::ToggleControl(toggle.c_str(), "Grid###id", &enabled, gui.fonts, false));
                else
                    static_cast<void>(Ui::ToggleControl("Grid###id", &enabled, gui.fonts, false));
            }, "grid-row", layout);
        });
    };
    draw(false);
    const auto raw = capture.Frame();
    REQUIRE(raw.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(raw.controls.size() == 3);
    CHECK(raw.missingNames == 1);
    CHECK(raw.Text(raw.controls[1].name) == "Font");
    CHECK(raw.Text(raw.controls[2].name) == "Grid");
    const auto ids = std::array{raw.controls[0].item, raw.controls[1].item, raw.controls[2].item};
    draw(true);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == ids.size());
    CHECK(frame.missingNames == 0);
    for (std::size_t i = 0; i < ids.size(); ++i)
        CHECK(frame.controls[i].item == ids[i]);
    CHECK(frame.Text(frame.controls[0].name) == "Dil##seçimi");
    CHECK(frame.Text(frame.controls[1].name) == "Yazı tipi###adı");
    CHECK(frame.Text(frame.controls[2].name) == "Izgara##görünümü");
    CHECK(frame.controls[0].role == UiAccessibilityRole::List);
    CHECK(frame.controls[1].value.integer == selected);
    CHECK(frame.controls[2].role == UiAccessibilityRole::Toggle);
    CHECK(frame.controls[2].state.Has(UiAccessibilityStateFlag::Checked));
    CHECK(frame.controls[2].value.boolean == enabled);
}

TEST_CASE("Settings text fields copy visible names while keeping hidden identities and private values",
          "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    const auto layout = GENERATE(Ui::SettingRowLayout::Columns, Ui::SettingRowLayout::Stacked);
    std::string path{"private/theme.json"};
    char scene[64]{"private/main.scene"};
    const auto draw = [&](const bool resolved) {
        RenderMetadataFrame([&] {
            const std::string themeLabel{"Özel##tema"}, sceneLabel{"Sahne###adı"};
            Ui::SettingRow(themeLabel.c_str(), "", gui.fonts, [&] {
                const Ui::InputTextOptions options{.error = true, .hint = "placeholder"};
                if (resolved)
                    static_cast<void>(Ui::InputTextControl(themeLabel.c_str(), "##custom-theme", path, 128, gui.fonts, options));
                else
                    static_cast<void>(Ui::InputTextControl("##custom-theme", path, 128, gui.fonts, options));
            }, "theme-row", layout);
            Ui::SettingRow(sceneLabel.c_str(), "", gui.fonts, [&] {
                if (resolved)
                    static_cast<void>(Ui::InputTextControl(sceneLabel.c_str(), "##default-scene", scene, sizeof(scene), gui.fonts));
                else
                    static_cast<void>(Ui::InputTextControl("##default-scene", scene, sizeof(scene), gui.fonts));
            }, "scene-row", layout);
        });
    };
    draw(false);
    const auto raw = capture.Frame();
    REQUIRE(raw.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(raw.controls.size() == 2);
    CHECK(raw.missingNames == 2);
    const std::array ids{raw.controls[0].item, raw.controls[1].item};
    draw(true);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == ids.size());
    CHECK(frame.missingNames == 0);
    CHECK(frame.Text(frame.controls[0].name) == "Özel##tema");
    CHECK(frame.Text(frame.controls[1].name) == "Sahne###adı");
    CHECK(frame.controls[0].state.Has(UiAccessibilityStateFlag::Invalid));
    CHECK_FALSE(frame.controls[1].state.Has(UiAccessibilityStateFlag::Invalid));
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const auto &field = frame.controls[i];
        CHECK(field.item == ids[i]);
        CHECK(field.role == UiAccessibilityRole::TextField);
        CHECK(field.state.Has(UiAccessibilityStateFlag::Editable));
        CHECK(field.valueRedacted);
        CHECK(field.value.kind == UiAccessibilityValueKind::None);
    }
    const std::string_view text{frame.text.data(), frame.text.size()};
    CHECK(text.find("private/") == std::string_view::npos);
    CHECK(text.find("placeholder") == std::string_view::npos);
}

TEST_CASE("Shared controls require meaningful accessible names after framework suffix removal",
          "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    RenderMetadataFrame([] {
        static_cast<void>(Ui::Button({.label = "  ##first"}));
        static_cast<void>(Ui::Button({.label = "\u00A0\u3000###second"}));
        static_cast<void>(Ui::IconButton({.id = "blank", .tooltip = "\u2068\u200B\u2069"}));
        static_cast<void>(Ui::Button({.label = "\u2068Aç\u2069##valid"}));
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 4);
    CHECK(frame.missingNames == 3);
    for (std::size_t index = 0; index < 3; ++index)
        CHECK(frame.Text(frame.controls[index].name).empty());
    CHECK(frame.Text(frame.controls[3].name) == "\u2068Aç\u2069");
}

TEST_CASE("Invisible fillers and variation selectors do not name a shared editor control", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    RenderMetadataFrame([] {
        static_cast<void>(Ui::Button({.label = "\u115F\u1160##hangul"}));
        static_cast<void>(Ui::Button({.label = "\u3164\uFFA0##fillers"}));
        static_cast<void>(Ui::Button({.label = "\u034F\u180B\u180E##selectors"}));
        static_cast<void>(Ui::Button({.label = "\u034F열기##visible"}));
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 4);
    CHECK(frame.missingNames == 3);
    CHECK(frame.Text(frame.controls.back().name) == "\u034F열기");
}

TEST_CASE("Invalid control metadata text rejects the frame without inspecting redacted fields",
          "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    const bool malformedLabel = GENERATE(false, true);
    RenderMetadataFrame([&] {
        static_cast<void>(Ui::Button({.label = "First"}));
        static_cast<void>(ImGui::Button("Second"));
        Metadata::ObserveEditorControl(UiAccessibilityRole::TextField, malformedLabel ? "A\xFF" : "Valid", {},
                                       {.kind = UiAccessibilityValueKind::Text, .text = {"\xFF", UiAccessibilityTextSource::UserContent}},
                                       malformedLabel);
    });
    CHECK(capture.Frame().status == Metadata::EditorControlMetadataStatus::InvalidInput);
    CHECK(capture.Frame().controls.empty());
    CHECK(capture.Frame().text.empty());
}

TEST_CASE("Metadata redaction and focus observation cannot be overridden by caller supplied facts and allocate no storage",
          "[unit][editor][gui][accessibility][metadata][allocation]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    Horo::Tests::AllocationProbe::Measurement allocation;
    bool focused = false;
    RenderMetadataFrame([&] {
        static_cast<void>(ImGui::Button("Actual control"));
        focused = ImGui::IsItemFocused();
        Horo::Tests::AllocationProbe::ScopedMeasurement probe;
        Metadata::ObserveEditorControl(UiAccessibilityRole::Button, "Probe",
                                       UiAccessibilityState{UiAccessibilityStateFlag::Disabled | UiAccessibilityStateFlag::Focused},
                                       {.kind = UiAccessibilityValueKind::Text,
                                        .text = {"sensitive", UiAccessibilityTextSource::UserContent}},
                                       true);
        allocation = probe.Snapshot();
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 1);
    CHECK(allocation.requests == 0);
    CHECK(frame.controls[0].state.Has(UiAccessibilityStateFlag::Focused) == focused);
    CHECK_FALSE(frame.controls[0].state.Has(UiAccessibilityStateFlag::Disabled));
    CHECK(frame.controls[0].valueRedacted);
    CHECK(frame.controls[0].value.kind == UiAccessibilityValueKind::None);
    CHECK(std::string_view(frame.text.data(), frame.text.size()).find("sensitive") == std::string_view::npos);
}

TEST_CASE("Metadata contexts isolate foreign user data and rebind without reviving destroyed context observations",
          "[unit][editor][gui][accessibility][metadata][lifetime]") {
    using namespace Horo::Editor;
    Metadata::EditorControlMetadataCapture capture;
    ImGuiTestContext first{{800, 500}};
    REQUIRE(capture.Bind(first.context));
    RenderMetadataFrame([] {
        static_cast<void>(Ui::Button({.label = "First"}));
    });
    const auto sequence = capture.Frame().sequence;
    {
        ImGuiTestContext second{{800, 500}};
        second.io->UserData = reinterpret_cast<void *>(static_cast<std::uintptr_t>(1));
        RenderMetadataFrame([] {
            static_cast<void>(Ui::Button({.label = "Foreign"}));
        });
        CHECK(Metadata::CurrentEditorControlMetadata().status == Metadata::EditorControlMetadataStatus::NoFrame);
        REQUIRE(capture.Frame().controls.size() == 1);
        CHECK(capture.Frame().Text(capture.Frame().controls[0].name) == "First");
        REQUIRE(capture.Bind(second.context));
        RenderMetadataFrame([] {
            static_cast<void>(Ui::Button({.label = "Second"}));
        });
        REQUIRE(capture.Frame().controls.size() == 1);
        CHECK(capture.Frame().Text(capture.Frame().controls[0].name) == "Second");
    }
    CHECK(capture.Frame().status == Metadata::EditorControlMetadataStatus::Retired);
    CHECK(ImGui::GetCurrentContext() == first.context);
    REQUIRE(capture.Bind(first.context));
    RenderMetadataFrame([] {
        static_cast<void>(Ui::Button({.label = "Restored"}));
    });
    CHECK(capture.Frame().sequence > sequence);
    REQUIRE(capture.Frame().controls.size() == 1);
    CHECK(capture.Frame().Text(capture.Frame().controls[0].name) == "Restored");
}

TEST_CASE("Destroying a metadata capture revokes its hooks without replacing another owner or leaving callbacks",
          "[unit][editor][gui][accessibility][metadata][lifetime]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{800, 500}};
    {
        Metadata::EditorControlMetadataCapture capture, other;
        REQUIRE(capture.Bind(gui.context));
        CHECK_FALSE(other.Bind(gui.context));
        RenderMetadataFrame([] {
            static_cast<void>(Ui::Button({.label = "Owned"}));
        });
        REQUIRE(capture.Frame().controls.size() == 1);
    }
    RenderMetadataFrame([] {
        static_cast<void>(Ui::Button({.label = "After owner destruction"}));
    });
    CHECK(Metadata::CurrentEditorControlMetadata().status == Metadata::EditorControlMetadataStatus::NoFrame);
}

TEST_CASE("Metadata capacity refusal exposes no partial frame and recovers at the next real frame boundary",
          "[unit][editor][gui][accessibility][metadata][capacity]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    RenderMetadataFrame([] {
        for (std::size_t item = 0; item <= Metadata::EditorControlMetadataCapture::MaximumControls; ++item) {
            ImGui::PushID(static_cast<int>(item));
            static_cast<void>(Ui::Button({.label = "Entry"}));
            ImGui::PopID();
        }
    });
    CHECK(capture.Frame().status == Metadata::EditorControlMetadataStatus::CapacityExceeded);
    CHECK(capture.Frame().controls.empty());
    CHECK(capture.Frame().text.empty());
    const auto rejected = capture.Frame().sequence;
    RenderMetadataFrame([] {
        static_cast<void>(Ui::Button({.label = "Recovered"}));
    });
    CHECK(capture.Frame().status == Metadata::EditorControlMetadataStatus::Complete);
    CHECK(capture.Frame().sequence > rejected);
    REQUIRE(capture.Frame().controls.size() == 1);
}

TEST_CASE("Duplicate actual widget identities reject the complete metadata attempt rather than overwriting observations",
          "[unit][editor][gui][accessibility][metadata][identity]") {
    using namespace Horo::Editor;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    RenderMetadataFrame([] {
        static_cast<void>(Ui::Button({.label = "Duplicate"}));
        static_cast<void>(Ui::Button({.label = "Duplicate"}));
    });
    CHECK(capture.Frame().status == Metadata::EditorControlMetadataStatus::InvalidInput);
    CHECK(capture.Frame().controls.empty());
    CHECK(capture.Frame().text.empty());
}

TEST_CASE("Shared text links expose their rendered names and activate through actual keyboard navigation",
          "[unit][editor][gui][input][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    int activations = 0;
    bool focused = false;
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Keyboard link");
        activations += Ui::TextLink("##link", "Visible##literal", gui.fonts.sansCompact, Theme::TextPx::Label(), true);
        focused = ImGui::IsItemFocused();
        ImGui::End();
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    REQUIRE(focused);
    REQUIRE(GImGui->NavCursorVisible);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 1);
    CHECK(frame.Text(frame.controls[0].name) == "Visible##literal");
    CHECK(frame.controls[0].role == UiAccessibilityRole::Link);
    CHECK(frame.controls[0].state.Has(UiAccessibilityStateFlag::Selected));
    CHECK(frame.controls[0].state.Has(UiAccessibilityStateFlag::Focused));
    CHECK(frame.controls[0].state.Has(UiAccessibilityStateFlag::Focusable));
    CHECK(activations == 0);
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    CHECK(activations == 1);
}

TEST_CASE("Shared toggles publish their checked value on keyboard and pointer activation",
          "[unit][editor][gui][input][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    bool enabled = false;
    bool disabled = false;
    int activations = 0;
    ImVec2 position;
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Keyboard toggle");
        ImGui::BeginDisabled(disabled);
        position = ImGui::GetCursorScreenPos();
        activations += Ui::ToggleControl("Grid###grid", &enabled, gui.fonts, true);
        ImGui::EndDisabled();
        ImGui::Button("Neighbor");
        ImGui::End();
    };
    const auto check = [&](const bool expected, const int count) {
        const auto frame = capture.Frame();
        REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
        REQUIRE(frame.controls.size() == 1);
        const auto &toggle = frame.controls.front();
        CHECK(toggle.role == UiAccessibilityRole::Toggle);
        CHECK(toggle.state.Has(UiAccessibilityStateFlag::Checked) == expected);
        CHECK(toggle.value.kind == UiAccessibilityValueKind::Boolean);
        CHECK(toggle.value.boolean == expected);
        CHECK(enabled == expected);
        CHECK(activations == count);
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    check(false, 0);
    CHECK(capture.Frame().controls.front().state.Has(UiAccessibilityStateFlag::Focusable));
    CHECK(capture.Frame().controls.front().state.Has(UiAccessibilityStateFlag::Focused));
    gui.io->AddKeyEvent(ImGuiKey_Space, true);
    RenderImGuiFrame(draw);
    check(true, 1);
    gui.io->AddKeyEvent(ImGuiKey_Space, false);
    RenderImGuiFrame(draw);
    check(true, 1);
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    check(false, 2);
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    CHECK_FALSE(capture.Frame().controls.front().state.Has(UiAccessibilityStateFlag::Focused));

    const ImVec2 target{position.x + 8, position.y + 8};
    gui.io->AddMousePosEvent(target.x, target.y);
    RenderImGuiFrame(draw);
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RenderImGuiFrame(draw);
    check(true, 3);
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, false);
    RenderImGuiFrame(draw);
    check(true, 3);
    disabled = true;
    ClickImGuiItem(*gui.io, target, draw);
    check(true, 3);
}

TEST_CASE("Integer sliders expose the focused localized name and the current keyboard value",
          "[unit][editor][gui][input][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    int value = 75;
    const auto draw = [&] {
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Keyboard slider");
        const std::string label = "Ölçek##literal";
        Ui::SliderIntControl(label.c_str(), "##scale", &value, 75, 135, Ui::SliderValueFormat::Percent, gui.fonts, 25);
        ImGui::SameLine();
        ImGui::Button("Neighbor");
        ImGui::End();
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    const auto check = [&](const int expected) {
        const auto frame = capture.Frame();
        REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
        REQUIRE(frame.controls.size() == 1);
        const auto &slider = frame.controls.front();
        CHECK(frame.Text(slider.name) == "Ölçek##literal");
        CHECK(slider.role == UiAccessibilityRole::Slider);
        CHECK(slider.state.Has(UiAccessibilityStateFlag::Focused));
        CHECK(slider.state.Has(UiAccessibilityStateFlag::Focusable));
        CHECK(slider.value.kind == UiAccessibilityValueKind::Integer);
        CHECK(slider.value.integer == expected);
        CHECK(value == expected);
    };
    check(75);
    PressImGuiKey(*gui.io, ImGuiKey_RightArrow, draw);
    check(100);
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    check(100);
    PressImGuiKey(*gui.io, ImGuiKey_RightArrow, draw);
    PressImGuiKey(*gui.io, ImGuiKey_RightArrow, draw);
    check(135);
    PressImGuiKey(*gui.io, ImGuiKey_LeftArrow, draw);
    check(125);
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    CHECK_FALSE(capture.Frame().controls.front().state.Has(UiAccessibilityStateFlag::Focused));
}

TEST_CASE("Integer sliders bound pointer steps and respect disabled or malformed ranges",
          "[unit][editor][gui][input][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    int value = 7;
    int minimum = std::numeric_limits<int>::min();
    int maximum = std::numeric_limits<int>::max();
    int step = 1;
    bool disabled = false;
    SECTION("Full signed domain") {}
    SECTION("Inherited disablement") {
        disabled = true;
    }
    SECTION("Invalid increments") {
        step = GENERATE(0, -1);
    }
    SECTION("Empty or inverted bounds") {
        minimum = 7;
        maximum = GENERATE(7, 5);
    }
    const auto draw = [&] {
        ImGui::SetNextWindowPos({0, 0}, ImGuiCond_Always);
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Pointer slider");
        ImGui::BeginDisabled(disabled);
        Ui::SliderIntControl("Offset###id", &value, minimum, maximum, Ui::SliderValueFormat::Integer, gui.fonts, step);
        ImGui::EndDisabled();
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    auto frame = capture.Frame();
    REQUIRE(frame.controls.size() == 1);
    const auto &slider = frame.controls.front();
    const bool enabled = !disabled && step > 0 && minimum < maximum;
    CHECK(frame.Text(slider.name) == "Offset");
    CHECK(slider.state.Has(UiAccessibilityStateFlag::Disabled) == !enabled);
    CHECK(slider.state.Has(UiAccessibilityStateFlag::Focusable) == enabled);
    const auto bounds = slider.bounds;
    ClickImGuiItem(*gui.io, {bounds[0], (bounds[1] + bounds[3]) * 0.5F}, draw);
    CHECK(value == (enabled ? minimum : 7));
    if (enabled) {
        PressImGuiKey(*gui.io, ImGuiKey_LeftArrow, draw);
        CHECK(value == minimum);
        value = maximum;
        PressImGuiKey(*gui.io, ImGuiKey_RightArrow, draw);
        CHECK(value == maximum);
        PressImGuiKey(*gui.io, ImGuiKey_LeftArrow, draw);
        CHECK(value == maximum - 1);
    }
    REQUIRE(capture.Frame().controls.size() == 1);
    CHECK(capture.Frame().controls.front().value.integer == value);
}

TEST_CASE("Inspector property metadata uses visible names and typed values", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    const std::array entries{"Automatic", "Manual"};
    int selection = 1;
    float strength = 0.5F;
    RenderMetadataFrame([&] {
        static_cast<void>(Ui::DrawComboPropRow("Mode##label", "##mode", selection, entries, gui.fonts));
        static_cast<void>(Ui::DrawFloatPropRow("Strength", "##strength", strength, gui.fonts, {.error = true}));
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 2);
    const auto &mode = frame.controls[0];
    CHECK(frame.Text(mode.name) == "Mode##label");
    CHECK(mode.role == UiAccessibilityRole::List);
    CHECK(mode.value.kind == UiAccessibilityValueKind::Integer);
    CHECK(mode.value.integer == 1);
    const auto &field = frame.controls[1];
    CHECK(frame.Text(field.name) == "Strength");
    CHECK(field.role == UiAccessibilityRole::TextField);
    CHECK(field.state.Has(UiAccessibilityStateFlag::Editable));
    CHECK(field.state.Has(UiAccessibilityStateFlag::Invalid));
    CHECK(field.value.kind == UiAccessibilityValueKind::Number);
    CHECK(field.value.number == 0.5);
}

TEST_CASE("Vector inspector metadata distinguishes axes and omits mixed numbers", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    std::array values{1.25F, 2.0F, -3.0F};
    RenderMetadataFrame([&] {
        static_cast<void>(Ui::DrawFloat3PropRow("Position##literal", "##position", values, gui.fonts, 0.1F, {false, true, false}));
        static_cast<void>(Ui::DrawFloat3PropRow("", "##rotation", values, gui.fonts));
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 6);
    const auto fields = frame.controls;
    CHECK(frame.Text(fields[0].name) == "Position##literal X");
    CHECK(frame.Text(fields[1].name) == "Position##literal Y");
    CHECK(frame.Text(fields[2].name) == "Position##literal Z");
    CHECK(fields[0].value.kind == UiAccessibilityValueKind::Number);
    CHECK(fields[0].value.number == 1.25);
    CHECK(fields[1].value.kind == UiAccessibilityValueKind::None);
    CHECK(fields[2].value.number == -3.0);
    CHECK(frame.Text(fields[3].name) == "X");
    CHECK(frame.Text(fields[4].name) == "Y");
    CHECK(fields[4].value.number == 2.0);
    CHECK(frame.Text(fields[5].name) == "Z");
    for (const auto &field : fields) {
        CHECK(field.role == UiAccessibilityRole::TextField);
        CHECK(field.state.Has(UiAccessibilityStateFlag::Editable));
    }

    const std::string fullLabel(Metadata::EditorControlMetadataCapture::MaximumFieldBytes, 'x');
    RenderMetadataFrame([&] {
        static_cast<void>(Ui::DrawFloat3PropRow(fullLabel.c_str(), "##oversized", values, gui.fonts));
    });
    CHECK(capture.Frame().status == Metadata::EditorControlMetadataStatus::CapacityExceeded);
    CHECK(capture.Frame().controls.empty());
}

TEST_CASE("Integer property metadata preserves exact signed and unsigned boundaries", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    auto density = std::numeric_limits<std::int32_t>::min();
    std::uint64_t limit = std::numeric_limits<std::int64_t>::max();
    auto maximum = std::numeric_limits<std::uint64_t>::max();
    RenderMetadataFrame([&] {
        static_cast<void>(Ui::DrawIntegerPropRow("Density##literal", "##density", density, gui.fonts));
        static_cast<void>(Ui::DrawUnsignedPropRow("Limit", "##limit", limit, gui.fonts));
        ImGui::BeginDisabled();
        static_cast<void>(Ui::DrawUnsignedPropRow("Maximum", "##maximum", maximum, gui.fonts, true));
        ImGui::EndDisabled();
    });
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 3);
    const auto &field = frame.controls[0];
    CHECK(frame.Text(field.name) == "Density##literal");
    CHECK(field.role == UiAccessibilityRole::TextField);
    CHECK(field.state.Has(UiAccessibilityStateFlag::Editable));
    CHECK_FALSE(field.state.Has(UiAccessibilityStateFlag::Invalid));
    CHECK(field.value.kind == UiAccessibilityValueKind::Integer);
    CHECK(field.value.integer == density);
    CHECK(frame.controls[1].value.kind == UiAccessibilityValueKind::Integer);
    CHECK(frame.controls[1].value.integer == std::numeric_limits<std::int64_t>::max());
    const auto &wide = frame.controls[2];
    CHECK(frame.Text(wide.name) == "Maximum");
    CHECK(wide.state.Has(UiAccessibilityStateFlag::Disabled));
    CHECK(wide.state.Has(UiAccessibilityStateFlag::Invalid));
    CHECK(wide.value.kind == UiAccessibilityValueKind::Text);
    CHECK(wide.value.text.source == UiAccessibilityTextSource::UserContent);
    CHECK(frame.Text(wide.value.text) == "18446744073709551615");

    maximum = 42;
    RenderMetadataFrame([&] {
        static_cast<void>(Ui::DrawUnsignedPropRow("Maximum", "##maximum", maximum, gui.fonts));
    });
    const auto updated = capture.Frame();
    REQUIRE(updated.controls.size() == 1);
    CHECK(updated.controls.front().value.kind == UiAccessibilityValueKind::Integer);
    CHECK(updated.controls.front().value.integer == 42);
    CHECK_FALSE(updated.controls.front().state.Has(UiAccessibilityStateFlag::Invalid));
}

TEST_CASE("Disabled shared links and selected theme chips retain actual metadata without enabling activation",
          "[unit][editor][gui][input][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    bool activated = false;
    ImVec2 center;
    const auto draw = [&] {
        ImGui::Begin("Disabled link");
        ImGui::BeginDisabled();
        activated = Ui::TextLink("##disabled-link", "Disabled link", gui.fonts.sansCompact, Theme::TextPx::Label()) || activated;
        const auto minimum = ImGui::GetItemRectMin(), maximum = ImGui::GetItemRectMax();
        center = {(minimum.x + maximum.x) * 0.5F, (minimum.y + maximum.y) * 0.5F};
        ImGui::EndDisabled();
        static_cast<void>(Ui::ThemeChip("Selected###stable-theme", {1, 0, 0, 1}, true, gui.fonts));
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    ClickImGuiItem(*gui.io, center, draw);
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    CHECK_FALSE(activated);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 2);
    CHECK(frame.controls[0].state.Has(UiAccessibilityStateFlag::Disabled));
    CHECK_FALSE(frame.controls[0].state.Has(UiAccessibilityStateFlag::Focusable));
    CHECK(frame.Text(frame.controls[1].name) == "Selected");
    CHECK(frame.controls[1].role == UiAccessibilityRole::Button);
    CHECK(frame.controls[1].state.Has(UiAccessibilityStateFlag::Selected));
}

TEST_CASE("Color swatches open by keyboard with localized names and redacted drafts", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    std::string draft{"#DA11A5"};
    bool opened = false;
    bool changed = false;
    const auto draw = [&] {
        ImGui::SetNextWindowSize({540, 420});
        ImGui::Begin("Color test");
        changed |= Ui::ColorHexControl("Renk##1", "##hidden-color", draft, 16, gui.fonts);
        ImGui::PushID("##hidden-color");
        opened = ImGui::IsPopupOpen("picker");
        ImGui::PopID();
        ImGui::End();
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    const auto observed = capture.Frame();
    REQUIRE(observed.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(observed.controls.size() == 2);
    const auto &button = observed.controls.front();
    const auto &field = observed.controls.back();
    CHECK(button.item != field.item);
    CHECK(button.role == UiAccessibilityRole::Button);
    CHECK(button.state.Has(UiAccessibilityStateFlag::Focusable));
    CHECK(observed.Text(button.name) == "Renk##1");
    CHECK(field.role == UiAccessibilityRole::TextField);
    CHECK(observed.Text(field.name) == "Renk##1");
    CHECK(field.valueRedacted);
    CHECK(field.value.kind == UiAccessibilityValueKind::None);
    CHECK_FALSE(opened);
    const auto swatch = button.item;
    for (int attempt = 0; attempt < 3; ++attempt) {
        PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
        if (gui.context->NavId == swatch)
            break;
    }
    REQUIRE(gui.context->NavId == swatch);
    PressImGuiKey(*gui.io, ImGuiKey_Enter, draw);
    CHECK(opened);
    CHECK_FALSE(changed);
    CHECK(draft == "#DA11A5");
}

TEST_CASE("Integer controls expose the editable field and real step buttons", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    int value = -8;
    const bool steps = GENERATE(true, false);
    std::array<ImGuiID, 3> ids{};
    const auto draw = [&] {
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Integer controls");
        ids[0] = ImGui::GetID("##clients");
        ImGui::PushID("##clients");
        ids[1] = ImGui::GetID("-");
        ids[2] = ImGui::GetID("+");
        ImGui::PopID();
        Ui::InputIntControl("##clients", &value, gui.fonts, steps);
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == (steps ? 3 : 1));
    CHECK(frame.missingNames == 1);
    const auto &field = frame.controls.front();
    CHECK(field.item == ids[0]);
    CHECK(field.role == UiAccessibilityRole::TextField);
    CHECK(field.state.Has(UiAccessibilityStateFlag::Editable));
    CHECK(field.value.kind == UiAccessibilityValueKind::Integer);
    CHECK(field.value.integer == value);
    if (steps) {
        for (std::size_t i = 1; i < ids.size(); ++i) {
            CHECK(frame.controls[i].item == ids[i]);
            CHECK(frame.controls[i].role == UiAccessibilityRole::Button);
            CHECK(frame.Text(frame.controls[i].name) == (i == 1 ? "-" : "+"));
            CHECK(frame.controls[i - 1].bounds[2] <= frame.controls[i].bounds[0]);
        }
        const auto bounds = frame.controls.back().bounds;
        ClickImGuiItem(*gui.io, {(bounds[0] + bounds[2]) / 2, (bounds[1] + bounds[3]) / 2}, draw);
        CHECK(value == -7);
        REQUIRE(capture.Frame().controls.size() == 3);
        CHECK(capture.Frame().controls.front().value.integer == value);
    }
    RenderMetadataFrame([&] {
        const std::string label{"İstemci##sayısı"};
        Ui::SettingRow(label.c_str(), "", gui.fonts, [&] {
            ImGui::BeginDisabled();
            Ui::InputIntControl(label.c_str(), "##clients", &value, gui.fonts, steps);
            ImGui::EndDisabled();
        });
    });
    const auto resolved = capture.Frame();
    REQUIRE(resolved.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(resolved.controls.size() == (steps ? 3 : 1));
    CHECK(resolved.missingNames == 0);
    CHECK(resolved.Text(resolved.controls.front().name) == "İstemci##sayısı");
    for (const auto &control : resolved.controls)
        CHECK(control.state.Has(UiAccessibilityStateFlag::Disabled));
}

TEST_CASE("Float settings capture exact model values and both native step sizes", "[unit][editor][gui][accessibility][metadata]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    gui.io->ConfigMacOSXBehaviors = GENERATE(false, true);
    float value = 3.125F;
    const auto draw = [&] {
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Float controls");
        Ui::InputFloatControl("Distance##field", &value, gui.fonts);
        ImGui::End();
    };
    RenderImGuiFrame(draw);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == 3);
    const auto &field = frame.controls.front();
    CHECK(frame.Text(field.name) == "Distance");
    CHECK(field.role == UiAccessibilityRole::TextField);
    CHECK(field.state.Has(UiAccessibilityStateFlag::Editable));
    CHECK(field.value.kind == UiAccessibilityValueKind::Number);
    CHECK(field.value.number == value);
    const auto click = [&](const std::size_t index, const float expected) {
        const auto button = capture.Frame().controls[index];
        CHECK(button.role == UiAccessibilityRole::Button);
        const auto &bounds = button.bounds;
        ClickImGuiItem(*gui.io, {(bounds[0] + bounds[2]) / 2, (bounds[1] + bounds[3]) / 2}, draw);
        CHECK(value == expected);
        REQUIRE(capture.Frame().controls.size() == 3);
        CHECK(capture.Frame().controls.front().value.number == value);
    };
    click(2, value + 0.1F);
    gui.io->AddKeyEvent(gui.io->ConfigMacOSXBehaviors ? ImGuiMod_Super : ImGuiMod_Ctrl, true);
    click(1, value - 1.0F);

    value = std::numeric_limits<float>::quiet_NaN();
    RenderMetadataFrame([&] {
        const std::string label{"Eşik##ms"};
        Ui::SettingRow(label.c_str(), "", gui.fonts, [&] {
            Ui::InputFloatControl(label.c_str(), "##stutter", &value, gui.fonts);
        });
    });
    const auto resolved = capture.Frame();
    REQUIRE(resolved.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(resolved.controls.size() == 3);
    CHECK(resolved.Text(resolved.controls.front().name) == "Eşik##ms");
    CHECK(resolved.controls.front().value.kind == UiAccessibilityValueKind::None);
}

TEST_CASE("Completed control metadata reports only the final focus after a pointer transfer",
          "[unit][editor][gui][accessibility][metadata][focus]") {
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    gui.io->ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    const bool observedTarget = GENERATE(true, false);
    ImVec2 target{};
    const auto draw = [&] {
        ImGui::SetNextWindowSize({600, 450}, ImGuiCond_Always);
        ImGui::Begin("Focus transfer");
        static_cast<void>(Ui::Button({.label = "First"}));
        if (observedTarget)
            static_cast<void>(Ui::Button({.label = "Next"}));
        else
            static_cast<void>(ImGui::Button("Next"));
        target = GImGui->LastItemData.Rect.GetCenter();
        ImGui::End();
    };
    for (int frame = 0; frame < 3; ++frame)
        RenderImGuiFrame(draw);
    PressImGuiKey(*gui.io, ImGuiKey_Tab, draw);
    REQUIRE(capture.Frame().controls.size() == (observedTarget ? 2 : 1));
    REQUIRE(capture.Frame().controls.front().state.Has(UiAccessibilityStateFlag::Focused));

    gui.io->AddMousePosEvent(target.x, target.y);
    RenderImGuiFrame(draw);
    gui.io->AddMouseButtonEvent(ImGuiMouseButton_Left, true);
    RenderImGuiFrame(draw);
    const auto frame = capture.Frame();
    REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
    REQUIRE(frame.controls.size() == (observedTarget ? 2 : 1));
    REQUIRE(gui.context->NavId != frame.controls.front().item);
    CHECK_FALSE(frame.controls.front().state.Has(UiAccessibilityStateFlag::Focused));
    if (observedTarget) {
        REQUIRE(gui.context->NavId == frame.controls.back().item);
        CHECK(frame.controls.back().state.Has(UiAccessibilityStateFlag::Focused));
    }
}

TEST_CASE("Focused value changes compare the active scalar or copied text across consecutive captures",
          "[unit][editor][gui][accessibility][metadata][focus]") {
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    const auto kind = GENERATE(UiAccessibilityValueKind::Boolean, UiAccessibilityValueKind::Integer, UiAccessibilityValueKind::Number,
                               UiAccessibilityValueKind::Text);
    const auto draw = [&](const char *prefix, const bool changed, const int inactive) {
        RenderMetadataFrame([&] {
            static_cast<void>(ImGui::Button("Before"));
            Metadata::ObserveEditorControl(UiAccessibilityRole::Button, prefix);
            static_cast<void>(ImGui::Button("Field"));
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            const std::string text = changed ? "blue" : "grey";
            Metadata::ObserveEditorControl(UiAccessibilityRole::TextField, "Field", {},
                                           {.kind = kind,
                                            .boolean = kind == UiAccessibilityValueKind::Boolean ? changed : inactive != 0,
                                            .integer = kind == UiAccessibilityValueKind::Integer ? INT64_MAX - changed : inactive,
                                            .number = kind == UiAccessibilityValueKind::Number ? 0.125 + changed : inactive * 1.0,
                                            .text = {text, UiAccessibilityTextSource::UserContent}});
        });
        const auto frame = capture.Frame();
        REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::Complete);
        REQUIRE(frame.controls.size() == 2);
        REQUIRE(frame.controls.back().state.Has(UiAccessibilityStateFlag::Focused));
        return frame.focusedValueChanged;
    };
    CHECK_FALSE(draw("Short", false, 0));
    CHECK_FALSE(draw("A longer label moves the text offset", false, 1));
    CHECK(draw("A longer label moves the text offset", true, 1));
    CHECK_FALSE(draw("Short", true, 0));
    CHECK(draw("Short", false, 0));
}

TEST_CASE("Focused value changes do not cross privacy, visibility, identity or capture boundaries",
          "[unit][editor][gui][accessibility][metadata][focus]") {
    using namespace Horo::Runtime::Ui;
    ImGuiTestContext gui{{800, 500}};
    Metadata::EditorControlMetadataCapture capture;
    REQUIRE(capture.Bind(gui.context));
    int value{};
    bool hidden{}, redacted{}, duplicate{};
    const char *id = "Field";
    auto role = UiAccessibilityRole::TextField;
    const auto draw = [&] {
        RenderMetadataFrame([&] {
            if (hidden)
                ImGui::PushClipRect({0, 0}, {1, 1}, true);
            static_cast<void>(ImGui::Button(id));
            ImGui::SetFocusID(ImGui::GetItemID(), ImGui::GetCurrentWindow());
            Metadata::ObserveEditorControl(role, "Field", {}, {.kind = UiAccessibilityValueKind::Integer, .integer = ++value}, redacted);
            if (duplicate)
                Metadata::ObserveEditorControl(role, "Field");
            if (hidden)
                ImGui::PopClipRect();
        });
        const auto frame = capture.Frame();
        if (duplicate)
            REQUIRE(frame.status == Metadata::EditorControlMetadataStatus::InvalidInput);
        else {
            REQUIRE(frame.controls.size() == 1);
            REQUIRE(frame.controls.front().clipped == hidden);
        }
        return frame.focusedValueChanged;
    };
    CHECK_FALSE(draw());
    CHECK(draw());
    redacted = true;
    CHECK_FALSE(draw());
    CHECK_FALSE(draw());
    redacted = false;
    CHECK_FALSE(draw());
    hidden = true;
    CHECK_FALSE(draw());
    hidden = false;
    CHECK_FALSE(draw());
    role = UiAccessibilityRole::Slider;
    CHECK_FALSE(draw());
    id = "Other";
    CHECK_FALSE(draw());
    CHECK(draw());
    duplicate = true;
    CHECK_FALSE(draw());
    duplicate = false;
    CHECK_FALSE(draw());
    CHECK(draw());
    capture.Unbind();
    REQUIRE(capture.Bind(gui.context));
    CHECK_FALSE(draw());
    CHECK(draw());
}
