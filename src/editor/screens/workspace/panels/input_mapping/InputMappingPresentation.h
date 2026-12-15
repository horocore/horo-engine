#pragma once

/** @file InputMappingPresentation.h @brief Mounted Input Mapping composition and its Input-owned effects. */

#include "InputMappingView.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

struct ImVec2;

namespace Horo::Editor {
    class ILocalizationService;

    using InputMappingProfileResolver = std::function<Result<Input::BindingProfilePaths>(const std::filesystem::path &)>;

    /** @brief Host-supplied profile discovery for a single draw. The resolver is called only for explicit profile operations. */
    struct InputMappingProfileSource final {
        const std::filesystem::path &projectRoot;
        const InputMappingProfileResolver &resolve;
    };

    /** @brief Owns the mounted widget's transient drafts and exclusive Input capture. */
    class InputMappingPresentation final {
    public:
        /** @brief Draws Input Mapping and applies synchronous gestures through the canonical Input owner.
         * @param position Panel origin. @param size Available region. @param input Borrowed mounted Input owner, if any.
         * @param source Host-supplied current profile namespace. @param context Current localized frame services.
         * @return Owned request for opening the exclusive gyroscope modal, if requested.
         * @pre Call CancelPresentation before replacing the project's profile namespace within a mount.
         */
        [[nodiscard]] std::optional<GyroscopeBindingEditRequest> Draw(const ImVec2 &position, const ImVec2 &size, Input::InputRouter *input,
                                                                      const InputMappingProfileSource &source,
                                                                      const EditorGuiContext &context);
        /** @brief Withdraws only this presentation's capture, transient edits and status. */
        void CancelPresentation() noexcept;
        /** @brief Withdraws presentation and resets raw-axis capture preferences for the next mount. */
        void Detach() noexcept;

    private:
        struct Capture final {
            Input::InputContextToken context; /**< Owns admission until the capture is released. */
            Input::InputBindingCapture capture;
            Input::ActionId action;
            std::optional<std::size_t> binding;
        };

        /** @brief Opens the focused context and publishes its capture together, after fallible startup. */
        void StartCapture(InputMappingCaptureRequest request, Input::InputRouter &input, const ILocalizationService &localization);
        /** @brief Handles pointer departure and terminal capture before borrowing the next view's binding inventory. */
        void PollCapture(Input::InputRouter &input, const InputMappingProfileSource &source, const ILocalizationService &localization);
        /** @brief Runs the shared binding transaction using paths resolved for the current host namespace. */
        void ApplyBindingChange(InputMappingBindingChange edit, Input::InputRouter &input, const InputMappingProfileSource &source,
                                const ILocalizationService &localization);
        /** @brief Runs read-only validation or reopens the existing saved profile layers. */
        void ApplyProfileAction(InputMappingProfileAction action, Input::InputRouter &input, const InputMappingProfileSource &source,
                                const ILocalizationService &localization);
        /** @brief Dispatches gestures after the view releases its borrows and forwards modal open intent to the workspace. */
        [[nodiscard]] std::optional<GyroscopeBindingEditRequest> ApplyIntent(InputMappingIntent intent, Input::InputRouter &input,
                                                                             const InputMappingProfileSource &source,
                                                                             const ILocalizationService &localization);

        InputMappingView view_;
        std::optional<Capture> capture_;

        struct CheckedProfile final {
            const Input::InputRouter *owner; /**< Identity only, never dereferenced. */
            std::uint64_t revision;
        };

        std::optional<CheckedProfile> checkedProfile_;
        std::string status_;
    };
}  // namespace Horo::Editor
