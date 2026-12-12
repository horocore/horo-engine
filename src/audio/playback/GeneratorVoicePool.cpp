#include "Horo/Audio/GeneratorVoicePool.h"

#include "Horo/Audio/ScheduledAudioCommandBatch.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        using Status = GeneratorVoiceStatus;
        struct Slot final {
            std::uint32_t generation{};
            std::uint64_t seed{}, frame{}, lastRequest{};
            bool active{};
            std::unique_ptr<std::byte[]> state;
            std::vector<float> cells;

            /** @brief Kernel objects have trivial destruction and occupy precomputed disjoint offsets. */
            template <typename T> T *At(const GeneratorInstruction &step) noexcept {
                static_assert(std::is_trivially_destructible_v<T> && alignof(T) <= 16);
                return reinterpret_cast<T *>(state.get() + step.stateOffset);
            }
        };

        /** @brief Resolve strictly ordered targets before advancing any state. Ties use ascending compiled instruction index. */
        bool ValidEvents(const CompiledSoundGenerator &plan, const std::span<const GeneratorEvent> events, AudioVoiceHandle voice,
                         std::uint64_t first, std::uint32_t frames) noexcept {
            if (events.size() > plan.Profile().maximumEvents || first > std::numeric_limits<std::uint64_t>::max() - frames)
                return false;
            const GeneratorEvent *previous{};
            for (const auto &event : events) {
                if (event.voice != voice || event.frame < first || event.frame >= first + frames ||
                    event.instruction >= plan.Instructions().size() || !std::isfinite(event.value))
                    return false;
                if (previous && (previous->frame > event.frame ||
                                 (previous->frame == event.frame && previous->instruction >= event.instruction)))
                    return false;
                previous = &event;
                const auto &payload = plan.Instructions()[event.instruction].node.payload;
                if (const auto *parameter = std::get_if<GeneratorParameter>(&payload)) {
                    const auto *id = std::get_if<AudioParameterId>(&event.target);
                    if (!id || *id != parameter->id || event.value < parameter->minimum || event.value > parameter->maximum)
                        return false;
                } else {
                    const auto *gate = std::get_if<GeneratorShape>(&payload);
                    const auto *id = std::get_if<AudioEventId>(&event.target);
                    if (!gate || !id || *id != gate->gate || event.rampFrames || (event.value != 0 && event.value != 1))
                        return false;
                }
            }
            return true;
        }

        /** @brief One sample of a finite ramp. A new target always starts at the last emitted value. */
        struct Scalar final {
            float value{}, target{};
            std::uint32_t remaining{};

            float Next() noexcept {
                if (remaining) {
                    const auto count = remaining--;
                    value = static_cast<float>(std::lerp(static_cast<double>(value), static_cast<double>(target), 1.0 / count));
                }
                return value;
            }
        };
        static_assert(sizeof(Scalar) <= 16);

        struct Gate final {
            GeneratorEnvelope envelope;
            bool high{};
        };
        static_assert(sizeof(Gate) <= ((sizeof(GeneratorEnvelope) + 16) & ~std::size_t{15}));

        /** @brief Apply one already checked target without lookup or allocation. */
        void Apply(Slot &slot, const GeneratorInstruction &step, const GeneratorEvent &event) noexcept {
            if (std::holds_alternative<GeneratorParameter>(step.node.payload)) {
                auto &scalar = *slot.At<Scalar>(step);
                scalar.target = event.value;
                scalar.remaining = event.rampFrames;
                if (!scalar.remaining)
                    scalar.value = event.value;
            } else {
                slot.At<Gate>(step)->high = event.value != 0;
            }
        }

        /** @brief Initialize only declared kernel objects. Parameter cells start from their pinned defaults. */
        void Reset(Slot &slot, const CompiledSoundGenerator &plan) noexcept {
            slot.frame = 0;
            for (const auto &step : plan.Instructions()) {
                const auto &p = step.node.payload;
                if (std::holds_alternative<GeneratorTone>(p))
                    std::construct_at(slot.At<GeneratorOscillator>(step));
                else if (std::holds_alternative<GeneratorWhiteNoise>(p))
                    std::construct_at(slot.At<GeneratorNoise>(step))->Reset(slot.seed, step.node.id.Value());
                else if (std::holds_alternative<GeneratorShape>(p))
                    std::construct_at(slot.At<Gate>(step));
                else if (std::holds_alternative<GeneratorSample>(p))
                    std::construct_at(slot.At<GeneratorSampler>(step));
                else if (const auto *parameter = std::get_if<GeneratorParameter>(&p))
                    std::construct_at(slot.At<Scalar>(step), Scalar{parameter->initial});
            }
        }

        /** @brief Check all retained resources against the exact compiled declarations before copying PCM. */
        bool MatchResources(const CompiledSoundGenerator &plan, std::span<const GeneratorResource> resources) {
            if (resources.size() != plan.Costs().resources)
                return false;
            for (const auto &step : plan.Instructions()) {
                const auto *sample = std::get_if<GeneratorSample>(&step.node.payload);
                if (!sample)
                    continue;
                auto it = std::ranges::find(resources, sample->clip, &GeneratorResource::clip);
                if (it == resources.end() || it->digest != sample->digest || it->sampleRate != plan.Profile().sampleRate ||
                    it->samples.size() != sample->frames)
                    return false;
            }
            return true;
        }

        /** @brief Subtraction-first budget checks avoid wrapping combined per-slot and resource charges. */
        bool Fits(const CompiledSoundGenerator &plan, std::span<const GeneratorResource> resources, const GeneratorPoolLimits &limits) {
            const auto &cost = plan.Costs();
            const auto perSlot = sizeof(Slot) + cost.stateBytes + cost.scratchBytes;
            const auto maxBytes = std::min<std::uint64_t>(limits.maximumBytes, MaximumAudioMemoryBytes);
            if (cost.operationsPerBlock > limits.maximumBlockOperations / limits.slots || perSlot > maxBytes / limits.slots)
                return false;
            auto remaining = maxBytes - limits.slots * perSlot;
            for (const auto &resource : resources) {
                if (resource.samples.size() > remaining / sizeof(float))
                    return false;
                remaining -= resource.samples.size_bytes();
            }
            return true;
        }

        /** @brief Execute a pre-resolved scalar cell. No dependency or address lookup occurs in the sample loop. */
        float Evaluate(Slot &slot, const GeneratorInstruction &step, const double rate, const std::span<const float> pcm) noexcept {
            const auto &p = step.node.payload;
            if (const auto *constant = std::get_if<GeneratorConstant>(&p))
                return constant->value;
            if (std::holds_alternative<GeneratorParameter>(p))
                return slot.At<Scalar>(step)->Next();
            if (const auto *tone = std::get_if<GeneratorTone>(&p))
                return slot.At<GeneratorOscillator>(step)->Next(tone->waveform, slot.cells[step.inputs[0]] / rate);
            if (std::holds_alternative<GeneratorWhiteNoise>(p))
                return slot.At<GeneratorNoise>(step)->Next();
            if (const auto *shape = std::get_if<GeneratorShape>(&p)) {
                auto &gate = *slot.At<Gate>(step);
                return gate.envelope.Next(shape->envelope, gate.high);
            }
            if (const auto *sample = std::get_if<GeneratorSample>(&p))
                return slot.At<GeneratorSampler>(step)->Next(pcm, sample->loop);
            const double a = slot.cells[step.inputs[0]];
            const double b = slot.cells[step.inputs[1]];
            const auto value = std::holds_alternative<GeneratorSum>(p) ? a + b : a * b;
            if (std::abs(value) > std::numeric_limits<float>::max())
                return std::numeric_limits<float>::infinity();
            return std::abs(value) < std::numeric_limits<float>::min() ? 0.0F : static_cast<float>(value);
        }
    }  // namespace

    struct GeneratorVoicePool::State final {
        CompiledSoundGenerator plan;
        GeneratorPoolLimits limits;
        AudioProcessingFormat format;
        std::vector<Slot> slots;
        std::vector<std::vector<float>> resources;
        std::vector<std::span<const float>> bindings;

        State(const CompiledSoundGenerator &compiled, const GeneratorPoolLimits &budget)
            : plan(compiled), limits(budget), format{plan.Profile().sampleRate, MakeAudioSpeakerLayout(plan.Profile().layout)},
              slots(budget.slots), resources(plan.Costs().resources), bindings(plan.Instructions().size()) {}

        Slot *Find(const AudioVoiceHandle voice, const bool live = true) noexcept {
            const auto index = voice.slot - limits.firstSlot;
            if (!voice.IsValid() || voice.owner != limits.owner || index >= slots.size())
                return nullptr;
            auto &slot = slots[index];
            if (live && (!slot.active || slot.generation != voice.generation))
                return nullptr;
            return &slot;
        }

        /** @brief Advance each cell once even when both output channels reference it. */
        bool Frame(Slot &slot, const AudioPlanarBlockView &output, std::uint32_t frame, float gain, bool silent) const noexcept {
            const auto steps = plan.Instructions();
            for (std::size_t i = 0; i < steps.size(); ++i) {
                slot.cells[i] = Evaluate(slot, steps[i], format.sampleRate, bindings[i]);
                if (!std::isfinite(slot.cells[i]))
                    return false;
            }
            for (std::size_t c = 0; c < output.planes.size(); ++c) {
                const double sample = static_cast<double>(slot.cells[plan.Outputs()[c]]) * gain;
                if (std::abs(sample) > std::numeric_limits<float>::max())
                    return false;
                output.planes[c][frame] = silent || std::abs(sample) < std::numeric_limits<float>::min() ? 0 : static_cast<float>(sample);
            }
            return true;
        }
    };

    /** @copydoc GeneratorVoicePool::Prepare */
    Result<GeneratorVoicePool> GeneratorVoicePool::Prepare(const CompiledSoundGenerator &plan,
                                                           const std::span<const GeneratorResource> resources,
                                                           const GeneratorPoolLimits &limits) {
        using Output = Result<GeneratorVoicePool>;
        if (!limits.owner.IsValid() || !limits.firstSlot || !limits.slots || limits.firstSlot > MaximumAudioHandleSlots ||
            limits.slots > MaximumAudioHandleSlots - limits.firstSlot + 1 || plan.Instructions().empty() || plan.Outputs().empty() ||
            !MatchResources(plan, resources))
            return Output::Failure(MakeError(AudioErrors::PlaybackRequestInvalid));
        if (!Fits(plan, resources, limits))
            return Output::Failure(MakeError(AudioErrors::MemoryBudgetExceeded));
        try {
            auto state = std::make_unique<State>(plan, limits);
            for (auto &slot : state->slots) {
                slot.state = std::make_unique<std::byte[]>(plan.Costs().stateBytes);
                slot.cells.resize(plan.Instructions().size());
            }
            for (std::size_t i = 0; i < resources.size(); ++i) {
                const auto &source = resources[i];
                state->resources[i].assign(source.samples.begin(), source.samples.end());
                for (std::size_t j = 0; j < plan.Instructions().size(); ++j) {
                    const auto *sample = std::get_if<GeneratorSample>(&plan.Instructions()[j].node.payload);
                    if (sample && sample->clip == source.clip)
                        state->bindings[j] = state->resources[i];
                }
            }
            return Output::Success(GeneratorVoicePool{std::move(state)});
        } catch (const std::bad_alloc &) {
            return Output::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }

    /** @copydoc GeneratorVoicePool::GeneratorVoicePool */
    GeneratorVoicePool::GeneratorVoicePool(std::unique_ptr<State> state) : state_(std::move(state)) {}
    /** @copydoc GeneratorVoicePool::GeneratorVoicePool */
    GeneratorVoicePool::GeneratorVoicePool(GeneratorVoicePool &&other) noexcept = default;
    /** @copydoc GeneratorVoicePool::~GeneratorVoicePool */
    GeneratorVoicePool::~GeneratorVoicePool() = default;

    /** @copydoc GeneratorVoicePool::Start */
    GeneratorVoiceStatus GeneratorVoicePool::Start(const AudioVoiceHandle voice, const std::uint64_t seed) noexcept {
        auto *slot = state_ ? state_->Find(voice, false) : nullptr;
        if (!slot || voice.generation <= slot->generation)
            return Status::Stale;
        if (slot->active)
            return Status::Occupied;
        slot->generation = voice.generation;
        slot->seed = seed;
        slot->lastRequest = 0;
        Reset(*slot, state_->plan);
        slot->active = true;
        return Status::Ready;
    }

    /** @copydoc GeneratorVoicePool::Restart */
    GeneratorVoiceStatus GeneratorVoicePool::Restart(const AudioVoiceHandle voice) noexcept {
        auto *slot = state_ ? state_->Find(voice) : nullptr;
        if (!slot)
            return Status::Stale;
        Reset(*slot, state_->plan);
        return Status::Ready;
    }

    /** @copydoc GeneratorVoicePool::Retire */
    GeneratorVoiceStatus GeneratorVoicePool::Retire(const AudioVoiceHandle voice) noexcept {
        auto *slot = state_ ? state_->Find(voice) : nullptr;
        if (!slot)
            return Status::Stale;
        slot->active = false;
        return Status::Ready;
    }

    /** @copydoc GeneratorVoicePool::ApplyBatch */
    GeneratorCompletion GeneratorVoicePool::ApplyBatch(const AudioCommandScope &scope, const AudioSampleClock &clock,
                                                        const ScheduledAudioCommandBatch &batch) noexcept {
        GeneratorCompletion completion{.sampleFrame = clock.sampleFrame};
        if (!batch.commandCount || batch.commandCount > MaximumScheduledAudioCommands)
            return completion;
        const auto *first = std::get_if<AudioGeneratorCommand>(&batch.commands[0].payload);
        if (!first)
            return completion;
        const auto &request = first->request;
        completion.request = request;
        const auto &target = batch.target;
        if (!state_ ||
            target.kind != AudioCommandTargetKind::ExactSampleFrame || !target.clockGeneration || !target.discontinuityRevision ||
            target.sampleFrame != clock.sampleFrame || target.clockGeneration != clock.generation ||
            target.discontinuityRevision != clock.discontinuityRevision || clock.state != AudioSampleClockState::Running ||
            clock.owner != scope.owner || !scope.epoch || clock.epoch != scope.epoch || clock.sampleRate != state_->format.sampleRate ||
            !scope.scene.IsValid() || scope.scene.owner != scope.owner)
            return completion;
        auto *slot = state_->Find(request.voice);
        if (!slot || request.asset != state_->plan.Asset().Asset() || request.revision != state_->plan.Revision() ||
            request.requestId <= slot->lastRequest) {
            completion.status = Status::Stale;
            return completion;
        }
        std::array<GeneratorEvent, MaximumScheduledAudioCommands> buffer{};
        auto events = std::span(buffer).first(batch.commandCount);
        for (std::size_t i = 0; i < events.size(); ++i) {
            const auto &item = batch.commands[i];
            const auto *action = std::get_if<AudioGeneratorCommand>(&item.payload);
            if (item.scope != scope || !action || action->request != request)
                return completion;
            events[i] = {request.voice, slot->frame, action->instruction, action->control.target, action->control.value,
                         action->control.rampFrames};
        }
        if (!ValidEvents(state_->plan, events, request.voice, slot->frame, 1))
            return completion;
        for (const auto &event : events)
            Apply(*slot, state_->plan.Instructions()[event.instruction], event);
        slot->lastRequest = request.requestId;
        completion.status = Status::Ready;
        return completion;
    }

    /** @copydoc GeneratorVoicePool::Render */
    GeneratorVoiceStatus GeneratorVoicePool::Render(const MixerVoiceInput &output, float gain, bool virtualized) noexcept {
        return RenderScheduled(output, gain, virtualized, {});
    }

    /** @copydoc GeneratorVoicePool::RenderScheduled */
    GeneratorVoiceStatus GeneratorVoicePool::RenderScheduled(const MixerVoiceInput &output, float gain, bool virtualized,
                                                             const std::span<const GeneratorEvent> events) noexcept {
        auto *slot = state_ ? state_->Find(output.voice) : nullptr;
        if (!slot)
            return Status::Stale;
        const auto &block = output.samples;
        if (!output.graphGeneration || !std::isfinite(gain) || gain < 0 || gain > 16 || !block.validFrames ||
            block.validFrames > state_->plan.Profile().maximumFrames || !ValidateAudioPlanarBlock(block, state_->format))
            return Status::InvalidBlock;
        if (!ValidEvents(state_->plan, events, output.voice, slot->frame, block.validFrames))
            return Status::InvalidBlock;
        std::size_t next{};
        for (std::uint32_t f = 0; f < block.validFrames; ++f) {
            while (next < events.size() && events[next].frame == slot->frame) {
                const auto &event = events[next++];
                Apply(*slot, state_->plan.Instructions()[event.instruction], event);
            }
            ++slot->frame;
            if (!state_->Frame(*slot, block, f, gain, virtualized)) {
                for (auto *plane : block.planes)
                    std::fill_n(plane, block.validFrames, 0.0F);
                slot->active = false;
                return Status::Fault;
            }
        }
        return virtualized ? Status::Virtual : Status::Rendered;
    }
}  // namespace Horo::Audio
