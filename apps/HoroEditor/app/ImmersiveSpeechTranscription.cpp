#include "ImmersiveSpeechTranscription.h"

#include "Horo/Audio/AudioErrors.h"
#include "Horo/Foundation/Utf8.h"
#include "Horo/Security/SecureMemory.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <new>
#include <system_error>
#include <thread>
#include <utility>

namespace Horo::Editor {
    const ErrorCodeDescriptor EditorSpeechCaptureDurationLimit{ErrorDomainId{"horo.editor.speech_capture"},
                                                               ErrorCode{"horo.editor.speech_capture.duration_limit"},
                                                               ErrorSeverity::Warning, "The speech recording reached its duration limit.",
                                                               "Start a shorter recording."};

    /** @copydoc ClassifySpeechCaptureFailure */
    SpeechTranscriptionStatus ClassifySpeechCaptureFailure(const Error &error) noexcept {
        using enum SpeechTranscriptionStatus;
        const auto contains = [&error](const ErrorCodeDescriptor &reason) {
            return ErrorChainContains(error, reason.domain, reason.code);
        };
        if (contains(Audio::AudioErrors::CapturePermissionDenied))
            return CapturePermissionDenied;
        if (contains(Audio::AudioErrors::CaptureDeviceLost) || contains(Audio::AudioErrors::DeviceUnavailable))
            return CaptureDeviceLost;
        if (contains(EditorSpeechCaptureDurationLimit))
            return CaptureLimitExceeded;
        return CaptureInterrupted;
    }

    namespace {
        using enum SpeechTranscriptionStatus;
        using Clock = std::chrono::steady_clock;
        constexpr std::uint64_t NanosecondsPerSecond = 1'000'000'000;
        constexpr auto MaximumInputSeconds = static_cast<std::uint64_t>(ImmersiveSpeechTranscription::MaximumInputDuration.count());
        constexpr std::uint32_t MaximumHypotheses = 64;
        constexpr auto AuthorityCheckInterval = std::chrono::milliseconds{10};

        /** @brief Keep the adapter alive across synchronous cancellation and exclude nested stream calls. */
        template <typename Operation>
        auto InvokeProvider(std::unique_ptr<ISpeechProviderStream> &stream, SpeechTranscriptionStatus &status,
                            Operation operation) noexcept {
            auto active = std::move(stream);
            status = Closed;
            auto result = operation(*active);
            if (status == Closed) {
                stream = std::move(active);
                status = Accepted;
            } else {
                // The stop token was signalled during the call. Only now can the adapter safely retire.
                result = {};  // Drop any borrowed hypothesis before its storage is released.
                active->Cancel();
            }
            return result;
        }

        /** @brief Checks the editor's language and subtag bounds before an adapter can apply a fallback locale. */
        bool ValidLocale(std::string_view locale) noexcept {
            constexpr std::string_view Letters = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ";
            constexpr std::string_view Alphanumeric = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
            const auto language = locale.substr(0, locale.find('-'));
            if (language.size() < 2 || language.size() > 8 || language.find_first_not_of(Letters) != std::string_view::npos)
                return false;
            locale.remove_prefix(language.size());
            while (!locale.empty()) {
                locale.remove_prefix(1);  // Separator before the next subtag.
                const auto part = locale.substr(0, locale.find('-'));
                if (part.empty() || part.size() > 8 || part.find_first_not_of(Alphanumeric) != std::string_view::npos)
                    return false;
                locale.remove_prefix(part.size());
            }
            return true;
        }

        /** @brief Bounds each block and verifies its exact interleaved finite PCM shape. */
        bool ValidPcm(const Audio::Backend::AudioCaptureBufferDescriptor &source, const std::uint32_t frames,
                      const std::span<const Audio::AudioSample> pcm) noexcept {
            return frames != 0 && frames <= source.maximumFrames && pcm.size() == frames * source.format.layout.orderedChannels.size() &&
                   std::ranges::all_of(pcm, [](const auto sample) {
                return std::isfinite(sample);
            });
        }

        /** @brief Checks the exact Audio capture generation and processing bounds once before dispatch. */
        bool ValidSource(const Audio::Backend::AudioCaptureBufferDescriptor &source) noexcept {
            return source.device.IsValid() && source.generation != 0 && source.clockDomain != 0 && source.maximumFrames != 0 &&
                   source.maximumFrames <= Audio::MaximumAudioCallbackFrames && Audio::ValidateAudioProcessingFormat(source.format);
        }

        struct BlockTimeBounds final {
            std::uint64_t earliestNextStart;
            std::uint64_t latestEnd;
        };

        /** @brief Bounds an audio frame boundary rounded to the host's integral nanosecond clock. */
        std::optional<BlockTimeBounds> FrameBoundary(const std::uint64_t start, const std::uint64_t frames,
                                                     const std::uint32_t rate) noexcept {
            const auto scaled = frames * NanosecondsPerSecond;
            const auto floorDuration = scaled / rate;
            const auto ceilDuration = floorDuration + (scaled % rate != 0);
            if (start > std::numeric_limits<std::uint64_t>::max() - ceilDuration)
                return std::nullopt;
            return BlockTimeBounds{start + floorDuration, start + ceilDuration};
        }

        /** @brief Accepts confidence only within the provider-neutral normalized range. */
        bool ValidConfidence(const float confidence) noexcept {
            return std::isfinite(confidence) && confidence >= 0.0F && confidence <= 1.0F;
        }

        struct UnicodeRange final {
            char32_t first;
            char32_t last;
        };

        // Unicode 17.0 PropList.txt (White_Space and Bidi_Control) and DerivedCoreProperties.txt (Default_Ignorable_Code_Point).
        constexpr auto TranscriptWhitespace = std::to_array<UnicodeRange>({
            {0x0009, 0x000D},
            {0x0020, 0x0020},
            {0x0085, 0x0085},
            {0x00A0, 0x00A0},
            {0x1680, 0x1680},
            {0x2000, 0x200A},
            {0x2028, 0x2029},
            {0x202F, 0x202F},
            {0x205F, 0x205F},
            {0x3000, 0x3000},
        });
        constexpr auto TranscriptBidiControls = std::to_array<UnicodeRange>({
            {0x061C, 0x061C},
            {0x200E, 0x200F},
            {0x202A, 0x202E},
            {0x2066, 0x2069},
        });
        constexpr auto TranscriptDefaultIgnorables = std::to_array<UnicodeRange>({
            {0x00AD, 0x00AD},
            {0x034F, 0x034F},
            {0x061C, 0x061C},
            {0x115F, 0x1160},
            {0x17B4, 0x17B5},
            {0x180B, 0x180F},
            {0x200B, 0x200F},
            {0x202A, 0x202E},
            {0x2060, 0x206F},
            {0x3164, 0x3164},
            {0xFE00, 0xFE0F},
            {0xFEFF, 0xFEFF},
            {0xFFA0, 0xFFA0},
            {0xFFF0, 0xFFF8},
            {0x1BCA0, 0x1BCA3},
            {0x1D173, 0x1D17A},
            {0xE0000, 0xE0FFF},
        });

        /** @brief Tests one scalar against a Unicode property table. */
        bool InRanges(const char32_t scalar, const std::span<const UnicodeRange> ranges) noexcept {
            return std::ranges::any_of(ranges, [scalar](const UnicodeRange range) {
                return range.first <= scalar && scalar <= range.last;
            });
        }

        /** @brief Consumes one scalar from a nonempty, already validated UTF-8 sequence. */
        char32_t ReadValidatedScalar(std::string_view &text) noexcept {
            const auto lead = static_cast<unsigned char>(text.front());
            text.remove_prefix(1);
            if (lead < 0x80)
                return lead;
            const auto trailing = lead < 0xE0 ? 1U : lead < 0xF0 ? 2U : 3U;
            char32_t scalar = lead & (0x7FU >> (trailing + 1U));
            for (unsigned index = 0; index < trailing; ++index)
                scalar = (scalar << 6U) | (static_cast<unsigned char>(text[index]) & 0x3FU);
            text.remove_prefix(trailing);
            return scalar;
        }

        /** @brief Rejects explicit controls while retaining normal script and emoji joiners in admissible text. */
        bool InvalidTranscriptControl(const char32_t scalar) noexcept {
            const bool c0 = scalar < 0x20 && scalar != U'\t' && scalar != U'\n';
            const bool delOrC1 = scalar >= 0x7F && scalar <= 0x9F;
            return c0 || delOrC1 || InRanges(scalar, TranscriptBidiControls);
        }

        /** @brief Requires bounded, nonblank UTF-8 and preserves the exact admissible bytes for preview and dispatch. */
        bool ValidText(const std::string_view text) noexcept {
            if (text.size() > ImmersiveSpeechEvidence::MaximumTextBytes || !IsValidUtf8ScalarSequence(text))
                return false;
            bool hasContent = false;
            auto remaining = text;
            while (!remaining.empty()) {
                const auto scalar = ReadValidatedScalar(remaining);
                if (InvalidTranscriptControl(scalar))
                    return false;
                hasContent = hasContent || (!InRanges(scalar, TranscriptWhitespace) && !InRanges(scalar, TranscriptDefaultIgnorables));
            }
            return hasContent;
        }
    }  // namespace

    /** @brief Stops a synchronous provider call on elapsed time, host cancellation, or stale authoring context. */
    struct ImmersiveSpeechTranscription::ProviderWindow final {
        std::stop_source providerStop;
        std::mutex mutex;
        std::condition_variable_any wake;
        std::jthread timer;

        ProviderWindow(const Clock::time_point deadline, const std::stop_token parent, const ImmersivePlanningContext &context)
            : timer([this, deadline, parent, context](const std::stop_token done) {
                  std::unique_lock lock{mutex};
                  auto now = Clock::now();
                  while (!done.stop_requested() && !parent.stop_requested() && now < deadline && context.IsCurrent()) {
                      wake.wait_until(lock, done, std::min(deadline, now + AuthorityCheckInterval), [] {
                          return false;
                      });
                      now = Clock::now();
                  }
                  lock.unlock();
                  if (!done.stop_requested())
                      providerStop.request_stop();
              }) {}
    };

    /** @copydoc ImmersiveSpeechEvidence::~ImmersiveSpeechEvidence */
    ImmersiveSpeechEvidence::~ImmersiveSpeechEvidence() noexcept {
        Security::SecureZero(std::as_writable_bytes(std::span{text_}));
    }

    /** @copydoc ImmersiveSpeechEvidence::IsCurrent */
    bool ImmersiveSpeechEvidence::IsCurrent() const noexcept {
        return context_.IsCurrent() && !release_.stop_requested() && !stop_.stop_requested() && !draftProvider_.stop_requested();
    }

    /** @copydoc ImmersiveSpeechEvidence::AdmittedAudioDuration */
    std::optional<std::chrono::nanoseconds> ImmersiveSpeechEvidence::AdmittedAudioDuration() const noexcept {
        if (!IsCurrent())
            return std::nullopt;
        return admittedAudioDuration_;
    }

    /** @copydoc ImmersiveSpeechEvidence::Hypothesis */
    SpeechHypothesisView ImmersiveSpeechEvidence::Hypothesis() const & noexcept {
        if (!IsCurrent())
            return {};
        return {kind_, start_, end_, confidence_, {text_.data(), textSize_}};
    }

    /** @copydoc ImmersiveSpeechEvidence::PreviewText */
    std::string_view ImmersiveSpeechEvidence::PreviewText(const SpeechHypothesisKind kind) const & noexcept {
        return kind_ == kind && IsCurrent() ? std::string_view{text_.data(), textSize_} : std::string_view{};
    }

    ImmersiveSpeechTranscription::ImmersiveSpeechTranscription(ConstructionKey, const ImmersivePlanningContext &context,
                                                               const Audio::Backend::AudioCaptureBufferDescriptor &source,
                                                               const std::string_view locale, const float minimumConfidence,
                                                               const std::stop_token stop, const std::chrono::milliseconds providerBudget)
        : source_(source), providerBudget_(providerBudget), minimumConfidence_(minimumConfidence) {
        evidence_.context_ = context;
        evidence_.stop_ = stop;
        evidence_.localeSize_ = locale.size();
        std::ranges::copy(locale, evidence_.locale_.begin());
    }

    ImmersiveSpeechTranscription::~ImmersiveSpeechTranscription() {
        if (stream_)
            Cancel();
    }

    /** @copydoc ImmersiveSpeechTranscription::Prepare */
    SpeechTranscriptionStart ImmersiveSpeechTranscription::Prepare(const ImmersiveAuthoringContext &owner,
                                                                   const ImmersivePlanningContext &context,
                                                                   const Audio::Backend::AudioCaptureBufferDescriptor &source,
                                                                   const std::string_view locale, const float minimumConfidence,
                                                                   const std::stop_token stop,
                                                                   const std::chrono::milliseconds providerBudget) {
        if (const auto admission = owner.Admit(context, ImmersiveRequestKind::SpeechCapture); admission != ImmersiveAdmission::Admitted)
            return {admission == ImmersiveAdmission::StaleContext ? StaleContext : InvalidRequest, {}};
        if (stop.stop_requested())
            return {Cancelled, {}};
        if (!ValidSource(source) || !ValidConfidence(minimumConfidence) || locale.size() > ImmersiveSpeechEvidence::MaximumLocaleBytes ||
            !ValidLocale(locale) || providerBudget <= std::chrono::milliseconds::zero() || providerBudget > MaximumProviderDuration)
            return {InvalidRequest, {}};
        return {Accepted, std::make_unique<ImmersiveSpeechTranscription>(ConstructionKey{}, context, source, locale, minimumConfidence,
                                                                         stop, providerBudget)};
    }

    /** @copydoc ImmersiveSpeechTranscription::Start */
    SpeechTranscriptionStatus ImmersiveSpeechTranscription::Start(ISpeechProvider &provider) {
        if (const auto status = CheckLive(); status != Pending)
            return status == Accepted ? InvalidRequest : status;
        deadline_ = Clock::now() + providerBudget_;
        try {
            providerWindow_ = std::make_unique<ProviderWindow>(deadline_, evidence_.stop_, evidence_.context_);
        } catch (const std::bad_alloc &) {
            return CloseWith(ResourceUnavailable);
        } catch (const std::system_error &) {
            return CloseWith(ResourceUnavailable);
        }
        // Open may synchronously call back before there is a stream to poll or cancel.
        status_ = Closed;
        if (const auto status = CheckLive(); status != Closed)
            return status;
        stream_ = provider.Open(evidence_.Locale(), source_.format, providerWindow_->providerStop.get_token());
        if (status_ != Closed) {
            RetireProvider();
            return status_;
        }
        status_ = Accepted;
        return CheckProvider(static_cast<bool>(stream_));
    }

    /** @copydoc ImmersiveSpeechTranscription::Append */
    SpeechTranscriptionStatus ImmersiveSpeechTranscription::Append(const Audio::Backend::AudioCaptureBufferDescriptor &source,
                                                                   const Audio::Backend::AudioCapturedBlock &block,
                                                                   const std::span<const Audio::AudioSample> pcm) {
        if (const auto status = CheckLive(); status != Accepted)
            return status;
        if (inputFinished_)
            return Closed;
        if (!MatchesSource(source) || !ContinuesCapture(block))
            return CloseWith(CaptureInterrupted);
        if (!ValidPcm(source_, block.frames, pcm))
            return CloseWith(InvalidRequest);
        const auto origin = sequence_ == 0 ? block.start.nanoseconds : firstTime_;
        const auto totalFrames = nextFrame_ + block.frames;
        const auto end = FrameBoundary(origin, totalFrames, source_.format.sampleRate);
        if (!end || !FitsWindow(block, origin, totalFrames))
            return CloseWith(CaptureLimitExceeded);
        if (!MatchesCaptureClock(block))
            return CloseWith(CaptureInterrupted);
        const auto accepted = InvokeProvider(stream_, status_, [&](ISpeechProviderStream &stream) noexcept {
            return stream.Append(block, pcm, providerWindow_->providerStop.get_token());
        });
        if (const auto status = CheckProvider(accepted); status != Accepted)
            return status;
        if (sequence_ == 0)
            firstTime_ = block.start.nanoseconds;
        endTime_ = end->latestEnd;
        nextFrame_ = totalFrames;
        sequence_ = block.sequence;
        return Accepted;
    }

    /** @copydoc ImmersiveSpeechTranscription::FinishInput */
    SpeechTranscriptionStatus ImmersiveSpeechTranscription::FinishInput() {
        if (const auto status = CheckLive(); status != Accepted)
            return status;
        if (inputFinished_)
            return Accepted;
        if (sequence_ == 0)
            return CloseWith(CaptureInterrupted);
        const auto accepted = InvokeProvider(stream_, status_, [&](ISpeechProviderStream &stream) noexcept {
            return stream.FinishInput(providerWindow_->providerStop.get_token());
        });
        if (const auto status = CheckProvider(accepted); status != Accepted)
            return status;
        inputFinished_ = true;
        return Accepted;
    }

    /** @copydoc ImmersiveSpeechTranscription::Poll */
    SpeechTranscriptionUpdate ImmersiveSpeechTranscription::Poll(const std::function<void()> &onFinalRecognized) {
        if (const auto status = CheckLive(); status != Accepted)
            return {status, {}};
        const auto update = InvokeProvider(stream_, status_, [&](ISpeechProviderStream &stream) noexcept {
            return stream.Poll(providerWindow_->providerStop.get_token());
        });
        if (const auto status = CheckLive(); status != Accepted)
            return {status, {}};
        if (const auto *hypothesis = std::get_if<SpeechHypothesisView>(&update))
            return Admit(*hypothesis, onFinalRecognized);
        if (std::holds_alternative<SpeechProviderUnavailable>(update))
            return {CloseWith(ProviderUnavailable), {}};
        if (std::holds_alternative<SpeechProviderInvalidTranscript>(update))
            return {CloseWith(InvalidTranscript), {}};
        return {Pending, {}};
    }

    /** @copydoc ImmersiveSpeechTranscription::Cancel */
    void ImmersiveSpeechTranscription::Cancel() noexcept {
        CloseWith(Cancelled);
    }

    /** @copydoc ImmersiveSpeechTranscription::AudioDuration */
    std::chrono::nanoseconds ImmersiveSpeechTranscription::AudioDuration() const noexcept {
        return std::chrono::nanoseconds{nextFrame_ * NanosecondsPerSecond / source_.format.sampleRate};
    }

    SpeechTranscriptionStatus ImmersiveSpeechTranscription::CheckLive() noexcept {
        // Closed seals provider access during provider calls and finalization without suspending the deadline or revocation.
        if (status_ != Accepted && status_ != Pending && status_ != Closed)
            return status_;
        if (evidence_.stop_.stop_requested())
            return CloseWith(Cancelled);
        if (!evidence_.context_.IsCurrent())
            return CloseWith(StaleContext);
        if (status_ != Pending && Clock::now() >= deadline_)
            return CloseWith(ProviderTimedOut);
        return status_;
    }

    SpeechTranscriptionStatus ImmersiveSpeechTranscription::CheckProvider(const bool accepted) noexcept {
        if (const auto status = CheckLive(); status != Accepted)
            return status;
        return accepted ? Accepted : CloseWith(ProviderUnavailable);
    }

    /** @copydoc ImmersiveSpeechTranscription::RetireProvider */
    void ImmersiveSpeechTranscription::RetireProvider() noexcept {
        // Stop callbacks and provider destruction may synchronously cancel this operation again.
        auto window = std::move(providerWindow_);
        auto stream = std::move(stream_);
        if (window)
            window->providerStop.request_stop();
        if (stream)
            stream->Cancel();
    }

    SpeechTranscriptionStatus ImmersiveSpeechTranscription::CloseWith(const SpeechTranscriptionStatus status) noexcept {
        status_ = status;
        if (onFailure_)
            onFailure_(status);
        release_.request_stop();
        RetireProvider();
        return status_;
    }

    SpeechTranscriptionUpdate ImmersiveSpeechTranscription::Admit(const SpeechHypothesisView &hypothesis,
                                                                  const std::function<void()> &onFinalRecognized) {
        using enum SpeechHypothesisKind;
        const bool isFinal = hypothesis.kind == Final;
        if (++hypotheses_ > MaximumHypotheses)
            return {CloseWith(HypothesisLimitExceeded), {}};
        if (!ValidHypothesis(hypothesis))
            return {CloseWith(InvalidTranscript), {}};
        release_.request_stop();
        // Recognition ends before teardown even when confidence prevents publishing the final text.
        const auto closeFinal = [&](const SpeechTranscriptionStatus outcome) {
            status_ = Closed;
            if (onFinalRecognized)
                onFinalRecognized();
            RetireProvider();
            if (CheckLive() == Closed)
                status_ = outcome;
            return status_;
        };
        if (hypothesis.confidence < minimumConfidence_)
            return {isFinal ? closeFinal(LowConfidence) : DraftWithdrawn, {}};

        try {
            release_ = std::stop_source{};
        } catch (const std::bad_alloc &) {
            return {CloseWith(ResourceUnavailable), {}};
        }
        auto owned = evidence_;
        owned.release_ = release_.get_token();
        owned.kind_ = hypothesis.kind;
        owned.start_ = hypothesis.start;
        owned.end_ = hypothesis.end;
        owned.admittedAudioDuration_ = AudioDuration();
        owned.confidence_ = hypothesis.confidence;
        owned.textSize_ = hypothesis.text.size();
        std::ranges::copy(hypothesis.text, owned.text_.begin());
        if (!isFinal)
            owned.draftProvider_ = providerWindow_->providerStop.get_token();
        else if (const auto live = closeFinal(Finished); live != Finished)
            return {live, {}};
        return {status_, std::move(owned)};
    }

    bool ImmersiveSpeechTranscription::MatchesSource(const Audio::Backend::AudioCaptureBufferDescriptor &source) const noexcept {
        return source.device == source_.device && source.generation == source_.generation && source.clockDomain == source_.clockDomain &&
               source.format == source_.format && source.maximumFrames == source_.maximumFrames;
    }

    bool ImmersiveSpeechTranscription::ContinuesCapture(const Audio::Backend::AudioCapturedBlock &block) const noexcept {
        return block.start.clockDomain == source_.clockDomain && block.sequence == sequence_ + 1 && block.firstFrame == nextFrame_ &&
               block.missingSourceFramesBefore == 0 && block.droppedFramesBefore == 0;
    }

    /** @copydoc ImmersiveSpeechTranscription::MatchesCaptureClock */
    bool ImmersiveSpeechTranscription::MatchesCaptureClock(const Audio::Backend::AudioCapturedBlock &block) const noexcept {
        if (sequence_ == 0)
            return true;
        const auto boundary = FrameBoundary(firstTime_, nextFrame_, source_.format.sampleRate);
        return boundary && block.start.nanoseconds >= boundary->earliestNextStart && block.start.nanoseconds <= boundary->latestEnd;
    }

    /** @copydoc ImmersiveSpeechTranscription::FitsWindow */
    bool ImmersiveSpeechTranscription::FitsWindow(const Audio::Backend::AudioCapturedBlock &block, const std::uint64_t origin,
                                                   const std::uint64_t totalFrames) const noexcept {
        const auto reportedStart = std::max(origin, block.start.nanoseconds);
        return reportedStart - origin <= MaximumInputSeconds * NanosecondsPerSecond &&
               totalFrames <= MaximumInputSeconds * source_.format.sampleRate;
    }

    bool ImmersiveSpeechTranscription::ValidTiming(const SpeechHypothesisView &hypothesis) const noexcept {
        return sequence_ != 0 && hypothesis.start.clockDomain == source_.clockDomain && hypothesis.end.clockDomain == source_.clockDomain &&
               firstTime_ <= hypothesis.start.nanoseconds && hypothesis.start.nanoseconds < hypothesis.end.nanoseconds &&
               hypothesis.end.nanoseconds <= endTime_;
    }

    bool ImmersiveSpeechTranscription::ValidHypothesis(const SpeechHypothesisView &hypothesis) const noexcept {
        using enum SpeechHypothesisKind;
        const bool allowedKind = hypothesis.kind == Partial || (hypothesis.kind == Final && inputFinished_);
        return allowedKind && ValidText(hypothesis.text) && ValidTiming(hypothesis) && ValidConfidence(hypothesis.confidence);
    }
}  // namespace Horo::Editor
