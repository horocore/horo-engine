#pragma once

#include "Horo/Cinematic/CompositeClipPlan.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace Horo::Cinematic::MediaTestSupport {
    /** @brief One 24 Hz event track drives a 48 Hz child containing both audio and animation. */
    inline CompositeClipPlan NestedMediaPlan(TrackId eventTrack) {
        const auto root = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000001").Value();
        const auto child = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000002").Value();
        const auto audio = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000003").Value();
        const auto animation = Assets::AssetId::Parse("00000000-0000-0000-0000-000000000004").Value();
        SequenceAssetData parent{CurrentSequenceSchemaVersion, root, {1, 1}, "Intro", 11, {24, 1}};
        parent.tracks =
            {{eventTrack, SequenceTrackType::Event, 4, {}},
             {{20, 1}, SequenceTrackType::SubSequence, 1, {{child, SequenceReferenceKind::SubSequence}}, {}, {{0, 11, 21, {1, 1}, true}}}};
        SequenceAssetData nested{CurrentSequenceSchemaVersion, child, {2, 1}, "Take", 21, {48, 1}};
        nested
            .tracks = {{{3, 1},
                        SequenceTrackType::Audio,
                        1,
                        {{audio, SequenceReferenceKind::AudioClip}},
                        {},
                        {{0, 21, 21, {1, 1}, false, SequenceAudioKey{5, 0.75F, 1.0F, true}}}},
                       {{22, 1}, SequenceTrackType::Animation, 1, {{animation, SequenceReferenceKind::AnimationClip}}, {}, {{0, 21, 21}}}};
        const std::array media{SequenceResolvedReference{audio, SequenceReferenceKind::AudioClip, SequenceReferenceAvailability::Available},
                               SequenceResolvedReference{animation, SequenceReferenceKind::AnimationClip,
                                                         SequenceReferenceAvailability::Available}};
        const auto source = SequenceAsset::Create(std::move(parent));
        const auto take = SequenceAsset::Create(std::move(nested));
        REQUIRE(source.HasValue());
        REQUIRE(take.HasValue());
        auto plan = CompositeClipPlan::Create(source.Value(), SequenceCookTier::Standard, std::array{take.Value()}, media);
        REQUIRE(plan.HasValue());
        return std::move(plan).Value();
    }
}  // namespace Horo::Cinematic::MediaTestSupport
