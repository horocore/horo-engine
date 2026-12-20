#include "AudioMiddlewareEventBridge.h"

#include "Horo/Audio/AudioDeviceTiming.h"

#include <algorithm>
#include <cmath>

namespace Horo::Audio::Internal {
    namespace {
        using Status = MiddlewareEventStatus;
        using Operation = AudioFrontendOperation;
        using Budget = AudioMiddlewareVoiceStatus;
        using Phase = AudioMiddlewareVoicePhase;

        /** @brief Type and inclusive numeric bounds must both match the frozen schema. */
        bool InRange(const MiddlewareParameterBinding &schema, const AudioParameterValue &value) noexcept {
            if (value.index() != schema.minimum.index() || value.index() != schema.maximum.index())
                return false;
            if (const auto *number = std::get_if<float>(&value))
                return std::isfinite(*number) && std::isfinite(std::get<float>(schema.minimum)) &&
                       std::isfinite(std::get<float>(schema.maximum)) && schema.minimum <= value && value <= schema.maximum;
            return schema.minimum <= value && value <= schema.maximum;
        }

        /** @brief Reject missing dependencies and aliases before any binding can be dispatched. */
        bool ValidRegistry(const MiddlewareBridgeConfig &config) noexcept {
            for (std::size_t i = 0; i < config.events.size(); ++i) {
                const auto &event = config.events[i];
                if (!event.event.IsValid() || !event.token || !event.bus.IsValid() || !event.physical ||
                    event.physical > MaximumAudioVoiceSlots || event.virtualVoices > MaximumAudioVoiceSlots ||
                    (event.virtualStart && !event.virtualVoices))
                    return false;
                for (const auto &other : config.events.first(i))
                    if (other.event == event.event || other.token == event.token)
                        return false;
            }
            for (std::size_t i = 0; i < config.parameters.size(); ++i) {
                const auto &parameter = config.parameters[i];
                if (!parameter.parameter.IsValid() || !parameter.token || !InRange(parameter, parameter.minimum) ||
                    std::ranges::find(config.events, parameter.event, &MiddlewareEventBinding::event) == config.events.end())
                    return false;
                for (const auto &other : config.parameters.first(i))
                    if (other.event == parameter.event && (other.token == parameter.token || other.parameter == parameter.parameter))
                        return false;
            }
            return true;
        }

        /** @brief A live event retains the proxy, bus and extracted identities accepted at posting. */
        bool Matches(const AudioFrontendFrame &post, const AudioFrontendFrame &frame) noexcept {
            return post.instance == frame.instance && post.event == frame.event && post.proxy == frame.proxy &&
                   post.priority == frame.priority && post.bus == frame.bus && post.emitter.identity == frame.emitter.identity &&
                   post.listener.identity == frame.listener.identity;
        }
    }  // namespace

    /** @copydoc ValidateMiddlewareRegistry */
    bool ValidateMiddlewareRegistry(const MiddlewareBridgeConfig &config) noexcept {
        return !config.events.empty() && config.events.size() <= MaximumMiddlewareEvents &&
               config.parameters.size() <= MaximumMiddlewareParameters && ValidRegistry(config);
    }

    /** @copydoc AudioMiddlewareEventBridge::AudioMiddlewareEventBridge */
    AudioMiddlewareEventBridge::AudioMiddlewareEventBridge(AudioMiddlewareVoiceBudget &budget, MiddlewareEventAdapter &adapter) noexcept
        : budget_(budget), adapter_(adapter) {}

    /** @copydoc AudioMiddlewareEventBridge::Activate */
    MiddlewareEventStatus AudioMiddlewareEventBridge::Activate(const MiddlewareBridgeConfig &config) noexcept {
        const auto limits = budget_.Limits();
        if (!limits.IsValid() || limits.model != AudioMiddlewareModel::EventBridge || !config.scene.IsValid() ||
            config.scene.owner != limits.runtime || !MatchesAudioDeviceEpoch(config.epoch, config.epoch) ||
            config.epoch.device.owner != limits.runtime || !config.contentGeneration || !ValidateMiddlewareRegistry(config))
            return Status::InvalidRegistry;
        if (budget_.Usage().active)
            return Status::Busy;
        if (config.contentGeneration < active_.contentGeneration ||
            (config.epoch != active_.epoch && config.epoch.callbackEpoch <= active_.epoch.callbackEpoch))
            return Status::Stale;
        if (config.contentGeneration == active_.contentGeneration) {
            if (config.epoch == active_.epoch || config.scene != active_.scene)
                return Status::Stale;
            if (!std::ranges::equal(config.events, active_.events) || !std::ranges::equal(config.parameters, active_.parameters))
                return Status::InvalidRegistry;
        }
        if (!adapter_.Ready(config))
            return Status::NotReady;
        std::ranges::copy(config.events, events_.begin());
        std::ranges::copy(config.parameters, parameters_.begin());
        active_ = {config.scene, config.epoch, config.contentGeneration, std::span(events_).first(config.events.size()),
                   std::span(parameters_).first(config.parameters.size())};
        return Status::Activated;
    }

    /** @copydoc AudioMiddlewareEventBridge::Post */
    MiddlewareEventOutcome AudioMiddlewareEventBridge::Post(const MiddlewareEventBinding &event, const AudioFrontendFrame &frame,
                                                            const AudioVoiceAdmissionRequest &request, const std::uint64_t submittedAt) {
        const AudioEventVoiceCost cost{frame.instance, frame.proxy,         frame.priority,
                                       event.physical, event.virtualVoices, event.virtualStart};
        const auto decision = budget_.Reserve(request, cost);
        if (decision.status != Budget::Reserved && decision.status != Budget::ReservedVirtual)
            return {Status::BudgetRejected, frame.requestId, decision};
        const bool accepted = adapter_.Submit({frame, event.token, 0, decision.status == Budget::ReservedVirtual});
        const auto phase = accepted ? Phase::Admitted : Phase::Rejected;
        const auto status = budget_.Reconcile({frame.instance, 1, phase, frame.priority, 0, 0});
        lastRequest_ = frame.requestId;
        if (!accepted)
            return {Status::AdapterRejected, frame.requestId, {status, {}}};
        instances_[frame.instance.slot - 1] = {frame, frame.sampleFrame, submittedAt, Status::Queued};
        return {Status::Queued, frame.requestId, decision};
    }

    /** @copydoc AudioMiddlewareEventBridge::Submit */
    MiddlewareEventOutcome AudioMiddlewareEventBridge::Submit(const AudioFrontendFrame &frame, const std::uint64_t now,
                                                              const AudioVoiceAdmissionRequest *admission) {
        auto result = Dispatch(frame, now, admission);
        result.requestId = frame.requestId;
        return result;
    }

    /** @brief Resolve an operation while keeping its submission ID independent of the original event post. */
    MiddlewareEventOutcome AudioMiddlewareEventBridge::Dispatch(const AudioFrontendFrame &frame, const std::uint64_t now,
                                                                const AudioVoiceAdmissionRequest *admission) {
        if (!ValidateAudioFrontendFrame(frame, AudioMiddlewareModel::EventBridge))
            return {Status::InvalidFrame};
        if (!active_.contentGeneration)
            return {Status::NotReady};
        if (frame.scene != active_.scene || frame.epoch != active_.epoch || frame.contentGeneration != active_.contentGeneration ||
            frame.requestId <= lastRequest_ || frame.sampleFrame < now)
            return {Status::Stale};
        const auto event = std::ranges::find(active_.events, frame.event, &MiddlewareEventBinding::event);
        if (event == active_.events.end())
            return {Status::MissingEvent};
        if (frame.bus != event->bus)
            return {Status::InvalidFrame};
        if (frame.operation == Operation::Post)
            return admission ? Post(*event, frame, *admission, now) : MiddlewareEventOutcome{Status::InvalidFrame};

        auto &slot = instances_[frame.instance.slot - 1];
        if (!Matches(slot.post, frame) || slot.stopping || slot.cancelling || slot.stolen || slot.phase == Status::Tail ||
            frame.sampleFrame < slot.lastObservation)
            return {Status::Stale};
        const bool cancel = frame.operation == Operation::Cancel;
        if (cancel ? (slot.phase != Status::Queued || frame.sampleFrame >= slot.post.sampleFrame) : frame.sampleFrame < slot.lastCommand)
            return {Status::Stale};
        std::uint32_t token{};
        if (frame.operation == Operation::SetParameter) {
            const auto schema = std::ranges::find_if(active_.parameters, [&](const auto &item) {
                return item.event == frame.event && item.parameter == frame.parameter;
            });
            if (schema == active_.parameters.end())
                return {Status::MissingParameter};
            if (!InRange(*schema, frame.value))
                return {Status::OutOfRange};
            token = schema->token;
        }
        if (!adapter_.Submit({frame, event->token, token, false}))
            return {Status::AdapterRejected, slot.post.requestId};
        lastRequest_ = frame.requestId;
        slot.lastCommand = frame.sampleFrame;
        slot.cancelling = cancel;
        slot.stopping = frame.operation == Operation::Stop;
        return {Status::Queued, slot.post.requestId};
    }

    /** @copydoc AudioMiddlewareEventBridge::Observe */
    MiddlewareEventOutcome AudioMiddlewareEventBridge::Observe(const AudioMiddlewareVoiceReport &report, const std::uint64_t sampleFrame,
                                                               const bool failed) noexcept {
        if (!report.instance.IsValid() || report.instance.slot > instances_.size())
            return {Status::Stale};
        auto &slot = instances_[report.instance.slot - 1];
        const auto request = slot.post.requestId;
        const bool terminal = report.phase == Phase::Retired;
        if (slot.post.instance != report.instance || sampleFrame < slot.lastObservation || (!terminal && (failed || slot.cancelling)) ||
            (!failed && sampleFrame < (slot.cancelling ? slot.lastCommand : slot.post.sampleFrame)))
            return {Status::Stale};
        const auto status = budget_.Reconcile(report);
        if (status == Budget::Released) {
            auto result = Status::Completed;
            if (failed)
                result = Status::Failed;
            else if (slot.cancelling)
                result = Status::Cancelled;
            else if (slot.stolen)
                result = Status::Stolen;
            else if (slot.stopping && sampleFrame >= slot.lastCommand)
                result = Status::Stopped;
            slot = {};
            return {result, request, {status, {}}};
        }
        // An excess count consumes its report sequence and blocks admission until retirement.
        // Keep the same time boundary even though the reported phase is not adopted.
        if (status == Budget::Reported || status == Budget::BudgetViolation)
            slot.lastObservation = sampleFrame;
        if (status != Budget::Reported)
            return {status == Budget::Stale ? Status::Stale : Status::BudgetRejected, request, {status, {}}};
        slot.stolen |= report.phase == Phase::Stolen;
        switch (report.phase) {
            case Phase::Playing:
                slot.phase = Status::Playing;
                break;
            case Phase::Virtualized:
                slot.phase = Status::Virtualized;
                break;
            case Phase::Tail:
                slot.phase = Status::Tail;
                break;
            case Phase::Stolen:
                slot.phase = Status::Stolen;
                break;
            default:
                break;
        }
        return {slot.phase, request, {status, {}}};
    }
}  // namespace Horo::Audio::Internal
