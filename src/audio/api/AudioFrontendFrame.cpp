#include "Horo/Audio/AudioFrontendFrame.h"

#include "Horo/Audio/AudioDeviceTiming.h"

#include <cmath>
#include <limits>

namespace Horo::Audio {
    namespace {
        /** @brief Require a complete scene identity and finite right-handed pose with unit orientation. */
        bool ValidPose(const AudioFrontendPose &subject, const AudioSceneContextHandle scene) noexcept {
            const auto &q = subject.pose.orientation;
            return subject.identity.IsValid() && subject.identity.context == scene && Math::IsFinite(subject.pose.position) &&
                   Math::IsFinite(q) && std::abs(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w - 1.0F) <= 0.0001F;
        }

        /** @brief Reject ambiguous extraction results instead of relying on source ordering. */
        bool CopyPose(AudioFrontendPose &target, const auto subjects) noexcept {
            bool found{};
            for (const auto &subject : subjects) {
                if (subject.identity != target.identity)
                    continue;
                if (found)
                    return false;
                target.pose = subject.motion.current;
                found = true;
            }
            return found;
        }
    }  // namespace

    /** @copydoc ValidateAudioFrontendFrame */
    bool ValidateAudioFrontendFrame(const AudioFrontendFrame &frame, const AudioMiddlewareModel model) noexcept {
        using enum AudioFrontendOperation;
        const auto owner = frame.scene.owner;
        if (frame.version != 1 || frame.operation > Cancel || !frame.scene.IsValid() ||
            !MatchesAudioDeviceEpoch(frame.epoch, frame.epoch) ||
            frame.epoch.device.owner != owner || !frame.contentGeneration || !frame.requestId || !frame.instance.IsValid() ||
            frame.instance.owner != owner || frame.instance.slot > MaximumMiddlewareInstances || !frame.event.IsValid() ||
            !frame.bus.IsValid() || frame.priority > MaximumAudioPriority || !ValidPose(frame.emitter, frame.scene) ||
            !ValidPose(frame.listener, frame.scene))
            return false;
        if (model == AudioMiddlewareModel::EventBridge) {
            if (!frame.proxy.IsValid() || frame.proxy.owner != owner || frame.proxy.slot > MaximumAudioVoiceSlots)
                return false;
        } else if (model != AudioMiddlewareModel::BackendReplacement || frame.proxy != AudioVoiceHandle{})
            return false;
        if ((frame.operation != Stop && frame.fadeFrames) ||
            frame.sampleFrame > std::numeric_limits<std::uint64_t>::max() - frame.fadeFrames)
            return false;
        if (frame.operation != SetParameter)
            return !frame.parameter.IsValid() && frame.value == AudioParameterValue{};
        const auto *number = std::get_if<float>(&frame.value);
        return frame.parameter.IsValid() && (!number || std::isfinite(*number));
    }

    /** @copydoc PrepareAudioFrontendFrame */
    std::optional<AudioFrontendFrame> PrepareAudioFrontendFrame(AudioFrontendFrame intent, const AudioSpatialFrame &spatial,
                                                              const AudioMiddlewareModel model) noexcept {
        if (!spatial.sequence || spatial.context != intent.scene || spatial.sourceCount > spatial.sources.size() ||
            spatial.listenerCount > spatial.listeners.size() || !CopyPose(intent.emitter, spatial.Sources()) ||
            !CopyPose(intent.listener, spatial.Listeners()) || !ValidateAudioFrontendFrame(intent, model))
            return std::nullopt;
        return intent;
    }
}  // namespace Horo::Audio
