#include "UiCanvasDocumentView.h"

#include "Horo/Editor/EditorGuiContext.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/Localization/ILocalizationService.h"
#include "Horo/Runtime/Ui/UiElementCatalog.h"
#include "UiCanvasWorkspaceAction.h"
#include "UiCanvasWorkspaceDocument.h"
#include "editor/screens/workspace/panels/inspector/ui_canvas/UiCanvasInspectorPanel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Exact source-session fence copied by ImGui only for the active drag lifetime. */
        struct CanvasDrag final {
            DocumentInstanceId instance;
            UiCanvasDocumentStateId state;
            Runtime::Ui::UiElementId element;
        };

        /** @brief Emits sibling ordering using stable IDs from the complete unfiltered projection. */
        void Reorder(const UiCanvasWorkspaceDocument &document, const bool earlier, UiCanvasWorkspaceAction &output) {
            const auto selected = std::ranges::find(document.rows, document.selection, &UiCanvasHierarchyRow::element);
            if (selected == document.rows.end() || !selected->parent.IsValid() || !document.search.empty())
                return;
            const auto index = static_cast<std::size_t>(selected - document.rows.begin());
            if (earlier) {
                for (std::size_t previous = index; previous > 0; --previous)
                    if (document.rows[previous - 1].parent == selected->parent) {
                        output.kind = UiCanvasActionKind::Move;
                        output.move = UiCanvasMoveElement{selected->element, selected->parent, document.rows[previous - 1].element};
                        return;
                    }
            } else {
                bool passedNext = false;
                for (std::size_t next = index + 1; next < document.rows.size(); ++next) {
                    if (document.rows[next].parent != selected->parent)
                        continue;
                    if (passedNext) {
                        output.kind = UiCanvasActionKind::Move;
                        output.move = UiCanvasMoveElement{selected->element, selected->parent, document.rows[next].element};
                        return;
                    }
                    passedNext = true;
                }
                if (passedNext) {
                    output.kind = UiCanvasActionKind::Move;
                    output.move = UiCanvasMoveElement{selected->element, selected->parent, {}};
                }
            }
        }

        /** @brief Resolves canvas copy through the host localization service. */
        std::string Text(const EditorGuiContext &context, const char *key) {
            return context.localization.Get("editor", key);
        }

        /** @brief Emits one typed canvas toolbar gesture using the shared button. */
        void ToolbarButton(const EditorGuiContext &context, const char *key, const UiCanvasActionKind command, const bool enabled,
                           UiCanvasWorkspaceAction &output, const bool continueRow = false) {
            const auto &label = context.localization.Get("editor", key);
            if (continueRow) {
                const auto &metrics = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Medium);
                const Theme::ScopedTextStyle textStyle{context.theme.fonts.sans, metrics.fontSize, Theme::FontPx::Sans};
                const float width = ImGui::CalcTextSize(label.c_str(), nullptr, true).x + metrics.paddingX * 2.0F;
                const float nextX = ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x;
                const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
                if (nextX + width <= right)
                    ImGui::SameLine();
            }
            if (Ui::Button({.label = label.c_str(), .enabled = enabled, .font = context.theme.fonts.sans}))
                output.kind = command;
        }

        /** @brief Presents persistence/history actions and the bounded transient search draft. */
        void DrawToolbar(const EditorGuiContext &context, const UiCanvasWorkspaceDocument &document, UiCanvasWorkspaceAction &output) {
            using enum UiCanvasActionKind;
            ToolbarButton(context, "workspace.documents.save", Save, document.dirty, output);
            ToolbarButton(context, "workspace.ui_canvas.undo", Undo, document.canUndo, output, true);
            ToolbarButton(context, "workspace.ui_canvas.redo", Redo, document.canRedo, output, true);
            ToolbarButton(context, "workspace.ui_canvas.reload", Reload, !document.dirty, output);
            if (document.recovery) {
                ToolbarButton(context, "workspace.ui_canvas.recover", Recover, !document.dirty, output);
                ToolbarButton(context, "workspace.ui_canvas.discard_recovery", DiscardRecovery, true, output);
                if (output.kind == Recover || output.kind == DiscardRecovery)
                    output.recovery = document.recovery;
            }
            if (document.diagnostic)
                Ui::ErrorText(Text(context, "workspace.ui_canvas.command_failed").c_str(), context.theme.fonts);
            std::array<char, 257> search{};
            std::copy_n(document.search.begin(), std::min(document.search.size(), search.size() - 1), search.begin());
            const auto hint = Text(context, "workspace.ui_canvas.search");
            if (Ui::InputTextControl("search", search.data(), search.size(), context.theme.fonts, {.hint = hint.c_str()})) {
                output.kind = Search;
                output.search = search.data();
            }
        }

        /** @brief Enumerates the canonical descriptor palette and emits stable-neighbor ordering gestures. */
        void DrawPalette(const EditorGuiContext &context, const UiCanvasWorkspaceDocument &document, UiCanvasWorkspaceAction &output) {
            const auto selected = std::ranges::find(document.rows, document.selection, &UiCanvasHierarchyRow::element);
            const auto *parentType = selected == document.rows.end() ? nullptr : Runtime::Ui::UiElementCatalog::Find(selected->label);
            if (const bool canCreate = !document.selection.IsValid() || (parentType && parentType->admitsChildren); Ui::Button(
                    {.label = Text(context, "workspace.ui_canvas.create").c_str(), .enabled = canCreate, .font = context.theme.fonts.sans}))
                ImGui::OpenPopup("palette");
            if (Ui::BeginMenuPopup("palette")) {
                for (const auto &descriptor : Runtime::Ui::UiElementCatalog::All()) {
                    if (descriptor.kind == Runtime::Ui::UiElementKind::Canvas)
                        continue;
                    const auto label = context.localization.Get("editor", descriptor.localizationKey);
                    if (Ui::ContextMenuItem(label.c_str(), nullptr, context.theme.fonts)) {
                        output.kind = UiCanvasActionKind::Create;
                        output.elementKind = descriptor.kind;
                        output.element = document.selection.IsValid() ? document.selection : document.root;
                    }
                }
                Ui::EndMenuPopup();
            }
            const bool movable = selected != document.rows.end() && selected->parent.IsValid() && document.search.empty();
            if (Ui::Button(
                    {.label = Text(context, "workspace.ui_canvas.move_up").c_str(), .enabled = movable, .font = context.theme.fonts.sans}))
                Reorder(document, true, output);
            ImGui::SameLine();
            if (Ui::Button({.label = Text(context, "workspace.ui_canvas.move_down").c_str(),
                            .enabled = movable,
                            .font = context.theme.fonts.sans}))
                Reorder(document, false, output);
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(context, "workspace.ui_canvas.reparent_hint"), Theme::Muted(),
                            context.theme.fonts);
        }

        /** @brief Copies exact drag evidence and emits a reparent gesture only within its unchanged source session. */
        void DrawDrag(const EditorGuiContext &context, const UiCanvasWorkspaceDocument &document, const UiCanvasHierarchyRow &row,
                      const Runtime::Ui::UiElementTypeDescriptor *type, const std::string &label, UiCanvasWorkspaceAction &output) {
            if (row.parent.IsValid() && ImGui::BeginDragDropSource()) {
                const CanvasDrag payload{document.identity.instance, document.state, row.element};
                ImGui::SetDragDropPayload("HORO_UI_CANVAS_ELEMENT", &payload, sizeof(payload));
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, label, Theme::Text(), context.theme.fonts);
                ImGui::EndDragDropSource();
            }
            if (type && type->admitsChildren && ImGui::BeginDragDropTarget()) {
                if (const auto *payload = ImGui::AcceptDragDropPayload("HORO_UI_CANVAS_ELEMENT");
                    payload && payload->DataSize == static_cast<int>(sizeof(CanvasDrag))) {
                    CanvasDrag drag;
                    std::memcpy(&drag, payload->Data, sizeof(drag));
                    if (drag.instance == document.identity.instance && drag.state == document.state) {
                        output.kind = UiCanvasActionKind::Move;
                        output.move = UiCanvasMoveElement{drag.element, row.element, {}};
                    }
                }
                ImGui::EndDragDropTarget();
            }
        }

        /** @brief Draws one visible hierarchy row, leaving mutations with its typed command receiver. */
        void DrawRow(const EditorGuiContext &context, const UiCanvasWorkspaceDocument &document, const UiCanvasHierarchyRow &row,
                     const float rowHeight, UiCanvasWorkspaceAction &output) {
            const auto &bytes = row.element.Bytes();
            const auto *id = reinterpret_cast<const char *>(bytes.data());
            ImGui::PushID(id, id + bytes.size());
            const float indent = std::min(static_cast<float>(row.depth) * Theme::GetActiveTokens().spacing.propertyRowGap,
                                          std::max(0.0F, ImGui::GetContentRegionAvail().x * 0.5F));
            ImGui::Indent(indent);
            const auto *type = Runtime::Ui::UiElementCatalog::Find(row.label);
            const auto label = type ? context.localization.Get("editor", type->localizationKey) : row.label;
            if (Ui::Button({.label = label.c_str(),
                            .size = {ImGui::GetContentRegionAvail().x, rowHeight - ImGui::GetStyle().ItemSpacing.y},
                            .variant = row.element == document.selection ? Ui::ButtonVariant::Primary : Ui::ButtonVariant::Secondary,
                            .font = context.theme.fonts.sans})) {
                output.kind = UiCanvasActionKind::Select;
                output.element = row.element;
            }
            DrawDrag(context, document, row, type, label, output);
            ImGui::Unindent(indent);
            ImGui::PopID();
        }

        /** @brief Clips cached rows to the visible region without rebuilding source topology during draw work. */
        void DrawHierarchy(const EditorGuiContext &context, const UiCanvasWorkspaceDocument &document, UiCanvasWorkspaceAction &output,
                           const float height = 0) {
            const auto &tokens = Theme::GetActiveTokens();
            const float rowHeight =
                DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Medium).minimumHeight + ImGui::GetStyle().ItemSpacing.y;
            if (ImGui::BeginChild("hierarchy", {0, height})) {
                ImGuiListClipper clipper;
                clipper.Begin(static_cast<int>(document.rows.size()), rowHeight);
                while (clipper.Step())
                    for (int index = clipper.DisplayStart; index < clipper.DisplayEnd; ++index)
                        DrawRow(context, document, document.rows[static_cast<std::size_t>(index)], rowHeight, output);
                if (document.rows.empty())
                    Ui::WrappedText(ImGui::GetContentRegionAvail().x, Text(context, "workspace.ui_canvas.no_results"), Theme::Muted(),
                                    context.theme.fonts);
            }
            ImGui::EndChild();
        }
    }  // namespace

    namespace {
        /** @brief Edit the virtual input set without changing the device or the authored document. */
        bool DrawPreviewInputs(const EditorGuiContext &context, UiCanvasPreviewState &state) {
            const auto &fonts = context.theme.fonts;
            const auto title = state.inputCapabilities ? "workspace.ui_canvas.preview.custom_inputs" : "workspace.ui_canvas.preview.inputs";
            const auto label = Text(context, title) + "###preview_input_button";
            if (Ui::Button({.label = label.c_str(), .font = fonts.sans}))
                ImGui::OpenPopup("preview_inputs");
            if (!Ui::BeginMenuPopup("preview_inputs"))
                return false;

            using Input = Runtime::Ui::UiPresentationCapabilities;
            const auto before = state.inputCapabilities;
            const auto toggle = [&](const char *key, const Input input) {
                const auto mask = static_cast<unsigned>(state.AvailableInput());
                const auto bit = static_cast<unsigned>(input);
                bool selected = (mask & bit) != 0;
                if (Ui::CheckboxControl(Text(context, key).c_str(), &selected, fonts))
                    state.inputCapabilities = static_cast<Input>(mask ^ bit);
            };
            toggle("workspace.ui_canvas.preview.keyboard", Input::Keyboard);
            toggle("workspace.ui_canvas.preview.pointer", Input::Pointer);
            toggle("workspace.ui_canvas.preview.gamepad", Input::Gamepad);
            toggle("workspace.ui_canvas.preview.touch", Input::Touch);
            if (Ui::Button({.label = Text(context, "workspace.ui_canvas.preview.reset_inputs").c_str(),
                            .enabled = state.inputCapabilities.has_value(),
                            .font = fonts.sans}))
                state.inputCapabilities.reset();
            Ui::EndMenuPopup();
            return before != state.inputCapabilities;
        }

        /** @brief Edits finite workspace controls through the shared editor design system. */
        bool DrawPreviewControls(const EditorGuiContext &context, UiCanvasPreviewState &state) {
            const auto label = [&](const char *key) {
                return context.localization.Get("editor", key).c_str();
            };
            // Catalog references are borrowed only for this immediate-mode call, never retained across locale changes.
            auto devices = std::array{label("workspace.ui_canvas.preview.desktop"), label("workspace.ui_canvas.preview.phone"),
                                      label("workspace.ui_canvas.preview.tablet")};
            auto device = static_cast<int>(state.device);
            bool changed =
                Ui::ComboControl("preview_device", &device, devices.data(), static_cast<int>(devices.size()), context.theme.fonts);
            state.device = static_cast<UiCanvasPreviewDevice>(device);
            changed |= DrawPreviewInputs(context, state);
            const auto *scaleLabel = label("workspace.ui_canvas.preview.user_scale");
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, scaleLabel, Theme::Muted(), context.theme.fonts);
            const auto previousScale = state.userScalePercent;
            Ui::SliderIntControl(scaleLabel, "##preview_user_scale", &state.userScalePercent, UiCanvasPreviewState::MinimumScalePercent,
                                 UiCanvasPreviewState::MaximumScalePercent, Ui::SliderValueFormat::Percent, context.theme.fonts, 5);
            changed |= previousScale != state.userScalePercent;
            changed |= Ui::CheckboxControl(label("workspace.ui_canvas.preview.high_contrast"), &state.highContrast, context.theme.fonts);
            changed |= Ui::CheckboxControl(label("workspace.ui_canvas.preview.rotate"), &state.rotated, context.theme.fonts);
            auto tools = std::array{label("workspace.ui_canvas.preview.select"), label("workspace.ui_canvas.preview.move"),
                                    label("workspace.ui_canvas.preview.resize"), label("workspace.ui_canvas.preview.anchors")};
            auto tool = static_cast<int>(state.tool);
            changed |= Ui::ComboControl("preview_tool", &tool, tools.data(), static_cast<int>(tools.size()), context.theme.fonts);
            state.tool = static_cast<UiCanvasLayoutTool>(tool);
            changed |= Ui::CheckboxControl(label("workspace.ui_canvas.preview.snap"), &state.snap, context.theme.fonts);
            if (Ui::Button({.label = label("workspace.ui_canvas.preview.zoom_out"),
                            .enabled = state.zoomPercent > 10,
                            .font = context.theme.fonts.sans})) {
                state.zoomPercent = std::max(10U, state.zoomPercent - 10);
                changed = true;
            }
            ImGui::SameLine();
            if (Ui::Button({.label = label("workspace.ui_canvas.preview.zoom_in"),
                            .enabled = state.zoomPercent < 800,
                            .font = context.theme.fonts.sans})) {
                state.zoomPercent = std::min(800U, state.zoomPercent + 10);
                changed = true;
            }
            if (Ui::Button({.label = label("workspace.ui_canvas.preview.clear_guides"),
                            .enabled = state.verticalGuideCount != 0 || state.horizontalGuideCount != 0,
                            .font = context.theme.fonts.sans})) {
                state.verticalGuideCount = 0;
                state.horizontalGuideCount = 0;
                changed = true;
            }
            return changed;
        }

        struct PreviewGeometry final {
            ImVec2 origin;
            ImVec2 pickEnd;
            float scale;
        };

        /** @brief Draws copied Runtime UI layout output and bounded session guides with semantic theme colors. */
        PreviewGeometry DrawPreviewGeometry(const UiCanvasWorkspaceDocument &document, const ImVec2 start, const ImVec2 available) {
            const auto &preview = *document.preview.layout;
            const auto &state = document.preview.state;
            const float padding = Theme::GetActiveTokens().spacing.propertyRowGap * 2;
            const auto pixelWidth = static_cast<float>(preview.canvas.pixelExtent.width);
            const auto pixelHeight = static_cast<float>(preview.canvas.pixelExtent.height);
            const float fit =
                std::max(0.001F, std::min((available.x - padding * 2) / pixelWidth, (available.y - padding * 2) / pixelHeight));
            const float deviceScale = fit * static_cast<float>(state.zoomPercent) / 100;
            const auto safe = preview.canvas.ContentPixelRect();
            // The logical extent is rounded to fixed-point units. Keep the resolved pixel ratio for both axes.
            const auto ratio = preview.canvas.pixelsPerDip;
            const float scale = deviceScale * static_cast<float>(ratio.pixelUnits) /
                                (static_cast<float>(ratio.logicalDips) * Runtime::Ui::UiScalarUnitsPerDip);
            const ImVec2 deviceOrigin{start.x + padding + static_cast<float>(state.pan.x) * scale,
                                      start.y + padding + static_cast<float>(state.pan.y) * scale};
            const ImVec2 origin{deviceOrigin.x + static_cast<float>(safe.x) * deviceScale,
                                deviceOrigin.y + static_cast<float>(safe.y) * deviceScale};
            const float width = static_cast<float>(safe.width) * deviceScale;
            const float height = static_cast<float>(safe.height) * deviceScale;
            const auto logical = preview.canvas.logicalExtent;
            const ImVec2 pickEnd{origin.x + std::min(width, static_cast<float>(logical.width) * scale),
                                 origin.y + std::min(height, static_cast<float>(logical.height) * scale)};
            const auto point = [&](Runtime::Ui::UiLogicalPoint p) {
                return ImVec2{origin.x + static_cast<float>(p.x) * scale, origin.y + static_cast<float>(p.y) * scale};
            };
            const auto color = ImGui::ColorConvertFloat4ToU32(Theme::Muted());
            const auto accent = ImGui::GetColorU32(ImGuiCol_ButtonActive);
            auto *draw = ImGui::GetWindowDrawList();
            draw->AddRect(deviceOrigin, {deviceOrigin.x + pixelWidth * deviceScale, deviceOrigin.y + pixelHeight * deviceScale}, accent);
            draw->AddRect(origin, {origin.x + width, origin.y + height}, color);
            // Rulers use bounded major divisions regardless of zoom or document extent.
            for (int i = 0; i <= 10; ++i) {
                const float x = origin.x + width * static_cast<float>(i) / 10;
                const float y = origin.y + height * static_cast<float>(i) / 10;
                draw->AddLine({x, origin.y - padding}, {x, origin.y}, color);
                draw->AddLine({origin.x - padding, y}, {origin.x, y}, color);
            }
            for (std::size_t i = 0; i < state.verticalGuideCount; ++i) {
                const float x = point({state.verticalGuides[i], 0}).x;
                draw->AddLine({x, start.y}, {x, start.y + available.y}, accent);
            }
            for (std::size_t i = 0; i < state.horizontalGuideCount; ++i) {
                const float y = point({0, state.horizontalGuides[i]}).y;
                draw->AddLine({start.x, y}, {start.x + available.x, y}, accent);
            }
            const auto outline = [&](const Runtime::Ui::UiLogicalRect &bounds, const ImU32 tint) {
                const auto a = point(bounds.origin);
                const ImVec2 b{a.x + static_cast<float>(bounds.extent.width) * scale,
                               a.y + static_cast<float>(bounds.extent.height) * scale};
                draw->AddRect(a, b, tint);
            };
            for (const auto &box : preview.boxes) {
                outline(box.bounds, box.element == document.selection ? accent : color);
                if (box.element == document.selection && box.hitTest != box.bounds)
                    outline(box.hitTest, accent);
            }
            return {origin, pickEnd, scale};
        }
    }  // namespace

    namespace {
        /** @brief Convert through captured presentation scale with an explicit fixed-point overflow bound. */
        Runtime::Ui::UiScalar PreviewLogicalDelta(const float value, const float scale) {
            return static_cast<Runtime::Ui::UiScalar>(
                std::clamp(std::round(value / scale), static_cast<float>(std::numeric_limits<Runtime::Ui::UiScalar>::min() / 2),
                           static_cast<float>(std::numeric_limits<Runtime::Ui::UiScalar>::max() / 2)));
        }

        /** @brief Add one bounded workspace guide without touching authored layout. */
        bool AddPreviewGuide(UiCanvasPreviewState &state, const ImVec2 mouse, const ImVec2 origin, const float scale) {
            if (ImGui::GetIO().KeyCtrl && state.horizontalGuideCount < state.horizontalGuides.size()) {
                state.horizontalGuides[state.horizontalGuideCount++] = PreviewLogicalDelta(mouse.y - origin.y, scale);
                return true;
            }
            if (!ImGui::GetIO().KeyCtrl && state.verticalGuideCount < state.verticalGuides.size()) {
                state.verticalGuides[state.verticalGuideCount++] = PreviewLogicalDelta(mouse.x - origin.x, scale);
                return true;
            }
            return false;
        }

        /** @brief Apply a completed pan with saturating session coordinates. */
        void OffsetPreviewPan(UiCanvasPreviewState &state, const Runtime::Ui::UiLogicalPoint delta) {
            const auto offset = [](const auto value, const auto change) {
                return static_cast<Runtime::Ui::UiScalar>(
                    std::clamp(static_cast<std::int64_t>(value) + change,
                               static_cast<std::int64_t>(std::numeric_limits<Runtime::Ui::UiScalar>::min()),
                               static_cast<std::int64_t>(std::numeric_limits<Runtime::Ui::UiScalar>::max())));
            };
            state.pan = {offset(state.pan.x, delta.x), offset(state.pan.y, delta.y)};
        }
    }  // namespace

    /** @brief Holds the pending frame result alongside the inspector in one view allocation. */
    struct UiCanvasDocumentView::PresentationState final {
        UiCanvasInspectorPanel inspector;
        std::optional<UiCanvasWorkspaceAction> action;
    };

    /** @copydoc UiCanvasDocumentView::UiCanvasDocumentView */
    UiCanvasDocumentView::UiCanvasDocumentView(const EditorGuiContext &context)
        : m_context(context), m_presentation(std::make_unique<PresentationState>()) {}

    UiCanvasDocumentView::~UiCanvasDocumentView() = default;

    /** @copydoc UiCanvasDocumentView::StageWorkspaceAction */
    void UiCanvasDocumentView::StageWorkspaceAction(UiCanvasWorkspaceAction &&action) const {
        m_presentation->action.emplace(std::move(action));
    }

    /** @copydoc UiCanvasDocumentView::TakeWorkspaceAction */
    UiCanvasWorkspaceAction UiCanvasDocumentView::TakeWorkspaceAction() {
        if (!m_presentation->action)
            return {};
        auto action = std::move(*m_presentation->action);
        m_presentation->action.reset();
        return action;
    }

    /** @copydoc UiCanvasDocumentView::CancelGesture */
    void UiCanvasDocumentView::CancelGesture() const noexcept {
        m_gesture.reset();
    }

    /** @copydoc UiCanvasDocumentView::Reset */
    void UiCanvasDocumentView::Reset() const noexcept {
        CancelGesture();
        m_presentation->inspector.Clear();
        m_presentation->action.reset();
    }

    /** @copydoc UiCanvasDocumentView::HandlePress */
    void UiCanvasDocumentView::HandlePress(const UiCanvasWorkspaceDocument &document, const ImVec2 viewportExtent, const ImVec2 origin,
                                           const ImVec2 pickEnd, const float scale, const bool changed,
                                           UiCanvasWorkspaceAction &output) const {
        if (changed || !ImGui::IsItemHovered())
            return;
        const auto mouse = ImGui::GetIO().MousePos;
        const auto capture = [&](const bool pan) {
            m_gesture = Gesture{document.identity.instance,
                                document.state,
                                document.selection,
                                document.selectionRevision,
                                mouse,
                                viewportExtent,
                                origin,
                                scale,
                                document.preview.state,
                                pan};
        };
        if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle)) {
            capture(true);
            return;
        }
        if (!ImGui::IsMouseClicked(ImGuiMouseButton_Left))
            return;
        if (ImGui::GetIO().KeyShift) {
            if (auto state = document.preview.state; AddPreviewGuide(state, mouse, origin, scale)) {
                output.kind = UiCanvasActionKind::UpdatePreview;
                output.preview = state;
            }
            return;
        }
        // Runtime screen picking requires both physical safe content and logical canvas coverage.
        if (mouse.x < origin.x || mouse.y < origin.y || mouse.x >= pickEnd.x || mouse.y >= pickEnd.y)
            return;
        const auto &boxes = document.preview.layout->boxes;
        const auto hit = std::find_if(boxes.rbegin(), boxes.rend(), [&](const auto &box) {
            const float x = origin.x + static_cast<float>(box.hitTest.origin.x) * scale;
            const float y = origin.y + static_cast<float>(box.hitTest.origin.y) * scale;
            return mouse.x >= x && mouse.y >= y && mouse.x < x + static_cast<float>(box.hitTest.extent.width) * scale &&
                   mouse.y < y + static_cast<float>(box.hitTest.extent.height) * scale;
        });
        if (hit == boxes.rend())
            return;
        if (hit->element != document.selection) {
            output.kind = UiCanvasActionKind::Select;
            output.element = hit->element;
        } else if (document.preview.state.tool != UiCanvasLayoutTool::Select)
            capture(false);
    }

    /** @copydoc UiCanvasDocumentView::FinishGesture */
    void UiCanvasDocumentView::FinishGesture(const UiCanvasWorkspaceDocument &document, UiCanvasWorkspaceAction &output) const {
        if (!m_gesture || !ImGui::IsMouseReleased(m_gesture->pan ? ImGuiMouseButton_Middle : ImGuiMouseButton_Left))
            return;
        const auto gesture = *m_gesture;
        m_gesture.reset();
        const auto mouse = ImGui::GetIO().MousePos;
        if (mouse.x == gesture.start.x && mouse.y == gesture.start.y)
            return;
        output.kind = UiCanvasActionKind::CommitLayout;
        output.element = gesture.element;
        output.selectionRevision = gesture.selectionRevision;
        output.layoutDelta = {PreviewLogicalDelta(mouse.x - gesture.start.x, gesture.scale),
                              PreviewLogicalDelta(mouse.y - gesture.start.y, gesture.scale)};
        if (gesture.pan) {
            auto state = document.preview.state;
            OffsetPreviewPan(state, output.layoutDelta);
            output.kind = UiCanvasActionKind::UpdatePreview;
            output.preview = state;
        }
    }

    /** @copydoc UiCanvasDocumentView::DrawPreview */
    bool UiCanvasDocumentView::DrawPreview(const UiCanvasWorkspaceDocument &document, UiCanvasWorkspaceAction &output) const {
        auto state = document.preview.state;
        const auto label = [&](const char *key) {
            return m_context.localization.Get("editor", key).c_str();
        };
        const bool changed = DrawPreviewControls(m_context, state);
        if (changed) {
            output.kind = UiCanvasActionKind::UpdatePreview;
            output.preview = state;
            m_gesture.reset();
        }
        if (document.preview.diagnostic || !document.preview.layout || !document.preview.layout->canvas.IsValid()) {
            Ui::ErrorText(label("workspace.ui_canvas.preview.unavailable"), m_context.theme.fonts);
            if (const auto &problem = document.preview.problem) {
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, problem->code.Value().c_str(), Theme::Muted(), m_context.theme.fonts);
                if (const auto element = document.preview.ProblemElement(); element.IsValid()) {
                    const auto target = document.preview.problemStyleProperty;
                    const auto *action = target.IsValid() ? "workspace.ui_canvas.preview.inspect_problem_property"
                                                          : "workspace.ui_canvas.preview.inspect_problem_element";
                    if (Ui::Button({.label = Text(m_context, action).c_str(), .font = m_context.theme.fonts.sans})) {
                        output.kind = UiCanvasActionKind::Select;
                        output.element = element;
                        m_gesture.reset();
                        return true;
                    }
                }
            }
            m_gesture.reset();
            return false;
        }
        Ui::WrappedText(ImGui::GetContentRegionAvail().x, label("workspace.ui_canvas.preview.hint"), Theme::Muted(), m_context.theme.fonts);
        // Wrapped controls may exhaust a narrow pane; retain a scrollable preview instead of removing its interaction surface.
        const auto &tokens = Theme::GetActiveTokens();
        const float minimumHeight = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Medium).minimumHeight * 4;
        const float height = std::max(minimumHeight, ImGui::GetContentRegionAvail().y * 0.45F);
        const auto viewportExtent = ImGui::GetWindowSize();
        if (!ImGui::BeginChild("canvas_preview", {0, height})) {
            ImGui::EndChild();
            return false;
        }
        const auto start = ImGui::GetCursorScreenPos();
        const auto available = ImGui::GetContentRegionAvail();
        const auto geometry = DrawPreviewGeometry(document, start, available);
        ImGui::InvisibleButton("canvas_interaction", available);
        if (m_gesture &&
            (!ImGui::IsMousePosValid() || m_gesture->document != document.identity.instance || m_gesture->state != document.state ||
             m_gesture->element != document.selection || m_gesture->selectionRevision != document.selectionRevision ||
             m_gesture->presentation != state || m_gesture->scale != geometry.scale || m_gesture->viewportExtent.x != viewportExtent.x ||
             m_gesture->viewportExtent.y != viewportExtent.y || m_gesture->origin.x != geometry.origin.x ||
             m_gesture->origin.y != geometry.origin.y || ImGui::IsKeyPressed(ImGuiKey_Escape)))
            m_gesture.reset();
        HandlePress(document, viewportExtent, geometry.origin, geometry.pickEnd, geometry.scale, changed, output);
        FinishGesture(document, output);
        ImGui::EndChild();
        return false;
    }

    /** @copydoc UiCanvasDocumentView::Draw */
    bool UiCanvasDocumentView::Draw(const UiCanvasWorkspaceDocument *document, UiCanvasWorkspaceAction &outCommand) const {
        if (!document) {
            Reset();
            return false;
        }
        ImGui::PushID(static_cast<int>(document->identity.instance.Value()));
        DrawToolbar(m_context, *document, outCommand);
        DrawPalette(m_context, *document, outCommand);
        const bool inspectProblem = DrawPreview(*document, outCommand);
        const auto problemElement = outCommand.element;
        const float available = ImGui::GetContentRegionAvail().x;
        if (const float minimumColumn = ImGui::CalcTextSize(Text(m_context, "workspace.ui_inspector.title").c_str()).x +
                                        Theme::GetActiveTokens().spacing.propertyRowGap * 2;
            available >= minimumColumn * 2 &&
            ImGui::BeginTable("ui_canvas_inspector_split", 2, ImGuiTableFlags_Resizable | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableNextColumn();
            DrawHierarchy(m_context, *document, outCommand);
            ImGui::TableNextColumn();
            if (ImGui::BeginChild("ui_inspector"))
                m_presentation->inspector.Draw(*document, m_context, outCommand);
            ImGui::EndChild();
            ImGui::EndTable();
        } else {
            DrawHierarchy(m_context, *document, outCommand, ImGui::GetContentRegionAvail().y * 0.35F);
            if (ImGui::BeginChild("ui_inspector"))
                m_presentation->inspector.Draw(*document, m_context, outCommand);
            ImGui::EndChild();
        }
        ImGui::PopID();
        if (inspectProblem && outCommand.kind == UiCanvasActionKind::Select && outCommand.element == problemElement)
            m_presentation->inspector.QueueProblemFocus(*document, problemElement);
        if (outCommand.kind != UiCanvasActionKind::None) {
            outCommand.document = document->identity.instance;
            outCommand.state = document->state;
        }
        return true;
    }
}  // namespace Horo::Editor
