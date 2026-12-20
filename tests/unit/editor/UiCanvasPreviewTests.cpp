#include "Horo/Assets/AssetRegistry.h"
#include "Horo/Runtime/Ui/UiDocumentSerialization.h"
#include "Horo/Runtime/Ui/UiStyleAsset.h"
#include "UiCanvasPreview.h"

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <limits>

namespace {
    using namespace Horo;
    using namespace Horo::Editor;
    using namespace Horo::Runtime::Ui;

    template <typename T> T Id(std::uint8_t value) {
        SerializedUiId bytes{};
        bytes.back() = value;
        return T::Create(bytes).Value();
    }

    UiDocument Document(bool profiles = false, const UiElementPresentation *presentation = nullptr,
                        UiPresentationProfileSelector selector = {.formFactor = UiPresentationFormFactor::Handheld},
                        const UiLocalizedAssetReference *localized = nullptr) {
        UiDocumentBuilder builder{Id<UiDocumentId>(1), UiDocumentRevision::Create(1).Value()};
        REQUIRE(builder
                    .AddCanvas({.id = Id<UiCanvasId>(2),
                                .rootElement = Id<UiElementId>(3),
                                .referenceResolution = {800, 600},
                                .presentation = {.safeArea = UiSafeAreaMode::Inset}})
                    .HasValue());
        REQUIRE(builder.AddElement(CreateUiElement(UiElementKind::Canvas, Id<UiElementId>(3), {}).Value()).HasValue());
        auto panel = CreateUiElement(UiElementKind::Panel, Id<UiElementId>(4), Id<UiElementId>(3)).Value();
        panel.presentation->layout.positioning = UiLayoutPositioning::Absolute;
        panel.presentation->layout.width = UiLength::Dip(100 * 64);
        panel.presentation->layout.height = UiLength::Dip(60 * 64);
        panel.presentation->layout.offsets.left = 20 * 64;
        panel.presentation->layout.offsets.top = 30 * 64;
        if (presentation)
            panel.presentation = *presentation;
        REQUIRE(builder.AddElement(panel).HasValue());
        if (profiles) {
            auto compact = panel.presentation->layout;
            compact.width = UiLength::Dip(40 * 64);
            REQUIRE(builder
                        .AddPresentationProfiles({Id<UiCanvasId>(2),
                                                  UiPresentationProfileRevision::Create(1).Value(),
                                                  {{Id<UiPresentationProfileId>(5), 1, selector, {{panel.id, compact}}}}})
                        .HasValue());
        }
        if (localized)
            REQUIRE(builder.AddLocalizedAsset(*localized).HasValue());
        auto source = std::move(builder).Build();
        REQUIRE(source.HasValue());
        return std::move(source).Value();
    }

    DocumentInstanceId Instance() {
        DocumentIdentityRegistry identities;
        return identities.Open({DocumentKind::UiCanvas, SourceDocumentId::Parse("Hud.uicanvas").Value()}).Value().identity.instance;
    }

    UiInspectorResourceSnapshot Resources(const UiStyleAssetDocument &style) {
        auto schema = CreateCoreUiStyleSchema({});
        REQUIRE(schema.HasValue());
        auto registry = PrepareUiStyleRegistry(std::span{&style, 1}, schema.Value(), RuntimeStyleGeneration::Create(1).Value());
        REQUIRE(registry.HasValue());
        UiInspectorResourceSnapshot result;
        result.styles = std::make_shared<RuntimeStyleRegistry>(std::move(registry).Value());
        result.theme = style.style.id;
        result.publication = 1;
        return result;
    }

    UiStyleAssetDocument ZeroStyle(UiStyleOrigin origin, UiCoreStyleProperty property, UiElementPresentation &presentation) {
        UiStyleAssetDocument style{UiStyleContentRevision::Create(1).Value(), {.id = Id<RuntimeStyleAssetId>(8)}, {}, {}};
        const std::vector<UiStyleAssignment> values{
            {CoreUiStylePropertyId(property), UiStyleValueSource::Literal(UiStyleDimension{0}), false}};
        if (origin == UiStyleOrigin::StyleAsset)
            style.style.assignments = values;
        else if (origin == UiStyleOrigin::Inline)
            presentation.inlineStyle = values;
        else if (origin == UiStyleOrigin::VisualState) {
            presentation.state.enabled = false;
            style.style.states.push_back({UiVisualStateMask{UiVisualState::Disabled}, {}, UiStateLayer::Availability, values});
        } else {
            const auto id = Id<UiStyleClassId>(7);
            style.style.classes.push_back({.id = id, .assignments = values});
            if (origin == UiStyleOrigin::ElementTypeClass)
                presentation.typeClass = {style.style.id, id};
            else
                presentation.classes.push_back({style.style.id, id});
        }
        return style;
    }
}  // namespace

TEST_CASE("Canvas preview evaluates real Runtime UI layout and device profiles without source mutation", "[ui_canvas][preview]") {
    const auto source = Document(true);
    const auto before = SerializeUiDocument(source).Value();
    UiCanvasPreviewState state;
    auto desktop = BuildUiCanvasPreview(source, state, Instance());
    REQUIRE(desktop.HasValue());
    REQUIRE(desktop.Value().boxes.size() == 2);
    CHECK(desktop.Value().boxes.back().bounds.extent.width == 100 * 64);
    CHECK(desktop.Value().boxes.back().measurement.desired.width == 100 * 64);
    CHECK_FALSE(desktop.Value().profile.has_value());
    state.device = UiCanvasPreviewDevice::Phone;
    auto phone = BuildUiCanvasPreview(source, state, Instance());
    REQUIRE(phone.HasValue());
    CHECK(phone.Value().viewport.dpiScale == UiCanvasDeviceScale{3, 1});
    CHECK(phone.Value().canvas.safeAreaInsets.top == 141);
    CHECK(phone.Value().profile == Id<UiPresentationProfileId>(5));
    CHECK(phone.Value().boxes.back().bounds.extent.width == 40 * 64);
    CHECK(phone.Value().boxes.back().measurement.desired.width == 40 * 64);
    state.rotated = true;
    auto rotated = BuildUiCanvasPreview(source, state, Instance());
    REQUIRE(rotated.HasValue());
    CHECK(rotated.Value().viewport.pixelExtent == UiCanvasPixelExtent{2532, 1170});
    CHECK(rotated.Value().viewport.safeAreaInsets.left == 102);
    CHECK(SerializeUiDocument(source).Value() == before);
}

TEST_CASE("Desktop preview supplies keyboard and pointer profile evidence together", "[ui_canvas][preview][input]") {
    using enum UiPresentationCapabilities;
    constexpr auto desktop = static_cast<UiPresentationCapabilities>(static_cast<unsigned>(Keyboard) | static_cast<unsigned>(Pointer));
    const auto source = Document(true, nullptr, {.required = desktop});
    const auto preview = BuildUiCanvasPreview(source, {}, Instance());
    REQUIRE(preview.HasValue());
    CHECK(preview.Value().profile == Id<UiPresentationProfileId>(5));
    CHECK(preview.Value().boxes.back().bounds.extent.width == 40 * 64);
}

TEST_CASE("Virtual gamepad and touch capabilities select authored layouts independently of device", "[ui_canvas][preview][input]") {
    using enum UiPresentationCapabilities;
    constexpr auto both = static_cast<UiPresentationCapabilities>(static_cast<unsigned>(Touch) | static_cast<unsigned>(Gamepad));
    const auto source = Document(true, nullptr, {.required = both});
    const auto before = SerializeUiDocument(source).Value();
    UiCanvasPreviewState state;
    state.device = GENERATE(UiCanvasPreviewDevice::Desktop, UiCanvasPreviewDevice::Phone, UiCanvasPreviewDevice::Tablet);
    const auto instance = Instance();
    for (const auto input : {None, Touch, Gamepad, both}) {
        state.inputCapabilities = input;
        const auto preview = BuildUiCanvasPreview(source, state, instance);
        REQUIRE(preview.HasValue());
        CHECK(preview.Value().profile.has_value() == (input == both));
        CHECK(preview.Value().boxes.back().bounds.extent.width == (input == both ? 40 : 100) * 64);
    }
    state.inputCapabilities = static_cast<UiPresentationCapabilities>(128);
    CHECK(BuildUiCanvasPreview(source, state, instance).HasError());
    state.inputCapabilities.reset();
    const auto restored = BuildUiCanvasPreview(source, state, instance);
    REQUIRE(restored.HasValue());
    CHECK_FALSE(restored.Value().profile.has_value());
    CHECK(SerializeUiDocument(source).Value() == before);
}

TEST_CASE("Canvas focus preview uses authored participation and ancestor eligibility on reload", "[ui_canvas][preview][focus]") {
    const auto root = Id<UiElementId>(3);
    const auto group = Id<UiElementId>(4);
    const auto nested = Id<UiElementId>(9);
    const auto sibling = Id<UiElementId>(5);
    const auto document = [&](const std::uint64_t revision, bool visible, bool enabled) {
        UiDocumentBuilder builder{Id<UiDocumentId>(1), UiDocumentRevision::Create(revision).Value()};
        REQUIRE(builder.AddCanvas({.id = Id<UiCanvasId>(2), .rootElement = root}).HasValue());
        auto canvas = CreateUiElement(UiElementKind::Canvas, root, {}).Value();
        canvas.presentation->state.focusable = false;
        REQUIRE(builder.AddElement(canvas).HasValue());
        auto panel = CreateUiElement(UiElementKind::Panel, group, root).Value();
        panel.presentation->state = {.visible = visible, .enabled = enabled, .focusable = false};
        REQUIRE(builder.AddElement(panel).HasValue());
        REQUIRE(builder.AddElement(CreateUiElement(UiElementKind::Button, nested, group).Value()).HasValue());
        REQUIRE(builder.AddElement(CreateUiElement(UiElementKind::Button, sibling, root).Value()).HasValue());
        auto source = std::move(builder).Build();
        REQUIRE(source.HasValue());
        return std::move(source).Value();
    };
    const auto instance = Instance();
    const auto initial = BuildUiCanvasPreview(document(1, true, true), {}, instance);
    REQUIRE(initial.HasValue());
    CHECK(initial.Value().focusOrder == std::vector{nested, sibling});
    const bool visible = GENERATE(true, false);
    const auto source = document(2, visible, !visible);
    const auto before = SerializeUiDocument(source).Value();
    const auto replaced = BuildUiCanvasPreview(source, {}, instance);
    REQUIRE(replaced.HasValue());
    CHECK(replaced.Value().focusOrder == std::vector{sibling});
    CHECK(initial.Value().focusOrder == std::vector{nested, sibling});
    CHECK(SerializeUiDocument(source).Value() == before);
}

TEST_CASE("Canvas spatial simulation uses candidate hit boxes independently of sequential focus order", "[ui_canvas][preview][focus]") {
    const auto root = Id<UiElementId>(3);
    const auto left = Id<UiElementId>(4);
    const auto right = Id<UiElementId>(5);
    const auto middle = Id<UiElementId>(6);
    const auto document = [&](const std::uint64_t revision, const bool enabled) {
        UiDocumentBuilder builder{Id<UiDocumentId>(1), UiDocumentRevision::Create(revision).Value()};
        REQUIRE(builder.AddCanvas({.id = Id<UiCanvasId>(2), .rootElement = root}).HasValue());
        auto canvas = CreateUiElement(UiElementKind::Canvas, root, {}).Value();
        canvas.presentation->state.focusable = false;
        REQUIRE(builder.AddElement(canvas).HasValue());
        const auto button = [&](const UiElementId id, const UiScalar x) {
            auto control = CreateUiElement(UiElementKind::Button, id, root).Value();
            control.presentation->state.enabled = id != middle || enabled;
            auto &layout = control.presentation->layout;
            layout.positioning = UiLayoutPositioning::Absolute;
            layout.width = UiLength::Dip(50 * 64);
            layout.height = UiLength::Dip(30 * 64);
            layout.offsets.left = x * 64;
            REQUIRE(builder.AddElement(control).HasValue());
        };
        button(left, 10);
        button(right, 210);
        button(middle, 110);
        return std::move(builder).Build().Value();
    };
    const auto instance = Instance();
    const auto first = BuildUiCanvasPreview(document(1, true), {}, instance);
    REQUIRE(first.HasValue());
    CHECK(first.Value().focusOrder == std::vector{left, right, middle});
    const auto retained = first.Value();
    using enum UiNavigationDirection;
    const auto links = PreviewUiCanvasNeighbors(retained, middle);
    REQUIRE(links.HasValue());
    CHECK(links.Value().Target(Left) == left);
    CHECK(links.Value().Target(Right) == right);
    CHECK_FALSE(links.Value().Target(Up).IsValid());
    CHECK_FALSE(links.Value().Target(Down).IsValid());
    CHECK(PreviewUiCanvasNeighbors(retained, root).HasError());
    CHECK(PreviewUiCanvasNeighbors(retained, Id<UiElementId>(100)).HasError());
    const auto reloaded = BuildUiCanvasPreview(document(2, false), {}, instance);
    REQUIRE(reloaded.HasValue());
    CHECK(PreviewUiCanvasNeighbors(reloaded.Value(), middle).HasError());
    CHECK(PreviewUiCanvasNeighbors(reloaded.Value(), left).Value().Target(Right) == right);
    CHECK(PreviewUiCanvasNeighbors(retained, left).Value().Target(Right) == middle);
    CHECK(PreviewUiCanvasNeighbors({}, left).HasError());
}

TEST_CASE("Preview user scale selects responsive layouts independently of canvas zoom", "[ui_canvas][preview][accessibility]") {
    const auto source = Document(true, nullptr, {.width = {.maximum = 600 * 64}});
    const auto before = SerializeUiDocument(source).Value();
    const auto instance = Instance();
    UiCanvasPreviewState state;
    const auto baseline = BuildUiCanvasPreview(source, state, instance);
    REQUIRE(baseline.HasValue());
    REQUIRE_FALSE(baseline.Value().profile);
    state.zoomPercent = 200;
    state.userScalePercent = 200;
    const auto scaled = BuildUiCanvasPreview(source, state, instance);
    REQUIRE(scaled.HasValue());
    CHECK(scaled.Value().viewport.userUiScale == UiCanvasScaleFactor{2, 1});
    CHECK(scaled.Value().canvas.userUiScale == UiCanvasScaleFactor{2, 1});
    CHECK(scaled.Value().canvas.fontScale == baseline.Value().canvas.fontScale);
    CHECK(scaled.Value().canvas.pixelExtent == baseline.Value().canvas.pixelExtent);
    CHECK(scaled.Value().profile == Id<UiPresentationProfileId>(5));
    CHECK(scaled.Value().boxes.back().bounds.extent.width == 40 * 64);
    for (const int invalid : {49, 301}) {
        state.userScalePercent = invalid;
        CHECK(BuildUiCanvasPreview(source, state, instance).HasError());
    }
    for (const int percent : {50, 125, 300, 100}) {
        state.userScalePercent = percent;
        const auto preview = BuildUiCanvasPreview(source, state, instance);
        REQUIRE(preview.HasValue());
        const auto factor = preview.Value().canvas.userUiScale;
        CHECK(factor.numerator * 100 == factor.denominator * percent);
        CHECK(preview.Value().profile.has_value() == (percent == 300));
    }
    CHECK(SerializeUiDocument(source).Value() == before);
}

TEST_CASE("Preview zoom does not alter logical layout and invalid evidence never mutates source", "[ui_canvas][preview]") {
    const auto source = Document();
    UiCanvasPreviewState state;
    const auto baseline = BuildUiCanvasPreview(source, state, Instance());
    REQUIRE(baseline.HasValue());
    state.zoomPercent = 800;
    state.pan = {10000, -10000};
    const auto zoom = BuildUiCanvasPreview(source, state, Instance());
    REQUIRE(zoom.HasValue());
    CHECK(zoom.Value().boxes.back().bounds == baseline.Value().boxes.back().bounds);
    state.zoomPercent = 0;
    CHECK(BuildUiCanvasPreview(source, state, Instance()).HasError());
    CHECK(BuildUiCanvasPreview(source, {}, {}).HasError());
}

TEST_CASE("Visual gestures preserve canonical presentation and exact fixed point values across device DPI", "[ui_canvas][manipulation]") {
    const auto source = Document();
    const auto &panel = source.Elements().back();
    const UiLogicalRect box{{20 * 64, 30 * 64}, {100 * 64, 60 * 64}};
    UiCanvasPreviewState state;
    state.tool = UiCanvasLayoutTool::Move;
    state.snap = false;
    const auto move = PrepareUiCanvasLayoutGesture(panel, box, {7, -9}, {800 * 64, 600 * 64}, state);
    REQUIRE(move.HasValue());
    CHECK(move.Value().presentation->layout.offsets.left == 20 * 64 + 7);
    CHECK(move.Value().presentation->layout.offsets.top == 30 * 64 - 9);
    state.device = UiCanvasPreviewDevice::Phone;
    state.zoomPercent = 200;
    const auto phoneMove = PrepareUiCanvasLayoutGesture(panel, box, {7, -9}, {800 * 64, 600 * 64}, state);
    REQUIRE(phoneMove.HasValue());
    CHECK(phoneMove.Value().presentation == move.Value().presentation);
    state.tool = UiCanvasLayoutTool::Resize;
    auto resize = PrepareUiCanvasLayoutGesture(panel, box, {11, 13}, {800 * 64, 600 * 64}, state);
    REQUIRE(resize.HasValue());
    CHECK(resize.Value().presentation->layout.width == UiLength::Dip(100 * 64 + 11));
    CHECK(resize.Value().presentation->layout.height == UiLength::Dip(60 * 64 + 13));
    CHECK(resize.Value().presentation->inlineStyle == panel.presentation->inlineStyle);
    CHECK(PrepareUiCanvasLayoutGesture(panel, box, {-100 * 64 - 1, 0}, {}, state).HasError());
    state.tool = UiCanvasLayoutTool::Anchors;
    auto anchor = PrepareUiCanvasLayoutGesture(panel, box, {400 * 64, 300 * 64}, {800 * 64, 600 * 64}, state);
    REQUIRE(anchor.HasValue());
    CHECK(anchor.Value().presentation->layout.anchors.horizontal.start == 32);
    CHECK(anchor.Value().presentation->layout.anchors.vertical.start == 32);
    CHECK(PrepareUiCanvasLayoutGesture(panel, box, {1, 1}, {}, state).HasError());
}

TEST_CASE("Single-axis canvas drags preserve the other authored axis", "[ui_canvas][manipulation]") {
    const bool horizontal = GENERATE(true, false);
    CAPTURE(horizontal);
    auto panel = Document().Elements().back();
    auto &layout = panel.presentation->layout;
    layout.width = UiLength::Percent(32);
    layout.height = UiLength::Auto();
    const UiLogicalRect box{{20 * 64, 30 * 64}, {100 * 64, 60 * 64}};
    const UiLogicalPoint delta = horizontal ? UiLogicalPoint{8 * 64, 0} : UiLogicalPoint{0, 8 * 64};
    UiCanvasPreviewState state;
    state.tool = UiCanvasLayoutTool::Move;
    const auto move = PrepareUiCanvasLayoutGesture(panel, box, delta, {}, state);
    REQUIRE(move.HasValue());
    const auto &offsets = move.Value().presentation->layout.offsets;
    CHECK(offsets.left == (horizontal ? 32 * 64 : layout.offsets.left));
    CHECK(offsets.top == (horizontal ? layout.offsets.top : 40 * 64));

    state.tool = UiCanvasLayoutTool::Resize;
    const auto resize = PrepareUiCanvasLayoutGesture(panel, box, delta, {}, state);
    REQUIRE(resize.HasValue());
    const auto &resized = resize.Value().presentation->layout;
    CHECK(resized.width == (horizontal ? UiLength::Dip(108 * 64) : layout.width));
    CHECK(resized.height == (horizontal ? layout.height : UiLength::Dip(66 * 64)));

    state.tool = UiCanvasLayoutTool::Anchors;
    const auto anchor = PrepareUiCanvasLayoutGesture(panel, box, delta, {256 * 64, 256 * 64}, state);
    REQUIRE(anchor.HasValue());
    const auto &anchors = anchor.Value().presentation->layout.anchors;
    CHECK((horizontal ? anchors.horizontal : anchors.vertical).start == 2);
    CHECK_FALSE((horizontal ? anchors.vertical : anchors.horizontal).start.has_value());
}

TEST_CASE("Visual snapping is deterministic and bounded guides override the closest grid point", "[ui_canvas][manipulation]") {
    const auto source = Document();
    const auto &panel = source.Elements().back();
    UiCanvasPreviewState state;
    state.tool = UiCanvasLayoutTool::Move;
    state.verticalGuides[0] = 20 * 64 + 5;
    state.verticalGuideCount = 1;
    auto move = PrepareUiCanvasLayoutGesture(panel, {{20 * 64, 30 * 64}, {100, 100}}, {7, 0}, {}, state);
    REQUIRE(move.HasValue());
    CHECK(move.Value().presentation->layout.offsets.left == 20 * 64 + 5);
    state.verticalGuideCount = 9;
    CHECK(PrepareUiCanvasLayoutGesture(panel, {{}, {100, 100}}, {}, {}, state).HasError());
    state = {};
    state.tool = UiCanvasLayoutTool::Move;
    auto root = source.Elements().front();
    CHECK(PrepareUiCanvasLayoutGesture(root, {{}, {100, 100}}, {}, {}, state).HasError());
    auto overflow = panel;
    overflow.presentation->layout.offsets.left = std::numeric_limits<UiScalar>::max();
    state.snap = false;
    CHECK(PrepareUiCanvasLayoutGesture(overflow, {{}, {100, 100}}, {1, 0}, {}, state).HasError());
}

TEST_CASE("Authoring profile admission rejects foreign source topology and revisions", "[ui_canvas][preview][profiles]") {
    const auto source = Document(true);
    const auto owner = UiOwnershipGeneration::Create(1).Value();
    auto allocatorResult = UiElementSlotAllocator::Create(owner);
    REQUIRE(allocatorResult.HasValue());
    auto allocator = std::move(allocatorResult).Value();
    const std::array elements{UiElementDescriptor{Id<UiElementId>(3), {}}, UiElementDescriptor{Id<UiElementId>(5), Id<UiElementId>(3)}};
    auto tree = UiElementTree::Create(allocator,
                                      {{owner, 1, 1},
                                       {owner, 2, 1},
                                       source.Id(),
                                       source.Revision(),
                                       UiRuntimeTreeRevision::Create(1).Value(),
                                       {2, 4, 1}},
                                      elements);
    REQUIRE(tree.HasValue());
    CHECK(UiPresentationProfileTable::CreateForAuthoring(source, tree.Value(), Id<UiCanvasId>(2)).HasError());
    CHECK(UiPresentationProfileTable::CreateForAuthoring(source, tree.Value(), Id<UiCanvasId>(9)).HasError());
    CHECK(UiPresentationProfileTable::CreateForAuthoring(source, tree.Value(), {}).HasError());
    auto treeOwner = std::move(tree).Value();
    REQUIRE(treeOwner.BeginRetirement().HasValue());
    CHECK(UiPresentationProfileTable::CreateForAuthoring(source, treeOwner, Id<UiCanvasId>(2)).HasError());
}

TEST_CASE("Preview supports element counts above the structural command queue capacity", "[ui_canvas][preview][capacity]") {
    UiDocumentBuilder builder{Id<UiDocumentId>(1), UiDocumentRevision::Create(1).Value()};
    REQUIRE(builder.AddCanvas({.id = Id<UiCanvasId>(2), .rootElement = Id<UiElementId>(3)}).HasValue());
    REQUIRE(builder.AddElement(CreateUiElement(UiElementKind::Canvas, Id<UiElementId>(3), {}).Value()).HasValue());
    for (std::uint32_t i = 0; i < MaximumUiStructuralCommands + 1; ++i) {
        SerializedUiId bytes{};
        bytes[bytes.size() - 3] = 1;
        bytes[bytes.size() - 2] = static_cast<std::uint8_t>(i >> 8);
        bytes.back() = static_cast<std::uint8_t>(i);
        REQUIRE(builder.AddElement(CreateUiElement(UiElementKind::Panel, UiElementId::Create(bytes).Value(), Id<UiElementId>(3)).Value())
                    .HasValue());
    }
    auto source = std::move(builder).Build();
    REQUIRE(source.HasValue());
    auto preview = BuildUiCanvasPreview(source.Value(), {}, Instance());
    REQUIRE(preview.HasValue());
    CHECK(preview.Value().boxes.size() == MaximumUiStructuralCommands + 2);
}

TEST_CASE("Canvas preview uses the real selected theme computed projection after responsive bases", "[ui_canvas][preview][styles]") {
    const auto source = Document(true);
    UiStyleAssetDocument style{UiStyleContentRevision::Create(1).Value(), {.id = Id<RuntimeStyleAssetId>(8)}, {}, {}};
    style.style.assignments = {{CoreUiStylePropertyId(UiCoreStyleProperty::Width), UiStyleValueSource::Literal(UiStyleDimension{73 * 64}),
                                false},
                               {CoreUiStylePropertyId(UiCoreStyleProperty::Height), UiStyleValueSource::Literal(UiStyleDimension{29 * 64}),
                                false}};
    auto schema = CreateCoreUiStyleSchema({});
    REQUIRE(schema.HasValue());
    auto registry = PrepareUiStyleRegistry(std::span{&style, 1}, schema.Value(), RuntimeStyleGeneration::Create(1).Value());
    REQUIRE(registry.HasValue());
    UiInspectorResourceSnapshot resources;
    resources.styles = std::make_shared<RuntimeStyleRegistry>(std::move(registry).Value());
    resources.theme = style.style.id;
    resources.publication = 1;
    UiCanvasPreviewState state;
    state.device = UiCanvasPreviewDevice::Phone;
    auto preview = BuildUiCanvasPreview(source, state, Instance(), &resources);
    REQUIRE(preview.HasValue());
    CHECK(preview.Value().profile == Id<UiPresentationProfileId>(5));
    CHECK(preview.Value().boxes.back().bounds.extent.width == 73 * 64);
    CHECK(preview.Value().boxes.back().bounds.extent.height == 29 * 64);
    resources.theme = Id<RuntimeStyleAssetId>(9);
    CHECK(BuildUiCanvasPreview(source, state, Instance(), &resources).HasError());
}

TEST_CASE("Preview registered layout defaults preserve authored percentages padding and responsive bases", "[ui_canvas][preview][styles]") {
    auto presentation = *Document().Elements().back().presentation;
    presentation.layout.width = UiLength::Percent(64);
    presentation.layout.height = UiLength::Percent(64);
    presentation.layout.padding = {64, 128, 192, 256};
    const auto source = Document(true, &presentation);
    const auto before = SerializeUiDocument(source).Value();
    UiStyleAssetDocument style{UiStyleContentRevision::Create(1).Value(), {.id = Id<RuntimeStyleAssetId>(8)}, {}, {}};
    const auto resources = Resources(style);
    for (const auto device : {UiCanvasPreviewDevice::Desktop, UiCanvasPreviewDevice::Phone}) {
        UiCanvasPreviewState state;
        state.device = device;
        const auto unstyled = BuildUiCanvasPreview(source, state, Instance());
        const auto styled = BuildUiCanvasPreview(source, state, Instance(), &resources);
        REQUIRE(unstyled.HasValue());
        REQUIRE(styled.HasValue());
        REQUIRE(unstyled.Value().boxes.back().bounds.extent.width > 0);
        CHECK(styled.Value().boxes.back().bounds == unstyled.Value().boxes.back().bounds);
        CHECK(styled.Value().profile == unstyled.Value().profile);
    }
    CHECK(SerializeUiDocument(source).Value() == before);
}

TEST_CASE("Preview explicit asset class inline and availability zero layout values retain precedence", "[ui_canvas][preview][styles]") {
    const auto origin = GENERATE(UiStyleOrigin::StyleAsset, UiStyleOrigin::ElementTypeClass, UiStyleOrigin::AuthoredClass,
                                 UiStyleOrigin::Inline, UiStyleOrigin::VisualState);
    const auto property = GENERATE(UiCoreStyleProperty::Width, UiCoreStyleProperty::Height, UiCoreStyleProperty::Padding);
    INFO("origin=" << static_cast<unsigned>(origin) << " property=" << static_cast<unsigned>(property));
    auto presentation = *Document().Elements().back().presentation;
    presentation.layout.padding = {64, 128, 192, 256};
    const auto style = ZeroStyle(origin, property, presentation);
    const auto source = Document(false, &presentation);
    const auto resources = Resources(style);
    const auto preview = BuildUiCanvasPreview(source, {}, Instance(), &resources);
    REQUIRE(preview.HasValue());
    if (property == UiCoreStyleProperty::Width)
        CHECK(preview.Value().boxes.back().bounds.extent.width == 0);
    else if (property == UiCoreStyleProperty::Height)
        CHECK(preview.Value().boxes.back().bounds.extent.height == 0);
    else {
        presentation.layout.padding = {};
        presentation.inlineStyle.clear();
        presentation.classes.clear();
        presentation.typeClass = {};
        const auto expected = BuildUiCanvasPreview(Document(false, &presentation), {}, Instance());
        REQUIRE(expected.HasValue());
        CHECK(preview.Value().boxes.back().bounds == expected.Value().boxes.back().bounds);
    }
}

TEST_CASE("Preview invalid session evidence never changes the canonical document", "[ui_canvas][preview][validation]") {
    const auto source = Document();
    const auto before = SerializeUiDocument(source).Value();
    std::array<UiCanvasPreviewState, 7> invalid{};
    invalid[0].device = UiCanvasPreviewDevice::Count;
    invalid[1].tool = UiCanvasLayoutTool::Count;
    invalid[2].zoomPercent = 9;
    invalid[3].zoomPercent = 801;
    invalid[4].grid = 0;
    invalid[5].horizontalGuideCount = 9;
    invalid[6].verticalGuideCount = 9;
    for (const auto &state : invalid)
        CHECK(BuildUiCanvasPreview(source, state, Instance()).HasError());
    CHECK(SerializeUiDocument(source).Value() == before);
}

TEST_CASE("Preview admits the legacy implicit root and rejects world projection without changing source", "[ui_canvas][preview][legacy]") {
    for (const auto mode : {UiRenderMode::ScreenSpaceOverlay, UiRenderMode::WorldSpace}) {
        UiDocumentBuilder builder{Id<UiDocumentId>(1), UiDocumentRevision::Create(1).Value()};
        REQUIRE(builder.AddCanvas({.id = Id<UiCanvasId>(2), .rootElement = Id<UiElementId>(3), .renderMode = mode}).HasValue());
        const auto source = std::move(builder).Build();
        REQUIRE(source.HasValue());
        const auto before = SerializeUiDocument(source.Value()).Value();
        const auto preview = BuildUiCanvasPreview(source.Value(), {}, Instance());
        if (mode == UiRenderMode::ScreenSpaceOverlay) {
            REQUIRE(preview.HasValue());
            CHECK(preview.Value().boxes.size() == 1);
        } else {
            REQUIRE(preview.HasError());
            CHECK(preview.ErrorValue().domain.Value() == UiErrors::CanvasSpaceModeMismatch.domain.Value());
            CHECK(preview.ErrorValue().code.Value() == UiErrors::CanvasSpaceModeMismatch.code.Value());
        }
        CHECK(SerializeUiDocument(source.Value()).Value() == before);
    }
}

TEST_CASE("Canvas preview retains the exact failing authored override from an active registry", "[ui_canvas][preview][styles]") {
    const UiStyleAssetDocument style{UiStyleContentRevision::Create(1).Value(), {.id = Id<RuntimeStyleAssetId>(8)}, {}, {}};
    const auto resources = Resources(style);
    auto property = Id<UiStylePropertyId>(99);
    const auto *expected = &UiErrors::StyleReferenceInvalid;
    SECTION("unregistered property") {}
    SECTION("registered property with incompatible value") {
        property = CoreUiStylePropertyId(UiCoreStyleProperty::Width);
        expected = &UiErrors::StyleTypeMismatch;
    }
    auto presentation = *Document().Elements().back().presentation;
    presentation.inlineStyle = {{property, UiStyleValueSource::Literal(UiStyleScalar{1}), false}};
    const auto document = Document(false, &presentation);
    const auto original = SerializeUiDocument(document).Value();
    std::optional<UiDiagnosticRecord> problem;
    UiStylePropertyId rejected;
    REQUIRE(BuildUiCanvasPreview(document, {}, Instance(), &resources, &problem, &rejected).HasError());
    REQUIRE(problem);
    REQUIRE(problem->correlationCount == 3);
    CHECK(problem->code.Value() == expected->code.Value());
    CHECK(std::get<UiElementId>(problem->correlation[1].value) == document.Elements().back().id);
    CHECK(rejected == property);
    CHECK(SerializeUiDocument(document).Value() == original);
    REQUIRE(BuildUiCanvasPreview(Document(), {}, Instance(), &resources, &problem, &rejected).HasValue());
    CHECK_FALSE(problem);
    CHECK_FALSE(rejected.IsValid());
}

TEST_CASE("Canvas preview locates the panel rejected during theme surface projection", "[ui_canvas][preview][styles]") {
    const auto opacity = CoreUiStylePropertyId(UiCoreStyleProperty::Opacity);
    // The registry accepts this scalar, but the projected paint surface requires opacity in [0, 1].
    UiStyleRegistryDefinition definition;
    definition.properties.push_back(
        {.id = opacity, .category = UiStyleValueCategory::Scalar, .defaultValue = UiStyleScalar{1.0F}, .maximumScalar = 2.0F});
    auto registry = RuntimeStyleRegistry::Create(std::move(definition), RuntimeStyleGeneration::Create(1).Value());
    REQUIRE(registry.HasValue());
    UiInspectorResourceSnapshot resources;
    resources.styles = std::make_shared<RuntimeStyleRegistry>(std::move(registry).Value());
    resources.publication = 1;
    auto presentation = *Document().Elements().back().presentation;
    presentation.inlineStyle = {{opacity, UiStyleValueSource::Literal(UiStyleScalar{1.5F}), false}};
    const auto document = Document(false, &presentation);
    std::optional<UiDiagnosticRecord> problem;
    UiStylePropertyId rejected = opacity;
    const auto preview = BuildUiCanvasPreview(document, {}, Instance(), &resources, &problem, &rejected);
    REQUIRE(preview.HasError());
    CHECK(preview.ErrorValue().code.Value() == UiErrors::StyleInvalid.code.Value());
    REQUIRE(problem);
    CHECK(problem->category == UiDiagnosticCategory::Render);
    REQUIRE(problem->correlationCount == 3);
    CHECK(problem->correlation[1].key == UiDiagnosticCorrelationKey::Element);
    CHECK(std::get<UiElementId>(problem->correlation[1].value) == document.Elements().back().id);
    CHECK_FALSE(rejected.IsValid());
    REQUIRE(BuildUiCanvasPreview(Document(), {}, Instance(), &resources, &problem, &rejected).HasValue());
    CHECK_FALSE(problem);
}

TEST_CASE("Preview preserves typed missing style and intrinsic capability failures", "[ui_canvas][preview][capabilities]") {
    auto presentation = *Document().Elements().back().presentation;
    presentation.styleAsset = Id<RuntimeStyleAssetId>(8);
    const auto styled = Document(false, &presentation);
    std::optional<UiDiagnosticRecord> problem;
    const auto missingStyle = BuildUiCanvasPreview(styled, {}, Instance(), nullptr, &problem);
    REQUIRE(missingStyle.HasError());
    REQUIRE(problem);
    CHECK(problem->category == UiDiagnosticCategory::Render);
    REQUIRE(problem->correlationCount == 3);
    CHECK(problem->correlation[0].key == UiDiagnosticCorrelationKey::Document);
    CHECK(std::get<UiDocumentId>(problem->correlation[0].value) == styled.Id());
    CHECK(problem->correlation[1].key == UiDiagnosticCorrelationKey::Element);
    CHECK(std::get<UiElementId>(problem->correlation[1].value) == styled.Elements().back().id);
    CHECK(problem->correlation[2].key == UiDiagnosticCorrelationKey::Canvas);
    CHECK(std::get<UiCanvasId>(problem->correlation[2].value) == styled.Canvases().front().id);
    CHECK(missingStyle.ErrorValue().domain.Value() == UiErrors::StyleReferenceInvalid.domain.Value());
    CHECK(missingStyle.ErrorValue().code.Value() == UiErrors::StyleReferenceInvalid.code.Value());
    presentation.styleAsset = {};
    presentation.intrinsic = {.kind = UiLayoutIntrinsicKind::Text, .required = true};
    const auto source = Document(false, &presentation);
    const auto before = SerializeUiDocument(source).Value();
    const auto missingIntrinsic = BuildUiCanvasPreview(source, {}, Instance(), nullptr, &problem);
    REQUIRE(missingIntrinsic.HasError());
    REQUIRE(problem);
    CHECK(problem->category == UiDiagnosticCategory::Layout);
    REQUIRE(problem->correlationCount == 3);
    CHECK(problem->correlation[1].key == UiDiagnosticCorrelationKey::Element);
    CHECK(std::get<UiElementId>(problem->correlation[1].value) == source.Elements().back().id);
    CHECK(missingIntrinsic.ErrorValue().domain.Value() == UiErrors::LayoutIntrinsicUnavailable.domain.Value());
    CHECK(missingIntrinsic.ErrorValue().code.Value() == UiErrors::LayoutIntrinsicUnavailable.code.Value());
    CHECK(SerializeUiDocument(source).Value() == before);
    REQUIRE(BuildUiCanvasPreview(Document(), {}, Instance(), nullptr, &problem).HasValue());
    CHECK_FALSE(problem);
}

TEST_CASE("Canvas preview resolves only the simulated locale against the pinned registry", "[ui_canvas][preview][localization]") {
    const auto french = UiLocaleTag::Parse("fr").Value();
    const auto german = UiLocaleTag::Parse("de").Value();
    const auto selected = Assets::AssetId::FromBytes(Id<UiDocumentId>(7).Bytes());
    const auto other = Assets::AssetId::FromBytes(Id<UiDocumentId>(8).Bytes());
    const auto type = Assets::AssetTypeId::Parse("game.ui.image").Value();
    const auto reference =
        UiLocalizedAssetReference::Create(type, UiLocalizedAssetFallbackPolicy::Required, {{french, selected}, {german, other}}).Value();
    const auto document = Document(false, nullptr, {}, &reference);
    const auto instance = Instance();
    UiCanvasPreviewState state;
    REQUIRE(BuildUiCanvasPreview(document, state, instance).Value().localizedAssets.empty());
    state.assetLocales =
        std::make_shared<const UiLocaleFallbackChain>(UiLocaleFallbackChain::Create({UiLocaleTag::Parse("fr-CA").Value(), french}).Value());
    std::optional<Assets::AssetRegistry> registry{std::in_place};
    Assets::AssetRecord image{selected, type, ProjectPath::Parse("Assets/image.horoasset").Value(),
                              ProjectPath::Parse("Assets/image.horoasset.horo").Value()};
    REQUIRE(registry->Publish(std::vector{image}).status == Assets::AssetRegistryBuildStatus::Complete);
    const UiInspectorResourceSnapshot pinned{.assets = registry->Snapshot()};
    std::optional<UiDiagnosticRecord> problem;
    const auto preview = BuildUiCanvasPreview(document, state, instance, &pinned, &problem);
    REQUIRE(preview.HasValue());
    REQUIRE(preview.Value().localizedAssets.size() == 1);
    CHECK(preview.Value().localizedAssets.front().asset == selected);
    state.assetLocales = std::make_shared<const UiLocaleFallbackChain>(UiLocaleFallbackChain::Create({german}).Value());
    REQUIRE(BuildUiCanvasPreview(document, state, instance, &pinned, &problem).HasError());
    REQUIRE(problem);
    CHECK(problem->code.Value() == UiErrors::AssetMissing.code.Value());
    CHECK(problem->category == UiDiagnosticCategory::Document);
    REQUIRE(problem->correlationCount == 2);
    CHECK(std::get<UiDocumentId>(problem->correlation[0].value) == document.Id());
    CHECK(std::get<UiCanvasId>(problem->correlation[1].value) == document.Canvases().front().id);
    state.assetLocales = std::make_shared<const UiLocaleFallbackChain>(UiLocaleFallbackChain::Create({french}).Value());
    image.type = Assets::AssetTypeId::Parse("core.font").Value();
    REQUIRE(registry->Publish(std::vector{image}).status == Assets::AssetRegistryBuildStatus::Complete);
    const UiInspectorResourceSnapshot replaced{.assets = registry->Snapshot()};
    REQUIRE(BuildUiCanvasPreview(document, state, instance, &replaced, &problem).HasError());
    REQUIRE(problem);
    CHECK(problem->code.Value() == UiErrors::AssetTypeMismatch.code.Value());
    registry.reset();
    CHECK(BuildUiCanvasPreview(document, state, instance, &pinned, &problem).HasValue());
    CHECK_FALSE(problem);
}

TEST_CASE("Canvas localized preview retains the route when a variant shares its neutral asset", "[ui_canvas][preview][localization]") {
    const auto shared = Assets::AssetId::FromBytes(Id<UiDocumentId>(7).Bytes());
    const auto evaluate = [&](std::vector<UiLocaleTag> chain) {
        const auto type = Assets::AssetTypeId::Parse("game.ui.image").Value();
        const auto reference = UiLocalizedAssetReference::Create(type, UiLocalizedAssetFallbackPolicy::UseNeutral,
                                                                 {{UiLocaleTag::Parse("fr").Value(), shared}}, shared)
                                   .Value();
        UiCanvasPreviewState state;
        state.assetLocales = std::make_shared<const UiLocaleFallbackChain>(UiLocaleFallbackChain::Create(std::move(chain)).Value());
        Assets::AssetRegistry registry;
        const Assets::AssetRecord image{shared, type, ProjectPath::Parse("Assets/image.horoasset").Value(),
                                        ProjectPath::Parse("Assets/image.horoasset.horo").Value()};
        REQUIRE(registry.Publish(std::vector{image}).status == Assets::AssetRegistryBuildStatus::Complete);
        const UiInspectorResourceSnapshot resources{.assets = registry.Snapshot()};
        return BuildUiCanvasPreview(Document(false, nullptr, {}, &reference), state, Instance(), &resources);
    };

    const auto direct = evaluate({UiLocaleTag::Parse("fr").Value()});
    const auto parent = evaluate({UiLocaleTag::Parse("fr-CA").Value(), UiLocaleTag::Parse("fr").Value()});
    const auto neutral = evaluate({UiLocaleTag::Parse("de").Value()});
    for (const auto *result : {&direct, &parent, &neutral}) {
        REQUIRE(result->HasValue());
        REQUIRE(result->Value().assetLocales);
        REQUIRE(result->Value().localizedAssets.size() == 1);
        CHECK(result->Value().localizedAssets.front().asset == shared);
    }
    CHECK(direct.Value().localizedAssets.front().localeIndex == 0);
    const auto index = parent.Value().localizedAssets.front().localeIndex;
    REQUIRE(index == 1);
    REQUIRE(parent.Value().assetLocales->Locales().size() == 2);
    CHECK(parent.Value().assetLocales->Locales()[*index].Value() == "fr");
    CHECK_FALSE(neutral.Value().localizedAssets.front().localeIndex);
}

TEST_CASE("Canvas preview preserves runtime localized asset fallback policies", "[ui_canvas][preview][localization]") {
    using enum UiLocalizedAssetFallbackPolicy;
    const auto policy = GENERATE(Required, UseNeutral, Omit);
    const auto variant = Assets::AssetId::FromBytes(Id<UiDocumentId>(7).Bytes());
    const auto neutral = Assets::AssetId::FromBytes(Id<UiDocumentId>(8).Bytes());
    const auto type = Assets::AssetTypeId::Parse("game.ui.image").Value();
    const auto reference = UiLocalizedAssetReference::Create(type, policy, {{UiLocaleTag::Parse("fr").Value(), variant}},
                                                             policy == UseNeutral ? std::optional{neutral} : std::nullopt)
                               .Value();
    const auto document = Document(false, nullptr, {}, &reference);
    UiCanvasPreviewState state;
    state.assetLocales =
        std::make_shared<const UiLocaleFallbackChain>(UiLocaleFallbackChain::Create({UiLocaleTag::Parse("de").Value()}).Value());
    Assets::AssetRegistry registry;
    Assets::AssetRecord image{neutral, type, ProjectPath::Parse("Assets/image.horoasset").Value(),
                              ProjectPath::Parse("Assets/image.horoasset.horo").Value()};
    REQUIRE(registry.Publish(std::vector{image}).status == Assets::AssetRegistryBuildStatus::Complete);
    const UiInspectorResourceSnapshot resources{.assets = registry.Snapshot()};
    std::optional<UiDiagnosticRecord> problem;
    const auto preview = BuildUiCanvasPreview(document, state, Instance(), &resources, &problem);
    if (policy == Required) {
        REQUIRE(preview.HasError());
        REQUIRE(problem);
        CHECK(problem->code.Value() == UiErrors::LocalizedAssetUnavailable.code.Value());
    } else {
        REQUIRE(preview.HasValue());
        REQUIRE(preview.Value().localizedAssets.size() == 1);
        CHECK(preview.Value().localizedAssets.front().asset == (policy == UseNeutral ? std::optional{neutral} : std::nullopt));
    }
}

TEST_CASE("Canvas preview skips missing optional locale variants in the pinned registry", "[ui_canvas][preview][localization]") {
    using enum UiLocalizedAssetFallbackPolicy;
    const auto policy = GENERATE(Required, UseNeutral, Omit);
    const auto regional = UiLocaleTag::Parse("fr-CA").Value();
    const auto parent = UiLocaleTag::Parse("fr").Value();
    const auto missing = Assets::AssetId::FromBytes(Id<UiDocumentId>(7).Bytes());
    const auto available = Assets::AssetId::FromBytes(Id<UiDocumentId>(8).Bytes());
    const auto neutral = Assets::AssetId::FromBytes(Id<UiDocumentId>(9).Bytes());
    const auto type = Assets::AssetTypeId::Parse("game.ui.image").Value();
    const auto reference = UiLocalizedAssetReference::Create(type, policy, {{regional, missing}, {parent, available}},
                                                             policy == UseNeutral ? std::optional{neutral} : std::nullopt)
                               .Value();
    const auto document = Document(false, nullptr, {}, &reference);
    UiCanvasPreviewState state;
    state.assetLocales = std::make_shared<const UiLocaleFallbackChain>(UiLocaleFallbackChain::Create({regional, parent}).Value());
    Assets::AssetRegistry registry;
    const Assets::AssetRecord fallback{neutral, type, ProjectPath::Parse("Assets/base.horoasset").Value(),
                                       ProjectPath::Parse("Assets/base.horoasset.horo").Value()};
    const Assets::AssetRecord french{available, type, ProjectPath::Parse("Assets/fr.horoasset").Value(),
                                     ProjectPath::Parse("Assets/fr.horoasset.horo").Value()};
    REQUIRE(registry.Publish(std::vector{fallback, french}).status == Assets::AssetRegistryBuildStatus::Complete);
    const UiInspectorResourceSnapshot pinned{.assets = registry.Snapshot()};
    REQUIRE(registry.Publish(std::vector{fallback}).status == Assets::AssetRegistryBuildStatus::Complete);
    const UiInspectorResourceSnapshot replaced{.assets = registry.Snapshot()};
    std::optional<UiDiagnosticRecord> problem;
    const auto preview = BuildUiCanvasPreview(document, state, Instance(), &pinned, &problem);
    if (policy == Required) {
        REQUIRE(preview.HasError());
        REQUIRE(problem);
        CHECK(problem->code.Value() == UiErrors::AssetMissing.code.Value());
        return;
    }
    REQUIRE(preview.HasValue());
    REQUIRE(preview.Value().localizedAssets.size() == 1);
    CHECK(preview.Value().localizedAssets.front().asset == available);
    CHECK(preview.Value().localizedAssets.front().localeIndex == 1);
    const auto refreshed = BuildUiCanvasPreview(document, state, Instance(), &replaced, &problem);
    REQUIRE(refreshed.HasValue());
    CHECK_FALSE(problem);
    REQUIRE(refreshed.Value().localizedAssets.size() == 1);
    CHECK_FALSE(refreshed.Value().localizedAssets.front().localeIndex);
    CHECK(refreshed.Value().localizedAssets.front().asset == (policy == UseNeutral ? std::optional{neutral} : std::nullopt));
}

TEST_CASE("Canvas high contrast composes with authored availability without changing the document", "[ui_canvas][preview][styles]") {
    UiElementPresentation presentation;
    presentation.state.enabled = false;
    presentation.state.visible = GENERATE(true, false);
    const auto source = Document(false, &presentation);
    const auto before = SerializeUiDocument(source).Value();
    UiStyleAssetDocument style{UiStyleContentRevision::Create(1).Value(), {.id = Id<RuntimeStyleAssetId>(8)}, {}, {}};
    const auto fill = CoreUiStylePropertyId(UiCoreStyleProperty::Fill);
    const auto width = CoreUiStylePropertyId(UiCoreStyleProperty::Width);
    style.style.assignments = {{fill, UiStyleValueSource::Literal(UiStyleColor{0.25F, 0, 0, 1}), false},
                               {width, UiStyleValueSource::Literal(UiStyleDimension{42 * 64}), false}};
    style.style.states.push_back({UiVisualState::HighContrast | UiVisualState::Disabled,
                                  {},
                                  UiStateLayer::Availability,
                                  {{fill, UiStyleValueSource::Literal(UiStyleColor{1, 1, 1, 1}), false},
                                   {width, UiStyleValueSource::Literal(UiStyleDimension{72 * 64}), false}}});
    auto resources = Resources(style);
    UiCanvasPreviewState state;
    for (const bool contrast : {false, true, false}) {
        state.highContrast = contrast;
        const auto result = BuildUiCanvasPreview(source, state, Instance(), &resources);
        REQUIRE(result.HasValue());
        const auto &panel = result.Value().boxes.back();
        REQUIRE(panel.surface);
        const UiLinearColor expected = contrast ? UiLinearColor{1, 1, 1, 1} : UiLinearColor{0.25F, 0, 0, 1};
        CHECK(panel.surface->fill == expected);
        CHECK(panel.surface->opacity == (presentation.state.visible ? 1.0F : 0.0F));
        CHECK(panel.bounds.extent.width == (contrast ? 72 : 42) * 64);
    }
    state.highContrast = true;
    resources.theme = Id<RuntimeStyleAssetId>(9);
    CHECK(BuildUiCanvasPreview(source, state, Instance(), &resources).HasError());
    const auto unstyled = BuildUiCanvasPreview(source, state, Instance());
    REQUIRE(unstyled.HasValue());
    CHECK_FALSE(unstyled.Value().boxes.back().surface);
    CHECK(SerializeUiDocument(source).Value() == before);
}

TEST_CASE("High contrast preview withholds hit geometry while the selected theme is unavailable", "[ui_canvas][preview][styles]") {
    const auto source = Document();
    const auto instance = Instance();
    UiCanvasPreviewState state;
    state.highContrast = true;
    UiStyleAssetDocument style{UiStyleContentRevision::Create(1).Value(), {.id = Id<RuntimeStyleAssetId>(8)}, {}, {}};
    const auto width = CoreUiStylePropertyId(UiCoreStyleProperty::Width);
    style.style.states.push_back({UiVisualStateMask{UiVisualState::HighContrast},
                                  {},
                                  UiStateLayer::Availability,
                                  {{width, UiStyleValueSource::Literal(UiStyleDimension{72 * 64}), false}}});
    const auto ready = Resources(style);
    const auto initial = BuildUiCanvasPreview(source, state, instance, &ready);
    REQUIRE(initial.HasValue());
    const auto target = initial.Value().boxes.back().hitTest;
    REQUIRE(target.extent.width == 72 * 64);

    const UiInspectorResourceSnapshot unavailable{.theme = ready.theme, .pending = GENERATE(true, false)};
    std::optional<UiDiagnosticRecord> problem;
    const auto result = BuildUiCanvasPreview(source, state, instance, &unavailable, &problem);
    REQUIRE(result.HasError());
    CHECK(result.ErrorValue().code.Value() == UiErrors::StyleLifecycleUnavailable.code.Value());
    REQUIRE(problem);
    CHECK(problem->category == UiDiagnosticCategory::Render);
    CHECK(problem->correlationCount == 2);

    const auto restored = BuildUiCanvasPreview(source, state, instance, &ready, &problem);
    REQUIRE(restored.HasValue());
    CHECK_FALSE(problem);
    CHECK(restored.Value().boxes.back().hitTest == target);
    const UiInspectorResourceSnapshot unthemed{};
    const auto plain = BuildUiCanvasPreview(source, state, instance, &unthemed);
    REQUIRE(plain.HasValue());
    CHECK(plain.Value().boxes.back().hitTest.extent.width == 100 * 64);
}

TEST_CASE("Canvas focus target advisories use the initial hit box including padding", "[ui_canvas][preview][focus]") {
    const auto root = Id<UiElementId>(3);
    const auto narrow = Id<UiElementId>(4);
    const auto shortButton = Id<UiElementId>(5);
    constexpr auto unit = UiScalarUnitsPerDip;
    constexpr auto floor = static_cast<UiScalar>(DefaultUiAccessibleTargetDips) * unit;
    const auto document = [&](const bool repaired) {
        UiDocumentBuilder builder{Id<UiDocumentId>(1), UiDocumentRevision::Create(repaired ? 2 : 1).Value()};
        REQUIRE(builder.AddCanvas({.id = Id<UiCanvasId>(2), .rootElement = root}).HasValue());
        auto canvas = CreateUiElement(UiElementKind::Canvas, root, {}).Value();
        canvas.presentation->state.focusable = false;
        REQUIRE(builder.AddElement(canvas).HasValue());
        const auto button = [&](UiElementId id, UiScalar width, UiScalar height, UiScalar padding, bool visible = true) {
            auto control = CreateUiElement(UiElementKind::Button, id, root).Value();
            control.presentation->state.visible = visible;
            auto &layout = control.presentation->layout;
            layout.positioning = UiLayoutPositioning::Absolute;
            layout.width = UiLength::Dip(width);
            layout.height = UiLength::Dip(height);
            layout.padding = {padding, padding, padding, padding};
            REQUIRE(builder.AddElement(control).HasValue());
        };
        button(narrow, repaired ? floor : floor - 1, floor, 0);
        button(Id<UiElementId>(6), floor - 8 * unit, floor - 8 * unit, 4 * unit);
        button(shortButton, floor, repaired ? floor : 0, 0);
        button(Id<UiElementId>(7), unit, unit, 0, false);
        return std::move(builder).Build().Value();
    };
    const auto source = document(false);
    const auto before = SerializeUiDocument(source).Value();
    const auto instance = Instance();
    UiCanvasPreviewState state;
    state.userScalePercent = GENERATE(50, 100, 200);
    const auto preview = BuildUiCanvasPreview(source, state, instance);
    REQUIRE(preview.HasValue());
    const auto &padded = preview.Value().boxes.at(2);
    CHECK(padded.element == Id<UiElementId>(6));
    CHECK(padded.bounds.extent == UiLogicalExtent{floor - 8 * unit, floor - 8 * unit});
    CHECK(padded.hitTest.extent == UiLogicalExtent{floor, floor});
    CHECK(padded.hitTest.origin.x == padded.bounds.origin.x - 4 * unit);
    CHECK(padded.hitTest.origin.y == padded.bounds.origin.y - 4 * unit);
    const auto &issues = preview.Value().smallTargets;
    REQUIRE(issues.size() == 2);
    CHECK(issues[0].position == 1);
    CHECK(issues[0].element == narrow);
    CHECK(issues[0].extent.width == floor - 1);
    CHECK(issues[1].position == 3);
    CHECK(issues[1].element == shortButton);
    CHECK(issues[1].extent.height == 0);
    const auto fixed = BuildUiCanvasPreview(document(true), state, instance);
    REQUIRE(fixed.HasValue());
    CHECK(fixed.Value().smallTargets.empty());
    CHECK(issues.size() == 2);
    CHECK(SerializeUiDocument(source).Value() == before);
}
