#include "AccessibilityContrastView.h"

#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"

#include <algorithm>
#include <charconv>
#include <imgui.h>
#include <new>
#include <optional>
#include <utility>

namespace Horo::Editor {
    namespace {
        /** @brief Parses an entire fixed opaque color draft, including its final terminator. */
        std::optional<Accessibility::SrgbColor> ParseColor(const std::array<char, 8> &draft) noexcept {
            if (draft.front() != '#' || draft.back() != '\0')
                return std::nullopt;
            std::uint32_t packed{};
            const auto parsed = std::from_chars(draft.data() + 1, draft.data() + 7, packed, 16);
            if (parsed.ec != std::errc{} || parsed.ptr != draft.data() + 7)
                return std::nullopt;
            return Accessibility::SrgbColor{((packed >> 16) & 255) / 255.0, ((packed >> 8) & 255) / 255.0, (packed & 255) / 255.0};
        }

        /** @brief Requires an actual opaque normalized color; compositing remains with the caller. */
        bool IsOpaque(const ImVec4 &color) noexcept {
            return color.w == 1.0F && Accessibility::SrgbColor{color.x, color.y, color.z}.IsValid();
        }

    }  // namespace

    /** @copydoc ContrastInspectionDraft::Evaluate */
    Result<Accessibility::TextContrast> ContrastInspectionDraft::Evaluate() const {
        const auto text = ParseColor(foreground);
        const auto surface = ParseColor(background);
        if (!text || !surface)
            return Result<Accessibility::TextContrast>::Failure(MakeError(Accessibility::ContrastErrors::InvalidColor));
        return Accessibility::EvaluateTextContrast(*text, *surface, size);
    }

    /** @copydoc EvaluateOpaqueContrastPair */
    Result<Accessibility::TextContrast> EvaluateOpaqueContrastPair(const ImVec4 &text, const ImVec4 &surface,
                                                                   const Accessibility::ContrastTextSize size) {
        if (!IsOpaque(text) || !IsOpaque(surface))
            return Result<Accessibility::TextContrast>::Failure(MakeError(Accessibility::ContrastErrors::InvalidColor));
        return Accessibility::EvaluateTextContrast({text.x, text.y, text.z}, {surface.x, surface.y, surface.z}, size);
    }

    /** @copydoc EvaluateThemeContrastPair */
    Result<Accessibility::TextContrast> EvaluateThemeContrastPair(const ThemeContrastPair pair,
                                                                  const Accessibility::ContrastTextSize size) {
        // Native colors and Theme::U32 both apply style alpha at draw time, after the raw color lookup.
        if (!ImGui::GetCurrentContext() || ImGui::GetStyle().Alpha != 1.0F)
            return Result<Accessibility::TextContrast>::Failure(MakeError(Accessibility::ContrastErrors::InvalidColor));
        switch (pair) {
            case ThemeContrastPair::PrimaryRoot:
                return EvaluateOpaqueContrastPair(Theme::Text(), Theme::Bg0(), size);
            case ThemeContrastPair::PrimaryWindow:
                return EvaluateOpaqueContrastPair(Theme::Text(), Theme::Bg1(), size);
            case ThemeContrastPair::PrimaryPanel:
                return EvaluateOpaqueContrastPair(Theme::Text(), Theme::Bg2(), size);
            case ThemeContrastPair::PrimaryRaised:
                return EvaluateOpaqueContrastPair(Theme::Text(), Theme::Bg3(), size);
            case ThemeContrastPair::MutedRoot:
                return EvaluateOpaqueContrastPair(Theme::Muted(), Theme::Bg0(), size);
            case ThemeContrastPair::MutedPanel:
                return EvaluateOpaqueContrastPair(Theme::Muted(), Theme::Bg2(), size);
            case ThemeContrastPair::DimRaised:
                return EvaluateOpaqueContrastPair(Theme::Dim(), Theme::Bg3(), size);
            case ThemeContrastPair::NativeTextWindow:
                return EvaluateOpaqueContrastPair(ImGui::GetStyleColorVec4(ImGuiCol_Text), ImGui::GetStyleColorVec4(ImGuiCol_WindowBg),
                                                  size);
            case ThemeContrastPair::NativeTextPopup:
                return EvaluateOpaqueContrastPair(ImGui::GetStyleColorVec4(ImGuiCol_Text), ImGui::GetStyleColorVec4(ImGuiCol_PopupBg),
                                                  size);
            case ThemeContrastPair::NativeTextFrame:
                return EvaluateOpaqueContrastPair(ImGui::GetStyleColorVec4(ImGuiCol_Text), ImGui::GetStyleColorVec4(ImGuiCol_FrameBg),
                                                  size);
            case ThemeContrastPair::NativeDisabledWindow:
                return EvaluateOpaqueContrastPair(ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled),
                                                  ImGui::GetStyleColorVec4(ImGuiCol_WindowBg), size);
            default:
                return Result<Accessibility::TextContrast>::Failure(MakeError(Accessibility::ContrastErrors::InvalidColor));
        }
    }

    /** @copydoc EditorControlFocusHistory::Observe */
    void EditorControlFocusHistory::Observe(const std::uint64_t frame, const Detail::EditorControlMetadataRecord *focused, const bool named,
                                            const bool valueChanged) noexcept {
        if (frame <= lastFrame_)
            return;
        const bool consecutive = frame - lastFrame_ == 1;
        lastFrame_ = frame;
        const auto focus = focused ? Focus{focused->window, focused->item, named ? State::Named : State::Unnamed} : Focus{};
        // The first observation cannot reveal edits made before opt-in or across gaps in the panel's history.
        const bool changed = focused && consecutive && previous_ == focus && valueChanged;
        if (previous_ == focus && !changed)
            return;
        previous_ = focus;
        entries_[(oldest_ + count_) % Capacity] = {frame, focus.state, changed};
        if (count_ == Capacity)
            oldest_ = (oldest_ + 1) % Capacity;
        else
            ++count_;
    }

    /** @copydoc EditorControlFocusHistory::BreakContinuity */
    void EditorControlFocusHistory::BreakContinuity() noexcept {
        previous_.reset();
    }

    /** @copydoc EditorControlFocusHistory::Read */
    std::optional<EditorControlFocusHistory::Entry> EditorControlFocusHistory::Read(const std::size_t index) const noexcept {
        return index < count_ ? std::optional{entries_[(oldest_ + index) % Capacity]} : std::nullopt;
    }

    /** @copydoc AccessibilityContrastView::Withdraw */
    void AccessibilityContrastView::Withdraw(IAccessibilityColorPreview *preview) {
        if (preview && previewSelection_ != 0)
            static_cast<void>(preview->Request(std::nullopt));
        previewSelection_ = 0;
        previewRejected_ = false;
        ResetControlInspection();
    }

    /** @copydoc AccessibilityContrastView::DrawColorPreview */
    void AccessibilityContrastView::DrawColorPreview(const AccessibilityContrastContext &context) {
        if (!context.preview)
            return;
        using enum Accessibility::ColorblindMode;
        constexpr std::array modes{None, Protanopia, Deuteranopia, Tritanopia, Achromatopsia};
        const auto &localization = context.localization;
        const std::array labels{kTextScope.Text(localization, "preview_off").c_str(),
                                kTextScope.Text(localization, "preview_protanopia").c_str(),
                                kTextScope.Text(localization, "preview_deuteranopia").c_str(),
                                kTextScope.Text(localization, "preview_tritanopia").c_str(),
                                kTextScope.Text(localization, "preview_achromatopsia").c_str()};
        static_assert(labels.size() == modes.size());
        auto selection = previewSelection_;
        if (Ui::DrawComboPropRow(kTextScope.Text(localization, "preview_label").c_str(), "##ColorVisionPreview", selection, labels,
                                 context.fonts)) {
            const auto mode = modes[static_cast<std::size_t>(selection)];
            const auto preview = mode == None ? std::nullopt : std::optional{Accessibility::ColorblindSettings{.mode = mode}};
            previewRejected_ = context.preview->Request(preview).HasError();
            if (!previewRejected_)
                previewSelection_ = selection;
        }
        if (previewRejected_)
            ImGui::TextWrapped("%s", kTextScope.Text(localization, "preview_unavailable").c_str());
    }

    /** @copydoc AccessibilityContrastView::StartControlInspection */
    void AccessibilityContrastView::StartControlInspection() {
        inspectionStartFrame_ = ImGui::GetFrameCount();
        controlBinding_ = Detail::EditorControlMetadataCapture::CurrentBinding();
        controlCaptureUnavailable_ = false;
        if (controlBinding_.context)
            return;
        try {
            auto capture = std::make_unique<Detail::EditorControlMetadataCapture>();
            if (capture->Bind(ImGui::GetCurrentContext())) {
                controlBinding_ = Detail::EditorControlMetadataCapture::CurrentBinding();
                controlCapture_ = std::move(capture);
                return;
            }
        } catch (const std::bad_alloc &) {
            // The inspection is optional; allocation failure must leave the workspace usable.
        }
        controlCaptureUnavailable_ = true;
    }

    /** @copydoc AccessibilityContrastView::ResetControlInspection */
    void AccessibilityContrastView::ResetControlInspection() noexcept {
        controlCapture_.reset();
        controlBinding_ = {};
        focusHistory_ = {};
        controlCaptureUnavailable_ = false;
    }

    /** @copydoc AccessibilityContrastView::DrawControlInspection */
    void AccessibilityContrastView::DrawControlInspection(const AccessibilityContrastContext &context) {
        const auto &localization = context.localization;
        const auto action = controlBinding_.context ? "controls_stop" : "controls_start";
        const auto label = std::string{kTextScope.Text(localization, action).c_str()} + "###ControlInspectionToggle";
        if (Ui::Button({.label = label.c_str(), .font = context.fonts.sans})) {
            if (controlBinding_.context)
                ResetControlInspection();
            else
                StartControlInspection();
        }
        if (controlCaptureUnavailable_)
            ImGui::TextWrapped("%s", kTextScope.Text(localization, "controls_unavailable").c_str());
        if (controlBinding_.context) {
            if (Detail::EditorControlMetadataCapture::CurrentBinding() != controlBinding_) {
                ResetControlInspection();
                return;
            }
            DrawControlInspectionFrame(context, Detail::CurrentEditorControlMetadata());
            DrawControlFocusHistory(context);
        }
    }

    /** @copydoc AccessibilityContrastView::DrawControlInspectionFrame */
    void AccessibilityContrastView::DrawControlInspectionFrame(const AccessibilityContrastContext &context,
                                                               const Detail::EditorControlMetadataFrame &frame) {
        const auto &localization = context.localization;
        using enum Detail::EditorControlMetadataStatus;
        // Exclude both pre-opt-in host evidence and the frame in which inspection began.
        if (frame.status == NoFrame || ImGui::GetFrameCount() - inspectionStartFrame_ < 2) {
            ImGui::TextWrapped("%s", kTextScope.Text(localization, "controls_waiting").c_str());
            return;
        }
        if (frame.status != Complete) {
            focusHistory_.BreakContinuity();
            ImGui::TextWrapped("%s", kTextScope.Text(localization, "controls_incomplete").c_str());
            return;
        }

        ImGui::TextWrapped("%s %zu", kTextScope.Text(localization, "controls_observed").c_str(), frame.controls.size());
        ImGui::TextWrapped("%s %u", kTextScope.Text(localization, "controls_missing").c_str(), frame.missingNames);
        const auto focused = std::ranges::find_if(frame.controls, [](const Detail::EditorControlMetadataRecord &control) {
            return !control.clipped && control.state.Has(Runtime::Ui::UiAccessibilityStateFlag::Focused);
        });
        if (focused == frame.controls.end()) {
            focusHistory_.Observe(frame.sequence, nullptr, false);
            return;
        }
        const auto name = frame.Text(focused->name);
        focusHistory_.Observe(frame.sequence, std::to_address(focused), !name.empty(), frame.focusedValueChanged);
        if (name.empty())
            ImGui::TextWrapped("%s", kTextScope.Text(localization, "controls_focus_unnamed").c_str());
        else
            ImGui::TextWrapped("%s %.*s", kTextScope.Text(localization, "controls_focus").c_str(), static_cast<int>(name.size()),
                               name.data());
    }

    /** @copydoc AccessibilityContrastView::DrawControlFocusHistory */
    void AccessibilityContrastView::DrawControlFocusHistory(const AccessibilityContrastContext &context) const {
        if (focusHistory_.Size() == 0)
            return;
        const auto &localization = context.localization;
        ImGui::TextWrapped("%s", kTextScope.Text(localization, "controls_focus_history").c_str());
        constexpr std::array labels{"controls_history_no_focus", "controls_history_named", "controls_focus_unnamed"};
        for (std::size_t index = 0; index < focusHistory_.Size(); ++index) {
            const auto entry = focusHistory_.Read(index).value();
            const auto key = entry.valueChanged ? "controls_history_value_changed" : labels[static_cast<std::size_t>(entry.state)];
            ImGui::TextWrapped("%llu %s", static_cast<unsigned long long>(entry.frame), kTextScope.Text(localization, key).c_str());
        }
    }

    /** @copydoc AccessibilityContrastView::DrawIcon */
    void AccessibilityContrastView::DrawIcon(ImDrawList *drawList, const ImVec2 &position, const ImVec2 &size, const ImU32 color) {
        const ImVec2 center{position.x + size.x * 0.5F, position.y + size.y * 0.5F};
        drawList->AddCircle(center, size.x * 0.3F, color, 20, 2.0F);
        drawList->AddLine({center.x, center.y - size.y * 0.3F}, {center.x, center.y + size.y * 0.3F}, color, 2.0F);
    }

    /** @copydoc AccessibilityContrastView::DrawThemePairSelection */
    void AccessibilityContrastView::DrawThemePairSelection(const AccessibilityContrastContext &context) {
        const auto &localization = context.localization;
        ImGui::TextWrapped("%s", kTextScope.Text(localization, "theme_hint").c_str());
        const std::array labels{kTextScope.Text(localization, "pair_primary_root").c_str(),
                                kTextScope.Text(localization, "pair_primary_window").c_str(),
                                kTextScope.Text(localization, "pair_primary_panel").c_str(),
                                kTextScope.Text(localization, "pair_primary_raised").c_str(),
                                kTextScope.Text(localization, "pair_muted_root").c_str(),
                                kTextScope.Text(localization, "pair_muted_panel").c_str(),
                                kTextScope.Text(localization, "pair_dim_raised").c_str(),
                                kTextScope.Text(localization, "pair_native_window").c_str(),
                                kTextScope.Text(localization, "pair_native_popup").c_str(),
                                kTextScope.Text(localization, "pair_native_frame").c_str(),
                                kTextScope.Text(localization, "pair_native_disabled").c_str()};
        static_assert(labels.size() == static_cast<std::size_t>(ThemeContrastPair::Count));
        int selection = static_cast<int>(themePair_);
        const auto &selectionLabel = kTextScope.Text(context.localization, "pair_label");
        ImGui::TextWrapped("%s", selectionLabel.c_str());
        if (Ui::ComboControl(selectionLabel.c_str(), "##ContrastThemePair", &selection, labels.data(), static_cast<int>(labels.size()),
                             context.fonts))
            themePair_ = static_cast<ThemeContrastPair>(selection);
    }

    /** @copydoc AccessibilityContrastView::Draw */
    void AccessibilityContrastView::Draw(const ImVec2 &size, const AccessibilityContrastContext &context) {
        ImGui::BeginChild("##ContrastInspection", size, false, ImGuiWindowFlags_NoSavedSettings);
        ImGui::TextWrapped("%s", kTextScope.Text(context.localization, "scope").c_str());
        const std::array sourceLabels{kTextScope.Text(context.localization, "custom").c_str(),
                                      kTextScope.Text(context.localization, "theme").c_str()};
        int source = inspectTheme_ ? 1 : 0;
        const auto &sourceLabel = kTextScope.Text(context.localization, "source_label");
        ImGui::TextWrapped("%s", sourceLabel.c_str());
        if (Ui::ComboControl(sourceLabel.c_str(), "##ContrastSource", &source, sourceLabels.data(), static_cast<int>(sourceLabels.size()),
                             context.fonts))
            inspectTheme_ = source == 1;
        if (!inspectTheme_) {
            const auto color = [&](const char *key, const char *id, auto &draft) {
                const auto &label = kTextScope.Text(context.localization, key);
                ImGui::TextWrapped("%s", label.c_str());
                static_cast<void>(Ui::ColorHexControl(label.c_str(), id, draft.data(), draft.size(), context.fonts));
            };
            color("foreground", "##ContrastForeground", draft_.foreground);
            color("background", "##ContrastBackground", draft_.background);
        } else {
            DrawThemePairSelection(context);
        }
        const std::array labels{kTextScope.Text(context.localization, "standard").c_str(),
                                kTextScope.Text(context.localization, "large").c_str()};
        int category = static_cast<int>(draft_.size);
        const auto &categoryLabel = kTextScope.Text(context.localization, "category_label");
        ImGui::TextWrapped("%s", categoryLabel.c_str());
        if (Ui::ComboControl(categoryLabel.c_str(), "##ContrastTextCategory", &category, labels.data(), static_cast<int>(labels.size()),
                             context.fonts))
            draft_.size = static_cast<Accessibility::ContrastTextSize>(category);
        ImGui::TextWrapped("%s", kTextScope.Text(context.localization, "large_hint").c_str());
        const auto result = inspectTheme_ ? EvaluateThemeContrastPair(themePair_, draft_.size) : draft_.Evaluate();
        if (result.HasError()) {
            ImGui::TextWrapped("%s", kTextScope.Text(context.localization, inspectTheme_ ? "needs_composition" : "invalid").c_str());
        } else {
            ImGui::Text("%s: %.6f:1", kTextScope.Text(context.localization, "ratio").c_str(), result.Value().ratio);
            ImGui::Text("AA: %s", kTextScope.Text(context.localization, result.Value().meetsAA ? "pass" : "fail").c_str());
            ImGui::Text("AAA: %s", kTextScope.Text(context.localization, result.Value().meetsAAA ? "pass" : "fail").c_str());
        }
        DrawColorPreview(context);
        ImGui::Separator();
        DrawControlInspection(context);
        ImGui::EndChild();
    }
}  // namespace Horo::Editor
