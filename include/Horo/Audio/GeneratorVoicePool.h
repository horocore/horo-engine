#pragma once

/** @file GeneratorVoicePool.h
 * @brief Fixed generator slots with deterministic advancement into borrowed mixer voice blocks.
 */

#include "Horo/Audio/MixerGraphCompiler.h"
#include "Horo/Audio/SoundGeneratorCompiler.h"

#include <optional>

namespace Horo::Audio {
    /** @brief Host-resolved, digest-verified mono dependency copied during control preparation. */
    struct GeneratorResource final {
        AudioClipId clip;
        std::array<std::uint8_t, 32> digest{};
        std::uint32_t sampleRate{};
        std::span<const AudioSample> samples;
    };

    /** @brief One host-dispatched operation at an absolute voice-local frame since start or restart.
     * Resolve instruction index on control. A gate accepts only zero or one and no ramp.
     */
    struct GeneratorEvent final {
        AudioVoiceHandle voice;
        std::uint64_t frame{};
        std::uint32_t instruction{};
        std::variant<AudioParameterId, AudioEventId> target;
        float value{};
        std::uint32_t rampFrames{};
    };

    /** @brief One pool maps a contiguous window of slots from an existing voice registry. */
    struct GeneratorPoolLimits final {
        AudioRuntimeId owner;
        std::uint32_t firstSlot{1};
        std::uint32_t slots{};
        std::uint64_t maximumBytes{}; /**< Slot records, state, sample cells and shared PCM. Excludes plan and allocator overhead. */
        std::uint64_t maximumBlockOperations{}; /**< All slots, including virtual voices. */
    };

    /** @brief Offline replay of one instruction including its input gathers. CPU seconds may be unavailable. */
    struct GeneratorNodeMeasurement final {
        GeneratorNodeId node;
        std::uint32_t stateBytes{}, scratchBytes{};
        std::optional<double> cpuSeconds;
    };

    /** @brief One detached, event-free voice block. Process CPU and elapsed seconds have different clock domains. */
    struct GeneratorMeasurement final {
        GeneratorAssetId asset;
        std::uint64_t revision{};
        GeneratorProfile profile;
        GeneratorCosts perVoice;
        std::uint32_t preparedVoices{}, activeVoices{}, frames{};
        std::optional<double> cpuSeconds;
        double elapsedSeconds{};
        bool overrun{};
        std::vector<GeneratorNodeMeasurement> nodes;
    };

    /** @brief Fixed voice execution dispositions. Rejected calls do not advance a slot. */
    enum class GeneratorVoiceStatus : std::uint8_t {
        Ready,
        Rendered,
        Virtual,
        Stale,
        Occupied,
        InvalidBlock,
        Fault
    };

    /** @brief One callback result handed to the ordinary control completion queue by the host. */
    struct GeneratorCompletion final {
        AudioGeneratorRequest request;
        std::uint64_t sampleFrame{};
        GeneratorVoiceStatus status{GeneratorVoiceStatus::InvalidBlock};
    };

    /** @brief Prepare and destroy on control. Start, restart, retire and render belong to one non-reentrant render owner.
     * The host admits live voices and resolves mixer routes before dispatch. It must detach the callback before destruction.
     */
    class GeneratorVoicePool final {
    public:
        struct State;
        /** @brief Validate the complete resource set and allocate all slot state before activation.
         * @param plan Compiled program. @param resources Pinned PCM at the program rate.
         * @param limits Exact voice slot window and combined budgets.
         * @param rejection Optional diagnostic cleared on entry and populated on a budget failure.
         * @return Complete detached pool or typed failure.
         */
        [[nodiscard]] static Result<GeneratorVoicePool> Prepare(const CompiledSoundGenerator &plan,
                                                                std::span<const GeneratorResource> resources,
                                                                const GeneratorPoolLimits &limits,
                                                                GeneratorBudgetRejection *rejection = nullptr);
        /** @brief Profile a scratch voice on detached control only. Allocates and reads clocks outside playback.
         * @param frames Nonzero block length within the compiled profile. @param seed Initial seed of both probes.
         * @return Whole-graph timing and separate node-major measurements or a typed failure.
         */
        [[nodiscard]] Result<GeneratorMeasurement> ProfileOffline(std::uint32_t frames, std::uint64_t seed) const;
        /** @brief Transfer a detached pool. @param other Inactive owner. */
        GeneratorVoicePool(GeneratorVoicePool &&other) noexcept;
        /** @brief Release resources on detached control. */
        ~GeneratorVoicePool();
        /** @brief Accept a strictly newer generation on a free slot.
         * @param voice Pre-admitted exact handle. @param seed Explicit per-voice seed. @return Slot admission.
         */
        [[nodiscard]] GeneratorVoiceStatus Start(AudioVoiceHandle voice, std::uint64_t seed) noexcept;
        /** @brief Reset a live voice to its original seed and timeline origin.
         * @param voice Exact handle. @return Ready or stale.
         */
        [[nodiscard]] GeneratorVoiceStatus Restart(AudioVoiceHandle voice) noexcept;
        /** @brief Retire a live generation without freeing storage.
         * @param voice Exact handle. @return Ready or stale.
         */
        [[nodiscard]] GeneratorVoiceStatus Retire(AudioVoiceHandle voice) noexcept;
        /** @brief Dispatch once at the exact sample boundary before the corresponding render slice.
         * @param scope Expected owner and scene. @param clock Current sample timestamp.
         * @param batch Retained, control-prepared commands. @return Numeric evidence for the entire request.
         */
        [[nodiscard]] GeneratorCompletion ApplyBatch(const AudioCommandScope &scope, const AudioSampleClock &clock,
                                                     const ScheduledAudioCommandBatch &batch) noexcept;
        /** @brief Render with typed events in strictly increasing (frame, instruction) order.
         * @param output Borrowed mixer destination. @param gain Linear trim. @param virtualized Advance silently.
         * @param events Pre-resolved operations for this complete block. The entire batch is rejected on any mismatch.
         * @return Render disposition. Invalid events leave history and caller storage unchanged.
         */
        [[nodiscard]] GeneratorVoiceStatus RenderScheduled(const MixerVoiceInput &output, float gain, bool virtualized,
                                                           std::span<const GeneratorEvent> events) noexcept;
        /** @brief Advance a complete borrowed output block. Virtual voices advance identically and write silence.
         * @param output Voice and pre-resolved mixer route, with requested validFrames.
         * @param gain Finite linear trim in [0,16]. @param virtualized Suppress signal but keep state current.
         * @return Only Rendered results may enter the mixer. A numeric fault silences and retires the voice.
         */
        [[nodiscard]] GeneratorVoiceStatus Render(const MixerVoiceInput &output, float gain, bool virtualized) noexcept;

    private:
        explicit GeneratorVoicePool(std::unique_ptr<State> state);
        std::unique_ptr<State> state_;
    };
}  // namespace Horo::Audio
