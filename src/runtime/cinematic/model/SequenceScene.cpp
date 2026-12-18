#include "Horo/Cinematic/SequenceScene.h"

#include "Horo/Cinematic/CinematicErrors.h"

#include <array>
#include <utility>

namespace Horo::Cinematic {
    /** @copydoc SampleSequenceObject */
    Result<SequenceObjectSample> SampleSequenceObject(const SequenceAsset &asset, std::uint64_t object, const Math::Transform &base,
                                                      std::uint64_t frame, SequenceChannelFilter filter) {
        using Return = Result<SequenceObjectSample>;
        if (!object || frame >= asset.Data().durationFrames || !std::in_range<CurveTime>(frame))
            return Return::Failure(MakeError(CinematicErrors::TransformSampleInvalid));
        auto local = base;
        auto &[t, q, s] = local;
        const std::array fields{&t.x, &t.y, &t.z, &q.x, &q.y, &q.z, &q.w, &s.x, &s.y, &s.z};
        bool changed{};
        SequenceObjectSample result;
        for (const auto &track : asset.Data().tracks) {
            const auto id = track.id.stableValue;
            if (track.binding.object != object || track.keys.empty() || id == filter.mute || (filter.solo && filter.solo != id))
                continue;
            const auto curve = ScalarCurveView::Create(track.keys);
            if (curve.HasError())
                return Return::Failure(curve.ErrorValue());
            const auto sample = curve.Value().Sample(static_cast<CurveTime>(frame));
            if (sample.HasError())
                return Return::Failure(sample.ErrorValue());
            const float value = sample.Value().value;
            if (track.binding.channel == SequenceChannel::LightIntensity) {
                if (value < 0)
                    return Return::Failure(MakeError(CinematicErrors::PropertySampleInvalid));
                result.lightIntensity = value;
            } else {
                *fields.at(static_cast<std::size_t>(track.binding.channel) - 1) = value;
                changed = true;
            }
        }
        if (changed) {
            auto rotation = q.TryNormalized();
            if (rotation.HasError())
                return Return::Failure(MakeError(CinematicErrors::TransformSampleInvalid));
            q = rotation.Value();
            result.local = local;
        }
        return Return::Success(result);
    }
}  // namespace Horo::Cinematic
