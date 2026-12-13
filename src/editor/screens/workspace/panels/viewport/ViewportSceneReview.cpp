#include "ViewportSceneReview.h"

#include "EditorUiLabelWrap.h"
#include "Horo/Editor/EditorTheme.h"
#include "Horo/Editor/EditorUiComponents.h"
#include "Horo/Editor/EditorUiLayout.h"
#include "Horo/Editor/Localization/ILocalizationService.h"

#include <algorithm>
#include <format>
#include <limits>

namespace Horo::Editor {
    namespace {
        /** @brief Keeps a localized review action legible and its keyboard identity stable across wrapping. */
        bool DrawReviewAction(const ILocalizationService &localization, const char *key, const Theme::Fonts &fonts) {
            const auto &label = localization.GetScoped("editor", "workspace.viewport.agent_review", key);
            const auto &tokens = Theme::GetActiveTokens();
            const auto &metrics = DesignSystem::MetricsFor(tokens, Ui::ComponentSize::Medium);
            const float available = std::max(1.0F, ImGui::GetContentRegionAvail().x);
            const auto layout = [&] {
                const Theme::ScopedTextStyle text{fonts.sans, metrics.fontSize, Theme::FontPx::Sans};
                return Ui::MeasureWrappedButtonLabel(label, key, available, metrics, available);
            }();
            return Ui::Button({.label = layout.label.c_str(),
                               .size = {0, layout.height / tokens.sizes.uiScale},
                               .font = fonts.sans,
                               .style = {.width = Ui::StyleWidth::FillAvailable}});
        }

        /** @brief Formats an authored vector for the text alternative to a spatial preview. */
        std::string ReviewValue(const Math::Vec3 &value) {
            return std::format("({}, {}, {})", value.x, value.y, value.z);
        }

        /** @brief Keeps rotations in the same XYZW representation as the proposed operation. */
        std::string ReviewValue(const Math::Quaternion &value) {
            return std::format("({}, {}, {}, {})", value.x, value.y, value.z, value.w);
        }

        /** @brief Writes one changed property without asking the user to infer it from the rendered pose. */
        template <class Value>
        void DrawReviewTransformChange(const AgentSceneReviewView::Transform &target, std::string_view key, const Value &before,
                                       const Value &after, const Theme::Fonts &fonts, const ILocalizationService &localization) {
            if (before == after)
                return;
            const auto oldValue = ReviewValue(before);
            const auto newValue = ReviewValue(after);
            const auto row =
                std::vformat(localization.Get("editor", key), std::make_format_args(target.name, target.object, oldValue, newValue));
            Ui::WrappedText(ImGui::GetContentRegionAvail().x, row, Theme::Text(), fonts);
        }

        /** @brief Writes the proposed changes in the review's shared scrolling region. */
        void DrawSceneReviewDetails(const AgentSceneReviewView &review, const Theme::Fonts &fonts,
                                    const ILocalizationService &localization) {
            const auto pattern = localization.Get("editor", "workspace.viewport.agent_review.rename");
            for (const auto &transform : review.transforms) {
                DrawReviewTransformChange(transform, "workspace.viewport.agent_review.position", transform.before.translation,
                                          transform.after.translation, fonts, localization);
                DrawReviewTransformChange(transform, "workspace.viewport.agent_review.rotation", transform.before.rotation,
                                          transform.after.rotation, fonts, localization);
                DrawReviewTransformChange(transform, "workspace.viewport.agent_review.scale", transform.before.scale, transform.after.scale,
                                          fonts, localization);
            }
            for (const auto &rename : review.renames) {
                const auto row = std::vformat(pattern, std::make_format_args(rename.before, rename.after, rename.object));
                ImGui::TextWrapped("%s", row.c_str());
            }
            const auto removalPattern = localization.Get("editor", "workspace.viewport.agent_review.remove");
            for (const auto &removal : review.removals) {
                const auto row = std::vformat(removalPattern, std::make_format_args(removal.name, removal.object));
                ImGui::TextWrapped("%s", row.c_str());
            }
            const auto &creationPattern = localization.Get("editor", "workspace.viewport.agent_review.create");
            for (const auto &creation : review.creations) {
                const auto &kind = creation.primitive ? localization.Get("editor", *creation.primitive)
                                                      : localization.Get("editor", "workspace.viewport.agent_review.empty_object");
                const auto &[position, rotation, scale] = creation.localTransform;
                const auto row = std::vformat(creationPattern, std::make_format_args(creation.name, creation.object, kind, position.x,
                                                                                     position.y, position.z, rotation.x, rotation.y,
                                                                                     rotation.z, rotation.w, scale.x, scale.y, scale.z));
                Ui::WrappedText(ImGui::GetContentRegionAvail().x, row, Theme::Text(), fonts);
            }
            for (const auto &light : review.lights) {
                const auto lightPattern = localization.Get("editor", light.enabled ? "workspace.viewport.agent_review.enable_light"
                                                                                   : "workspace.viewport.agent_review.disable_light");
                const auto row = std::vformat(lightPattern, std::make_format_args(light.name, light.object));
                ImGui::TextWrapped("%s", row.c_str());
            }
        }
    }  // namespace

    /** @copydoc DrawViewportSceneReview */
    std::optional<AgentSceneReviewDecision> DrawViewportSceneReview(const AgentSceneReviewView &review,
                                                                    ViewportSceneReviewScrollState &scrollState, const Theme::Fonts &fonts,
                                                                    const ILocalizationService &localization) {
        if (scrollState.reviewId != review.id || scrollState.workspaceIdentity != review.workspaceIdentity) {
            scrollState.workspaceIdentity = review.workspaceIdentity;
            scrollState.reviewId = review.id;
            ImGui::SetNextWindowScroll({-1.0F, 0.0F});
        }
        constexpr float MaximumReviewHeightFraction = 0.75F;
        const auto availableHeight = ImGui::GetContentRegionAvail().y;
        const auto preferredHeight = availableHeight * MaximumReviewHeightFraction;
        const auto &control = DesignSystem::MetricsFor(Theme::GetActiveTokens(), Ui::ComponentSize::Medium);
        // A strip shorter than the scaled toolbar and status controls is unavailable as a usable viewport.
        const auto maximumHeight =
            std::max(1.0F, availableHeight - preferredHeight < 2.0F * control.minimumHeight ? availableHeight : preferredHeight);
        ImGui::SetNextWindowSizeConstraints({0.0F, 0.0F}, {std::numeric_limits<float>::max(), maximumHeight});
        const Ui::ScopedContentRegion region({.id = "##SceneReview", .autoHeight = true});
        if (!region.IsVisible())
            return std::nullopt;
        const auto summary =
            std::vformat(localization.Get("editor", "workspace.viewport.agent_review.summary"), std::make_format_args(review.objectCount));
        ImGui::TextWrapped("%s", summary.c_str());
        if (review.requiresSpatialWarning)
            ImGui::TextWrapped("%s", localization.Get("editor", "workspace.viewport.agent_review.spatial_warning").c_str());
        if (review.requiresCameraWarning)
            Ui::WrappedText(ImGui::GetContentRegionAvail().x,
                            localization.Get("editor", "workspace.local_agent.xr_edit_plan_camera_warning"), Theme::ConsoleWarning(),
                            fonts);
        const bool removesObjects = !review.removals.empty();
        if (removesObjects)
            ImGui::TextWrapped("%s", localization.Get("editor", "workspace.viewport.agent_review.removal_warning").c_str());
        if (!review.transforms.empty() || !review.creations.empty()) {
            const auto key = review.hasSpatialPreview ? "workspace.viewport.agent_review.preview_legend"
                                                      : "workspace.viewport.agent_review.preview_unavailable";
            ImGui::TextWrapped("%s", localization.Get("editor", key).c_str());
        }
        DrawSceneReviewDetails(review, fonts, localization);
        const bool confirmImpact = (review.requiresSpatialWarning || removesObjects) && !review.impactConfirmed;
        // The warning at the top may be offscreen when keyboard navigation reaches the decision.
        const auto confirmationKey = removesObjects ? "confirm_removal_impact" : "confirm_spatial_impact";
        const auto actionKey = review.requiresCameraWarning ? (confirmImpact ? "confirm_camera_impact" : "apply_camera_changes")
                                                            : (confirmImpact ? confirmationKey : "apply");
        // Pending navigation input belongs to the review and workspace that presented the button.
        ImGui::PushID(review.workspaceIdentity.c_str());
        ImGui::PushID(static_cast<int>(review.id >> 32U));
        ImGui::PushID(static_cast<int>(review.id & 0xffffffffU));
        const bool approved = DrawReviewAction(localization, actionKey, fonts);
        const bool rejected = DrawReviewAction(localization, "discard", fonts);
        ImGui::PopID();
        ImGui::PopID();
        ImGui::PopID();
        if (!approved && !rejected)
            return std::nullopt;
        using enum AgentSceneReviewDecision::Action;
        const auto action = confirmImpact ? ConfirmImpact : Apply;
        return AgentSceneReviewDecision{review.id, rejected ? Discard : action, review.workspaceIdentity};
    }
}  // namespace Horo::Editor
