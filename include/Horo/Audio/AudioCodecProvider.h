#pragma once

/** @file AudioCodecProvider.h
 * @brief Control-side codec capability negotiation for approved host adapters.
 */

#include "Horo/Audio/AudioExtensionLifetime.h"
#include "Horo/Audio/AudioStreamingService.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace Horo::Audio {
    /** @brief Offline discovery metadata. Carries no callable worker or render entry point. */
    struct AudioCodecImportCapability final {
        std::uint32_t version{1};
        AudioMediaFormatBinding format;
        std::size_t maximumSourceBytes{};
    };

    /** @brief One host-adapted worker contract. The activation lease must retain both context and code. */
    struct AudioRuntimeDecoderCapability final {
        std::uint32_t version{1};
        AudioMediaFormatBinding format;
        AudioStreamDecoderLimits limits;
        std::size_t minimumWorkingBytes{};
        bool seekable{};
        bool cooperativeCancellation{};
        std::uint64_t activation{};
        std::weak_ptr<const AudioExtensionLifetime> lifetime;
        BorrowedCallbackContext context{};
        AudioStreamPackageSource::OpenFunction open{};
    };

    /** @brief Independently versioned offline and worker capabilities. Either family can be absent. */
    struct AudioCodecProviderDescriptor final {
        std::optional<AudioCodecImportCapability> importer;
        std::optional<AudioRuntimeDecoderCapability> runtime;
    };

    /** @brief Validated control-side snapshot. Serialize admission with host activation retirement. */
    class AudioCodecProvider final {
    public:
        /** @brief Validate every declared family before publishing either one.
         * @param registry Host-owned exact media bindings.
         * @param descriptor Approved in-process metadata and optional worker adapter.
         * @return Immutable capability snapshot or a typed format, contract or activation error.
         */
        [[nodiscard]] static Result<AudioCodecProvider> Create(const AudioMediaFormatRegistry &registry,
                                                               AudioCodecProviderDescriptor descriptor);

        /** @brief Check offline eligibility without running an importer.
         * @param format Exact source binding.
         * @param sourceBytes Size of the source to be imported.
         * @return Success only for an explicitly admitted offline tuple within budget.
         */
        [[nodiscard]] Result<void> CheckImport(const AudioMediaFormatBinding &format, std::size_t sourceBytes) const;

        /** @brief Reserve a worker stream and pin its provider before issuing a handle.
         * @param service Host streaming service, which may have no default source.
         * @param format Exact package binding supplied by the host.
         * @param request Bounded stream and decoder requirements.
         * @param cancellation Preflight cancellation. After admission the service owns worker cancellation.
         * @return Stream handle or a typed failure without opening a decoder.
         */
        [[nodiscard]] Result<AudioStreamHandle> Admit(AudioStreamingService &service, const AudioMediaFormatBinding &format,
                                                      const AudioStreamRequest &request, const CancellationToken &cancellation = {}) const;

    private:
        explicit AudioCodecProvider(AudioCodecProviderDescriptor descriptor) noexcept;
        AudioCodecProviderDescriptor descriptor_;
    };
}  // namespace Horo::Audio
