#include "Horo/Audio/AudioFrontend.h"

#include "Horo/Audio/ScheduledAudioCommandBatch.h"
#include "Horo/Audio/SoundGeneratorCompiler.h"

namespace Horo::Audio {
    namespace {
        /** @brief Resolve typed gameplay addresses on control. Parameter and trigger ID spaces are independent. */
        bool Matches(const GeneratorPayload &p, const AudioGeneratorValue &value) noexcept {
            if (const auto *parameter = std::get_if<GeneratorParameter>(&p)) {
                const auto *id = std::get_if<AudioParameterId>(&value.target);
                return id && *id == parameter->id && value.value >= parameter->minimum && value.value <= parameter->maximum;
            }
            const auto *shape = std::get_if<GeneratorShape>(&p);
            const auto *id = std::get_if<AudioEventId>(&value.target);
            return shape && id && *id == shape->gate;
        }
    }  // namespace

    /** @copydoc AudioFrontend::PrepareGeneratorBatch */
    bool AudioFrontend::PrepareGeneratorBatch(const CompiledSoundGenerator &plan, const AudioCommandScope &scope,
                                              const AudioGeneratorRequest &request, const std::span<const AudioGeneratorValue> values,
                                              const AudioCommandTarget target, ScheduledAudioCommandBatch &batch) noexcept {
        if (request.asset != plan.Asset().Asset() || request.revision != plan.Revision() || values.empty() ||
            values.size() > MaximumScheduledAudioCommands || values.size() > plan.Profile().maximumEvents ||
            target.kind != AudioCommandTargetKind::ExactSampleFrame)
            return false;
        ScheduledAudioCommandBatch candidate;
        candidate.target = target;
        const auto steps = plan.Instructions();
        for (std::size_t i = 0; i < steps.size(); ++i) {
            bool bound{};
            for (const auto &value : values) {
                if (!Matches(steps[i].node.payload, value))
                    continue;
                if (bound)
                    return false;
                bound = true;
                const AudioGeneratorCommand action{request, value, static_cast<std::uint32_t>(i)};
                candidate.commands[candidate.commandCount++] = {scope, action};
            }
        }
        return candidate.commandCount == values.size() &&
               NormalizeScheduledAudioCommandBatch(candidate, batch) == ScheduledAudioCommandBatchStatus::Ok;
    }
}  // namespace Horo::Audio
