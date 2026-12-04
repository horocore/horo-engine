#pragma once

/** @file MacSpeechRecognitionState.h @brief Input and callback ordering for one macOS speech request. */

namespace Horo::Editor {
    /** @brief Serializes recognition state through the enclosing mailbox's mutex. */
    class MacSpeechRecognitionState final {
    public:
        enum class Callback { Ignore, Keep, Clear };

        /** @brief Checks whether the native request can still accept PCM. */
        [[nodiscard]] bool AcceptsAudio() const noexcept {
            return phase_ == Phase::Receiving;
        }

        /** @brief Commits the input seal after the last PCM append and before calling the framework. */
        [[nodiscard]] bool Seal() noexcept {
            if (!AcceptsAudio())
                return false;
            phase_ = Phase::Sealed;
            return true;
        }

        /** @brief Classifies one callback under the same lock as the input seal. */
        [[nodiscard]] Callback Publish(const bool final, const bool error) noexcept {
            if (!AcceptsAudio() && phase_ != Phase::Sealed)
                return Callback::Ignore;
            if (final && phase_ == Phase::Sealed) {
                phase_ = Phase::Final;
                return Callback::Keep;
            }
            if (final || error) {
                phase_ = Phase::Failed;
                return Callback::Clear;
            }
            return Callback::Keep;
        }

        /** @brief Reports a native failure or a recognizer that finished while input was still open. */
        [[nodiscard]] bool Failed() const noexcept {
            return phase_ == Phase::Failed;
        }

        /** @brief Rejects all further input and callbacks when the request retires. */
        void Close() noexcept {
            phase_ = Phase::Closed;
        }

    private:
        enum class Phase { Receiving, Sealed, Final, Failed, Closed };
        Phase phase_{Phase::Receiving};
    };
}  // namespace Horo::Editor
