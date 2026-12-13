#include "Horo/Runtime/Ui/UiVisualAccessibility.h"

#include "Horo/Runtime/Ui/UiErrors.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace Horo::Runtime::Ui::UiErrors {
    /** @copydoc VisualAccessibilityInvalid */
    const ErrorCodeDescriptor VisualAccessibilityInvalid{ErrorDomainId{"horo.runtime_ui"},
                                                         ErrorCode{"runtime_ui.visual_accessibility.invalid"},
                                                         ErrorSeverity::Error,
                                                         "UI accessibility preferences or text size are invalid.",
                                                         "Compose UI visual settings and use finite readable sizes within the scale range.",
                                                         false,
                                                         false};
}  // namespace Horo::Runtime::Ui::UiErrors

namespace Horo::Runtime::Ui {
    namespace {
        constexpr std::int64_t UiScaleUnit = 1000;
        constexpr SettingIntegerRange UiScaleRange{UiScaleUnit / 2, 3 * UiScaleUnit};

        /** @brief Inert UI-owned keys, initialized before frame capture by explicit contribution composition. */
        const std::array<SettingKey, 2> &Keys() {
            static const std::array<SettingKey, 2> keys{SettingKey{"accessibility.visual.ui.ui_scale"},
                                                        SettingKey{"accessibility.visual.ui.high_contrast"}};
            return keys;
        }
    }  // namespace

    /** @copydoc UiVisualPresentationPolicy::ValidateReplacement */
    Result<void> UiVisualPresentationPolicy::ValidateReplacement(const UiVisualPresentationPolicy &current) const {
        if (revision == 0 || !scale.IsValid() || 2 * scale.numerator < scale.denominator || scale.numerator > 3 * scale.denominator ||
            minimumControlTargetDips > MaximumUiAccessibleTargetDips || (revision == current.revision && *this != current))
            return Result<void>::Failure(MakeError(UiErrors::VisualAccessibilityInvalid));
        if (revision < current.revision)
            return Result<void>::Failure(MakeError(UiErrors::RevisionStale));
        return Result<void>::Success();
    }

    /** @copydoc MakeUiVisualAccessibilityContribution */
    ModuleConfigurationContribution MakeUiVisualAccessibilityContribution() {
        ModuleConfigurationContribution contribution{.module = ModuleId{"horo.runtime.ui.accessibility"},
                                                     .ownerPrefix = "accessibility.visual.ui"};
        const auto &keys = Keys();
        for (std::size_t i = 0; i < keys.size(); ++i) {
            const SettingValue value = i == 0 ? SettingValue{UiScaleUnit} : SettingValue{false};
            contribution.settings.push_back(
                {keys[i], i == 0 ? SettingValueType::Integer : SettingValueType::Boolean, value, SettingScope::User,
                 ReloadPolicy::NextFrame, SettingSensitivity::Public,
                 ConfigurationSourcePolicy{ConfigurationSourceMask::User | ConfigurationSourceMask::Session |
                                               ConfigurationSourceMask::Invocation | ConfigurationSourceMask::PackagedProfile,
                                           false},
                 false, i == 0 ? SettingValidation{UiScaleRange} : SettingValidation{}});
        }
        return contribution;
    }

    /** @copydoc UiVisualAccessibilitySnapshot::Capture */
    Result<UiVisualAccessibilitySnapshot> UiVisualAccessibilitySnapshot::Capture(ConfigurationSnapshot snapshot) {
        const auto &keys = Keys();
        const auto *scaleEntry = snapshot.FindResolved(keys[0]);
        const auto *contrastEntry = snapshot.FindResolved(keys[1]);
        const auto *scale = scaleEntry ? std::get_if<std::int64_t>(&scaleEntry->value) : nullptr;
        const auto *contrast = contrastEntry ? std::get_if<bool>(&contrastEntry->value) : nullptr;
        if (!scale || !contrast || *scale < UiScaleRange.minimum || *scale > UiScaleRange.maximum)
            return Result<UiVisualAccessibilitySnapshot>::Failure(MakeError(UiErrors::VisualAccessibilityInvalid));
        const auto divisor = std::gcd(*scale, UiScaleUnit);
        const UiCanvasScaleFactor multiplier{static_cast<std::uint32_t>(*scale / divisor),
                                             static_cast<std::uint32_t>(UiScaleUnit / divisor)};
        return Result<UiVisualAccessibilitySnapshot>::Success(UiVisualAccessibilitySnapshot{std::move(snapshot), multiplier, *contrast});
    }

    /** @copydoc UiVisualAccessibilitySnapshot::UiVisualAccessibilitySnapshot */
    UiVisualAccessibilitySnapshot::UiVisualAccessibilitySnapshot(ConfigurationSnapshot snapshot, const UiCanvasScaleFactor scale,
                                                                 const bool highContrast) noexcept
        : snapshot_(std::move(snapshot)), scale_(scale), highContrast_(highContrast) {}

    /** @copydoc UiVisualAccessibilitySnapshot::UiScale */
    float UiVisualAccessibilitySnapshot::UiScale() const noexcept {
        return static_cast<float>(scale_.numerator) / static_cast<float>(scale_.denominator);
    }

    /** @copydoc UiVisualAccessibilitySnapshot::ScaleFactor */
    UiCanvasScaleFactor UiVisualAccessibilitySnapshot::ScaleFactor() const noexcept {
        return scale_;
    }

    /** @copydoc UiVisualAccessibilitySnapshot::HighContrast */
    bool UiVisualAccessibilitySnapshot::HighContrast() const noexcept {
        return highContrast_;
    }

    /** @copydoc UiVisualAccessibilitySnapshot::Revision */
    ConfigurationRevision UiVisualAccessibilitySnapshot::Revision() const noexcept {
        return snapshot_.Revision();
    }

    /** @copydoc UiVisualAccessibilitySnapshot::TextSize */
    Result<float> UiVisualAccessibilitySnapshot::TextSize(const float authoredDips) const {
        if (!std::isfinite(authoredDips) || authoredDips <= 0 || authoredDips > std::numeric_limits<float>::max() / 3)
            return Result<float>::Failure(MakeError(UiErrors::VisualAccessibilityInvalid));
        return Result<float>::Success(std::max(16.0F, authoredDips * UiScale()));
    }
}  // namespace Horo::Runtime::Ui
