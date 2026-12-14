#pragma once

/** @file InspectorContributionPresentation.h @brief Shared-control rendering of an admitted Inspector contribution. */
#include "Horo/Extensions/EditorUiForm.h"

#include <array>
#include <cstddef>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace Horo::Editor {
    class ILocalizationService;

    namespace Theme {
        struct Fonts;
    }

    /** @brief Display state derived from an exact matched declaration and the selected authored values. */
    struct InspectorContributionFieldView final {
        bool bound{};
        bool editable{};
        bool mixed{};
    };

    /** @brief Captured form and local drafts for the current attachment and selection revisions. */
    struct InspectorContributionDraft final {
        Extensions::EditorUiForm form;
        std::array<std::string, 256> buffers;
        std::array<InspectorContributionFieldView, 256> fields{};
        std::vector<std::pair<std::size_t, Extensions::EditorUiScalarState>> scalars;
        std::optional<Extensions::EditorUiRenderSnapshot> render;
        float preparedWidth{};
        std::array<std::size_t, 256> order{};
        bool invalidValue{};
    };

    /** @brief A request to review and grant presentation to the displayed declaration. */
    struct InspectorContributionApprovalIntent final {};

    /** @brief One typed edit to a declared node of the current form. */
    struct InspectorContributionEditIntent final {
        const Extensions::EditorUiId &node;
        Extensions::EditorUiValue value;
    };

    /** @brief Synchronous gesture from the displayed form, whose node reference lives for the draw. */
    using InspectorContributionIntent = std::variant<InspectorContributionApprovalIntent, InspectorContributionEditIntent>;

    /** @brief Adapter response to a gesture, used to retain or update visible validation feedback. */
    enum class InspectorContributionResult {
        Ignored,
        Accepted,
        InvalidValue
    };

    /** @brief Receives a gesture within the draw without keeping its borrowed node. */
    using InspectorContributionIntentSink = std::function<InspectorContributionResult(InspectorContributionIntent)>;

    /** @brief Presentation data and native interaction gates borrowed only for this form's draw. */
    struct InspectorContributionFrame final {
        const Extensions::EditorThemeFrame &theme;
        const Theme::Fonts &fonts;
        const ILocalizationService &localization;
        const std::function<const char *(const Extensions::EditorUiText &)> text; /**< Returns a terminated borrowed string. */
        const std::string &provider;
        const std::string &surface;
        const std::string &behavior;
        std::span<const std::string> coveredFields;
        bool approved{};
        bool enabled{};
        bool inputAdmitted{};
        bool commandAvailable{};
    };

    /**
     * @brief Discards custom scalar drafts when the owning surface is withdrawn.
     * @param draft Captured form and its local preview.
     */
    void ResetInspectorContributionPreview(InspectorContributionDraft &draft) noexcept;

    /**
     * @brief Prepares layout at the current available width before the panel suppresses generic fields.
     * @param draft Captured form and its cached render snapshot.
     * @param theme Current immutable editor theme.
     * @param inputAdmitted Whether the workspace and behavior permit input.
     * @return True when the validated form can render with the current geometry.
     * @pre The caller has admitted the contribution and entered its native GUI window.
     */
    [[nodiscard]] bool PrepareInspectorContribution(InspectorContributionDraft &draft, const Extensions::EditorThemeFrame &theme,
                                                    bool inputAdmitted);

    /**
     * @brief Draws the admitted form or its approval prompt using shared controls.
     * @param draft Form and native input state owned by the attached panel.
     * @param frame Borrowed view of current presentation and input gates.
     * @param emit Synchronous recipient of approval and edit gestures.
     * @pre The caller has scoped native identity to the provider, surface and owner epoch.
     */
    void DrawInspectorContribution(InspectorContributionDraft &draft, const InspectorContributionFrame &frame,
                                   const InspectorContributionIntentSink &emit);
}  // namespace Horo::Editor
