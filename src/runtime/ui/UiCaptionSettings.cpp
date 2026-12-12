#include "Horo/Runtime/Ui/UiCaptionSettings.h"

#include "Horo/Runtime/Ui/UiErrors.h"

#include <optional>

namespace Horo::Runtime::Ui {
    namespace {
        struct CaptionSetting final {
            SettingKey key;
            SettingValue initial;
            std::optional<SettingIntegerRange> range;
        };

        /** @brief Shares the caption wire format between schema registration and frame capture. */
        const std::array<CaptionSetting, 10> &Settings() {
            constexpr SettingIntegerRange color{0, 0xffffffffLL};
            static const std::array<CaptionSetting, 10> settings{{
                {SettingKey{"accessibility.captions.enabled"}, false, {}},
                {SettingKey{"accessibility.captions.font_size"}, std::int64_t{1000}, SettingIntegerRange{500, 3000}},
                {SettingKey{"accessibility.captions.text_color"}, std::int64_t{0xffffffff}, color},
                {SettingKey{"accessibility.captions.background_color"}, std::int64_t{255}, color},
                {SettingKey{"accessibility.captions.background_opacity"}, std::int64_t{750}, SettingIntegerRange{0, 1000}},
                {SettingKey{"accessibility.captions.position"}, std::int64_t{0}, SettingIntegerRange{0, 2}},
                {SettingKey{"accessibility.captions.show_speaker"}, true, {}},
                {SettingKey{"accessibility.captions.show_sound_descriptions"}, true, {}},
                {SettingKey{"accessibility.captions.show_directional_indicators"}, false, {}},
                {SettingKey{"accessibility.captions.safe_area_margin_percent"}, std::int64_t{5000}, SettingIntegerRange{0, 25000}},
            }};
            return settings;
        }

        /** @brief Reads one exact descriptor value without source fallback or allocation. */
        template <typename T> const T *Value(const ConfigurationSnapshot &snapshot, const std::size_t index) noexcept {
            const auto &setting = Settings()[index];
            const auto *entry = snapshot.FindResolved(setting.key);
            const auto *value = entry ? std::get_if<T>(&entry->value) : nullptr;
            if (value && setting.range && (*value < setting.range->minimum || *value > setting.range->maximum))
                return nullptr;
            return value;
        }

        /** @brief Decodes already range-checked packed RRGGBBAA into normalized components. */
        std::array<float, 4> Color(const std::int64_t encoded) noexcept {
            const auto value = static_cast<std::uint32_t>(encoded);
            return {static_cast<float>((value >> 24) & 255) / 255, static_cast<float>((value >> 16) & 255) / 255,
                    static_cast<float>((value >> 8) & 255) / 255, static_cast<float>(value & 255) / 255};
        }
    }  // namespace

    /** @copydoc MakeCaptionSettingsContribution */
    ModuleConfigurationContribution MakeCaptionSettingsContribution() {
        ModuleConfigurationContribution contribution{.module = ModuleId{"horo.runtime.ui.captions"},
                                                     .ownerPrefix = "accessibility.captions"};
        for (const auto &setting : Settings()) {
            const auto type = setting.range ? SettingValueType::Integer : SettingValueType::Boolean;
            contribution.settings.push_back(
                {setting.key, type, setting.initial, SettingScope::User, ReloadPolicy::NextFrame, SettingSensitivity::Public,
                 ConfigurationSourcePolicy{ConfigurationSourceMask::User | ConfigurationSourceMask::Session |
                                               ConfigurationSourceMask::Invocation | ConfigurationSourceMask::PackagedProfile,
                                           false},
                 false, setting.range ? SettingValidation{*setting.range} : SettingValidation{}});
        }
        return contribution;
    }

    /** @copydoc CaptionSettingsSnapshot::Capture */
    Result<CaptionSettingsSnapshot> CaptionSettingsSnapshot::Capture(ConfigurationSnapshot snapshot) {
        const auto *enabled = Value<bool>(snapshot, 0);
        const auto *scale = Value<std::int64_t>(snapshot, 1);
        const auto *text = Value<std::int64_t>(snapshot, 2);
        const auto *background = Value<std::int64_t>(snapshot, 3);
        const auto *opacity = Value<std::int64_t>(snapshot, 4);
        const auto *position = Value<std::int64_t>(snapshot, 5);
        const auto *speaker = Value<bool>(snapshot, 6);
        const auto *sound = Value<bool>(snapshot, 7);
        const auto *direction = Value<bool>(snapshot, 8);
        const auto *margin = Value<std::int64_t>(snapshot, 9);
        if (!enabled || !scale || !text || !background || !opacity || !position || !speaker || !sound || !direction || !margin)
            return Result<CaptionSettingsSnapshot>::Failure(MakeError(UiErrors::CaptionInvalid));
        CaptionAppearance appearance{*enabled,
                                     static_cast<float>(*scale) / 1000,
                                     Color(*text),
                                     Color(*background),
                                     static_cast<float>(*opacity) / 1000,
                                     static_cast<CaptionPosition>(*position),
                                     *speaker,
                                     *sound,
                                     *direction,
                                     static_cast<float>(*margin) / 1000};
        return Result<CaptionSettingsSnapshot>::Success(CaptionSettingsSnapshot{std::move(snapshot), appearance});
    }

    /** @copydoc CaptionSettingsSnapshot::CaptionSettingsSnapshot */
    CaptionSettingsSnapshot::CaptionSettingsSnapshot(ConfigurationSnapshot snapshot, const CaptionAppearance appearance) noexcept
        : snapshot_(std::move(snapshot)), appearance_(appearance) {}

    /** @copydoc CaptionSettingsSnapshot::Appearance */
    const CaptionAppearance &CaptionSettingsSnapshot::Appearance() const noexcept {
        return appearance_;
    }

    /** @copydoc CaptionSettingsSnapshot::Revision */
    ConfigurationRevision CaptionSettingsSnapshot::Revision() const noexcept {
        return snapshot_.Revision();
    }

    /** @copydoc CaptionSettingsSnapshot::Configuration */
    const ConfigurationSnapshot &CaptionSettingsSnapshot::Configuration() const noexcept {
        return snapshot_;
    }
}  // namespace Horo::Runtime::Ui
