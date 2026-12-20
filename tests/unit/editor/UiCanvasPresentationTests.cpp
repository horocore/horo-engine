#include "Horo/Runtime/Ui/UiStyleAsset.h"
#include "editor/screens/workspace/ui_canvas/UiCanvasDocumentView.h"
#include "support/UiCanvasRenderFixture.h"

#include <algorithm>
#include <array>
#include <catch2/generators/catch_generators.hpp>
#include <cstdint>
#include <imgui_internal.h>
#include <limits>
#include <string_view>

using namespace Horo::Editor;
using namespace Horo::Editor::Tests::UiCanvasRendering;
using namespace Horo::Runtime::Ui;

TEST_CASE("UI inspector layout capture and cancel preserve exact signed fixed-point values", "[editor][ui][inspector]") {
    UiLayoutStyle value;
    value.width = UiLength::Dip(std::numeric_limits<std::int32_t>::max());
    value.margin.left = std::numeric_limits<std::int32_t>::min();
    UiInspectorWidgets::Buffers buffers;
    UiInspectorWidgets::CaptureLayout(value, buffers);
    REQUIRE(buffers.IsValid());
    std::int32_t parsed{};
    REQUIRE(buffers.integers[0].Parse(parsed));
    CHECK(parsed == std::numeric_limits<std::int32_t>::max());
    REQUIRE(buffers.integers[6].Parse(parsed));
    CHECK(parsed == std::numeric_limits<std::int32_t>::min());
    buffers.integers[0].valid = false;
    CHECK_FALSE(buffers.IsValid());
    UiInspectorWidgets::CaptureLayout(value, buffers);
    CHECK(buffers.IsValid());
}

TEST_CASE("UI inspector style capture preserves unsigned flags and resets invalid text on source changes", "[editor][ui][inspector]") {
    UiInspectorWidgets::Buffers buffers;
    UiInspectorWidgets::CaptureStyle(UiStyleEnumValue{std::numeric_limits<std::uint32_t>::max()}, buffers);
    std::uint32_t flags{};
    REQUIRE(buffers.integers[0].Parse(flags));
    CHECK(flags == std::numeric_limits<std::uint32_t>::max());
    buffers.assetValid = false;
    CHECK_FALSE(buffers.IsValid());
    UiInspectorWidgets::CaptureStyle(UiStyleColor{}, buffers);
    CHECK(buffers.IsValid());
}

namespace {
    enum class RenderScenario {
        Normal,
        Narrow,
        Disabled,
        InvalidText,
        OversizedGrid
    };

    /** @brief Construct all actual literal categories with explicit, syntactically valid resource identities. */
    std::array<UiStyleValue, 8> LiteralSamples() {
        std::array<std::uint8_t, 16> bytes{};
        bytes.back() = 9;
        const auto asset = Horo::Assets::AssetId::FromBytes(bytes);
        return {UiStyleColor{},
                UiStyleDimension{64},
                UiStyleTypography{.family = asset},
                UiStyleImage{.asset = asset},
                UiStyleShape{},
                UiStyleScalar{0.5F},
                UiStyleEnumValue{42},
                UiStyleMotionReference{}};
    }

    /** @brief Stage fixed or deliberately invalid authored counts without changing the bounded backing arrays. */
    UiLayoutStyle GridLayout(const RenderScenario scenario) {
        UiLayoutStyle layout;
        layout.container.kind = UiLayoutContainerKind::Grid;
        const auto count = scenario == RenderScenario::OversizedGrid ? std::numeric_limits<std::uint16_t>::max() : MaximumUiGridTracks;
        layout.container.columnCount = count;
        layout.container.rowCount = count;
        return layout;
    }

    /** @brief Draw the full literal sample set within one owning ImGui frame. */
    void DrawSamples(const UiRenderHarness &harness, std::array<UiStyleValue, 8> &values, std::array<UiInspectorWidgets::Buffers, 8> &text,
                     const float width, const bool disabled) {
        for (std::size_t i = 0; i < values.size(); ++i) {
            ImGui::SetNextWindowSize({width, 850});
            ImGui::Begin("UiStyleInspectorRender", nullptr, ImGuiWindowFlags_NoSavedSettings);
            ImGui::PushID(static_cast<int>(i));
            ImGui::BeginDisabled(disabled);
            const auto previous = values[i];
            CHECK_FALSE(UiInspectorWidgets::Style(harness.context, values[i], text[i]));
            CHECK(values[i] == previous);
            ImGui::EndDisabled();
            ImGui::PopID();
            ImGui::End();
        }
    }

    /** @brief Exercise real shared controls without claiming GPU or native interaction coverage. */
    void DrawControls(const UiRenderHarness &harness, UiLayoutStyle &layout, UiInspectorWidgets::Buffers &layoutText,
                      std::array<UiStyleValue, 8> &values, std::array<UiInspectorWidgets::Buffers, 8> &styleText, const float width,
                      const bool disabled) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({width, 850});
        ImGui::Begin("UiLayoutInspectorRender", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::BeginDisabled(disabled);
        CHECK_FALSE(UiInspectorWidgets::Layout(harness.context, layout, layoutText));
        ImGui::EndDisabled();
        ImGui::End();
        DrawSamples(harness, values, styleText, width, disabled);
        ImGui::Render();
        REQUIRE(ImGui::GetDrawData() != nullptr);
        CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    }

    /** @brief Build the same immutable selection projection consumed by the real inspector surface. */
    UiCanvasWorkspaceDocument SelectedSource() {
        SerializedUiId bytes{};
        bytes.back() = 3;
        const auto element = UiElementId::Create(bytes).Value();
        const auto instance = DocumentInstanceId::Create(1).Value();
        UiCanvasWorkspaceDocument source;
        source.identity = {.key = {DocumentKind::UiCanvas, SourceDocumentId::Parse("Hud.uicanvas").Value()}, .instance = instance};
        source.state = {1, instance};
        source.selection = element;
        source.documentRevision = UiDocumentRevision::Create(1).Value();
        source.selectedElement = CreateUiElement(UiElementKind::Canvas, element, {}).Value();
        return source;
    }

    /** @brief Submit one real canvas frame, optionally queuing a document-scoped activation for the next frame. */
    UiCanvasWorkspaceAction DrawCanvas(UiCanvasDocumentView &view, const UiCanvasWorkspaceDocument &source, const char *item = nullptr) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({540, 800});
        ImGui::Begin("UiCanvasDocumentHost", nullptr, ImGuiWindowFlags_NoSavedSettings);
        UiCanvasWorkspaceAction action;
        REQUIRE(view.Draw(&source, action));
        if (item) {
            ImGui::PushID(static_cast<int>(source.identity.instance.Value()));
            ImGui::ActivateItemByID(ImGui::GetID(item));
            ImGui::PopID();
        }
        ImGui::End();
        ImGui::Render();
        return action;
    }

    /** @brief Click a physical pixel in an unpanned device preview without reproducing the logical transform under test. */
    UiCanvasWorkspaceAction ClickPreviewPixel(UiCanvasDocumentView &view, const UiCanvasWorkspaceDocument &source, const ImVec2 pixel,
                                              ImGuiMouseButton button = ImGuiMouseButton_Left) {
        for (int frame = 0; frame < 3; ++frame)
            REQUIRE(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
        ImGuiWindow *preview = nullptr;
        for (auto *window : GImGui->Windows)
            if (std::string_view{window->Name}.find("/canvas_preview_") != std::string_view::npos)
                preview = window;
        REQUIRE(preview);
        const auto device = source.preview.layout->viewport.pixelExtent;
        const float padding = Theme::GetActiveTokens().spacing.propertyRowGap * 2;
        const float fit = std::min((preview->WorkRect.GetWidth() - 2 * padding) / static_cast<float>(device.width),
                                   (preview->WorkRect.GetHeight() - 2 * padding) / static_cast<float>(device.height));
        const auto origin = preview->DC.CursorStartPos;
        auto &io = ImGui::GetIO();
        io.AddMousePosEvent(origin.x + padding + pixel.x * fit, origin.y + padding + pixel.y * fit);
        REQUIRE(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
        io.AddMouseButtonEvent(button, true);
        return DrawCanvas(view, source);
    }
}  // namespace

TEST_CASE("UI inspector shared layout and style controls render bounded localized and disabled frames", "[editor][ui][inspector][render]") {
    UiRenderHarness harness;
    const auto scenario = GENERATE(RenderScenario::Normal, RenderScenario::Narrow, RenderScenario::Disabled, RenderScenario::InvalidText,
                                   RenderScenario::OversizedGrid);
    const float width = scenario == RenderScenario::Narrow ? 180.0F : 360.0F;
    auto layout = GridLayout(scenario);
    UiInspectorWidgets::Buffers layoutText;
    UiInspectorWidgets::CaptureLayout(layout, layoutText);
    if (scenario == RenderScenario::InvalidText) {
        layoutText.integers[0].bytes.fill('9');
        layoutText.integers[0].valid = false;
    }
    const auto baseline = layout;
    auto values = LiteralSamples();
    std::array<UiInspectorWidgets::Buffers, 8> styleText;
    for (std::size_t i = 0; i < values.size(); ++i)
        UiInspectorWidgets::CaptureStyle(values[i], styleText[i]);
    for (int i = 0; i < 2; ++i) {
        DrawControls(harness, layout, layoutText, values, styleText, width, scenario == RenderScenario::Disabled);
        CHECK(layout == baseline);
        CHECK(layoutText.IsValid() == (scenario != RenderScenario::InvalidText));
    }
}

TEST_CASE("UI canvas inspector follows an exact diagnostic override only in the accepted resource generation",
          "[editor][ui][inspector][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    source.inspectorStyles = RuntimeStyleGeneration::Create(1).Value();
    source.inspectorResourcePublication = 1;
    SerializedUiId bytes{};
    bytes.back() = 9;
    const auto asset = RuntimeStyleAssetId::Create(bytes).Value();
    const auto token = UiStyleTokenId::Create(bytes).Value();
    const auto property = CoreUiStylePropertyId(UiCoreStyleProperty::Fill);
    source.selectedElement->presentation->inlineStyle = {{CoreUiStylePropertyId(UiCoreStyleProperty::Width),
                                                          UiStyleValueSource::Literal(UiStyleDimension{64}), false},
                                                         {property, UiStyleValueSource::Token({asset, token}), false}};
    source.preview.problemStyleProperty = property;
    UiCanvasInspectorPanel panel;
    panel.QueueProblemFocus(source, source.selection);
    bool expectedTokenField = true;
    SECTION("the accepted diagnostic selects the token override") {}
    SECTION("resource replacement abandons the stale focus") {
        ++source.inspectorResourcePublication;
        expectedTokenField = false;
    }
    DrawSource(panel, source, harness);
    CHECK(harness.localization.Saw("workspace.ui_inspector.token_asset") == expectedTokenField);
}

TEST_CASE("Canvas accessibility problem navigation focuses the inspector only for the accepted target",
          "[editor][ui][canvas][diagnostics][accessibility]") {
    UiRenderHarness harness;
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    auto source = SelectedSource();
    source.root = source.selection;
    const auto element = source.selection;
    auto &problem = source.preview.problem.emplace();
    problem.category = UiDiagnosticCategory::Accessibility;
    problem.code = Horo::DiagnosticCode{"runtime_ui.accessibility.name_missing"};
    problem.correlation[0] = {UiDiagnosticCorrelationKey::Element, element};
    problem.correlationCount = 1;
    UiCanvasDocumentView view{harness.context};
    const auto &inspect = harness.localization.Get("editor", "workspace.ui_canvas.preview.inspect_problem_element");
    REQUIRE(DrawCanvas(view, source, inspect.c_str()).kind == UiCanvasActionKind::None);
    const auto action = DrawCanvas(view, source);
    REQUIRE(action.kind == UiCanvasActionKind::Select);
    REQUIRE(action.element == element);
    bool focus = true;
    SECTION("same diagnostic and source") {}
    SECTION("replacement resource generation") {
        ++source.inspectorResourcePublication;
        focus = false;
    }
    SECTION("diagnostic cleared") {
        source.preview.problem.reset();
        focus = false;
    }
    CHECK(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
    CHECK(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
    auto *context = ImGui::GetCurrentContext();
    auto *inspector = context->NavWindow;
    if (!focus) {
        CHECK_FALSE((inspector && std::string_view{inspector->Name}.find("ui_inspector") != std::string_view::npos));
        return;
    }
    REQUIRE(inspector);
    REQUIRE(std::string_view{inspector->Name}.find("ui_inspector") != std::string_view::npos);
    const auto &bytes = element.Bytes();
    const auto seed = ImHashStr(reinterpret_cast<const char *>(bytes.data()), bytes.size(), inspector->IDStack.front());
    const auto &label = harness.localization.Get("editor", "workspace.ui_inspector.accessibility_enabled");
    CHECK(context->NavId == ImHashStr(label.c_str(), 0, seed));
    CHECK(context->NavIdIsAlive);
    CHECK(inspector->Scroll.y > 0);
}

TEST_CASE("Canvas inspector follows the cached focus order with the keyboard", "[editor][ui][inspector][focus]") {
    UiRenderHarness harness;
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    auto source = SelectedSource();
    SerializedUiId bytes{};
    bytes.back() = 9;
    const auto neighbor = UiElementId::Create(bytes).Value();
    auto &order = source.preview.layout.emplace().focusOrder;
    order = {source.selection, neighbor};
    source.preview.selectedLayout.emplace().element = source.selection;
    source.preview.selectedFocusPosition = 1;
    const char *key = "workspace.ui_inspector.focus_next";
    bool allowed = true;
    int tabs = 1;
    auto expected = neighbor;
    SECTION("review the next small target from the keyboard") {
        ++bytes.back();
        expected = UiElementId::Create(bytes).Value();
        order.push_back(expected);
        source.preview.layout->smallTargets = {{1, source.selection, {0, 0}}, {3, expected, {128, 128}}};
    }
    SECTION("review wraps to the first small target from the end") {
        ++bytes.back();
        order = {neighbor, UiElementId::Create(bytes).Value(), source.selection};
        source.preview.selectedFocusPosition = 3;
        source.preview.layout->smallTargets = {{1, neighbor, {128, 128}}};
    }
    SECTION("stale target evidence cannot select a different participant") {
        source.preview.layout->smallTargets = {{1, neighbor, {128, 128}}};
        key = "workspace.ui_inspector.focus_small_next";
        allowed = false;
    }
    SECTION("one small target cannot select itself") {
        source.preview.layout->smallTargets = {{1, source.selection, {0, 0}}};
        key = "workspace.ui_inspector.focus_small_next";
        allowed = false;
    }
    SECTION("forward from the first participant") {}
    SECTION("automatic directions select the cached target instead of the next participant") {
        using enum UiNavigationDirection;
        const auto direction = GENERATE(Up, Down, Left, Right);
        for (const auto edge : {Up, Down, Left, Right}) {
            ++bytes.back();
            const auto target = UiElementId::Create(bytes).Value();
            order.push_back(target);
            source.preview.selectedSpatialNeighbors.targets[static_cast<std::size_t>(edge)] = target;
            if (edge == direction) {
                expected = target;
                tabs = static_cast<int>(order.size()) - 1;
            }
        }
    }
    SECTION("keyboard skips missing directions and stale self-links") {
        ++bytes.back();
        expected = UiElementId::Create(bytes).Value();
        order.push_back(expected);
        auto &targets = source.preview.selectedSpatialNeighbors.targets;
        targets[static_cast<std::size_t>(UiNavigationDirection::Up)] = source.selection;
        targets[static_cast<std::size_t>(UiNavigationDirection::Left)] = expected;
        tabs = 2;
    }
    SECTION("backward from the last participant") {
        order = {neighbor, source.selection};
        source.preview.selectedFocusPosition = 2;
        key = "workspace.ui_inspector.focus_previous";
    }
    SECTION("start of the order does not wrap") {
        key = "workspace.ui_inspector.focus_previous";
        allowed = false;
    }
    SECTION("the only participant has no neighbor") {
        order.resize(1);
        allowed = false;
    }
    SECTION("a refreshed order no longer matches the selected position") {
        order = {neighbor, source.selection};
        allowed = false;
    }
    SECTION("a refreshed order is shorter than the cached position") {
        source.preview.selectedFocusPosition = 3;
        allowed = false;
    }
    UiCanvasInspectorPanel panel;
    const auto draw = [&](const bool activate = false) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({540, 800});
        ImGui::Begin("Focus order", nullptr, ImGuiWindowFlags_NoSavedSettings);
        UiCanvasWorkspaceAction output;
        panel.Draw(source, harness.context, output);
        if (activate) {
            const auto &id = source.selection.Bytes();
            const auto *start = reinterpret_cast<const char *>(id.data());
            ImGui::PushID(start, start + id.size());
            ImGui::ActivateItemByID(ImGui::GetID(harness.localization.Get("editor", key).c_str()));
            ImGui::PopID();
        }
        ImGui::End();
        ImGui::Render();
        return output;
    };
    REQUIRE(draw().kind == UiCanvasActionKind::None);
    REQUIRE(draw().kind == UiCanvasActionKind::None);
    if (allowed) {
        for (int step = 0; step < tabs; ++step) {
            io.AddKeyEvent(ImGuiKey_Tab, true);
            REQUIRE(draw().kind == UiCanvasActionKind::None);
            io.AddKeyEvent(ImGuiKey_Tab, false);
            REQUIRE(draw().kind == UiCanvasActionKind::None);
        }
        io.AddKeyEvent(ImGuiKey_Enter, true);
    } else {
        REQUIRE(draw(true).kind == UiCanvasActionKind::None);
    }
    const auto action = draw();
    CHECK(action.kind == (allowed ? UiCanvasActionKind::Select : UiCanvasActionKind::None));
    CHECK(action.element == (allowed ? expected : UiElementId{}));
    CHECK_FALSE(action.presentation);
    io.AddKeyEvent(ImGuiKey_Enter, false);
    CHECK(draw().kind == UiCanvasActionKind::None);
}

TEST_CASE("UI canvas inspector host surface captures and releases exact selected source frames", "[editor][ui][inspector][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    const auto element = source.selection;
    UiCanvasInspectorPanel panel;
    for (int i = 0; i < 4; ++i) {
        if (i == 1) {
            ++source.state.value;
            source.documentRevision = UiDocumentRevision::Create(2).Value();
        }
        if (i == 2) {
            source.selection = {};
            source.selectedElement.reset();
            ++source.selectionRevision;
        }
        if (i == 3) {
            source.selection = element;
            source.selectedElement = CreateUiElement(UiElementKind::Canvas, element, {}).Value();
            ++source.selectionRevision;
        }
        DrawSource(panel, source, harness);
    }
    panel.Clear();
}

TEST_CASE("Canonical authoring controls render localized typed fields without changing source records", "[editor][ui][inspector][render]") {
    UiRenderHarness harness;
    const auto kind = GENERATE(UiElementKind::Text, UiElementKind::Toggle, UiElementKind::Slider, UiElementKind::TextInput);
    const auto scenario = GENERATE(RenderScenario::Normal, RenderScenario::Narrow, RenderScenario::Disabled);
    const std::vector<UiLocalizedArgument> arguments{UiLocalizedArgument{"integer", std::int64_t{-9007199254740993LL}},
                                                     UiLocalizedArgument{"decimal", 0.12345678901234567},
                                                     UiLocalizedArgument{"boolean", true},
                                                     UiLocalizedArgument{"date", UiLocalizedDateTime{123}},
                                                     UiLocalizedArgument{"duration", UiLocalizedDuration{456}},
                                                     UiLocalizedArgument{"enum", UiLocalizedStableEnum{7, 8}},
                                                     UiLocalizedArgument{"text", std::string{"Ürün"}},
                                                     UiLocalizedArgument{"shortcut", UiLocalizedShortcut{0, 65}}};
    auto message = UiLocalizedText::Create(UiMessageKey::Create("game.ui", "test").Value(), arguments, "Fallback");
    REQUIRE(message.HasValue());
    UiElementPresentation value;
    if (kind == UiElementKind::Text)
        value.localizedText = message.Value();
    if (kind == UiElementKind::Toggle)
        value.state.initial = true;
    if (kind == UiElementKind::Slider)
        value.state.initial = UiControlScalarValues{-2, 2, 0.125, 0.375};
    if (kind == UiElementKind::TextInput)
        value.state.initial = std::string{"Initial ürün"};
    value.accessibility =
        UiElementAccessibility{.role = DefaultUiElementAccessibilityRole(kind), .name = message.Value(), .description = message.Value()};
    const auto baseline = value;
    UiInspectorAuthoringWidgets controls;
    controls.Capture(value);
    for (int frame = 0; frame < 2; ++frame) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({scenario == RenderScenario::Narrow ? 180.0F : 360.0F, 850});
        ImGui::Begin("UiCanonicalAuthoring", nullptr, ImGuiWindowFlags_NoSavedSettings);
        ImGui::BeginDisabled(scenario == RenderScenario::Disabled);
        CHECK_FALSE(controls.Draw(harness.context, kind, value));
        CHECK(controls.IsValid());
        CHECK(value == baseline);
        ImGui::EndDisabled();
        ImGui::End();
        ImGui::Render();
        REQUIRE(ImGui::GetDrawData() != nullptr);
        CHECK(ImGui::GetDrawData()->TotalVtxCount > 0);
    }
}

TEST_CASE("Canvas presentation publishes a save intent fenced to the visible document", "[editor][ui][canvas][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    source.root = source.selection;
    source.dirty = true;
    UiCanvasDocumentView view{harness.context};

    const auto &label = harness.localization.Get("editor", "workspace.documents.save");
    CHECK(DrawCanvas(view, source, label.c_str()).kind == UiCanvasActionKind::None);
    const auto saved = DrawCanvas(view, source);
    CHECK(saved.kind == UiCanvasActionKind::Save);
    CHECK(saved.document == source.identity.instance);
    CHECK(saved.state == source.state);

    UiCanvasWorkspaceAction inactive;
    CHECK_FALSE(view.Draw(nullptr, inactive));
    CHECK(inactive.kind == UiCanvasActionKind::None);
}

TEST_CASE("Canvas pointer selection includes the padded target outside its content", "[editor][ui][canvas][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    source.root = source.selection;
    auto &preview = source.preview.layout.emplace();
    preview.viewport.pixelExtent = {100, 100};
    preview.canvas.pixelExtent = preview.viewport.pixelExtent;
    preview.canvas.logicalExtent = {6400, 6400};
    preview.canvas.pixelsPerDip = {1, 1};
    SerializedUiId bytes{};
    bytes.back() = 4;
    const auto button = UiElementId::Create(bytes).Value();
    preview.boxes.push_back({.element = button, .bounds = {{3200, 3200}, {1280, 1280}}, .hitTest = {{640, 640}, {5120, 5120}}});
    UiCanvasDocumentView view{harness.context};
    const bool insidePadding = GENERATE(true, false);
    const auto pixel = insidePadding ? 30.0F : 5.0F;
    const auto action = ClickPreviewPixel(view, source, {pixel, pixel});
    if (insidePadding) {
        REQUIRE(action.kind == UiCanvasActionKind::Select);
        CHECK(action.element == button);
        CHECK(action.document == source.identity.instance);
    } else {
        CHECK(action.kind == UiCanvasActionKind::None);
    }
}

TEST_CASE("Canvas dragging and panning discard releases without a pointer position", "[editor][ui][canvas][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    source.preview.state.tool = UiCanvasLayoutTool::Move;
    auto &preview = source.preview.layout.emplace();
    preview.viewport.pixelExtent = {100, 100};
    preview.canvas.pixelExtent = preview.viewport.pixelExtent;
    preview.canvas.logicalExtent = {6400, 6400};
    preview.canvas.pixelsPerDip = {1, 1};
    const UiLogicalRect bounds{{0, 0}, {6400, 6400}};
    preview.boxes.push_back({.element = source.selection, .bounds = bounds, .hitTest = bounds});
    UiCanvasDocumentView view{harness.context};
    const auto button = GENERATE(ImGuiMouseButton_Left, ImGuiMouseButton_Middle);
    const bool lost = GENERATE(false, true);
    REQUIRE(ClickPreviewPixel(view, source, {30, 30}, button).kind == UiCanvasActionKind::None);
    auto &io = ImGui::GetIO();
    constexpr auto missing = -std::numeric_limits<float>::max();
    const auto start = io.MousePos;
    io.AddMousePosEvent(lost ? missing : start.x + 8, lost ? missing : start.y);
    REQUIRE(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
    io.AddMouseButtonEvent(button, false);
    const auto release = DrawCanvas(view, source);
    if (lost)
        CHECK(release.kind == UiCanvasActionKind::None);
    else if (button == ImGuiMouseButton_Left)
        CHECK(release.kind == UiCanvasActionKind::CommitLayout);
    else
        CHECK(release.kind == UiCanvasActionKind::UpdatePreview);
    CHECK(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
}

TEST_CASE("Canvas picking respects inset and rounded logical viewport edges", "[editor][ui][canvas][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    source.root = source.selection;
    auto &preview = source.preview.layout.emplace();
    SerializedUiId bytes{};
    bytes.back() = 4;
    const auto button = UiElementId::Create(bytes).Value();
    const bool roundDown = GENERATE(true, false);
    const UiCanvasDescriptor canvas{.id = UiCanvasId::Create(bytes).Value(),
                                    .rootElement = source.root,
                                    .referenceResolution = {1, 1},
                                    .presentation = {.safeArea = UiSafeAreaMode::Inset, .uiScale = {roundDown ? 8U : 7U, 1}}};
    source.preview.state.userScalePercent = 200;
    preview.viewport = {{100, 100}, {1, 1}, {20, 20, 20, 20}, {2, 1}};
    const auto resolved = ResolveUiScreenCanvasWithEvidence(canvas, preview.viewport);
    REQUIRE(resolved.HasValue());
    preview.canvas = resolved.Value();
    // Magnify fixed-point rounding: the 60-pixel safe extent rounds down to two logical units or up to three.
    const auto extent = roundDown ? 2 : 3;
    REQUIRE(preview.canvas.logicalExtent == UiCanvasLogicalExtent{extent, extent});
    preview.boxes.push_back({.element = button, .bounds = {{-1, -1}, {5, 5}}});
    const float pixel = GENERATE(10.0F, 40.0F, 75.0F, 83.0F, 90.0F);
    const bool horizontal = GENERATE(true, false);
    UiCanvasDocumentView view{harness.context};
    const auto action = ClickPreviewPixel(view, source, horizontal ? ImVec2{pixel, 40} : ImVec2{40, pixel});
    CAPTURE(roundDown, horizontal, pixel);
    const bool inside = pixel == 40 || (pixel == 75 && !roundDown);
    CHECK(action.kind == (inside ? UiCanvasActionKind::Select : UiCanvasActionKind::None));
}

TEST_CASE("Canvas preview input controls publish combined capabilities and restore device defaults", "[editor][ui][canvas][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    source.root = source.selection;
    source.preview.state.device = UiCanvasPreviewDevice::Phone;
    UiCanvasDocumentView view{harness.context};

    REQUIRE(DrawCanvas(view, source, "###preview_input_button").kind == UiCanvasActionKind::None);
    REQUIRE(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
    const auto activate = [&](const char *key) {
        REQUIRE_FALSE(GImGui->OpenPopupStack.empty());
        auto *popup = GImGui->OpenPopupStack.back().Window;
        REQUIRE(popup != nullptr);
        const auto &label = harness.localization.Get("editor", key);
        ImGui::ActivateItemByID(popup->GetID(label.c_str()));
        const auto action = DrawCanvas(view, source);
        REQUIRE(action.kind == UiCanvasActionKind::UpdatePreview);
        CHECK(action.document == source.identity.instance);
        CHECK(action.state == source.state);
        REQUIRE(action.preview.has_value());
        CHECK(action.preview->device == UiCanvasPreviewDevice::Phone);
        source.preview.state = *action.preview;
    };
    using Input = UiPresentationCapabilities;
    const auto &state = source.preview.state;
    activate("workspace.ui_canvas.preview.touch");
    CHECK(state.inputCapabilities == Input::None);
    activate("workspace.ui_canvas.preview.keyboard");
    CHECK(state.inputCapabilities == Input::Keyboard);
    activate("workspace.ui_canvas.preview.pointer");
    CHECK(state.inputCapabilities == UiCanvasPreviewState{}.AvailableInput());
    activate("workspace.ui_canvas.preview.gamepad");
    CHECK(state.inputCapabilities == static_cast<Input>(static_cast<unsigned>(Input::Keyboard) | static_cast<unsigned>(Input::Pointer) |
                                                        static_cast<unsigned>(Input::Gamepad)));
    activate("workspace.ui_canvas.preview.reset_inputs");
    CHECK_FALSE(state.inputCapabilities.has_value());
    CHECK(state.AvailableInput() == Input::Touch);
    CHECK(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
}

TEST_CASE("Keyboard preview scaling publishes a workspace update without changing zoom", "[editor][ui][canvas][render]") {
    UiRenderHarness harness;
    auto &io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;
    auto source = SelectedSource();
    source.root = source.selection;
    source.preview.state.zoomPercent = 175;
    UiCanvasDocumentView view{harness.context};
    for (int frame = 0; frame < 3; ++frame)
        REQUIRE(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
    auto *window = ImGui::FindWindowByName("UiCanvasDocumentHost");
    REQUIRE(window);
    const auto owner = window->GetID(static_cast<int>(source.identity.instance.Value()));
    const auto slider = ImHashStr("slider", 0, ImHashStr("##preview_user_scale", 0, owner));
    ImGui::SetFocusID(slider, window);
    io.AddKeyEvent(ImGuiKey_RightArrow, true);
    const auto action = DrawCanvas(view, source);
    REQUIRE(action.kind == UiCanvasActionKind::UpdatePreview);
    REQUIRE(action.preview);
    CHECK(action.document == source.identity.instance);
    CHECK(action.state == source.state);
    CHECK(action.preview->userScalePercent == 105);
    CHECK(action.preview->zoomPercent == 175);
    source.preview.state = *action.preview;
    io.AddKeyEvent(ImGuiKey_RightArrow, false);
    CHECK(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
}

TEST_CASE("High contrast toggles the virtual canvas without altering the input preset", "[editor][ui][canvas][render]") {
    UiRenderHarness harness;
    auto source = SelectedSource();
    source.root = source.selection;
    source.preview.state.device = UiCanvasPreviewDevice::Tablet;
    UiCanvasDocumentView view{harness.context};
    for (int frame = 0; frame < 3; ++frame)
        REQUIRE(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
    auto *window = ImGui::FindWindowByName("UiCanvasDocumentHost");
    REQUIRE(window);
    const auto owner = window->GetID(static_cast<int>(source.identity.instance.Value()));
    const auto &label = harness.localization.Get("editor", "workspace.ui_canvas.preview.high_contrast");
    for (const bool contrast : {true, false}) {
        ImGui::ActivateItemByID(ImHashStr(label.c_str(), 0, owner));
        const auto action = DrawCanvas(view, source);
        REQUIRE(action.kind == UiCanvasActionKind::UpdatePreview);
        REQUIRE(action.preview);
        auto expected = source.preview.state;
        expected.highContrast = contrast;
        CHECK(*action.preview == expected);
        source.preview.state = *action.preview;
        CHECK(DrawCanvas(view, source).kind == UiCanvasActionKind::None);
    }
}
