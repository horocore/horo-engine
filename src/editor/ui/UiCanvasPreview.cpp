#include "UiCanvasPreview.h"

#include "Horo/Runtime/Ui/UiFocusGraph.h"
#include "Horo/Runtime/Ui/UiStyleAsset.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <new>
#include <numeric>
#include <set>
#include <utility>

namespace Horo::Editor {
    /** @brief The graph and immutable layout share one evaluation and never borrow the source document. */
    struct UiCanvasSpatialPreview final {
        Runtime::Ui::UiFocusGraph graph;
        Runtime::Ui::UiLayoutSnapshot layout;
    };

    namespace {
        using namespace Runtime::Ui;

        template <typename T> Result<T> Failure() {
            return Result<T>::Failure(MakeError(UiCanvasDocumentErrors::InvalidDocument));
        }

        /** @brief Collects optional scoped evidence without replacing the authoritative preview error. */
        void CapturePreviewProblem(std::optional<UiDiagnosticRecord> &problem, const UiDocument &source,
                                   const UiDiagnosticCategory category, const Error &error, const UiElementId element) {
            try {
                using enum UiDiagnosticCorrelationKey;
                std::array<UiDiagnosticCorrelationEntry, 3> correlation{
                    {{Document, source.Id()}, {Element, element}, {Canvas, source.Canvases().front().id}}};
                if (!element.IsValid())
                    correlation[1] = correlation[2];
                const auto fields = std::span{correlation}.first(element.IsValid() ? 3u : 2u);
                if (auto record = MakeUiDiagnosticRecord(category, error, fields); record.HasValue())
                    problem.emplace(std::move(record).Value());
            } catch (const std::bad_alloc &) {
                // Optional evidence must not replace the failure that stopped layout.
            }
        }

        /** @brief Advance past unavailable optional variants in the pinned registry without inventing parent locales. */
        Result<UiCanvasPreviewAsset> SelectPreviewAsset(const UiLocalizedAssetReference &reference, const UiLocaleFallbackChain &locales,
                                                        const UiInspectorResourceSnapshot *resources) {
            using Selection = Result<UiCanvasPreviewAsset>;
            static_assert(MaximumUiLocaleFallbackChain <= std::numeric_limits<std::uint8_t>::max());
            auto remaining = locales.Locales();
            do {
                const auto resolved = reference.Resolve(remaining);
                if (resolved.HasError())
                    return Selection::Failure(resolved.ErrorValue());
                if (!resolved.Value())
                    return Selection::Success({});
                const auto &selected = *resolved.Value();
                if (selected.usedNeutral)
                    return Selection::Success({selected.asset, std::nullopt});
                const auto match = std::ranges::find(remaining, selected.matchedLocale, &UiLocaleTag::Value);
                if (match == remaining.end())
                    return Selection::Failure(MakeError(UiErrors::LocaleFallbackChainInvalid));
                if (reference.FallbackPolicy() == UiLocalizedAssetFallbackPolicy::Required ||
                    (resources && resources->assets.Find(selected.asset))) {
                    const auto index = locales.Locales().size() - remaining.size() + static_cast<std::size_t>(match - remaining.begin());
                    return Selection::Success({selected.asset, static_cast<std::uint8_t>(index)});
                }
                remaining = {match + 1, remaining.end()};
            } while (!remaining.empty());
            return Selection::Success({reference.NeutralAsset(), std::nullopt});
        }

        /** @brief Resolve only the simulated variant and retain stable IDs without borrowing locale or registry storage. */
        Result<void> ResolvePreviewAssets(const UiDocument &source, const UiLocaleFallbackChain &locales,
                                          const UiInspectorResourceSnapshot *resources, UiCanvasPreview &preview) {
            preview.localizedAssets.reserve(source.LocalizedAssets().size());
            for (const auto &reference : source.LocalizedAssets()) {
                const auto selection = SelectPreviewAsset(reference, locales, resources);
                if (selection.HasError())
                    return Result<void>::Failure(selection.ErrorValue());
                if (const auto id = selection.Value().asset) {
                    const auto *record = resources ? resources->assets.Find(*id) : nullptr;
                    if (!record)
                        return Result<void>::Failure(MakeError(UiErrors::AssetMissing));
                    if (record->type != reference.ExpectedType())
                        return Result<void>::Failure(MakeError(UiErrors::AssetTypeMismatch));
                }
                preview.localizedAssets.push_back(selection.Value());
            }
            return Result<void>::Success();
        }

        UiCanvasViewportEvidence Viewport(const UiCanvasPreviewState &state) {
            UiCanvasViewportEvidence result;
            using enum UiCanvasPreviewDevice;
            switch (state.device) {
                case Desktop:
                    result = {{1920, 1080}, {1, 1}, {}};
                    break;
                case Phone:
                    result = {{1170, 2532}, {3, 1}, {0, 141, 0, 102}};
                    break;
                case Tablet:
                    result = {{2048, 2732}, {2, 1}, {0, 48, 0, 40}};
                    break;
                case Count:
                    break;
            }
            const auto percent = static_cast<std::uint32_t>(state.userScalePercent);
            const auto divisor = std::gcd(percent, 100U);
            result.userUiScale = {percent / divisor, 100U / divisor};
            if (state.rotated) {
                std::swap(result.pixelExtent.width, result.pixelExtent.height);
                const auto insets = result.safeAreaInsets;
                result.safeAreaInsets = {insets.bottom, insets.left, insets.top, insets.right};
            }
            return result;
        }

        std::int64_t Snap(std::int64_t value, const UiCanvasPreviewState &state, const bool horizontal) {
            if (!state.snap)
                return value;
            auto snapped = static_cast<std::int64_t>(std::llround(static_cast<double>(value) / state.grid)) * state.grid;
            const auto &guides = horizontal ? state.verticalGuides : state.horizontalGuides;
            const auto count = horizontal ? state.verticalGuideCount : state.horizontalGuideCount;
            for (std::size_t i = 0; i < count; ++i)
                if (std::abs(static_cast<std::int64_t>(guides[i]) - value) < std::abs(snapped - value))
                    snapped = guides[i];
            return snapped;
        }

        /** @brief Keeps a stationary axis unsnapped and preserves its authored sizing and anchor policy. */
        bool ApplyGestureAxis(UiLayoutStyle &layout, const UiCanvasPreviewState &state, const bool horizontal, const UiScalar origin,
                              const UiScalar extent, const UiScalar parentExtent, const UiScalar delta) {
            if (delta == 0)
                return true;
            const auto target = static_cast<std::int64_t>(origin) + delta;
            if (state.tool == UiCanvasLayoutTool::Move) {
                auto &offset = horizontal ? layout.offsets.left : layout.offsets.top;
                const auto moved = Snap(target, state, horizontal) - origin + offset;
                if (!std::in_range<UiScalar>(moved))
                    return false;
                offset = static_cast<UiScalar>(moved);
            } else if (state.tool == UiCanvasLayoutTool::Resize) {
                const auto resized = Snap(target + extent, state, horizontal) - origin;
                if (resized < 0 || !std::in_range<UiScalar>(resized))
                    return false;
                auto &size = horizontal ? layout.width : layout.height;
                size = UiLength::Dip(static_cast<UiScalar>(resized));
            } else {
                if (parentExtent <= 0)
                    return false;
                auto &axis = horizontal ? layout.anchors.horizontal : layout.anchors.vertical;
                const auto start = axis.start.value_or(0) + static_cast<std::int64_t>(delta) * UiScalarUnit / parentExtent;
                if (start < 0 || start > UiScalarUnit)
                    return false;
                axis.start = static_cast<UiScalar>(start);
            }
            return true;
        }

        struct PreviewStyleInputs final {
            std::vector<UiStyleElementInput> inputs;
            std::vector<UiThemeSurfaceInput> surfaces;
            std::vector<std::vector<UiStyleClassReference>> classes;
        };

        /** @brief Keeps copied qualified classes alive through the synchronous canonical style resolution. */
        Result<PreviewStyleInputs> PreparePreviewStyleInputs(const std::vector<const UiDocumentElement *> &authored,
                                                             const std::vector<UiLayoutElementDescriptor> &descriptors,
                                                             RuntimeStyleAssetId theme, bool highContrast) {
            PreviewStyleInputs result;
            result.inputs.reserve(authored.size());
            result.surfaces.reserve(authored.size());
            result.classes.reserve(authored.size());
            for (std::size_t i = 0; i < authored.size(); ++i) {
                auto input = authored[i] ? ProjectUiElementStyle(*authored[i], descriptors[i].element)
                                         : Result<UiStyleElementInput>::Success({.element = descriptors[i].element});
                if (input.HasError())
                    return Result<PreviewStyleInputs>::Failure(input.ErrorValue());
                auto value = input.Value();
                if (highContrast)
                    value.state = value.state | UiVisualState::HighContrast;
                const auto asset = value.asset.IsValid() ? value.asset : theme;
                value.asset = asset;
                if (value.typeClass.id.IsValid() && !value.typeClass.asset.IsValid())
                    value.typeClass.asset = asset;
                result.classes.emplace_back(value.classes.begin(), value.classes.end());
                for (auto &reference : result.classes.back())
                    if (!reference.asset.IsValid())
                        reference.asset = asset;
                value.classes = result.classes.back();
                result.inputs.emplace_back(value);
                auto &surface = result.surfaces.emplace_back(value, descriptors[i].style, descriptors[i].intrinsic);
                surface.visible = !authored[i] || !authored[i]->presentation || authored[i]->presentation->state.visible;
            }
            return Result<PreviewStyleInputs>::Success(std::move(result));
        }

        /** @brief Run the sole Runtime UI style resolver against exact preview tree and actual registry evidence. */
        Result<UiComputedStyleSnapshot> ComputePreviewStyles(const UiDocument &source, const UiElementTree &tree,
                                                             const RuntimeStyleRegistry &registry,
                                                             std::span<const UiStyleElementInput> inputs, UiStyleFailureLocation &failure) {
            const auto capacity = tree.Size();
            const auto instance = tree.Instance();
            const auto canvas = tree.Canvas();
            const auto properties = registry.Properties().size();
            if (properties > MaximumUiStyleProperties)
                return Result<UiComputedStyleSnapshot>::Failure(MakeError(UiErrors::CapacityExceeded));
            auto resolverResult = UiStyleResolver::Create({instance, canvas, source.Id(), capacity, static_cast<std::uint32_t>(properties),
                                                           std::min(capacity, MaximumUiStructuralCommands), 2, registry.Generation(),
                                                           UiStylePublicationRevision::Create(1).Value()});
            if (resolverResult.HasError())
                return Result<UiComputedStyleSnapshot>::Failure(resolverResult.ErrorValue());
            auto resolver = std::move(resolverResult).Value();
            const UiStyleSourceRevisions styleSources{source.Revision(),
                                                      tree.Revision(),
                                                      registry.Generation(),
                                                      UiStyleContentRevision::Create(1).Value(),
                                                      UiStylePolicyRevision::Create(1).Value(),
                                                      UiInteractionRevision::Create(1).Value()};
            auto computed = resolver.Update(tree, registry, {styleSources, inputs, &failure});
            if (computed.HasError())
                return Result<UiComputedStyleSnapshot>::Failure(computed.ErrorValue());
            return computed;
        }

        /** @brief Admit explicit computed layout overrides; registered defaults do not replace the authored responsive base. */
        Result<UiThemeSurfaceProperties> PreviewStyleBindings(const UiComputedStyleSnapshot &computed, UiElementHandle element) {
            auto bindings = CoreUiStyleSurfaceProperties();
            const auto record = computed.Get(element);
            if (record.HasError())
                return Result<UiThemeSurfaceProperties>::Failure(record.ErrorValue());
            for (const auto &property : computed.Properties(record.Value())) {
                if (property.provenance.origin != UiStyleOrigin::RegisteredDefault)
                    continue;
                for (auto *layout : {&bindings.width, &bindings.height, &bindings.padding})
                    if (*layout == property.property)
                        *layout = {};
            }
            return Result<UiThemeSurfaceProperties>::Success(bindings);
        }

        struct PreviewSource final {
            UiElementTree tree;
            std::vector<const UiDocumentElement *> authored;
            std::vector<UiLayoutElementDescriptor> descriptors;
            std::vector<std::optional<UiCanvasPreviewSurface>> paint;
        };

        /** @brief Resolve real selected styles through the canonical theme projection after responsive base selection. */
        Result<void> ResolvePreviewStyles(const UiDocument &source, PreviewSource &preview, const UiInspectorResourceSnapshot *resources,
                                          bool highContrast, UiElementId &problemElement, UiStylePropertyId &problemProperty) {
            auto &[tree, authored, descriptors, paint] = preview;
            if (resources && resources->styles) {
                const auto &registry = *resources->styles;
                auto prepared = PreparePreviewStyleInputs(authored, descriptors, resources->theme, highContrast);
                if (prepared.HasError())
                    return Result<void>::Failure(prepared.ErrorValue());
                const auto &inputs = prepared.Value().inputs;
                const auto &surfaces = prepared.Value().surfaces;
                UiStyleFailureLocation failure;
                auto computed = ComputePreviewStyles(source, tree, registry, inputs, failure);
                if (computed.HasError()) {
                    if (const auto element = tree.Get(failure.element); element.HasValue()) {
                        problemElement = element.Value().id;
                        problemProperty = failure.inlineProperty;
                    }
                    return Result<void>::Failure(computed.ErrorValue());
                }
                paint.resize(descriptors.size());
                for (std::size_t i = 0; i < descriptors.size(); ++i) {
                    const auto failSurface = [&](const Error &error) {
                        if (authored[i])
                            problemElement = authored[i]->id;
                        return Result<void>::Failure(error);
                    };
                    const auto bindings = PreviewStyleBindings(computed.Value(), surfaces[i].style.element);
                    if (bindings.HasError())
                        return failSurface(bindings.ErrorValue());
                    const auto projection = ProjectUiThemeSurface(computed.Value(), surfaces[i], bindings.Value());
                    if (projection.HasError())
                        return failSurface(projection.ErrorValue());
                    descriptors[i] = projection.Value().layout;
                    const auto *type = authored[i] ? UiElementCatalog::Find(authored[i]->type.Value()) : nullptr;
                    const auto &command = projection.Value().paint;
                    if (const auto *solid = std::get_if<UiSolidDraw>(&command.payload); type && type->surface && solid)
                        paint[i] = UiCanvasPreviewSurface{solid->color, command.opacity};
                }
            } else {
                for (const auto *element : authored)
                    if (element && element->presentation &&
                        (element->presentation->styleAsset.IsValid() || element->presentation->typeClass.id.IsValid() ||
                         !element->presentation->classes.empty() || !element->presentation->inlineStyle.empty())) {
                        problemElement = element->id;
                        return Result<void>::Failure(MakeError(UiErrors::StyleReferenceInvalid));
                    }
                // Capture retains the selected theme while its registry is pending or stale.
                if (resources && resources->theme.IsValid())
                    return Result<void>::Failure(MakeError(UiErrors::StyleLifecycleUnavailable));
            }
            return Result<void>::Success();
        }

        /** @brief Copy canonical layout inputs with handles issued by this exact authoring tree. */
        Result<std::vector<UiLayoutElementDescriptor>> CreatePreviewLayouts(const UiElementTree &tree,
                                                                            const std::vector<const UiDocumentElement *> &authored) {
            std::vector<UiLayoutElementDescriptor> descriptors;
            descriptors.reserve(authored.size());
            for (const auto *element : authored) {
                const auto handle = element ? tree.Find(element->id) : Result<UiElementHandle>::Success(tree.Root().Value().handle);
                if (handle.HasError())
                    return Result<std::vector<UiLayoutElementDescriptor>>::Failure(handle.ErrorValue());
                const auto presentation = element ? element->presentation : std::nullopt;
                descriptors.emplace_back(handle.Value(), presentation ? presentation->layout : UiLayoutStyle{},
                                         presentation ? presentation->intrinsic : UiLayoutIntrinsicSource{});
            }
            std::ranges::sort(descriptors, {}, &UiLayoutElementDescriptor::element);
            return Result<std::vector<UiLayoutElementDescriptor>>::Success(std::move(descriptors));
        }

        /** @brief Admit one complete isolated source subtree and typed layout inputs outside draw work. */
        Result<PreviewSource> CreatePreviewSource(const UiDocument &source, UiOwnershipGeneration owner) {
            auto allocatorResult = UiElementSlotAllocator::Create(owner);
            if (allocatorResult.HasError())
                return Result<PreviewSource>::Failure(allocatorResult.ErrorValue());
            auto allocator = std::move(allocatorResult).Value();
            std::vector<UiElementDescriptor> elements;
            std::vector<const UiDocumentElement *> authored;
            std::set<UiElementId> included{source.Canvases().front().rootElement};
            for (const auto &element : source.Elements()) {
                if (included.contains(element.id) || included.contains(element.parent)) {
                    included.insert(element.id);
                    elements.emplace_back(element.id, element.parent);
                    authored.push_back(&element);
                }
            }
            if (elements.empty()) {
                elements.emplace_back(source.Canvases().front().rootElement, UiElementId{});
                authored.push_back(nullptr);
            }
            if (elements.size() > MaximumUiTreeElements)
                return Failure<PreviewSource>();
            const auto capacity = static_cast<std::uint32_t>(elements.size());
            const RuntimeUiInstanceId instance{owner, 1, 1};
            const UiCanvasInstanceId canvas{owner, 2, 1};
            auto tree = UiElementTree::Create(allocator,
                                              {instance,
                                               canvas,
                                               source.Id(),
                                               source.Revision(),
                                               UiRuntimeTreeRevision::Create(1).Value(),
                                               {capacity, MaximumUiTreeDepth, 1}},
                                              elements);
            if (tree.HasError())
                return Result<PreviewSource>::Failure(tree.ErrorValue());
            auto layouts = CreatePreviewLayouts(tree.Value(), authored);
            if (layouts.HasError())
                return Result<PreviewSource>::Failure(layouts.ErrorValue());
            return Result<PreviewSource>::Success({std::move(tree).Value(), std::move(authored), std::move(layouts).Value()});
        }

        /** @brief Apply the canonical profile selector to the actual admitted source and device evidence. */
        Result<std::optional<UiPresentationProfileId>> ApplyPreviewProfiles(const UiDocument &source, const UiElementTree &tree,
                                                                            const UiCanvasPreviewState &state,
                                                                            const UiResolvedScreenCanvas &resolved,
                                                                            std::vector<UiLayoutElementDescriptor> &descriptors) {
            auto profiles = UiPresentationProfileTable::CreateForAuthoring(source, tree, source.Canvases().front().id);
            if (profiles.HasError())
                return Result<std::optional<UiPresentationProfileId>>::Failure(profiles.ErrorValue());
            const auto selected = profiles.Value().Select(tree, {.canvas = source.Canvases().front().id,
                                                                 .instance = tree.Instance(),
                                                                 .runtimeCanvas = tree.Canvas(),
                                                                 .tree = tree.Revision(),
                                                                 .attachment = {tree.Instance().ownership, 3, 1},
                                                                 .revision = UiPresentationEvidenceRevision::Create(1).Value(),
                                                                 .content = resolved.logicalExtent,
                                                                 .formFactor = state.device == UiCanvasPreviewDevice::Desktop
                                                                                   ? UiPresentationFormFactor::Desktop
                                                                                   : UiPresentationFormFactor::Handheld,
                                                                 .available = state.AvailableInput()});
            if (selected.HasError())
                return Result<std::optional<UiPresentationProfileId>>::Failure(selected.ErrorValue());
            if (const auto applied = profiles.Value().ApplyLayouts(tree, selected.Value(), descriptors); applied.HasError())
                return Result<std::optional<UiPresentationProfileId>>::Failure(applied.ErrorValue());
            return Result<std::optional<UiPresentationProfileId>>::Success(selected.Value().profile);
        }

        /** @brief Builds the isolated navigation cache once per evaluated layout, never once per target. */
        Result<void> PreparePreviewNavigation(const PreviewSource &source, const UiLayoutSnapshot &snapshot, UiCanvasPreview &preview) {
            using Outcome = Result<void>;
            const auto &layout = snapshot.Descriptor();
            std::vector<UiFocusNodeDescriptor> nodes;
            nodes.reserve(source.authored.size());
            for (const auto *element : source.authored) {
                if (!element)
                    continue;  // A legacy implicit root has no authored participation.
                const auto handle = source.tree.Find(element->id);
                if (handle.HasError())
                    return Outcome::Failure(handle.ErrorValue());
                const auto *state = element->presentation ? &element->presentation->state : nullptr;
                nodes.push_back({.element = handle.Value(),
                                 .id = element->id,
                                 .parent = element->parent,
                                 .focusable = state && state->focusable,
                                 .enabled = !state || state->enabled,
                                 .visible = !state || state->visible});
            }
            if (nodes.empty())
                return Outcome::Success();
            const UiFocusOwnerContext owner{layout.instance,
                                            layout.canvas,
                                            layout.document,
                                            layout.sources.document,
                                            layout.sources.tree,
                                            layout.interaction,
                                            {{}, {layout.instance.ownership, 1, 1}}};
            auto graph = UiFocusGraph::Create({owner, {}, UiFocusRecoveryPolicy::Clear, source.tree.Size(), 1, 1}, nodes);
            if (graph.HasError())
                return Outcome::Failure(graph.ErrorValue());
            std::vector<UiFocusTarget> targets(nodes.size());
            const auto count = graph.Value().Order(targets);
            if (count.HasError())
                return Outcome::Failure(count.ErrorValue());
            preview.focusOrder.reserve(count.Value());
            constexpr auto minimum = UiCanvasSmallTarget::Minimum;
            for (const auto &target : std::span{targets}.first(count.Value())) {
                const auto record = snapshot.Get(target.element);
                if (record.HasError())
                    return Outcome::Failure(record.ErrorValue());
                preview.focusOrder.push_back(target.id);
                const auto extent = record.Value().arrangement.hitTest.extent;
                if (extent.width < minimum || extent.height < minimum)
                    preview.smallTargets.push_back({preview.focusOrder.size(), target.id, extent});
            }
            if (count.Value() > 0)
                preview.spatial = std::make_shared<UiCanvasSpatialPreview>(std::move(graph).Value(), snapshot);
            return Outcome::Success();
        }

        /** @brief Evaluate the complete shared layout authority and return its immutable publication lease. */
        Result<UiLayoutSnapshot> EvaluatePreviewLayout(const UiDocument &source, const UiElementTree &tree,
                                                       const std::vector<UiLayoutElementDescriptor> &descriptors,
                                                       const UiResolvedScreenCanvas &resolved, UiElementHandle &failedElement) {
            const auto capacity = tree.Size();
            const auto instance = tree.Instance();
            const auto canvas = tree.Canvas();
            auto evaluator = UiDeclarativeLayoutEvaluator::Create(descriptors, nullptr, &failedElement);
            if (evaluator.HasError())
                return Result<UiLayoutSnapshot>::Failure(evaluator.ErrorValue());
            auto engine = UiLayoutEngine::Create({instance, canvas, source.Id(), capacity, std::min(capacity, MaximumUiStructuralCommands),
                                                  2, UiInteractionRevision::Create(1).Value()});
            if (engine.HasError())
                return Result<UiLayoutSnapshot>::Failure(engine.ErrorValue());
            const UiLogicalExtent extent{resolved.logicalExtent.width, resolved.logicalExtent.height};
            const UiLayoutSourceRevisions revisions{source.Revision(),
                                                    UiRuntimeTreeRevision::Create(1).Value(),
                                                    UiLayoutContentRevision::Create(1).Value(),
                                                    UiLayoutStyleRevision::Create(1).Value(),
                                                    UiLayoutIntrinsicRevision::Create(1).Value(),
                                                    UiLayoutCanvasRevision::Create(1).Value(),
                                                    UiLayoutPolicyRevision::Create(1).Value()};
            auto layout = engine.Value().Update(tree, {.sources = revisions,
                                                       .rootConstraints = {extent, extent},
                                                       .rootContent = {{0, 0}, extent},
                                                       .evaluator = &evaluator.Value(),
                                                       .fontScale = resolved.fontScale,
                                                       .failedElement = &failedElement});
            if (layout.HasError())
                return Result<UiLayoutSnapshot>::Failure(layout.ErrorValue());
            return layout;
        }

    }  // namespace

    /** @copydoc PreviewUiCanvasNeighbors */
    Result<UiFocusNeighborLinks> PreviewUiCanvasNeighbors(const UiCanvasPreview &preview, const UiElementId selection) {
        if (!preview.spatial)
            return Result<UiFocusNeighborLinks>::Failure(MakeError(UiErrors::FocusTargetUnavailable));
        const auto &graph = preview.spatial->graph;
        const auto handle = graph.Find(selection);
        if (handle.HasError())
            return Result<UiFocusNeighborLinks>::Failure(handle.ErrorValue());
        return graph.PreviewSpatialNeighbors(preview.spatial->layout, handle.Value());
    }

    /** @copydoc BuildUiCanvasPreview */
    Result<UiCanvasPreview> BuildUiCanvasPreview(const UiDocument &source, const UiCanvasPreviewState &state,
                                                 const DocumentInstanceId ownership, const UiInspectorResourceSnapshot *resources,
                                                 std::optional<UiDiagnosticRecord> *problem, UiStylePropertyId *styleProblem) {
        if (problem)
            problem->reset();
        if (styleProblem)
            *styleProblem = {};
        try {
            if (!state.IsValid() || !ownership.IsValid() || source.Canvases().empty())
                return Failure<UiCanvasPreview>();
            const auto fail = [&](const UiDiagnosticCategory category, Error error, const UiElementId element = {}) {
                if (problem)
                    CapturePreviewProblem(*problem, source, category, error, element);
                return Result<UiCanvasPreview>::Failure(std::move(error));
            };
            UiCanvasPreview result;
            if (state.assetLocales) {
                result.assetLocales = state.assetLocales;
                const auto assets = ResolvePreviewAssets(source, *result.assetLocales, resources, result);
                if (assets.HasError())
                    return fail(UiDiagnosticCategory::Document, assets.ErrorValue());
            }
            result.viewport = Viewport(state);
            const auto resolved = ResolveUiScreenCanvasWithEvidence(source.Canvases().front(), result.viewport);
            if (resolved.HasError())
                return fail(UiDiagnosticCategory::Layout, resolved.ErrorValue());
            result.canvas = resolved.Value();
            const auto owner = UiOwnershipGeneration::Create(ownership.Value());
            if (owner.HasError())
                return Result<UiCanvasPreview>::Failure(owner.ErrorValue());
            auto prepared = CreatePreviewSource(source, owner.Value());
            if (prepared.HasError())
                return fail(UiDiagnosticCategory::Document, prepared.ErrorValue());
            auto values = std::move(prepared).Value();
            const auto &tree = values.tree;
            auto &descriptors = values.descriptors;
            auto selected = ApplyPreviewProfiles(source, tree, state, result.canvas, descriptors);
            if (selected.HasError())
                return fail(UiDiagnosticCategory::Layout, selected.ErrorValue());
            result.profile = selected.Value();
            UiElementId problemElement;
            UiStylePropertyId problemProperty;
            if (const auto styled = ResolvePreviewStyles(source, values, resources, state.highContrast, problemElement, problemProperty);
                styled.HasError()) {
                if (styleProblem)
                    *styleProblem = problemProperty;
                return fail(UiDiagnosticCategory::Render, styled.ErrorValue(), problemElement);
            }
            UiElementHandle failedLayoutElement;
            auto layout = EvaluatePreviewLayout(source, tree, descriptors, result.canvas, failedLayoutElement);
            if (layout.HasError()) {
                UiElementId affected;
                if (problem && failedLayoutElement.IsValid()) {
                    if (const auto element = tree.Get(failedLayoutElement); element.HasValue())
                        affected = element.Value().id;
                }
                return fail(UiDiagnosticCategory::Layout, layout.ErrorValue(), affected);
            }
            if (const auto navigation = PreparePreviewNavigation(values, layout.Value(), result); navigation.HasError())
                return fail(UiDiagnosticCategory::Focus, navigation.ErrorValue());
            result.boxes.reserve(tree.Size());
            for (const auto &record : layout.Value().Records()) {
                const auto element = tree.Get(record.element);
                if (element.HasError())
                    return Result<UiCanvasPreview>::Failure(element.ErrorValue());
                auto &box = result.boxes.emplace_back(element.Value().id, record.arrangement.contentBox, record.measurement);
                box.hitTest = record.arrangement.hitTest;
                if (!values.paint.empty()) {
                    const auto match = std::ranges::lower_bound(descriptors, record.element, {}, &UiLayoutElementDescriptor::element);
                    if (match == descriptors.end() || match->element != record.element)
                        return Failure<UiCanvasPreview>();
                    box.surface = values.paint[static_cast<std::size_t>(match - descriptors.begin())];
                }
            }
            return Result<UiCanvasPreview>::Success(std::move(result));
        } catch (const std::bad_alloc &) {
            return Result<UiCanvasPreview>::Failure(MakeError(UiErrors::CapacityExceeded));
        }
    }

    /** @copydoc PrepareUiCanvasLayoutGesture */
    Result<UiCanvasSetPresentation> PrepareUiCanvasLayoutGesture(const UiDocumentElement &element, const UiLogicalRect box,
                                                                 const UiLogicalPoint delta, const UiLogicalExtent parentExtent,
                                                                 const UiCanvasPreviewState &state) {
        try {
            if (!state.IsValid() || !box.IsValid() || !element.parent.IsValid() || !element.properties.empty() ||
                state.tool == UiCanvasLayoutTool::Select)
                return Failure<UiCanvasSetPresentation>();
            auto presentation = element.presentation.value_or(UiElementPresentation{});
            auto &layout = presentation.layout;
            // Flow placement must be deliberately changed in the inspector before a visual move can author offsets.
            if (layout.positioning != UiLayoutPositioning::Absolute)
                return Failure<UiCanvasSetPresentation>();
            if (!ApplyGestureAxis(layout, state, true, box.origin.x, box.extent.width, parentExtent.width, delta.x) ||
                !ApplyGestureAxis(layout, state, false, box.origin.y, box.extent.height, parentExtent.height, delta.y) ||
                !presentation.IsValid())
                return Failure<UiCanvasSetPresentation>();
            return Result<UiCanvasSetPresentation>::Success({element.id, std::move(presentation)});
        } catch (const std::bad_alloc &) {
            return Result<UiCanvasSetPresentation>::Failure(MakeError(UiErrors::CapacityExceeded));
        }
    }

    /** @copydoc ExecuteUiCanvasLayoutGesture */
    Result<void> ExecuteUiCanvasLayoutGesture(UiCanvasDocument &owner, const UiCanvasDocumentStateId state,
                                              const std::uint64_t expectedSelection, const std::uint64_t currentSelection,
                                              const UiCanvasSetPresentation &command) {
        if (expectedSelection == 0 || expectedSelection != currentSelection ||
            currentSelection == std::numeric_limits<std::uint64_t>::max() || owner.Selection() != command.element)
            return Result<void>::Failure(MakeError(UiCanvasDocumentErrors::Conflict));
        return owner.Execute(state, command);
    }
}  // namespace Horo::Editor
