#pragma once

/** @file EditorMicrophoneSpeechConsent.h @brief Revocation shared by speech presentation and microphone control. */

#include <stop_token>

namespace Horo::Editor {
    /** @brief Withdraws one speech generation on the first observation of lost consent.
     * @details Presentation may observe a denial between control ticks. Signal the worker immediately,
     * leaving native teardown to control. A later grant requires a new capture and stop source.
     * @param cancellation Stop authority of the current capture. @param granted Both native permissions are granted.
     * @return Whether this generation can still present or accept speech.
     */
    [[nodiscard]] inline bool ObserveEditorSpeechConsent(std::stop_source &cancellation, const bool granted) noexcept {
        if (!granted)
            cancellation.request_stop();
        return cancellation.stop_possible() && !cancellation.stop_requested();
    }
}  // namespace Horo::Editor
