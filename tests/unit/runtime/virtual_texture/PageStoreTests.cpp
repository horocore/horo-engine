#include "Horo/VirtualTexture/PageStore.h"
#include "Horo/VirtualTexture/TextureCookInput.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <map>
#include <string>

namespace Horo::VirtualTexture {
    namespace {
        struct Files final : ImmutableFileStorage {
            mutable std::map<std::string, std::vector<std::uint8_t>> entries;
            mutable std::size_t stores{};
            mutable std::size_t loads{};
            std::size_t failAt{};
            bool failRead{};
            bool damageWrite{};
            CancellationSource *stop{};
            CancellationToken *callerToken{};

            Result<std::optional<std::vector<std::uint8_t>>> Load(std::string_view path, std::size_t,
                                                                  const CancellationToken &) const override {
                ++loads;
                if (failRead)
                    return Result<std::optional<std::vector<std::uint8_t>>>::Failure(MakeError(PageEncodingFailed));
                const auto found = entries.find(std::string(path));
                return Result<std::optional<std::vector<std::uint8_t>>>::Success(found == entries.end() ? std::nullopt
                                                                                                        : std::optional{found->second});
            }

            Result<void> Store(std::string_view path, std::span<const std::uint8_t> bytes, const CancellationToken &) const override {
                if (++stores == failAt)
                    return Result<void>::Failure(MakeError(PageEncodingFailed));
                if (!entries.try_emplace(std::string(path), bytes.begin(), bytes.end()).second)
                    return Result<void>::Failure(MakeError(PageIntegrityFailed));
                if (damageWrite)
                    entries.at(std::string(path)).back() ^= 1;
                if (stop)
                    stop->RequestCancellation();
                if (callerToken)
                    *callerToken = {};
                return Result<void>::Success();
            }
        };

        struct CookFixture {
            Files files;
            Assets::AssetCookCache cache{files};
            std::array<std::byte, 129> pixels{};
            TargetProfile profile{AssetCookTargetId::Parse("linux-x64").Value(), 9, 129, pixels.size(), 10, true};
            ImportRequest request{Assets::AssetId::FromBytes({4}),
                                  3,
                                  profile.target,
                                  9,
                                  {ImportSchemaVersion, 64, 0, MipPolicy::FullChain, Compression::Lossless, Semantic::Mask},
                                  129,
                                  1,
                                  PixelFormat::R8,
                                  pixels};
            PageCookOptions options{4, 40960, 65536, {}, ComputeSha256({})};

            Result<PageGenerationLease> Cook(const CancellationToken &stop = {}) const {
                return CookPageGeneration(request, 3, profile, options, cache, stop);
            }
        };
    }  // namespace

    TEST_CASE("Virtual texture generation declares every page and stores complete Assets envelopes", "[vtx][store]") {
        CookFixture fixture;
        fixture.pixels.back() = std::byte{127};
        const auto result = fixture.Cook();
        REQUIRE(result.HasValue());
        const auto &generation = *result.Value();
        REQUIRE(generation.pages.size() == 10);
        REQUIRE(generation.packs.size() == 3);
        CHECK(fixture.files.stores == 4);
        const auto root = Assets::DecodeCookedArtifact(generation.manifest.envelope);
        REQUIRE(root.HasValue());
        CHECK(root.Value().id == fixture.request.asset);
        CHECK(root.Value().type.Value() == "core.vtx");
        CHECK(root.Value().cacheKeyDigest == generation.manifest.key.digest);
        REQUIRE(root.Value().payload.size() >= 12);
        CHECK(std::string(root.Value().payload.begin(), root.Value().payload.begin() + 8) == "HOROVTX1");
        CHECK(root.Value().payload[8] == PageManifestVersion);
        CHECK(generation.pages[2].coordinate == PageCoordinate{0, 2, 0});
        CHECK(generation.pages[3].coordinate == PageCoordinate{1, 0, 0});
        CHECK(generation.pages.back().coordinate == PageCoordinate{7, 0, 0});

        std::vector<std::byte> page(generation.encoding.PageBytes());
        std::size_t consumed{};
        for (std::size_t i = 0; i < generation.pages.size(); ++i) {
            const auto &range = generation.pages[i];
            REQUIRE(range.pack == i / fixture.options.pagesPerPack);
            const auto &pack = generation.packs.at(range.pack);
            const auto decoded = Assets::DecodeCookedArtifact(pack.envelope);
            REQUIRE(decoded.HasValue());
            CHECK(decoded.Value().type.Value() == "core.vtx.pack");
            CHECK(decoded.Value().id == pack.id);
            CHECK(pack.digest == ComputeSha256(std::as_bytes(std::span{pack.envelope})));
            const auto payload = std::as_bytes(std::span{decoded.Value().payload});
            REQUIRE(range.offset == consumed);
            REQUIRE(range.receipt.storedBytes <= payload.size() - consumed);
            const auto stored = payload.subspan(consumed, range.receipt.storedBytes);
            REQUIRE(generation.encoding.Decode(range.receipt, stored, page).HasValue());
            if (i == 2)
                CHECK(page.front() == std::byte{127});
            consumed += stored.size();
            if ((i + 1) % fixture.options.pagesPerPack == 0 || i + 1 == generation.pages.size()) {
                REQUIRE(consumed == payload.size());
                consumed = 0;
            }
        }
        const auto retry = fixture.Cook();
        REQUIRE(retry.HasValue());
        CHECK(retry.Value()->manifest.envelope == generation.manifest.envelope);
        CHECK(fixture.files.stores == 4);
    }

    TEST_CASE("Virtual texture generations distinguish grouping, dependency and exact source evidence", "[vtx][store]") {
        CookFixture fixture;
        const auto prior = fixture.Cook().Value();
        SECTION("regrouped") {
            ++fixture.options.pagesPerPack;
        }
        SECTION("new closure") {
            ++fixture.options.dependencyFingerprint.bytes[0];
        }
        SECTION("changed pixels") {
            fixture.pixels[0] = std::byte{8};
        }
        SECTION("new target") {
            fixture.request.target = fixture.profile.target = AssetCookTargetId::Parse("windows-x64").Value();
        }
        const auto replaced = fixture.Cook();
        REQUIRE(replaced.HasValue());
        CHECK(replaced.Value()->manifest.key != prior->manifest.key);
        CHECK(replaced.Value()->packs.front().key != prior->packs.front().key);
        CHECK(replaced.Value()->packs.front().id == prior->packs.front().id);
        CHECK(prior->manifest.digest == ComputeSha256(std::as_bytes(std::span{prior->manifest.envelope})));
    }

    TEST_CASE("Virtual texture cook rejects incomplete inventory or stale source before cache access", "[vtx][store]") {
        CookFixture fixture;
        SECTION("zero group") {
            fixture.options.pagesPerPack = 0;
        }
        SECTION("source") {
            --fixture.profile.maxSourceBytes;
        }
        SECTION("raw byte limit") {
            --fixture.options.maximumRawBytes;
        }
        SECTION("root also counts") {
            fixture.options.limits.maximumAssets = 3;
        }
        SECTION("manifest") {
            fixture.options.limits.maximumArtifactBytes = 1024;
        }
        SECTION("aggregate") {
            fixture.options.maximumArtifactBytes = 1500;
        }
        SECTION("missing fingerprint") {
            fixture.options.dependencyFingerprint = {};
        }
        SECTION("changed revision") {
            ++fixture.request.sourceRevision;
        }
        REQUIRE(fixture.Cook().HasError());
        CHECK(fixture.files.loads == 0);
        CHECK(fixture.files.stores == 0);
    }

    TEST_CASE("Virtual texture cache corruption never produces a replacement or overwrites immutable entries", "[vtx][store]") {
        CookFixture fixture;
        const auto prior = fixture.Cook().Value();
        auto &bytes = fixture.files.entries.begin()->second;
        bytes.back() ^= 1;
        const auto corrupt = fixture.Cook();
        REQUIRE(corrupt.HasError());
        CHECK(corrupt.ErrorValue().code.Value() == PageIntegrityFailed.code.Value());
        CHECK(fixture.files.stores == 4);
        CHECK(prior->manifest.digest == ComputeSha256(std::as_bytes(std::span{prior->manifest.envelope})));
    }

    TEST_CASE("Cancelled and failed pack writes leave no selected manifest and can retry", "[vtx][store]") {
        CookFixture fixture;
        CancellationSource stop;
        auto token = stop.Token();
        SECTION("shutdown and caller token replacement after one pack") {
            fixture.files.stop = &stop;
            fixture.files.callerToken = &token;
        }
        SECTION("second pack fails") {
            fixture.files.failAt = 2;
        }
        SECTION("shutdown after one pack") {
            fixture.files.stop = &stop;
        }
        REQUIRE(fixture.Cook(token).HasError());
        REQUIRE(fixture.files.entries.size() == 1);
        fixture.files.stop = nullptr;
        fixture.files.callerToken = nullptr;
        fixture.files.failAt = 0;
        REQUIRE(fixture.Cook().HasValue());
        CHECK(fixture.files.entries.size() == 4);
    }

    TEST_CASE("Healthy page cache recovery reads the complete inventory without touching staging", "[vtx][recovery]") {
        CookFixture fixture;
        const auto expected = fixture.Cook().Value();
        Files staging;
        const Assets::AssetCookCache replacement{staging};
        const auto before = fixture.files.loads;
        const auto result = RecoverPageCache(*expected, fixture.cache, replacement);
        REQUIRE(result.HasValue());
        CHECK(result.Value().condition == PageCacheCondition::Verified);
        CHECK_FALSE(result.Value().affected.IsValid());
        CHECK(fixture.files.loads == before + expected->packs.size() + 1);
        CHECK(staging.loads == 0);
        CHECK(staging.stores == 0);
    }

    TEST_CASE("Page recovery never follows damaged manifest offsets or copies compromised cache bytes", "[vtx][recovery]") {
        CookFixture fixture;
        const auto expected = fixture.Cook().Value();
        const auto canonical = fixture.files.entries;
        auto &files = fixture.files.entries;
        const auto root = std::ranges::find(files, expected->manifest.envelope, &decltype(fixture.files.entries)::value_type::second);
        REQUIRE(root != files.end());
        auto reason = PageCacheCondition::Corrupt;
        auto id = expected->manifest.id;
        SECTION("truncated root") {
            root->second.resize(1);
        }
        SECTION("unrecognized manifest version with valid outer digest") {
            auto artifact = Assets::DecodeCookedArtifact(root->second).Value();
            ++artifact.payload[8];
            artifact.payloadDigest = ComputeSha256(std::as_bytes(std::span{artifact.payload}));
            root->second = Assets::EncodeCookedArtifact(artifact).Value();
            reason = PageCacheCondition::IncompatibleManifest;
        }
        SECTION("out of range page offset in a valid outer envelope") {
            auto artifact = Assets::DecodeCookedArtifact(root->second).Value();
            const auto offset = artifact.payload.size() - 100 + 12 + 8;
            std::fill_n(artifact.payload.begin() + offset, 8, 0xff);
            artifact.payloadDigest = ComputeSha256(std::as_bytes(std::span{artifact.payload}));
            root->second = Assets::EncodeCookedArtifact(artifact).Value();
        }
        SECTION("missing root") {
            files.erase(root);
            reason = PageCacheCondition::Missing;
        }
        SECTION("missing pack") {
            const auto &pack = expected->packs.back();
            id = pack.id;
            const auto it = std::ranges::find(files, pack.envelope, &decltype(fixture.files.entries)::value_type::second);
            REQUIRE(it != files.end());
            files.erase(it);
            reason = PageCacheCondition::Missing;
        }
        SECTION("pack hash mismatch") {
            const auto &pack = expected->packs.front();
            id = pack.id;
            const auto it = std::ranges::find(files, pack.envelope, &decltype(fixture.files.entries)::value_type::second);
            REQUIRE(it != files.end());
            it->second.back() ^= 1;
        }
        const auto damaged = files;
        Files staging;
        const Assets::AssetCookCache replacement{staging};
        const auto recovered = RecoverPageCache(*expected, fixture.cache, replacement);
        REQUIRE(recovered.HasValue());
        CHECK(recovered.Value().condition == reason);
        CHECK(recovered.Value().affected == id);
        CHECK(files == damaged);
        CHECK(staging.entries == canonical);
        CHECK(staging.loads == canonical.size() * 2);
    }

    TEST_CASE("Page cache recovery propagates storage failures and verifies staging before selection", "[vtx][recovery]") {
        CookFixture fixture;
        const auto expected = fixture.Cook().Value();
        const auto canonical = fixture.files.entries;
        fixture.files.entries.clear();
        Files staging;
        const Assets::AssetCookCache replacement{staging};
        CancellationSource stop;
        auto token = stop.Token();
        SECTION("shutdown and caller token replacement during rebuild") {
            staging.stop = &stop;
            staging.callerToken = &token;
        }
        SECTION("read error is not corruption") {
            fixture.files.failRead = true;
        }
        SECTION("interrupted rebuild") {
            staging.stop = &stop;
        }
        SECTION("failed root after all packs") {
            staging.failAt = canonical.size();
        }
        SECTION("silent write corruption") {
            staging.damageWrite = true;
        }
        SECTION("same cache") {
            CHECK(RecoverPageCache(*expected, fixture.cache, fixture.cache).HasError());
            CHECK(fixture.files.entries.empty());
            return;
        }
        SECTION("distinct cache views cannot stage partial packs in the current storage") {
            const Assets::AssetCookCache alias{fixture.files};
            const auto loads = fixture.files.loads;
            const auto stores = fixture.files.stores;
            fixture.files.failAt = stores + 2;
            const auto rejected = RecoverPageCache(*expected, fixture.cache, alias);
            REQUIRE(rejected.HasError());
            CHECK(rejected.ErrorValue().code.Value() == ImportErrors::InvalidSource.code.Value());
            CHECK(fixture.files.loads == loads);
            CHECK(fixture.files.stores == stores);
            CHECK(fixture.files.entries.empty());
            REQUIRE(RecoverPageCache(*expected, fixture.cache, replacement).HasValue());
            CHECK(staging.entries == canonical);
            return;
        }
        const auto failed = RecoverPageCache(*expected, fixture.cache, replacement, token);
        REQUIRE(failed.HasError());
        CHECK(fixture.files.entries.empty());
        if (fixture.files.failRead) {
            CHECK(failed.ErrorValue().code.Value() == PageEncodingFailed.code.Value());
            CHECK(staging.stores == 0);
        }
        if (staging.damageWrite) {
            CHECK(failed.ErrorValue().code.Value() == PageIntegrityFailed.code.Value());
            CHECK(staging.entries != canonical);
            return;
        }
        fixture.files.failRead = false;
        if (staging.stop)
            CHECK(staging.entries.size() == 1);
        staging.stop = nullptr;
        staging.callerToken = nullptr;
        staging.failAt = 0;
        REQUIRE(RecoverPageCache(*expected, fixture.cache, replacement).HasValue());
        CHECK(staging.entries == canonical);
    }

    namespace {
        struct ProducerFixture : CookFixture {
            TextureReference reference{request.asset, Semantic::Mask, AddressMode::Clamp, MipPolicy::FullChain, TextureTier::Atlas};
            TextureCookRevision base{request.asset, 3, 10, options.dependencyFingerprint};
            TextureCookRevision next{request.asset, 4, 11, options.dependencyFingerprint};

            Result<TextureCookInput::Lease> Capture(const CancellationToken &stop = {}) const {
                return TextureCookInput::Capture(request, reference, TextureTier::Atlas, profile, base, stop);
            }
        };
    }  // namespace

    TEST_CASE("Texture producer leases detach source bytes and recook a dirty edge with verified reuse", "[vtx][producer]") {
        ProducerFixture source;
        const auto initial = source.Capture().Value();
        source.pixels.fill(std::byte{123});
        const auto original = initial->Cook(source.base, source.profile, source.options, source.cache).Value();
        CookFixture pristine;
        CHECK(original->manifest.envelope == pristine.Cook().Value()->manifest.envelope);

        auto edited = initial->ReplaceRegion(source.base, source.next, {128, 0, 1, 1, std::span{source.pixels}.last(1)}).Value();
        source.pixels.fill(std::byte{0});
        CHECK(initial->Revision() == source.base);
        CHECK(edited->Revision() == source.next);
        source.options.previous = original;
        const auto replacement = edited->Cook(source.next, source.profile, source.options, source.cache).Value();
        CHECK(replacement->reusedPages > 0);
        CHECK(replacement->pages[2].receipt.decodedDigest != original->pages[2].receipt.decodedDigest);
        CHECK(replacement->pages[3].receipt.decodedDigest != original->pages[3].receipt.decodedDigest);
        CookFixture expected;
        expected.pixels.back() = std::byte{123};
        expected.request.sourceRevision = source.next.sourceRevision;
        const auto full = CookPageGeneration(expected.request, 4, expected.profile, expected.options, expected.cache).Value();
        CHECK(replacement->manifest.envelope == full->manifest.envelope);
        REQUIRE(replacement->packs.size() == full->packs.size());
        for (std::size_t pack = 0; pack < full->packs.size(); ++pack)
            CHECK(replacement->packs[pack].envelope == full->packs[pack].envelope);
    }

    TEST_CASE("Texture producer retries a stale second edit against the latest lease", "[vtx][producer]") {
        ProducerFixture source;
        const auto initial = source.Capture().Value();
        const std::array firstPixel{std::byte{23}};
        const std::array lastPixel{std::byte{59}};
        const auto first = initial->ReplaceRegion(source.base, source.next, {0, 0, 1, 1, firstPixel}).Value();
        auto finalRevision = source.next;
        ++finalRevision.operation;
        ++finalRevision.sourceRevision;
        const TextureRegionUpdate lastEdit{128, 0, 1, 1, lastPixel};
        const auto stale = first->ReplaceRegion(source.base, finalRevision, lastEdit);
        REQUIRE(stale.HasError());
        CHECK(stale.ErrorValue().code.Value() == ImportErrors::Stale.code.Value());
        CHECK(source.files.stores == 0);

        const auto second = first->ReplaceRegion(source.next, finalRevision, lastEdit).Value();
        CHECK(initial->Revision() == source.base);
        CHECK(first->Revision() == source.next);
        const auto edited = second->Cook(finalRevision, source.profile, source.options, source.cache).Value();
        CookFixture expected;
        expected.pixels.front() = firstPixel.front();
        expected.pixels.back() = lastPixel.front();
        expected.request.sourceRevision = finalRevision.sourceRevision;
        const auto full =
            CookPageGeneration(expected.request, finalRevision.sourceRevision, expected.profile, expected.options, expected.cache).Value();
        CHECK(edited->manifest.envelope == full->manifest.envelope);
    }

    TEST_CASE("Texture producer edits preserve exact multi-row RGBA offsets and wrapped borders", "[vtx][producer]") {
        ProducerFixture source;
        std::array<std::byte, 3 * 4 * 4> pixels{};
        source.request.width = 3;
        source.request.height = 4;
        source.request.format = PixelFormat::Rgba8;
        source.request.pixels = pixels;
        source.request.settings.semantic = source.reference.semantic = Semantic::LinearColor;
        source.request.settings.address = source.reference.address = AddressMode::Repeat;
        source.request.settings.border = 1;
        source.options.maximumRawBytes = 65536;
        const auto initial = source.Capture().Value();
        std::array<std::byte, 16> patch{};
        patch.front() = std::byte{5};
        patch.back() = std::byte{7};
        const auto edited = initial->ReplaceRegion(source.base, source.next, {1, 2, 2, 2, patch}).Value();
        patch.fill(std::byte{0});
        const auto result = edited->Cook(source.next, source.profile, source.options, source.cache).Value();
        pixels[28] = std::byte{5};
        pixels[47] = std::byte{7};
        source.request.sourceRevision = 4;
        CookFixture expected;
        const auto full = CookPageGeneration(source.request, 4, source.profile, source.options, expected.cache).Value();
        CHECK(result->manifest.envelope == full->manifest.envelope);
    }

    TEST_CASE("Producer admission requires a current material slot and bounded source evidence", "[vtx][producer]") {
        ProducerFixture source;
        CancellationSource stop;
        SECTION("cancelled") {
            stop.RequestCancellation();
        }
        SECTION("stale source") {
            ++source.base.sourceRevision;
        }
        SECTION("other asset") {
            source.base.asset = Assets::AssetId::FromBytes({5});
        }
        SECTION("missing operation") {
            source.base.operation = 0;
        }
        SECTION("missing closure") {
            source.base.dependencyFingerprint = {};
        }
        SECTION("profile overflow") {
            --source.profile.maxSourceBytes;
        }
        SECTION("unavailable tier") {
            source.reference.required = TextureTier::Sparse;
        }
        SECTION("other material") {
            source.reference.address = AddressMode::Repeat;
        }
        SECTION("unknown source schema") {
            ++source.request.settings.version;
        }
        CHECK(source.Capture(stop.Token()).HasError());
        CHECK(source.files.stores == 0);
    }

    TEST_CASE("Rejected texture edits leave their original lease reusable", "[vtx][producer]") {
        ProducerFixture source;
        const auto initial = source.Capture().Value();
        TextureRegionUpdate patch{128, 0, 1, 1, std::span{source.pixels}.last(1)};
        auto base = source.base;
        CancellationSource stop;
        SECTION("cancelled") {
            stop.RequestCancellation();
        }
        SECTION("superseded base") {
            ++base.operation;
        }
        SECTION("same operation") {
            source.next.operation = base.operation;
        }
        SECTION("same revision") {
            source.next.sourceRevision = base.sourceRevision;
        }
        SECTION("changed material") {
            source.next.dependencyFingerprint = {};
        }
        SECTION("wrong source") {
            source.next.asset = {};
        }
        SECTION("empty region") {
            patch.width = 0;
        }
        SECTION("wrapped x") {
            patch.x = UINT32_MAX;
        }
        SECTION("wrapped width") {
            patch.width = UINT32_MAX;
        }
        SECTION("outside image") {
            patch.y = 1;
        }
        SECTION("truncated pixels") {
            patch.pixels = {};
        }
        SECTION("extra pixels") {
            patch.pixels = source.pixels;
        }
        CHECK(initial->ReplaceRegion(base, source.next, patch, stop.Token()).HasError());
        CHECK(initial->Cook(source.base, source.profile, source.options, source.cache).HasValue());
    }

    TEST_CASE("Stale or cancelled texture work cannot populate the cook cache", "[vtx][producer]") {
        ProducerFixture source;
        const auto initial = source.Capture().Value();
        CancellationSource stop;
        SECTION("cancelled") {
            stop.RequestCancellation();
        }
        SECTION("newer operation") {
            ++source.base.operation;
        }
        SECTION("source superseded") {
            ++source.base.sourceRevision;
        }
        SECTION("material changed") {
            source.options.dependencyFingerprint = {};
        }
        SECTION("profile changed") {
            ++source.profile.revision;
        }
        SECTION("limits changed at same revision") {
            ++source.profile.maxPages;
        }
        const auto result = initial->Cook(source.base, source.profile, source.options, source.cache, stop.Token());
        REQUIRE(result.HasError());
        const auto &expected = stop.Token().IsCancellationRequested() ? ExtractionCancelled : ImportErrors::Stale;
        CHECK(result.ErrorValue().code.Value() == expected.code.Value());
        CHECK(source.files.stores == 0);
    }
}  // namespace Horo::VirtualTexture
