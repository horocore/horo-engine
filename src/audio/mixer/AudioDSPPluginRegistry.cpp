#include "Horo/Audio/AudioDSPPluginRegistry.h"

#include "Horo/Audio/AudioErrors.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <new>
#include <utility>
#include <vector>

namespace Horo::Audio {
    namespace {
        using PlanResult = Result<std::unique_ptr<MixerRenderPlan>>;

        /** @brief Reject incomplete or mismatched host handoffs before inspecting any entry point. */
        bool Approved(const AudioDSPApproval &approval, const AudioDSPModuleIdentity &candidate) noexcept {
            const auto present = [](const auto &digest) {
                return std::ranges::any_of(digest, [](const auto byte) {
                    return byte != 0;
                });
            };
            return approval.nativeRealtimeApproved && approval.moduleLease && approval.moduleLease.use_count() > 0 &&
                   approval.identity == candidate && candidate.package != 0 && candidate.module != 0 && candidate.activation != 0 &&
                   present(candidate.artifactDigest) && present(candidate.descriptorDigest);
        }

        /** @brief v1 has an exact table shape and supports canonical mono and stereo only. */
        bool ValidTable(const HoroAudioDSPTableV1 &table) noexcept {
            return table.size == sizeof(table) && table.major == 1 && table.minor == 0 && table.reserved == 0 &&
                   table.guarantees == HORO_AUDIO_DSP_RT_V1 && table.prepare && table.process && table.reset && table.destroy &&
                   table.maximumOperationsPerFrame != 0 && table.stateBytes != 0 && (table.channels == 1 || table.channels == 2);
        }

        /** @brief Bound the entire set and reject conflicting identities before any provider preparation. */
        bool ValidSet(const std::span<const AudioDSPContribution> effects) noexcept {
            if (effects.empty() || effects.size() > MaximumMixerAssetEffects)
                return false;
            for (std::size_t index = 0; index < effects.size(); ++index) {
                const auto &entry = effects[index];
                if (!entry.effect.IsValid() || entry.contribution == 0 || !ValidTable(entry.table))
                    return false;
                for (const auto &previous : effects.first(index))
                    if (entry.effect == previous.effect || entry.contribution == previous.contribution)
                        return false;
            }
            return true;
        }

        /** @brief Detached probe planes provide aligned nonaliasing storage before graph publication. */
        struct alignas(AudioDSPMemoryAlignment) ProbePlanes final {
            std::array<std::array<float, MaximumAudioCallbackFrames>, 2> inputs{};
            // Reserve a full alignment unit after the largest block without misaligning the next channel.
            static constexpr std::size_t GuardFrames = AudioDSPMemoryAlignment / sizeof(float);
            std::array<std::array<float, MaximumAudioCallbackFrames + GuardFrames>, 2> outputs{};
        };
    }  // namespace

    /** @brief All table and module storage stays pinned through the last node's control-thread destructor. */
    struct AudioDSPPluginRegistry::Catalog final {
        class Node;
        class Factory;
        AudioDSPApproval approval;
        AudioRuntimeId owner;
        std::vector<AudioDSPContribution> effects;
        // A callback can only close admission. No other data is published through this flag.
        static_assert(std::atomic<bool>::is_always_lock_free);
        mutable std::atomic<bool> faulted{};

        const AudioDSPContribution *Lookup(const AudioEffectId id) const noexcept {
            const auto entry = std::ranges::find(effects, id, &AudioDSPContribution::effect);
            return entry == effects.end() ? nullptr : &*entry;
        }
    };

    /** @brief Host-owned C++ adapter. Only the fixed-width table crosses into the provider. */
    class AudioDSPPluginRegistry::Catalog::Node final : public IAudioDSPNode {
    public:
        Node(std::shared_ptr<const Catalog> catalog, const HoroAudioDSPTableV1 &table, const AudioProcessingFormat &format,
             const float gain)
            : catalog_(std::move(catalog)), table_(table) {
            descriptor_.inputs.push_back({AudioDSPPortKind::Main, format, table.maximumFrames});
            descriptor_.outputs = descriptor_.inputs;
            descriptor_.parameters.push_back({AudioParameterId::Create(1).Value(), 0.0F, 16.0F, gain});
            descriptor_.memory = {table.stateBytes, table.scratchBytes, AudioDSPMemoryAlignment};
            descriptor_.maximumFrames = table.maximumFrames;
            descriptor_.latencyFrames = table.latencyFrames;
            descriptor_.tailFrames = table.tailFrames;
        }

        ~Node() override {
            if (state_)
                table_.destroy(state_);
        }

        const AudioDSPNodeDescriptor &Descriptor() const noexcept override {
            return descriptor_;
        }

        Result<void> Prepare(const AudioDSPPrepareContext &context) override {
            if (const auto valid = ValidateAudioDSPPreparation(descriptor_, context); valid.HasError())
                return valid;
            if (state_ || table_.prepare(context.stateStorage.data(), table_.stateBytes, context.maximumFrames) != 0)
                return Result<void>::Failure(MakeError(AudioErrors::ProviderFailed, "DSP preparation failed."));
            state_ = context.stateStorage.data();
            maximumFrames_ = context.maximumFrames;
            if (!Probe(context.scratchStorage))
                return Result<void>::Failure(MakeError(AudioErrors::ProviderFailed, "DSP processing probe failed."));
            return Result<void>::Success();
        }

        AudioDSPProcessResult Process(const AudioDSPProcessContext &context) noexcept override {
            if (!state_ || state_ != context.stateStorage.data() || context.frames > maximumFrames_ ||
                !ValidateAudioDSPProcess(descriptor_, context))
                return {AudioDSPProcessStatus::Rejected, AudioDSPFault::InvalidInput};
            HoroAudioDSPBlockV1 block{};
            block.frames = context.frames;
            block.channels = table_.channels;
            block.gain = context.parameters.front().value;
            block.scratch = context.scratchStorage.data();
            block.scratchBytes = table_.scratchBytes;
            for (std::uint32_t channel = 0; channel < table_.channels; ++channel) {
                block.input[channel] = context.inputs.front().block.planes[channel];
                block.output[channel] = context.outputs.front().block.planes[channel];
                if (context.bypass == AudioDSPBypassMode::CopyMainInput)
                    std::copy_n(block.input[channel], block.frames, block.output[channel]);
                else if (context.bypass == AudioDSPBypassMode::Silence)
                    std::fill_n(block.output[channel], block.frames, 0.0F);
            }
            if (context.bypass != AudioDSPBypassMode::Process)
                return {AudioDSPProcessStatus::Bypassed, AudioDSPFault::None, block.frames};
            if (catalog_->faulted.load(std::memory_order_relaxed))
                return {AudioDSPProcessStatus::Fault, AudioDSPFault::InternalError};
            const auto result = Dispatch(block);
            if (result.fault != AudioDSPFault::None)
                catalog_->faulted.store(true, std::memory_order_relaxed);
            return result;
        }

        void Reset() noexcept override {
            if (state_ && !catalog_->faulted.load(std::memory_order_relaxed))
                table_.reset(state_);
        }

    private:
        /** @brief Check all reported counts and reject non-finite samples before downstream processing. */
        AudioDSPProcessResult Dispatch(const HoroAudioDSPBlockV1 &block) noexcept {
            HoroAudioDSPResultV1 result{};
            if (table_.process(state_, &block, &result) != 0)
                return {AudioDSPProcessStatus::Fault, AudioDSPFault::InternalError};
            if (result.processedFrames != block.frames || result.remainingTailFrames > table_.tailFrames)
                return {AudioDSPProcessStatus::Fault, AudioDSPFault::InvalidOutput};
            if (result.operations > static_cast<std::uint64_t>(table_.maximumOperationsPerFrame) * block.frames)
                return {AudioDSPProcessStatus::Fault, AudioDSPFault::WorkBudgetExceeded};
            for (std::uint32_t channel = 0; channel < block.channels; ++channel)
                for (std::uint32_t frame = 0; frame < block.frames; ++frame)
                    if (!std::isfinite(block.output[channel][frame]))
                        return {AudioDSPProcessStatus::Fault, AudioDSPFault::NonFiniteOutput};
            return {AudioDSPProcessStatus::Processed, AudioDSPFault::None, block.frames, result.remainingTailFrames};
        }

        /** @brief Exercise a full block and a partial block on detached storage. Reset all history before adoption. */
        bool Probe(const std::span<std::byte> scratch) {
            auto planes = std::make_unique<ProbePlanes>();
            HoroAudioDSPBlockV1 block{};
            block.channels = table_.channels;
            block.scratch = scratch.data();
            block.scratchBytes = table_.scratchBytes;
            block.gain = descriptor_.parameters.front().defaultValue;
            for (std::uint32_t channel = 0; channel < table_.channels; ++channel) {
                planes->inputs[channel][0] = 0.25F;
                block.input[channel] = planes->inputs[channel].data();
                block.output[channel] = planes->outputs[channel].data();
            }
            constexpr float unwritten = std::numeric_limits<float>::infinity();
            const auto checkedFrames = maximumFrames_ + ProbePlanes::GuardFrames;
            for (const auto frames : {maximumFrames_, 1U}) {
                block.frames = frames;
                for (std::uint32_t channel = 0; channel < block.channels; ++channel)
                    std::fill_n(block.output[channel], checkedFrames, unwritten);
                if (Dispatch(block).fault != AudioDSPFault::None)
                    return false;
                for (std::uint32_t channel = 0; channel < block.channels; ++channel)
                    for (std::size_t frame = frames; frame < checkedFrames; ++frame)
                        if (block.output[channel][frame] != unwritten)
                            return false;
            }
            Reset();
            std::ranges::fill(scratch, std::byte{});
            return true;
        }

        std::shared_ptr<const Catalog> catalog_;
        const HoroAudioDSPTableV1 &table_;
        AudioDSPNodeDescriptor descriptor_;
        void *state_{};
        std::uint32_t maximumFrames_{};
    };

    /** @brief Resolve only explicit gain insert bindings. No implicit fallback or callback discovery. */
    class AudioDSPPluginRegistry::Catalog::Factory final : public IMixerDSPFactory {
    public:
        explicit Factory(std::shared_ptr<const Catalog> catalog) : catalog_(std::move(catalog)) {}

        Result<MixerDSPStrategy> Create(const MixerEffectDescriptor &effect, const AudioProcessingFormat &format) override {
            const auto *entry = catalog_->Lookup(effect.id);
            const auto *parameters = std::get_if<MixerGainEffectParameters>(&effect.parameters);
            if (!entry || !parameters || effect.kind != MixerEffectKind::Gain)
                return Result<MixerDSPStrategy>::Failure(MakeError(AudioErrors::ProviderUnavailable));
            const auto &table = entry->table;
            const auto preset = table.channels == 1 ? AudioSpeakerPreset::Mono : AudioSpeakerPreset::Stereo;
            if (format.sampleRate != table.sampleRate || format.layout != MakeAudioSpeakerLayout(preset))
                return Result<MixerDSPStrategy>::Failure(MakeError(AudioErrors::DeviceFormatUnsupported));
            const auto gain = std::pow(10.0F, parameters->gainDb / 20.0F);
            ++resolved;
            auto node = std::make_unique<Node>(catalog_, table, format, gain);
            const auto work = static_cast<std::uint64_t>(table.maximumOperationsPerFrame) + table.channels;
            return Result<MixerDSPStrategy>::Success({std::move(node), work});
        }

        std::size_t resolved{};

    private:
        std::shared_ptr<const Catalog> catalog_;
    };

    /** @copydoc AudioDSPPluginRegistry::Register */
    PlanResult AudioDSPPluginRegistry::Register(const AudioDSPApproval &approval, const AudioDSPModuleIdentity &candidate,
                                                const std::span<const AudioDSPContribution> effects, const MixerAssetSchema &asset,
                                                const MixerPlanIdentity &identity, const MixerCompileProfile &profile) {
        if (!Approved(approval, candidate) || candidate.activation <= lastActivation_ || candidate.activation != identity.catalogRevision)
            return PlanResult::Failure(MakeError(AudioErrors::ProviderUnavailable));
        if (!ValidSet(effects))
            return PlanResult::Failure(MakeError(AudioErrors::DspContractInvalid));
        try {
            auto catalog = std::make_shared<Catalog>();
            catalog->approval = approval;
            catalog->owner = identity.owner;
            catalog->effects.assign(effects.begin(), effects.end());
            Catalog::Factory factory{catalog};
            auto plan = CompileMixerGraph(asset, identity, profile, &factory);
            if (plan.HasError())
                return plan;
            if (factory.resolved != effects.size())
                return PlanResult::Failure(MakeError(AudioErrors::DspContractInvalid, "Unbound DSP contribution."));
            current_ = std::move(catalog);
            lastActivation_ = candidate.activation;
            return plan;
        } catch (const std::bad_alloc &) {
            return PlanResult::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }

    /** @copydoc AudioDSPPluginRegistry::Compile */
    PlanResult AudioDSPPluginRegistry::Compile(const MixerAssetSchema &asset, const MixerPlanIdentity &identity,
                                               const MixerCompileProfile &profile) const {
        if (!current_ || current_->owner != identity.owner || lastActivation_ != identity.catalogRevision ||
            current_->faulted.load(std::memory_order_relaxed))
            return PlanResult::Failure(MakeError(AudioErrors::ProviderUnavailable));
        Catalog::Factory factory{current_};
        auto plan = CompileMixerGraph(asset, identity, profile, &factory);
        if (plan.HasValue() && current_->faulted.load(std::memory_order_relaxed))
            return PlanResult::Failure(MakeError(AudioErrors::ProviderFailed));
        return plan;
    }

    /** @copydoc AudioDSPPluginRegistry::Find */
    std::optional<std::uint64_t> AudioDSPPluginRegistry::Find(const AudioEffectId effect) const noexcept {
        if (!current_ || current_->faulted.load(std::memory_order_relaxed))
            return std::nullopt;
        const auto *entry = current_->Lookup(effect);
        if (!entry)
            return std::nullopt;
        return entry->contribution;
    }

    /** @copydoc AudioDSPPluginRegistry::Revoke */
    bool AudioDSPPluginRegistry::Revoke(const std::uint64_t activation) noexcept {
        if (!current_ || lastActivation_ != activation)
            return false;
        current_.reset();
        return true;
    }
}  // namespace Horo::Audio
