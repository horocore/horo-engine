#include "Horo/Audio/SoundGeneratorCompiler.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <map>
#include <set>

namespace Horo::Audio {
    namespace {
        using Payload = GeneratorPayload;
        enum class Pin {
            None,
            Control,
            Signal
        };

        /** @brief Pin ordinals are schema semantics, independent of source array order. */
        Pin Input(const Payload &payload, const std::uint8_t ordinal) noexcept {
            if (ordinal > 1)
                return Pin::None;
            if (std::holds_alternative<GeneratorTone>(payload))
                return ordinal == 0 ? Pin::Control : Pin::None;
            if (std::holds_alternative<GeneratorScale>(payload))
                return ordinal == 0 ? Pin::Signal : Pin::Control;
            if (std::holds_alternative<GeneratorSum>(payload) || std::holds_alternative<GeneratorProduct>(payload))
                return Pin::Signal;
            return Pin::None;
        }

        /** @brief A scalar is never implicitly promoted to an audio source. */
        Pin Output(const Payload &payload) noexcept {
            return std::holds_alternative<GeneratorConstant>(payload) || std::holds_alternative<GeneratorParameter>(payload) ? Pin::Control
                                                                                                                             : Pin::Signal;
        }

        /** @brief Check hard ceilings before copying any untrusted lengths. */
        bool ValidProfile(const GeneratorProfile &profile) noexcept {
            return (profile.layout == AudioSpeakerPreset::Mono || profile.layout == AudioSpeakerPreset::Stereo) &&
                   profile.sampleRate >= MinimumAudioSampleRate && profile.sampleRate <= MaximumAudioSampleRate && profile.maximumFrames &&
                   profile.maximumFrames <= MaximumAudioCallbackFrames && profile.revision && profile.maximumNodes &&
                   profile.maximumNodes <= MaximumGeneratorNodes && profile.maximumLinks <= MaximumGeneratorLinks &&
                   profile.maximumEvents && profile.maximumEvents <= 256;
        }

        /** @brief Domain checking happens before constants and parameter intervals reach the render lane. */
        bool ValidControl(const Payload &payload, const bool frequency, const std::uint32_t rate) noexcept {
            const auto admitted = [=](float x) {
                return std::isfinite(x) && (!frequency || (x >= 0 && x <= static_cast<float>(rate) * 0.5F));
            };
            if (const auto *value = std::get_if<GeneratorConstant>(&payload))
                return admitted(value->value);
            const auto *parameter = std::get_if<GeneratorParameter>(&payload);
            return parameter && parameter->id.IsValid() && admitted(parameter->minimum) && admitted(parameter->maximum) &&
                   parameter->minimum <= parameter->initial && parameter->initial <= parameter->maximum;
        }

        /** @brief Check unique public bindings and pinned resource metadata before topology construction. */
        struct Bindings final {
            std::set<AudioParameterId> parameters;
            std::set<AudioEventId> triggers;
            std::map<AudioClipId, GeneratorSample> resources;

            bool Admit(const Payload &payload) {
                if (const auto *parameter = std::get_if<GeneratorParameter>(&payload))
                    return parameters.insert(parameter->id).second && ValidControl(payload, false, 0);
                if (const auto *value = std::get_if<GeneratorConstant>(&payload))
                    return std::isfinite(value->value);
                if (const auto *tone = std::get_if<GeneratorTone>(&payload))
                    return tone->waveform <= GeneratorWaveform::Square;
                if (const auto *shape = std::get_if<GeneratorShape>(&payload))
                    return shape->gate.IsValid() && triggers.insert(shape->gate).second && shape->envelope.sustain >= 0 &&
                           shape->envelope.sustain <= 1;
                if (const auto *sample = std::get_if<GeneratorSample>(&payload)) {
                    if (!sample->clip.IsValid() || !sample->frames || sample->digest == std::array<std::uint8_t, 32>{})
                        return false;
                    const auto &prior = resources.try_emplace(sample->clip, *sample).first->second;
                    return prior.digest == sample->digest && prior.frames == sample->frames;
                }
                return !payload.valueless_by_exception();
            }
        };

        /** @brief All temporary edges are control-only and addressed by stable node ID. */
        struct Vertex final {
            GeneratorInstruction instruction;
            std::array<GeneratorNodeId, 2> sources{};
            std::vector<GeneratorNodeId> children;
            std::uint32_t incoming{};
            std::uint32_t index{};
        };

        using Graph = std::map<GeneratorNodeId, Vertex>;

        /** @brief Resolve one exact writer, rejecting malformed pin and type combinations. */
        bool Connect(Graph &graph, const GeneratorLink &link, const std::uint32_t rate) {
            const auto source = graph.find(link.source);
            const auto target = graph.find(link.destination);
            if (source == graph.end() || target == graph.end() || source == target || link.input >= 2)
                return false;
            auto &vertex = target->second;
            const auto &producer = source->second.instruction.node.payload;
            const auto &consumer = vertex.instruction.node.payload;
            if (vertex.sources[link.input].IsValid() || Input(consumer, link.input) != Output(producer))
                return false;
            if (std::holds_alternative<GeneratorTone>(consumer) && !ValidControl(producer, true, rate))
                return false;
            vertex.sources[link.input] = link.source;
            vertex.instruction.links[link.input] = link.id;
            ++vertex.incoming;
            source->second.children.push_back(link.destination);
            return true;
        }

        /** @brief Canonical Kahn traversal. Every terminal must be explicitly present in the output table. */
        bool Order(Graph &graph, const SoundGeneratorSource &source, std::vector<GeneratorInstruction> &result) {
            std::set<GeneratorNodeId> ready;
            for (const auto &[id, vertex] : graph) {
                if (vertex.children.empty() && std::ranges::find(source.outputs, id) == source.outputs.end())
                    return false;
                for (std::uint8_t pin = 0; pin < 2; ++pin)
                    if (Input(vertex.instruction.node.payload, pin) != Pin::None && !vertex.sources[pin].IsValid())
                        return false;
                if (!vertex.incoming)
                    ready.insert(id);
            }
            while (!ready.empty()) {
                auto &vertex = graph.at(*ready.begin());
                ready.erase(ready.begin());
                for (std::size_t pin = 0; pin < vertex.sources.size(); ++pin)
                    if (vertex.sources[pin].IsValid())
                        vertex.instruction.inputs[pin] = graph.at(vertex.sources[pin]).index;
                vertex.index = static_cast<std::uint32_t>(result.size());
                result.push_back(vertex.instruction);
                for (auto child : vertex.children)
                    if (--graph.at(child).incoming == 0)
                        ready.insert(child);
            }
            return result.size() == graph.size();
        }

        /** @brief Derive costs from the actual scalar kernels, with one aligned state region per node. */
        GeneratorKernelCost Cost(const Payload &p) noexcept {
            if (std::holds_alternative<GeneratorTone>(p))
                return GeneratorOscillator::Cost();
            if (std::holds_alternative<GeneratorWhiteNoise>(p))
                return GeneratorNoise::Cost();
            if (std::holds_alternative<GeneratorShape>(p)) {
                auto cost = GeneratorEnvelope::Cost();
                cost.stateBytes += sizeof(bool);
                return cost;
            }
            if (std::holds_alternative<GeneratorSample>(p))
                return GeneratorSampler::Cost();
            return {sizeof(float), 0, 4};
        }

        /** @brief Resolve state offsets and charge the fixed sample cells and bounded event scan. */
        bool Charge(std::vector<GeneratorInstruction> &instructions, GeneratorCosts &costs, const GeneratorProfile &profile,
                    GeneratorBudgetRejection &denial) {
            costs.operationsPerBlock = 48ULL * profile.maximumEvents;
            if (costs.operationsPerBlock > profile.maximumOperations) {
                denial = {{}, 0, {}, GeneratorBudget::Work, costs.operationsPerBlock, profile.maximumOperations};
                return false;
            }
            for (auto &step : instructions) {
                const auto cost = Cost(step.node.payload);
                step.stateOffset = costs.stateBytes;
                costs.stateBytes += static_cast<std::uint32_t>((cost.stateBytes + 15U) & ~std::size_t{15});
                costs.scratchBytes += sizeof(float);
                costs.operationsPerBlock += (cost.operationsPerSample + 16ULL) * profile.maximumFrames;
                if (const auto *shape = std::get_if<GeneratorShape>(&step.node.payload))
                    costs.tailFrames = std::max(costs.tailFrames, shape->envelope.releaseFrames);
                const auto check = [&](GeneratorBudget axis, std::uint64_t need, std::uint64_t limit) {
                    if (need <= limit)
                        return true;
                    denial = {{}, 0, step.node.id, axis, need, limit};
                    return false;
                };
                if (!check(GeneratorBudget::State, costs.stateBytes, profile.maximumStateBytes) ||
                    !check(GeneratorBudget::Scratch, costs.scratchBytes, profile.maximumScratchBytes) ||
                    !check(GeneratorBudget::Work, costs.operationsPerBlock, profile.maximumOperations))
                    return false;
            }
            return true;
        }

        /** @brief Schema v1 uses fixed-width little-endian fields. Never serialize C++ padding or addresses. */
        struct Encoder final {
            std::vector<std::byte> &bytes;

            void Word(std::uint64_t value, unsigned width = 4) {
                for (unsigned i = 0; i < width; ++i) {
                    bytes.push_back(static_cast<std::byte>(value & 255U));
                    value >>= 8;
                }
            }

            void Scalar(float value) {
                Word(std::bit_cast<std::uint32_t>(value == 0 ? 0.0F : value));
            }

            void operator()(GeneratorConstant p) {
                Scalar(p.value);
            }

            void operator()(GeneratorParameter p) {
                Word(p.id.Value(), 8);
                Scalar(p.minimum);
                Scalar(p.maximum);
                Scalar(p.initial);
            }

            void operator()(GeneratorTone p) {
                Word(static_cast<std::uint8_t>(p.waveform), 1);
            }

            void operator()(GeneratorWhiteNoise) {}

            void operator()(GeneratorShape p) {
                Word(p.gate.Value(), 8);
                Word(p.envelope.attackFrames);
                Word(p.envelope.decayFrames);
                Scalar(p.envelope.sustain);
                Word(p.envelope.releaseFrames);
            }

            void operator()(const GeneratorSample &p) {
                for (auto v : p.clip.Asset().Bytes())
                    Word(v, 1);
                for (auto v : p.digest)
                    Word(v, 1);
                Word(p.frames);
                Word(p.loop, 1);
            }

            void operator()(GeneratorScale) {}

            void operator()(GeneratorSum) {}

            void operator()(GeneratorProduct) {}

            void Write(const SoundGeneratorSource &source, const CompiledSoundGenerator &plan) {
                const auto &profile = plan.Profile();
                const auto &cost = plan.Costs();
                Word(0x474E5348);  // HSNG
                Word(source.schema);
                Word(2);  // Compiler, built-in kernel and deterministic stream policy revision.
                for (auto byte : source.asset.Asset().Bytes())
                    Word(byte, 1);
                Word(source.revision, 8);
                Word(profile.revision, 8);
                Word(profile.sampleRate);
                Word(profile.maximumFrames);
                Word(profile.maximumEvents);
                Word(cost.stateBytes);
                Word(cost.scratchBytes);
                Word(cost.operationsPerBlock, 8);
                Word(cost.parameters);
                Word(cost.triggers);
                Word(cost.resources);
                Word(cost.tailFrames);
                Word(plan.Outputs().size());
                for (auto output : plan.Outputs())
                    Word(output);
                Word(plan.Instructions().size());
                for (const auto &step : plan.Instructions()) {
                    Word(step.node.id.Value(), 8);
                    Word(step.node.payload.index(), 1);
                    Word(step.stateOffset);
                    for (std::size_t pin = 0; pin < 2; ++pin) {
                        Word(step.links[pin].Value(), 8);
                        Word(step.inputs[pin]);
                    }
                    std::visit(*this, step.node.payload);
                }
            }
        };
    }  // namespace

    /** @copydoc CompiledSoundGenerator::Compile */
    Result<CompiledSoundGenerator> CompiledSoundGenerator::Compile(const SoundGeneratorSource &source, const GeneratorProfile &profile,
                                                                   GeneratorBudgetRejection *rejection) {
        using Plan = Result<CompiledSoundGenerator>;
        if (rejection)
            *rejection = {};
        const auto denied = [&](GeneratorBudgetRejection failure) {
            failure.asset = source.asset;
            failure.revision = source.revision;
            if (rejection)
                *rejection = failure;
            return Plan::Failure(MakeError(AudioErrors::CookBudgetExceeded));
        };
        const auto invalid = [] {
            return Plan::Failure(MakeError(AudioErrors::GraphBuildFailed));
        };
        if (!ValidProfile(profile))
            return Plan::Failure(MakeError(AudioErrors::CookProfileInvalid));
        if (!source.asset.IsValid() || !source.revision || source.schema != 1 || source.nodes.empty() ||
            source.outputs.size() != (profile.layout == AudioSpeakerPreset::Mono ? 1U : 2U))
            return invalid();
        if (source.nodes.size() > profile.maximumNodes)
            return denied({{}, 0, {}, GeneratorBudget::Nodes, source.nodes.size(), profile.maximumNodes});
        if (source.links.size() > profile.maximumLinks)
            return denied({{}, 0, {}, GeneratorBudget::Links, source.links.size(), profile.maximumLinks});
        try {
            CompiledSoundGenerator plan;
            plan.asset_ = source.asset;
            plan.revision_ = source.revision;
            plan.profile_ = profile;
            Bindings bindings;
            Graph graph;
            for (const auto &node : source.nodes) {
                if (!node.id.IsValid() || !bindings.Admit(node.payload) || !graph.try_emplace(node.id).second)
                    return invalid();
                graph.at(node.id).instruction.node = node;
            }
            std::set<GeneratorLinkId> links;
            for (const auto &link : source.links)
                if (!link.id.IsValid() || !links.insert(link.id).second || !Connect(graph, link, profile.sampleRate))
                    return invalid();
            if (!Order(graph, source, plan.instructions_))
                return invalid();
            for (const auto id : source.outputs) {
                const auto cell = graph.find(id);
                if (cell == graph.end() || Output(cell->second.instruction.node.payload) != Pin::Signal)
                    return invalid();
                plan.outputs_.push_back(cell->second.index);
            }
            plan.costs_.parameters = static_cast<std::uint32_t>(bindings.parameters.size());
            plan.costs_.triggers = static_cast<std::uint32_t>(bindings.triggers.size());
            plan.costs_.resources = static_cast<std::uint32_t>(bindings.resources.size());
            GeneratorBudgetRejection denial;
            if (!Charge(plan.instructions_, plan.costs_, profile, denial))
                return denied(denial);
            Encoder{plan.bytes_}.Write(source, plan);
            return Plan::Success(std::move(plan));
        } catch (const std::bad_alloc &) {
            return Plan::Failure(MakeError(AudioErrors::MemoryAllocationFailed));
        }
    }
}  // namespace Horo::Audio
