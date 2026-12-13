#pragma once

/** @file AudioDSPPluginRegistry.h
 * @brief Transactional control-side admission of explicitly selected, trusted DSP gain inserts.
 */

#include "Horo/Audio/AudioDSPPluginABI.h"
#include "Horo/Audio/MixerGraphCompiler.h"

#include <array>
#include <memory>
#include <span>

namespace Horo::Audio {
    /** @brief Exact immutable identity provided by the verified extension host. Digests cover the artifact and complete manifest. */
    struct AudioDSPModuleIdentity final {
        std::uint64_t package{};
        std::uint64_t module{};
        std::uint64_t activation{};
        std::array<std::uint8_t, 32> artifactDigest{};
        std::array<std::uint8_t, 32> descriptorDigest{};
        bool operator==(const AudioDSPModuleIdentity &) const = default;
    };

    /** @brief Host-only approval for native in-process audio.dsp.node execution, never read from project data. */
    struct AudioDSPApproval final {
        AudioDSPModuleIdentity identity;
        bool nativeRealtimeApproved{};
        std::shared_ptr<const void> moduleLease;
    };

    /** @brief One manifest contribution and explicit target insert. The module table is copied on admission. */
    struct AudioDSPContribution final {
        std::uint64_t contribution{};
        AudioEffectId effect;
        HoroAudioDSPTableV1 table{};
    };

    /** @brief Single control-owner catalog. All mutations require exclusive access and no reentry.
     * The extension host validates package trust, digests and function ownership before calling Register.
     * Each prepared node independently pins the exact immutable activation through its final destroy call.
     */
    class AudioDSPPluginRegistry final {
    public:
        AudioDSPPluginRegistry() = default;
        AudioDSPPluginRegistry(const AudioDSPPluginRegistry &) = delete;
        AudioDSPPluginRegistry &operator=(const AudioDSPPluginRegistry &) = delete;

        /** @brief Publish the complete activation only after compiling and probing every selected insert.
         * @param approval Live host authority and lease for the candidate.
         * @param candidate Module identity of the verified contribution set.
         * @param effects Complete set of gain insert bindings for the supplied graph.
         * @param asset Detached source graph. All effects must resolve through this activation.
         * @param identity Pinned graph identity whose catalog revision equals the fresh activation.
         * @param profile Selected mixer resource and format bounds.
         * @return Prepared graph for ordinary mixer publication, or a typed failure preserving the current catalog.
         */
        [[nodiscard]] Result<std::unique_ptr<MixerRenderPlan>> Register(const AudioDSPApproval &approval,
                                                                         const AudioDSPModuleIdentity &candidate,
                                                                         std::span<const AudioDSPContribution> effects,
                                                                         const MixerAssetSchema &asset, const MixerPlanIdentity &identity,
                                                                         const MixerCompileProfile &profile);

        /** @brief Build another detached graph against the same immutable activation.
         * @param asset New source revision using the committed gain insert IDs.
         * @param identity Exact runtime owner and catalog revision for this build.
         * @param profile Selected mixer resource and format bounds.
         * @return Prepared graph or a typed rejection. Publication remains the host's responsibility.
         */
        [[nodiscard]] Result<std::unique_ptr<MixerRenderPlan>> Compile(const MixerAssetSchema &asset, const MixerPlanIdentity &identity,
                                                                        const MixerCompileProfile &profile) const;

        /** @brief Inspect a committed binding without exposing native function pointers.
         * @param effect Stable insert identity. @return Contribution ID, absent for unregistered or faulted generations.
         */
        [[nodiscard]] std::optional<std::uint64_t> Find(AudioEffectId effect) const noexcept;

        /** @brief Close an exact registration to new use. Existing graphs still require normal host retirement.
         * @param activation Generation being retired. @return False for stale or absent registrations.
         */
        [[nodiscard]] bool Revoke(std::uint64_t activation) noexcept;

    private:
        struct Catalog;
        std::shared_ptr<const Catalog> current_;
        std::uint64_t lastActivation_{};
    };
}  // namespace Horo::Audio
