#pragma once

/** @file SoundGeneratorCompiler.h
 * @brief Audio-owned schema and canonical compiler for versioned procedural voice plans.
 */

#include "Horo/Audio/AudioFormat.h"
#include "Horo/Audio/AudioIdentity.h"
#include "Horo/Audio/GeneratorKernels.h"

#include <array>
#include <span>
#include <variant>

namespace Horo::Audio {
    inline constexpr std::size_t MaximumGeneratorNodes = 256;
    inline constexpr std::size_t MaximumGeneratorLinks = MaximumGeneratorNodes * 2;

    struct GeneratorAssetTag;
    struct GeneratorNodeTag;
    struct GeneratorLinkTag;
    using GeneratorAssetId = AudioAssetIdentity<GeneratorAssetTag>;
    using GeneratorNodeId = AudioStableIdentity<GeneratorNodeTag>;
    using GeneratorLinkId = AudioStableIdentity<GeneratorLinkTag>;

    /** @brief Scalar control in physical units. A constant has no scheduled parameter address. */
    struct GeneratorConstant final {
        float value{};
    };

    /** @brief One block-rate parameter with an authored finite value interval. */
    struct GeneratorParameter final {
        AudioParameterId id;
        float minimum{}, maximum{}, initial{};
    };

    /** @brief One audio-rate oscillator with a required frequency control in Hz. */
    struct GeneratorTone final {
        GeneratorWaveform waveform{};
    };

    /** @brief A distinct deterministic stream derived from the node ID and voice seed. */
    struct GeneratorWhiteNoise final {};

    /** @brief Audio-rate shape driven by an explicit trigger address. */
    struct GeneratorShape final {
        AudioEventId gate;
        GeneratorADSR envelope;
    };

    /** @brief Same-rate mono dependency with host-resolved content fingerprint and length. */
    struct GeneratorSample final {
        AudioClipId clip;
        std::array<std::uint8_t, 32> digest{};
        std::uint32_t frames{};
        bool loop{};
    };

    /** @brief Required audio signal times required scalar control. */
    struct GeneratorScale final {};

    /** @brief Two required audio signals, combined in pin order. */
    struct GeneratorSum final {};

    /** @brief Two required audio signals, multiplied sample by sample. */
    struct GeneratorProduct final {};

    using GeneratorPayload = std::variant<GeneratorConstant, GeneratorParameter, GeneratorTone, GeneratorWhiteNoise, GeneratorShape,
                                          GeneratorSample, GeneratorScale, GeneratorSum, GeneratorProduct>;

    /** @brief Stable output pin is the node ID. An input pin is the destination ID and zero-based ordinal. */
    struct GeneratorNode final {
        GeneratorNodeId id;
        GeneratorPayload payload;
    };

    /** @brief One typed directed link. Input ordinals are stable within the schema version. */
    struct GeneratorLink final {
        GeneratorLinkId id;
        GeneratorNodeId source, destination;
        std::uint8_t input{};
    };

    /** @brief Control-owned immutable snapshot. Output nodes follow semantic speaker order. */
    struct SoundGeneratorSource final {
        GeneratorAssetId asset;
        std::uint64_t revision{};
        std::uint32_t schema{1};
        std::span<const GeneratorNode> nodes;
        std::span<const GeneratorLink> links;
        std::span<const GeneratorNodeId> outputs;
    };

    /** @brief Target identity pins admitted layout and rates independently of admission ceilings. */
    struct GeneratorProfile final {
        std::uint64_t revision{};
        AudioSpeakerPreset layout{AudioSpeakerPreset::Mono};
        std::uint32_t sampleRate{};
        std::uint32_t maximumFrames{};
        std::uint32_t maximumNodes{MaximumGeneratorNodes};
        std::uint32_t maximumLinks{MaximumGeneratorLinks};
        std::uint32_t maximumEvents{64};
        std::uint32_t maximumStateBytes{1U << 20};
        std::uint32_t maximumScratchBytes{1U << 20};
        std::uint64_t maximumOperations{1ULL << 30};
    };

    /** @brief The budget axis that denied a complete program or voice pool. */
    enum class GeneratorBudget : std::uint8_t {
        None,
        Nodes,
        Links,
        State,
        Scratch,
        Work,
        PoolBytes,
        PoolWork
    };

    /** @brief Optional control-side failure detail. An empty node denotes a whole-graph limit. */
    struct GeneratorBudgetRejection final {
        GeneratorAssetId asset;
        std::uint64_t revision{};
        GeneratorNodeId node;
        GeneratorBudget dimension{};
        std::uint64_t required{}, available{};
    };

    /** @brief One immutable instruction, with source indices resolved on control. */
    struct GeneratorInstruction final {
        GeneratorNode node;
        std::array<std::uint32_t, 2> inputs{};
        std::array<GeneratorLinkId, 2> links{};
        std::uint32_t stateOffset{};
    };

    /** @brief Per-voice charges excluding caller-owned output and shared immutable resources. */
    struct GeneratorCosts final {
        std::uint32_t stateBytes{}, scratchBytes{}, parameters{}, triggers{}, resources{}, tailFrames{};
        std::uint64_t operationsPerBlock{};
    };

    /** @brief Immutable prevalidated plan. Control owns storage and publication. */
    class CompiledSoundGenerator final {
    public:
        /** @brief Cook the current schema into stable execution order and canonical little-endian bytes.
         * @param source Borrowed graph snapshot. @param profile Pinned output constraints and resource ceilings.
         * @param rejection Optional diagnostic cleared on entry and populated on a budget failure.
         * @return Complete plan or typed failure. Unsupported schema revisions require explicit upstream migration.
         */
        [[nodiscard]] static Result<CompiledSoundGenerator> Compile(const SoundGeneratorSource &source, const GeneratorProfile &profile,
                                                                    GeneratorBudgetRejection *rejection = nullptr);

        /** @brief Read authored identity. @return Pinned procedural asset. */
        [[nodiscard]] GeneratorAssetId Asset() const noexcept {
            return asset_;
        }

        /** @brief Read exact semantic version. @return Pinned asset revision. */
        [[nodiscard]] std::uint64_t Revision() const noexcept {
            return revision_;
        }

        /** @brief Read ordered instructions. @return Span valid for this plan's lifetime. */
        [[nodiscard]] std::span<const GeneratorInstruction> Instructions() const noexcept {
            return instructions_;
        }

        /** @brief Resolve ordered output cells. @return One cell per admitted channel. */
        [[nodiscard]] std::span<const std::uint32_t> Outputs() const noexcept {
            return outputs_;
        }

        /** @brief Identify the cooked payload for host fingerprinting. @return Canonical semantic bytes. */
        [[nodiscard]] std::span<const std::byte> Bytes() const noexcept {
            return bytes_;
        }

        /** @brief Read admitted budgets. @return Immutable target profile. */
        [[nodiscard]] const GeneratorProfile &Profile() const noexcept {
            return profile_;
        }

        /** @brief Inspect precomputed charges. @return Per-voice limits at maximum block size. */
        [[nodiscard]] const GeneratorCosts &Costs() const noexcept {
            return costs_;
        }

    private:
        CompiledSoundGenerator() = default;
        GeneratorAssetId asset_;
        std::uint64_t revision_{};
        GeneratorProfile profile_;
        GeneratorCosts costs_;
        std::vector<GeneratorInstruction> instructions_;
        std::vector<std::uint32_t> outputs_;
        std::vector<std::byte> bytes_;
    };
}  // namespace Horo::Audio
