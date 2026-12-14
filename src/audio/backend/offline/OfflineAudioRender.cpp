#include "Horo/Audio/Internal/OfflineAudioRender.h"

#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/Internal/AudioRenderEnvironment.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <new>

namespace Horo::Audio::Backend {
    namespace {
        /** @brief Aligned scratch storage has no native or asynchronous readers. */
        struct ScratchDelete final {
            void operator()(AudioSample *samples) const noexcept {
                ::operator delete[](samples, std::align_val_t{64});
            }
        };

        /** @brief One synchronous process call with precleared canonical scratch and strict phase acknowledgement. */
        bool Process(const OfflineAudioRenderRequest &request, const RenderPort render, const RenderPhase phase, const std::uint64_t frame,
                     const AudioPlanarBlockView &block) noexcept {
            const AudioRenderEnvironment environment;
            for (auto *plane : block.planes)
                std::fill_n(plane, block.capacityFrames, 0.0F);
            const auto result = render.process(render.context, {request.epoch, phase, request.Timestamp(frame), frame, block});
            const auto expected = phase == RenderPhase::Priming     ? RenderDisposition::Ready
                                  : phase == RenderPhase::Quiescing ? RenderDisposition::Quiesced
                                                                    : RenderDisposition::Rendered;
            if (result.fault != AudioCallbackFaultCode::None || result.disposition != expected)
                return false;
            for (const auto *plane : block.planes) {
                if (!std::all_of(plane, plane + block.validFrames, [](const AudioSample sample) {
                    return std::isfinite(sample);
                }))
                    return false;
            }
            return true;
        }
    }  // namespace

    /** @copydoc OfflineAudioRenderRequest::IsValid */
    bool OfflineAudioRenderRequest::IsValid() const noexcept {
        constexpr auto maximum = std::numeric_limits<std::uint64_t>::max();
        if (!MatchesAudioDeviceEpoch(epoch, epoch) || !ValidateAudioProcessingFormat(format) || clockDomain == 0 || blockFrames == 0 ||
            blockFrames > MaximumAudioCallbackFrames || contentFrames > maximum - tailFrames)
            return false;
        const auto frames = contentFrames + tailFrames;
        const auto bytesPerFrame = format.layout.orderedChannels.size() * sizeof(AudioSample);
        const auto byteLimit = std::min<std::uint64_t>(maximumOutputBytes, std::numeric_limits<std::size_t>::max());
        return maximumOutputBytes <= MaximumOfflineAudioOutputBytes && frames != 0 && frames <= byteLimit / bytesPerFrame &&
               frames / format.sampleRate < maximum / 1'000'000'000;
    }

    /** @copydoc OfflineAudioRenderRequest::Timestamp */
    AudioMonotonicTimestamp OfflineAudioRenderRequest::Timestamp(const std::uint64_t frame) const noexcept {
        return {clockDomain, (frame / format.sampleRate) * 1'000'000'000 + (frame % format.sampleRate) * 1'000'000'000 / format.sampleRate};
    }

    /** @copydoc OfflineAudioRenderRequest::FramesAt */
    std::uint32_t OfflineAudioRenderRequest::FramesAt(const std::uint64_t frame) const noexcept {
        const auto boundary = frame < contentFrames ? contentFrames : contentFrames + tailFrames;
        return frame >= boundary ? 0 : static_cast<std::uint32_t>(std::min<std::uint64_t>(blockFrames, boundary - frame));
    }

    /** @copydoc RenderOfflineAudio */
    Result<OfflineAudioRenderOutput> RenderOfflineAudio(const OfflineAudioRenderRequest &request, const RenderPort render) {
        if (request.cancellation.stop_requested())
            return Result<OfflineAudioRenderOutput>::Failure(MakeError(AudioErrors::OperationCancelled));
        if (render.process == nullptr || !request.IsValid())
            return Result<OfflineAudioRenderOutput>::Failure(MakeError(AudioErrors::DeviceFormatUnsupported));
        try {
            const auto frames = request.contentFrames + request.tailFrames;
            const auto channels = request.format.layout.orderedChannels.size();
            const std::size_t stride = (request.blockFrames + 15u) & ~std::size_t{15};
            std::unique_ptr<AudioSample, ScratchDelete> scratch{
                static_cast<AudioSample *>(::operator new[](stride * channels * sizeof(AudioSample), std::align_val_t{64}))};
            std::vector<AudioSample *> planes(channels);
            for (std::size_t channel = 0; channel < channels; ++channel)
                planes[channel] = scratch.get() + channel * stride;
            OfflineAudioRenderOutput output{request.format, request.contentFrames, request.tailFrames,
                                            std::vector<AudioSample>(static_cast<std::size_t>(frames) * channels)};
            AudioPlanarBlockView block{ViewAudioChannelLayout(request.format.layout), request.format.sampleRate, planes,
                                       request.blockFrames, request.blockFrames};
            if (!Process(request, render, RenderPhase::Priming, 0, block)) {
                (void)Process(request, render, RenderPhase::Quiescing, 0, block);
                return Result<OfflineAudioRenderOutput>::Failure(MakeError(AudioErrors::CallbackFault));
            }
            bool succeeded = true;
            std::uint64_t frame{};
            while (frame < frames && !request.cancellation.stop_requested()) {
                block.validFrames = request.FramesAt(frame);
                succeeded = Process(request, render, RenderPhase::Rendering, frame, block);
                if (!succeeded)
                    break;  // Quiesce at the last accepted cursor, including faults in a partial tail block.
                for (std::uint32_t index = 0; index < block.validFrames; ++index)
                    for (std::size_t channel = 0; channel < channels; ++channel)
                        output.interleaved[(static_cast<std::size_t>(frame) + index) * channels + channel] = planes[channel][index];
                frame += block.validFrames;
            }
            block.validFrames = request.blockFrames;
            const bool quiesced = Process(request, render, RenderPhase::Quiescing, frame, block);
            if (!succeeded || !quiesced)
                return Result<OfflineAudioRenderOutput>::Failure(MakeError(AudioErrors::CallbackFault));
            if (request.cancellation.stop_requested())
                return Result<OfflineAudioRenderOutput>::Failure(MakeError(AudioErrors::OperationCancelled));
            return Result<OfflineAudioRenderOutput>::Success(std::move(output));
        } catch (const std::bad_alloc &) {
            return Result<OfflineAudioRenderOutput>::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }
}  // namespace Horo::Audio::Backend
