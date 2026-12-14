#pragma once

/** @file MacSpeechRecognitionState.h @brief Input and callback ordering for one macOS speech request. */

#include <cmath>
#include <optional>

namespace Horo::Editor {
    /** @brief Validates the bounded audio-relative timeline supplied by one native transcription. */
    class MacSpeechSegmentRange final {
    public:
        /** @brief Checks the next segment before extending the transcript's ordered bounds. */
        [[nodiscard]] bool Add(const double start, const double duration, const double limit) noexcept {
            const double end = start + duration;
            if (!std::isfinite(start) || !std::isfinite(duration) || start < 0.0 || duration < 0.0 || end > limit ||
                (first_ && (start < lastStart_ || end < end_)))
                return false;
            if (!first_)
                first_ = start;
            lastStart_ = start;
            end_ = end;
            return true;
        }

        /** @return Whether the complete range has a positive duration. */
        [[nodiscard]] bool HasTiming() const noexcept {
            return first_ && *first_ < end_;
        }

        /** @return First segment start in seconds. Requires HasTiming(). */
        [[nodiscard]] double Start() const noexcept {
            return *first_;
        }

        /** @return Last segment end in seconds. Requires HasTiming(). */
        [[nodiscard]] double End() const noexcept {
            return end_;
        }

    private:
        std::optional<double> first_;
        double lastStart_{};
        double end_{};
    };

    /** @brief Serializes recognition state through the enclosing mailbox's mutex. */
    class MacSpeechRecognitionState final {
    public:
        enum class Callback {
            Ignore,
            Keep,
            Clear
        };
        enum class Delivery {
            Pending,
            Ready,
            Failed
        };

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

        /** @brief Classifies one callback under the input seal lock. A native error invalidates any result in that callback. */
        [[nodiscard]] Callback Publish(const bool final, const bool error) noexcept {
            if (!AcceptsAudio() && phase_ != Phase::Sealed)
                return Callback::Ignore;
            if (error || (final && phase_ == Phase::Receiving)) {
                phase_ = Phase::Failed;
                return Callback::Clear;
            }
            if (final)
                phase_ = Phase::Final;
            return Callback::Keep;
        }

        /** @brief Reports a native failure or a recognizer that finished while input was still open. */
        [[nodiscard]] bool Failed() const noexcept {
            return phase_ == Phase::Failed;
        }

        /** @brief Rechecks a result after conversion, when a newer terminal callback may have arrived. */
        [[nodiscard]] Delivery Deliver(const bool final) const noexcept {
            if (Failed())
                return Delivery::Failed;
            if (final ? phase_ == Phase::Final : (phase_ == Phase::Receiving || phase_ == Phase::Sealed))
                return Delivery::Ready;
            return Delivery::Pending;
        }

        /** @brief Rejects all further input and callbacks when the request retires. */
        void Close() noexcept {
            phase_ = Phase::Closed;
        }

    private:
        enum class Phase {
            Receiving,
            Sealed,
            Final,
            Failed,
            Closed
        };
        Phase phase_{Phase::Receiving};
    };
}  // namespace Horo::Editor
