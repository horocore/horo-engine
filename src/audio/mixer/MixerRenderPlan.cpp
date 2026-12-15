#include "MixerPlanState.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Horo::Audio::MixerDetail {
    namespace {
        /** @brief Construct a borrow over immutable prepared pointer arrays without allocating layout copies. */
        AudioPlanarBlockView Block(const BusState &bus, const std::array<AudioSample *, MaximumAudioChannels> &planes,
                                   const std::uint32_t frames, const std::uint32_t capacity) noexcept {
            return {ViewAudioChannelLayout(bus.format.layout),
                    bus.format.sampleRate,
                    {planes.data(), bus.format.layout.orderedChannels.size()},
                    frames,
                    capacity};
        }

        /** @brief Reject nonfinite/out-of-range results before binary32 conversion; canonicalize tiny samples. */
        bool Store(const double value, AudioSample &output) noexcept {
            if (!std::isfinite(value) || std::abs(value) > std::numeric_limits<AudioSample>::max())
                return false;
            const auto sample = static_cast<float>(value);
            output = sample == 0.0F || std::fpclassify(sample) == FP_SUBNORMAL ? 0.0F : sample;
            return true;
        }

        /** @brief Validate and canonicalize insert output before a later node or immutable source tap can read it. */
        bool Normalize(const AudioPlanarBlockView &block) noexcept {
            for (AudioSample *plane : block.planes)
                for (std::uint32_t frame = 0; frame < block.validFrames; ++frame)
                    if (!Store(plane[frame], plane[frame]))
                        return false;
            return true;
        }

        /** @brief Accumulate a completed source tap in canonical incoming order, preserving finite headroom. */
        bool Accumulate(const AudioPlanarBlockView &source, const AudioPlanarBlockView &destination, const float gain,
                        const std::uint32_t sourceOffset = 0) noexcept {
            for (std::size_t c = 0; c < destination.planes.size(); ++c)
                for (std::uint32_t f = 0; f < destination.validFrames; ++f)
                    if (!Store(static_cast<double>(destination.planes[c][f]) +
                                   static_cast<double>(source.planes[c][f + sourceOffset]) * gain,
                               destination.planes[c][f]))
                        return false;
            return true;
        }

        /** @brief Validate stable identity and compiled bus index before dereferencing any per-bus binding. */
        bool VoiceIdentity(const MixerRenderPlan::State &s, const MixerVoiceInput &voice, const std::uint32_t previous) noexcept {
            return voice.voice.IsValid() && voice.voice.owner == s.identity.owner && voice.voice.slot <= MaximumAudioHandleSlots &&
                   voice.voice.slot > previous && voice.graphGeneration == s.identity.generation && voice.busIndex < s.buses.size();
        }

        /** @brief Validate admitted direct routing and caller-owned dynamic buffer shape. */
        bool VoiceBuffer(const MixerRenderPlan::State &s, const MixerVoiceInput &voice, const std::uint32_t frames) noexcept {
            return s.buses[voice.busIndex].role != MixerBusRole::Return && voice.samples.validFrames >= frames &&
                   voice.samples.capacityFrames <= s.profile.maximumFrames &&
                   ValidateAudioPlanarBlock(voice.samples, s.processing[voice.busIndex].format);
        }

        /** @brief Require exact-generation, live-shaped, stable-slot-ordered direct voice inputs. */
        bool ValidVoices(const MixerRenderPlan::State &s, const std::span<const MixerVoiceInput> voices,
                         const std::uint32_t frames) noexcept {
            if (voices.size() > s.profile.maximumVoices)
                return false;
            std::uint32_t previous{};
            for (const MixerVoiceInput &voice : voices) {
                if (!VoiceIdentity(s, voice, previous) || !VoiceBuffer(s, voice, frames))
                    return false;
                previous = voice.voice.slot;
            }
            return true;
        }

        /** @brief Accept only known successful process dispositions with exact work and declared tail bounds. */
        bool ValidResult(const AudioDSPProcessResult &result, const AudioDSPNodeDescriptor &descriptor,
                         const AudioDSPProcessContext &context) noexcept {
            using enum AudioDSPProcessStatus;
            // Only a planned bypass has a host delay line. A mode mismatch skips or doubles the insert latency.
            const bool disposition = context.bypass == AudioDSPBypassMode::Process ? result.status == Processed || result.status == Tail
                                                                                   : result.status == Bypassed;
            return disposition && result.fault == AudioDSPFault::None && result.processedFrames == context.frames &&
                   result.remainingTailFrames <= descriptor.tailFrames;
        }

        /** @brief Advance prepared history in place or into a separate tap. Unprimed slots always produce silence. */
        void DelayBlock(const MixerRenderPlan::State &s, Delay &delay, const AudioPlanarBlockView &input,
                        const AudioPlanarBlockView &output) noexcept {
            if (!delay.frames)
                return;
            auto *ring = reinterpret_cast<AudioSample *>(s.storage.get() + delay.offset);
            for (std::uint32_t f = 0; f < input.validFrames; ++f) {
                auto *slot = ring + delay.cursor * input.planes.size();
                for (std::size_t c = 0; c < input.planes.size(); ++c) {
                    const auto sample = input.planes[c][f];
                    output.planes[c][f] = delay.primed < delay.frames ? 0.0F : slot[c];
                    slot[c] = sample;
                }
                if (++delay.cursor == delay.frames)
                    delay.cursor = 0;
                if (delay.primed < delay.frames)
                    ++delay.primed;
            }
        }

        /** @brief Run the insert chain with disjoint output storage; pre-fader taps become immutable only afterward. */
        bool Inserts(const MixerRenderPlan::State &s, BusState &bus, const std::uint32_t frames) noexcept {
            AudioPlanarBlockView input = Block(bus, bus.pre, frames, s.profile.maximumFrames);
            AudioPlanarBlockView output = Block(bus, bus.work, frames, s.profile.maximumFrames);
            for (Insert &insert : bus.inserts) {
                DelayBlock(s, insert.alignMain, input, input);
                std::array<AudioDSPPortBuffer, 2> inputs{{{true, input}, {}}};
                if (insert.detectorBus) {
                    const BusState &source = s.processing[*insert.detectorBus];
                    auto detector = Block(source, source.post, frames, s.profile.maximumFrames);
                    if (insert.alignDetector.frames) {
                        auto aligned = Block(bus, bus.post, frames, s.profile.maximumFrames);
                        DelayBlock(s, insert.alignDetector, detector, aligned);
                        detector = aligned;
                    }
                    inputs[1] = {true, detector};
                }
                std::array<AudioDSPPortBuffer, 1> outputs{{{true, output}}};
                const AudioDSPProcessContext context{std::span(inputs).first(insert.descriptor.inputs.size()),
                                                     outputs,
                                                     insert.parameters,
                                                     {s.storage.get() + insert.stateOffset, insert.descriptor.memory.stateBytes},
                                                     {s.storage.get() + s.scratchOffset, insert.descriptor.memory.scratchBytes},
                                                     frames,
                                                     insert.effect.bypassed ? AudioDSPBypassMode::CopyMainInput
                                                                            : AudioDSPBypassMode::Process};
                if (const AudioDSPProcessResult result = insert.node->Process(context);
                    !ValidResult(result, insert.descriptor, context) || !Normalize(output))
                    return false;
                DelayBlock(s, insert.bypass, output, output);
                std::swap(input, output);
            }
            if (input.planes.data() != bus.pre.data()) {
                for (std::size_t c = 0; c < input.planes.size(); ++c)
                    std::copy_n(input.planes[c], frames, bus.pre[c]);
            }
            return true;
        }

        /** @brief Pull only already-complete taps; destination clearing cannot touch any source buffer. */
        bool Routes(MixerRenderPlan::State &s, const MixerCompiledBus &bus, BusState &destination,
                    const AudioPlanarBlockView &accumulator) noexcept {
            for (std::uint32_t i = bus.firstIncoming; i < bus.firstIncoming + bus.incomingCount; ++i) {
                const MixerCompiledRoute &route = s.routes[i];
                const BusState &source = s.processing[route.sourceBus];
                const auto &planes = route.tap == MixerSendTap::PostFader ? source.post : source.pre;
                auto tap = Block(source, planes, accumulator.validFrames, s.profile.maximumFrames);
                auto &state = s.routeState[i];
                if (state.compensation.frames) {
                    auto aligned = Block(destination, destination.work, accumulator.validFrames, s.profile.maximumFrames);
                    DelayBlock(s, state.compensation, tap, aligned);
                    tap = aligned;
                }
                if (!Accumulate(tap, accumulator, state.gain))
                    return false;
            }
            return true;
        }

        /** @brief Publish separate post-fader storage without modifying pre-fader samples still read by sends. */
        bool Fader(const MixerCompiledBus &bus, BusState &processing, const std::uint32_t frames) noexcept {
            const float target = processing.muted ? 0.0F : processing.gain;
            for (std::uint32_t f = 0; f < frames; ++f) {
                float gain = target;
                if (processing.fadeRemaining) {
                    const auto remaining = processing.fadeRemaining--;
                    gain = remaining == 1 ? target : processing.fadeGain + (target - processing.fadeGain) / static_cast<float>(remaining);
                    processing.fadeGain = gain;
                }
                for (std::size_t c = 0; c < bus.layout.orderedChannels.size(); ++c)
                    if (!Store(static_cast<double>(processing.pre[c][f]) * gain, processing.post[c][f]))
                        return false;
            }
            return true;
        }

        /** @brief Clear all retained signal/history after a fault, leaving the complete generation owned. */
        void ResetAfterFault(MixerRenderPlan::State &s) noexcept {
            const auto reset = [](Delay &delay) noexcept {
                delay.cursor = delay.primed = 0;
            };
            for (auto &route : s.routeState)
                reset(route.compensation);
            for (BusState &bus : s.processing) {
                reset(bus.direct);
                for (Insert &insert : bus.inserts) {
                    reset(insert.alignMain);
                    reset(insert.alignDetector);
                    reset(insert.bypass);
                    insert.node->Reset();
                }
                Silence(Block(bus, bus.pre, s.profile.maximumFrames, s.profile.maximumFrames));
                Silence(Block(bus, bus.post, s.profile.maximumFrames, s.profile.maximumFrames));
                Silence(Block(bus, bus.work, s.profile.maximumFrames, s.profile.maximumFrames));
            }
        }

        /** @brief Execute one bounded bus; direct voices precede sorted incoming routes and persisted inserts. */
        bool RenderBus(MixerRenderPlan::State &s, const std::size_t index, const std::span<const MixerVoiceInput> voices,
                       const std::uint32_t frames, const std::uint32_t sourceOffset = 0) noexcept {
            const MixerCompiledBus &bus = s.buses[index];
            BusState &processing = s.processing[index];
            const AudioPlanarBlockView accumulator = Block(processing, processing.pre, frames, s.profile.maximumFrames);
            Silence(accumulator);
            Silence(Block(processing, processing.post, frames, s.profile.maximumFrames));
            Silence(Block(processing, processing.work, frames, s.profile.maximumFrames));
            if (!bus.paused) {
                for (const MixerVoiceInput &voice : voices)
                    if (voice.busIndex == index && !Accumulate(voice.samples, accumulator, 1.0F, sourceOffset))
                        return false;
            }
            DelayBlock(s, processing.direct, accumulator, accumulator);
            return Routes(s, bus, processing, accumulator) && Inserts(s, processing, frames) && Fader(bus, processing, frames);
        }
    }  // namespace

    /** @copydoc Silence */
    void Silence(const AudioPlanarBlockView &output) noexcept {
        for (AudioSample *plane : output.planes)
            std::fill_n(plane, output.capacityFrames, 0.0F);
    }

    /** @copydoc RenderPlan */
    MixerRenderStatus RenderPlan(MixerRenderPlan::State &s, const std::span<const MixerVoiceInput> voices,
                                 const AudioPlanarBlockView &output) noexcept {
        if (!ValidVoices(s, voices, output.validFrames)) {
            Silence(output);
            return MixerRenderStatus::InvalidBuffer;
        }
        for (std::size_t i = 0; i < s.buses.size(); ++i) {
            if (!RenderBus(s, i, voices, output.validFrames)) {
                ResetAfterFault(s);
                Silence(output);
                return MixerRenderStatus::DSPFault;
            }
        }
        if (s.meter)
            MeasureBus(s, output.validFrames);
        const BusState &master = s.processing.back();
        for (std::size_t c = 0; c < output.planes.size(); ++c) {
            std::copy_n(master.post[c], output.validFrames, output.planes[c]);
            std::fill(output.planes[c] + output.validFrames, output.planes[c] + output.capacityFrames, 0.0F);
        }
        return MixerRenderStatus::Rendered;
    }

    namespace {
        /** @brief Reject unprojected targets before snapshot precedence can cancel the current graph's trajectories. */
        MixerSnapshotStatus CheckSnapshotBindings(const MixerRenderPlan::State &state, const PreparedMixerSnapshot &snapshot) noexcept {
            const auto &batch = snapshot.batch;
            if (batch.commandCount == 0 || batch.commandCount > MaximumMixerSnapshotParameters)
                return MixerSnapshotStatus::InvalidTransition;
            for (std::uint32_t index = 0; index < batch.commandCount; ++index) {
                const auto *command = std::get_if<AudioAutomateParameterCommand>(&batch.commands[index].payload);
                if (!command)
                    return MixerSnapshotStatus::InvalidTransition;
                if (std::ranges::none_of(state.projections, [command](const ParameterProjection &projection) {
                    return projection.binding.address == command->request.address;
                }))
                    return MixerSnapshotStatus::InvalidBinding;
            }
            return MixerSnapshotStatus::Ok;
        }

        /** @brief Project all admitted physical values before rendering one source-offset sample through the prepared graph. */
        MixerRenderStatus RenderAutomatedSample(MixerRenderPlan::State &state, const std::span<const MixerVoiceInput> voices,
                                                const AudioPlanarBlockView &output, const AudioParameterAutomation &automation,
                                                const std::span<const AudioAutomationValueSelector> selectors,
                                                const std::uint32_t frame) noexcept {
            using enum MixerRenderStatus;
            if (!ProjectAutomation(state, automation, selectors))
                return InvalidEpoch;
            for (std::size_t bus = 0; bus < state.buses.size(); ++bus) {
                if (!RenderBus(state, bus, voices, 1, frame)) {
                    ResetAfterFault(state);
                    return DSPFault;
                }
            }
            if (state.meter)
                MeasureBus(state, 1);
            const auto &master = state.processing.back();
            for (std::size_t channel = 0; channel < output.planes.size(); ++channel)
                output.planes[channel][frame] = master.post[channel][0];
            return Rendered;
        }
    }  // namespace

    /** @copydoc RenderAutomatedPlan */
    MixerRenderResult RenderAutomatedPlan(MixerRenderPlan::State &state, const std::span<const MixerVoiceInput> voices,
                                          const AudioPlanarBlockView &output, const MixerAutomationRenderContext &context) noexcept {
        if (!ValidVoices(state, voices, output.validFrames)) {
            Silence(output);
            return {MixerRenderStatus::InvalidBuffer};
        }
        std::array<AudioAutomationValueSelector, MaximumAudioAutomationParameters> selectorStorage{};
        const std::span selectors{selectorStorage.data(), state.projections.size()};
        if (!ValidateAutomationContext(state, context, output.validFrames, selectors)) {
            Silence(output);
            return {MixerRenderStatus::InvalidEpoch};
        }
        MixerRenderResult result{MixerRenderStatus::Rendered};
        const PreparedMixerSnapshot *snapshot = context.snapshot;
        if (const auto end = context.clock.sampleFrame + output.validFrames - 1U;
            snapshot && (snapshot->batch.target.kind != AudioCommandTargetKind::ExactSampleFrame ||
                         snapshot->batch.target.clockGeneration != context.clock.generation ||
                         snapshot->batch.target.discontinuityRevision != context.clock.discontinuityRevision ||
                         snapshot->batch.target.sampleFrame < context.clock.sampleFrame || snapshot->batch.target.sampleFrame > end)) {
            result.snapshotStatus = MixerSnapshotStatus::InvalidTransition;
            snapshot = nullptr;
        } else if (snapshot) {
            result.snapshotStatus = CheckSnapshotBindings(state, *snapshot);
            if (result.snapshotStatus != MixerSnapshotStatus::Ok)
                snapshot = nullptr;
        }
        auto clock = context.clock;
        for (std::uint32_t frame = 0; frame < output.validFrames; ++frame) {
            clock.sampleFrame = context.clock.sampleFrame + frame;
            if (context.automation.Advance(clock) != AudioAutomationStatus::Ok) {
                Silence(output);
                result.status = MixerRenderStatus::InvalidEpoch;
                return result;
            }
            if (snapshot && snapshot->batch.target.sampleFrame == clock.sampleFrame) {
                result.snapshotStatus = context.transitions->Apply(*snapshot);
                if (context.automation.Advance(clock) != AudioAutomationStatus::Ok) {
                    Silence(output);
                    result.status = MixerRenderStatus::InvalidEpoch;
                    return result;
                }
            }
            result.status = RenderAutomatedSample(state, voices, output, context.automation, selectors, frame);
            if (result.status != MixerRenderStatus::Rendered) {
                Silence(output);
                return result;
            }
        }
        for (AudioSample *plane : output.planes)
            std::fill(plane + output.validFrames, plane + output.capacityFrames, 0.0F);
        return result;
    }
}  // namespace Horo::Audio::MixerDetail
