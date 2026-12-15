#pragma once

/** @file AudioExtensionLifetime.h
 * @brief Control-thread admission and unload barrier for one verified audio extension activation.
 */

#include "Horo/Foundation/Result.h"

#include <cstdint>
#include <memory>

namespace Horo::Audio {
    /** @brief InUse requires later retry. Stale performs no action. Retired confirms release of all shared pins. */
    enum class AudioExtensionUnload : std::uint8_t {
        Stale,
        InUse,
        Retired
    };

    /** @brief One host-issued module lease shared across all audio owners of the activation.
     * @details Serialize creation, pinning and unload on control. Keep callback-visible pins on the owning
     * graph, service or spatial snapshot until detachment and job join. Never release the final pin on a callback.
     * The host must gate provider admission, retire owners and retain this barrier until Retired. Destruction
     * neither invalidates existing pins nor authorizes unloading executable code.
     */
    class AudioExtensionLifetime final {
    public:
        AudioExtensionLifetime(const AudioExtensionLifetime &) = delete;
        AudioExtensionLifetime &operator=(const AudioExtensionLifetime &) = delete;
        AudioExtensionLifetime(AudioExtensionLifetime &&other) noexcept;
        AudioExtensionLifetime &operator=(AudioExtensionLifetime &&) = delete;

        /** @brief Bind an already verified activation without loading code or granting trust.
         * @param activation Nonzero, non-reused host activation generation.
         * @param lease Host ownership token shared by every user of this code, moved in by the host.
         * @return Active barrier or a typed rejection of an invalid generation or non-owning lease.
         */
        [[nodiscard]] static Result<AudioExtensionLifetime> Create(std::uint64_t activation, std::shared_ptr<const void> lease);

        /** @brief Issue ownership for a prepared provider or work item on control.
         * @param activation Exact activation generation.
         * @return Module pin or typed stale/closed rejection. Never fall back to an unpinned binding.
         */
        [[nodiscard]] Result<std::shared_ptr<const void>> Pin(std::uint64_t activation) const;

        /** @brief Close issuance and release the barrier's own pin. No wait, cancellation or forced unload.
         * @param activation Exact activation generation.
         * @return InUse while any owner remains or this barrier is releasing its lease, Retired after release, or Stale.
         */
        [[nodiscard]] AudioExtensionUnload TryUnload(std::uint64_t activation) noexcept;

    private:
        AudioExtensionLifetime(std::uint64_t activation, std::shared_ptr<const void> lease) noexcept;
        std::uint64_t activation_;
        std::shared_ptr<const void> admission_;
        std::weak_ptr<const void> retirement_;
        bool releasing_{};
    };
}  // namespace Horo::Audio
