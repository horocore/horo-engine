#include "Horo/Audio/AudioCodecProvider.h"

#include "Horo/Audio/AudioErrors.h"
#include "Horo/Audio/AudioStreamDecoderErrors.h"

#include <utility>

namespace Horo::Audio {
    namespace {
        /** @brief Resolve a fresh ownership pin for the exact activation, including after an unload attempt. */
        [[nodiscard]] Result<std::shared_ptr<const void>> Pin(const AudioRuntimeDecoderCapability &runtime) {
            const auto lifetime = runtime.lifetime.lock();
            if (!lifetime)
                return Result<std::shared_ptr<const void>>::Failure(MakeError(AudioErrors::ProviderUnavailable));
            return lifetime->Pin(runtime.activation);
        }

        /** @brief Require an independently compatible family and an exact registered representation. */
        [[nodiscard]] Result<void> CheckFormat(const AudioMediaFormatRegistry &registry, const std::uint32_t version,
                                               const AudioMediaFormatBinding &format) {
            if (version != 1)
                return Result<void>::Failure(MakeError(AudioErrors::OperationUnsupported));
            if (const auto resolved = registry.Resolve(format); resolved.HasError())
                return Result<void>::Failure(resolved.ErrorValue());
            return Result<void>::Success();
        }

        /** @brief Reject incomplete contracts before touching a borrowed worker context. */
        [[nodiscard]] Result<void> CheckRuntime(const AudioMediaFormatRegistry &registry, const AudioRuntimeDecoderCapability &runtime) {
            if (const auto valid = CheckFormat(registry, runtime.version, runtime.format); valid.HasError())
                return valid;
            if (!runtime.limits.IsValid() || runtime.minimumWorkingBytes > runtime.limits.maximumWorkingBytes ||
                !runtime.cooperativeCancellation || !runtime.open)
                return Result<void>::Failure(MakeError(AudioStreamDecoderErrors::Invalid));
            const auto pin = Pin(runtime);
            if (pin.HasError())
                return Result<void>::Failure(pin.ErrorValue());
            if (!runtime.context.IsValid())
                return Result<void>::Failure(MakeError(AudioStreamDecoderErrors::Invalid));
            return Result<void>::Success();
        }
    }  // namespace

    AudioCodecProvider::AudioCodecProvider(AudioCodecProviderDescriptor descriptor) noexcept : descriptor_(std::move(descriptor)) {}

    /** @copydoc AudioCodecProvider::Create */
    Result<AudioCodecProvider> AudioCodecProvider::Create(const AudioMediaFormatRegistry &registry,
                                                          AudioCodecProviderDescriptor descriptor) {
        using Output = Result<AudioCodecProvider>;
        if (!descriptor.importer && !descriptor.runtime)
            return Output::Failure(MakeError(AudioErrors::ProviderUnavailable));
        if (const auto &importer = descriptor.importer) {
            if (const auto valid = CheckFormat(registry, importer->version, importer->format); valid.HasError())
                return Output::Failure(valid.ErrorValue());
            if (!importer->maximumSourceBytes)
                return Output::Failure(MakeError(AudioErrors::SourceInvalid));
        }
        if (descriptor.runtime) {
            if (const auto valid = CheckRuntime(registry, *descriptor.runtime); valid.HasError())
                return Output::Failure(valid.ErrorValue());
        }
        return Output::Success(AudioCodecProvider{std::move(descriptor)});
    }

    /** @copydoc AudioCodecProvider::CheckImport */
    Result<void> AudioCodecProvider::CheckImport(const AudioMediaFormatBinding &format, const std::size_t sourceBytes) const {
        if (!descriptor_.importer || descriptor_.importer->format != format)
            return Result<void>::Failure(MakeError(AudioErrors::SourceUnsupported));
        if (sourceBytes > descriptor_.importer->maximumSourceBytes)
            return Result<void>::Failure(MakeError(AudioErrors::SourceLimitExceeded));
        return Result<void>::Success();
    }

    /** @copydoc AudioCodecProvider::Admit */
    Result<AudioStreamHandle> AudioCodecProvider::Admit(AudioStreamingService &service, const AudioMediaFormatBinding &format,
                                                        const AudioStreamRequest &request, const CancellationToken &cancellation) const {
        using Output = Result<AudioStreamHandle>;
        if (cancellation.IsCancellationRequested())
            return Output::Failure(MakeError(AudioStreamDecoderErrors::Cancelled));
        if (!descriptor_.runtime)
            return Output::Failure(MakeError(AudioErrors::ProviderUnavailable));
        const auto &runtime = *descriptor_.runtime;
        const auto &spec = request.decoder;
        if (runtime.format != format || format.codec != spec.codec)
            return Output::Failure(MakeError(AudioErrors::FormatCombinationUnsupported));
        if (spec.seekable && !runtime.seekable)
            return Output::Failure(MakeError(AudioStreamDecoderErrors::SeekUnsupported));
        const auto &limits = runtime.limits;
        if (spec.frameCount > limits.maximumFrames || spec.maximumFramesPerDecode > limits.maximumFramesPerDecode ||
            spec.outputFormat.layout.orderedChannels.size() > limits.maximumChannels ||
            spec.requiredWorkingBytes < runtime.minimumWorkingBytes || spec.requiredWorkingBytes > limits.maximumWorkingBytes)
            return Output::Failure(MakeError(AudioStreamDecoderErrors::CapacityExceeded));
        auto pin = Pin(runtime);
        if (pin.HasError())
            return Output::Failure(pin.ErrorValue());
        return service.AdmitWithSource(request, {runtime.context, runtime.open, std::move(pin).Value()});
    }
}  // namespace Horo::Audio
