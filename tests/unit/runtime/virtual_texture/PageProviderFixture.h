#pragma once

/**
 * @file PageProviderFixture.h
 * @brief Small path-free texture publication for read, replay and lifecycle tests.
 */

#include "Horo/VirtualTexture/PageProvider.h"
#include "RecordingImmutableFiles.h"

#include <array>
#include <catch2/catch_test_macros.hpp>
#include <utility>

namespace Horo::VirtualTexture::Tests {
    struct ProviderFixture {
        TestSupport::RecordingImmutableFiles files;
        Assets::AssetCookCache cache{files};
        std::array<std::byte, 129> pixels{};
        TargetProfile profile{AssetCookTargetId::Parse("linux-x64").Value(), 9, 129, pixels.size(), 10, true};
        ImportRequest source{Assets::AssetId::FromBytes({4}),
                             3,
                             profile.target,
                             9,
                             {ImportSchemaVersion, 64, 0, MipPolicy::FullChain, Compression::Lossless, Semantic::Mask},
                             129,
                             1,
                             PixelFormat::R8,
                             pixels};
        PageCookOptions options{4, 40960, 65536, {}, ComputeSha256({})};
        PageGenerationLease generation;
        PageReadRequest request;
        PageProviderLimits limits{1, 4096, 65536};

        ProviderFixture() {
            pixels.back() = std::byte{127};
            generation = CookPageGeneration(source, 3, profile, options, cache).Value();
            request = {{}, {0, 2, 0}, 17, 4096};
        }

        PageOpenRequest Selection() const {
            auto bounds = options.limits;
            bounds.maximumAssets = generation->packs.size() + 1;
            auto bytes = generation->manifest.envelope.size();
            for (const auto &pack : generation->packs)
                bytes += pack.envelope.size();
            return {source.asset, generation->manifest.digest, options.dependencyFingerprint, profile, bounds, bytes};
        }

        void Publish(Assets::MemoryAssetProvider &published) const {
            published.Insert(generation->manifest.id, generation->manifest.envelope);
            for (const auto &pack : generation->packs)
                published.Insert(pack.id, pack.envelope);
        }

        std::shared_ptr<PageProvider> Create() {
            Assets::MemoryAssetProvider published;
            Publish(published);
            auto result = PageProvider::Create(published, generation, limits);
            REQUIRE(result.HasValue());
            request.generation = result.Value()->Identity();
            return std::move(result).Value();
        }
    };
}  // namespace Horo::VirtualTexture::Tests
