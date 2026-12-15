#include "Horo/Cinematic/CinematicErrors.h"
#include "Horo/Cinematic/SequenceAsset.h"

#include <array>
#include <nlohmann/json.hpp>

namespace Horo::Cinematic {
    namespace {
        using Json = nlohmann::json;

        Json EncodePlayback(const SequencePlaybackSettings &settings) {
            constexpr std::array loops{"once", "loop", "pingPong"};
            constexpr std::array clocks{"committedSimulation", "unscaledFixedControl", "monotonicWall", "external"};
            return {{"loopMode", loops.at(static_cast<std::size_t>(settings.loopMode))},
                    {"clockSource", clocks.at(static_cast<std::size_t>(settings.clockSource))},
                    {"pausePolicy", settings.pausePolicy == SequencePausePolicy::FollowGameplay ? "followGameplay" : "playerOnly"},
                    {"dilationPolicy",
                     settings.dilationPolicy == SequenceDilationPolicy::SourceNative ? "sourceNative" : "applyGameplayScale"},
                    {"pauseGameplay", settings.pauseGameplay},
                    {"hideHUD", settings.hideHud}};
        }

        Json EncodeTrack(const SequenceTrackSchema &track) {
            constexpr std::array types{"transform", "property", "cameraCut", "event", "audio", "subSequence", "animation"};
            constexpr std::array kinds{"audioClip", "subSequence", "bindingDescriptor", "animationClip"};
            Json result{{"id", {{"stableValue", track.id.stableValue}, {"generation", track.id.generation}}},
                        {"type", types.at(static_cast<std::size_t>(track.type))},
                        {"keyframeCount", track.keyframeCount},
                        {"references", Json::array()}};
            for (const auto &reference : track.references)
                result["references"].push_back(
                    {{"assetId", reference.asset.ToString()}, {"kind", kinds.at(static_cast<std::size_t>(reference.kind))}});
            if (track.binding.object)
                result["channelBinding"] = {{"object", track.binding.object}, {"channel", static_cast<unsigned>(track.binding.channel)}};
            for (const auto &cut : track.cuts)
                result["cuts"].push_back({{"frame", cut.frame}, {"object", cut.object}});
            for (const auto &window : track.windows) {
                result["windows"].push_back({{"firstFrame", window.firstFrame},
                                             {"duration", window.duration},
                                             {"childDuration", window.childDuration},
                                             {"numerator", window.speed.numerator},
                                             {"denominator", window.speed.denominator},
                                             {"syncToParent", window.syncToParent}});
                if (window.audio) {
                    const auto &audio = *window.audio;
                    result["windows"].back()["audio"] = {{"key", audio.key},
                                                         {"gain", audio.gain},
                                                         {"pitch", audio.pitch},
                                                         {"loop", audio.loop}};
                }
            }
            for (const auto &key : track.keys)
                result["keys"].push_back({{"frame", key.time},
                                          {"value", key.value},
                                          {"interpolation", static_cast<unsigned>(key.interpolation)},
                                          {"in", {{"frames", key.tangentIn.timeOffset}, {"value", key.tangentIn.valueOffset}}},
                                          {"out", {{"frames", key.tangentOut.timeOffset}, {"value", key.tangentOut.valueOffset}}}});
            return result;
        }
    }  // namespace

    /** @copydoc SerializeSequenceAsset */
    Result<std::string> SerializeSequenceAsset(const SequenceAsset &asset) {
        using Return = Result<std::string>;
        const auto &data = asset.Data();
        try {
            const Json header{{"schemaVersion", {{"major", data.version.major}, {"minor", data.version.minor}}},
                              {"assetId", data.asset.ToString()},
                              {"name", data.name},
                              {"sequenceId", {{"stableValue", data.sequence.stableValue}, {"generation", data.sequence.generation}}},
                              {"durationFrames", data.durationFrames},
                              {"frameRate", {{"numerator", data.frameRate.numerator}, {"denominator", data.frameRate.denominator}}},
                              {"playback", EncodePlayback(data.playback)}};
            auto output = header.dump();
            output.pop_back();
            output += R"(,"tracks":[)";
            for (const auto &track : data.tracks) {
                if (output.back() != '[')
                    output += ',';
                const auto encoded = EncodeTrack(track).dump();
                if (output.size() + encoded.size() + 2 > SequenceSchemaHardLimits::SourceBytes)
                    return Return::Failure(MakeError(CinematicErrors::SequenceSchemaLimitExceeded));
                output += encoded;
            }
            output += "]}";
            return Return::Success(std::move(output));
        } catch (const Json::exception &) {
            return Return::Failure(MakeError(CinematicErrors::SequenceSchemaMalformed));
        }
    }
}  // namespace Horo::Cinematic
