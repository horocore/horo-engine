#include "AllocationProbe.h"
#include "Horo/Runtime/Ui/UiErrors.h"
#include "Horo/Runtime/Ui/UiGlyphAtlas.h"

#include <algorithm>
#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        template <typename Revision> Revision RevisionValue(const std::uint64_t value) {
            const auto revision = Revision::Create(value);
            REQUIRE(revision.HasValue());
            return revision.Value();
        }

        UiOwnershipGeneration Owner() {
            return RevisionValue<UiOwnershipGeneration>(37);
        }

        UiTextFaceId Face() {
            SerializedUiId bytes{};
            bytes.back() = 1;
            const auto face = UiTextFaceId::Create(bytes);
            REQUIRE(face.HasValue());
            return face.Value();
        }

        UiGlyphAtlasGlyphKey Key(const std::uint32_t glyph) {
            return {Face(), glyph, {UiTextScale::Create(UiTextLayoutScaleUnit).Value()}, RevisionValue<UiFontFaceRevision>(1)};
        }

        UiGlyphAtlasDescriptor Descriptor(const std::uint32_t maximumFramesInFlight = 2, const std::uint32_t maximumUsesPerFrame = 2) {
            return {Owner(),
                    {8, 4},
                    {4, 4},
                    UiGlyphAtlasRasterFormat::Alpha8,
                    Key(0),
                    {1, 8, 64, maximumFramesInFlight, maximumUsesPerFrame, 1},
                    RevisionValue<UiGlyphAtlasRevision>(1)};
        }

        UiGlyphAtlasRasterData Raster(const UiGlyphAtlasGlyphKey key, std::array<std::byte, 16> &bytes) {
            return {key, UiGlyphAtlasRasterFormat::Alpha8, 4, 4, 4, std::span<const std::byte>{bytes}};
        }

        template <typename Value> void RequireError(const Result<Value> &result, const ErrorCodeDescriptor &expected) {
            REQUIRE(result.HasError());
            REQUIRE(result.ErrorValue().code.Value() == expected.code.Value());
        }

        UiGlyphAtlas MakeAtlas() {
            auto created = UiGlyphAtlas::Create(Descriptor());
            REQUIRE(created.HasValue());
            return std::move(created).Value();
        }

        UiGlyphAtlasUploadId CompleteUpload(UiGlyphAtlas &atlas, const UiGlyphAtlasGlyphKey key, std::array<std::byte, 16> &bytes,
                                            const std::uint64_t completionValue) {
            const auto requested = atlas.RequestUpload(Raster(key, bytes));
            REQUIRE(requested.HasValue());
            const auto upload = requested.Value();
            REQUIRE(atlas.DescribeUpload(upload).HasValue());
            REQUIRE(atlas.Payload(upload).HasValue());
            REQUIRE(atlas.MarkSubmitted(upload, {1, completionValue}).HasValue());
            REQUIRE(atlas.Payload(upload).HasError());
            REQUIRE(atlas.Complete(upload).HasValue());
            REQUIRE(atlas.State(upload).Value() == UiGlyphAtlasUploadState::Ready);
            return upload;
        }

        TEST_CASE("Glyph atlas admits bounded uploads and resolves missing glyphs to the resident fallback", "[runtime_ui][glyph_atlas]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            const auto fallbackUpload = atlas.RequestUpload(Raster(Key(0), bytes));
            REQUIRE(fallbackUpload.HasValue());
            REQUIRE(atlas.Snapshot().pendingEntries == 1);
            REQUIRE(atlas.Snapshot().occupiedTiles == 1);
            REQUIRE(atlas.Snapshot().tileCapacity >= atlas.Snapshot().occupiedTiles);
            REQUIRE(atlas.Snapshot().pendingUploadBytes == bytes.size());

            auto frame = atlas.BeginFrame();
            REQUIRE(frame.HasValue());
            RequireError(atlas.Resolve(frame.Value(), Key(99)), UiErrors::GlyphAtlasFallbackUnavailable);
            REQUIRE(atlas.RetireFrame(frame.Value(), UiGlyphAtlasFrameOutcome::Skipped).HasValue());

            REQUIRE(atlas.MarkSubmitted(fallbackUpload.Value(), {1, 1}).HasValue());
            REQUIRE(atlas.Complete(fallbackUpload.Value()).HasValue());
            const auto lookupFrame = atlas.BeginFrame();
            REQUIRE(lookupFrame.HasValue());
            const auto lookup = atlas.Resolve(lookupFrame.Value(), Key(99));
            REQUIRE(lookup.HasValue());
            REQUIRE(lookup.Value().state == UiGlyphAtlasResolutionState::Fallback);
            REQUIRE(lookup.Value().resolved == Key(0));
            REQUIRE(lookup.Value().IsValid());
            REQUIRE(atlas.RetireFrame(lookupFrame.Value(), UiGlyphAtlasFrameOutcome::Presented).HasValue());
            REQUIRE(atlas.Discard(fallbackUpload.Value()).HasValue());
        }

        TEST_CASE("Glyph atlas preserves frame-pinned entries and applies bounded pressure before eviction",
                  "[runtime_ui][glyph_atlas][eviction]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> fallbackBytes{};
            std::array<std::byte, 16> firstBytes{};
            std::array<std::byte, 16> secondBytes{};
            const auto fallbackUpload = CompleteUpload(atlas, Key(0), fallbackBytes, 1);
            const auto firstUpload = CompleteUpload(atlas, Key(1), firstBytes, 2);

            const auto frame = atlas.BeginFrame();
            REQUIRE(frame.HasValue());
            REQUIRE(atlas.Resolve(frame.Value(), Key(1)).HasValue());
            const auto pressure = atlas.RequestUpload(Raster(Key(2), secondBytes));
            RequireError(pressure, UiErrors::GlyphAtlasPressure);
            REQUIRE(atlas.Snapshot().pressureCount == 1);

            const auto blockedEviction = atlas.Evict({1});
            REQUIRE(blockedEviction.HasValue());
            REQUIRE(blockedEviction.Value().evictedEntries == 0);
            REQUIRE(blockedEviction.Value().pinnedEntries == 1);
            REQUIRE(atlas.RetireFrame(frame.Value(), UiGlyphAtlasFrameOutcome::Presented).HasValue());

            const auto admitted = atlas.RequestUpload(Raster(Key(2), secondBytes));
            REQUIRE(admitted.HasValue());
            REQUIRE(atlas.MarkSubmitted(admitted.Value(), {1, 3}).HasValue());
            REQUIRE(atlas.Complete(admitted.Value()).HasValue());
            const auto eviction = atlas.Evict({1});
            REQUIRE(eviction.HasValue());
            REQUIRE(eviction.Value().evictedEntries == 1);
            REQUIRE(atlas.Discard(fallbackUpload).HasValue());
            REQUIRE(atlas.Discard(firstUpload).HasValue());
            REQUIRE(atlas.Discard(admitted.Value()).HasValue());
        }

        TEST_CASE("Glyph upload failure preserves staged bytes when allocating the diagnostic fails", "[runtime_ui][glyph_atlas][retry]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{std::byte{42}};
            const auto request = atlas.RequestUpload(Raster(Key(1), bytes));
            REQUIRE(request.HasValue());
            const auto upload = request.Value();
            auto expected = UiGlyphAtlasUploadState::Pending;
            SECTION("pending") {}
            SECTION("submitted") {
                REQUIRE(atlas.MarkSubmitted(upload, {1, 1}).HasValue());
                expected = UiGlyphAtlasUploadState::Submitted;
            }
            auto diagnostic = MakeError(UiErrors::GlyphAtlasUploadInvalid);
            diagnostic.message.assign(512, 'x');
            const auto rejected = [&] {
                Tests::AllocationProbe::ScopedFailure fail;
                return atlas.Fail(upload, diagnostic);
            }();
            RequireError(rejected, UiErrors::GlyphAtlasCapacityExceeded);
            REQUIRE(atlas.State(upload).Value() == expected);
            CHECK(atlas.Snapshot().pendingUploadBytes == bytes.size());
            CHECK(atlas.Snapshot().pendingEntries == 1);
            if (expected == UiGlyphAtlasUploadState::Pending) {
                const auto payload = atlas.Payload(upload);
                REQUIRE(payload.HasValue());
                CHECK(std::ranges::equal(payload.Value(), bytes));
            }
            REQUIRE(atlas.Fail(upload, diagnostic).HasValue());
            CHECK(atlas.Snapshot().pendingUploadBytes == 0);
            REQUIRE(atlas.Discard(upload).HasValue());
            const auto retry = CompleteUpload(atlas, Key(1), bytes, 2);
            REQUIRE(atlas.Discard(retry).HasValue());
            RequireError(atlas.State(upload), UiErrors::GlyphAtlasUploadStale);
        }

        TEST_CASE("Glyph atlas retries failed uploads and deduplicates repeated frame pins", "[runtime_ui][glyph_atlas][retry]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            const auto failed = atlas.RequestUpload(Raster(Key(1), bytes));
            REQUIRE(failed.HasValue());
            REQUIRE(atlas.Fail(failed.Value(), MakeError(UiErrors::GlyphAtlasUploadInvalid)).HasValue());

            const auto retry = atlas.RequestUpload(Raster(Key(1), bytes));
            REQUIRE(retry.HasValue());
            REQUIRE(retry.Value() != failed.Value());
            REQUIRE(atlas.MarkSubmitted(retry.Value(), {1, 1}).HasValue());
            REQUIRE(atlas.Complete(retry.Value()).HasValue());

            const auto frame = atlas.BeginFrame();
            REQUIRE(frame.HasValue());
            REQUIRE(atlas.Resolve(frame.Value(), Key(1)).HasValue());
            REQUIRE(atlas.Resolve(frame.Value(), Key(1)).HasValue());
            REQUIRE(atlas.Resolve(frame.Value(), Key(1)).HasValue());
            REQUIRE(atlas.Snapshot().pinnedEntries == 1);
            REQUIRE(atlas.RetireFrame(frame.Value(), UiGlyphAtlasFrameOutcome::Presented).HasValue());
            REQUIRE(atlas.Discard(retry.Value()).HasValue());
            RequireError(atlas.State(failed.Value()), UiErrors::GlyphAtlasUploadStale);
        }

        TEST_CASE("Interleaved frame lookups preserve pin capacity for a second glyph scale", "[runtime_ui][glyph_atlas][eviction]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            const auto glyph = Key(1);
            auto scaled = glyph;
            scaled.variant.scale = UiTextScale::Create(2 * UiTextLayoutScaleUnit).Value();
            static_cast<void>(CompleteUpload(atlas, glyph, bytes, 1));
            static_cast<void>(CompleteUpload(atlas, scaled, bytes, 2));

            const auto first = atlas.BeginFrame().Value();
            const auto second = atlas.BeginFrame().Value();
            REQUIRE(atlas.Resolve(first, glyph).HasValue());
            REQUIRE(atlas.Resolve(second, glyph).HasValue());
            REQUIRE(atlas.Resolve(first, glyph).HasValue());
            REQUIRE(atlas.Resolve(first, scaled).HasValue());
            CHECK(atlas.Snapshot().pinnedEntries == 2);
            REQUIRE(atlas.RetireFrame(first, UiGlyphAtlasFrameOutcome::Presented).HasValue());
            CHECK(atlas.Evict({2}).Value().evictedEntries == 1);

            const auto reused = atlas.BeginFrame().Value();
            REQUIRE(reused.slot == first.slot);
            REQUIRE(reused != first);
            REQUIRE(atlas.Resolve(reused, glyph).HasValue());
            REQUIRE(atlas.RetireFrame(second, UiGlyphAtlasFrameOutcome::Skipped).HasValue());
            CHECK(atlas.Evict({1}).Value().evictedEntries == 0);
            REQUIRE(atlas.RetireFrame(reused, UiGlyphAtlasFrameOutcome::Presented).HasValue());
            CHECK(atlas.Evict({1}).Value().evictedEntries == 1);
        }

        TEST_CASE("Glyph atlas recycles bounded storage under sustained frame and upload pressure", "[runtime_ui][glyph_atlas][soak]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            const auto fallback = CompleteUpload(atlas, Key(0), bytes, 1);
            constexpr std::uint32_t frames = 1024;
            for (std::uint32_t index = 1; index <= frames; ++index) {
                const auto glyph = Key(index);
                const auto upload = CompleteUpload(atlas, glyph, bytes, index + 1);
                const auto frame = atlas.BeginFrame().Value();
                REQUIRE(atlas.Resolve(frame, glyph).HasValue());
                RequireError(atlas.RequestUpload(Raster(Key(index + 1), bytes)), UiErrors::GlyphAtlasPressure);
                const auto outcome = index % 2 == 0 ? UiGlyphAtlasFrameOutcome::Presented : UiGlyphAtlasFrameOutcome::Skipped;
                REQUIRE(atlas.RetireFrame(frame, outcome).HasValue());
                REQUIRE(atlas.Discard(upload).HasValue());
                const auto state = atlas.Snapshot();
                REQUIRE(state.pinnedEntries == 0);
                REQUIRE(state.pendingUploadBytes == 0);
                REQUIRE(state.occupiedTiles == 2);
            }
            CHECK(atlas.Snapshot().pressureCount == frames);
            CHECK(atlas.Evict({2}).Value().evictedEntries == 1);
            CHECK(atlas.Snapshot().occupiedTiles == 1);
            REQUIRE(atlas.Discard(fallback).HasValue());
        }

        TEST_CASE("Recycling a failed glyph rejects stale discard after atlas entry reuse", "[runtime_ui][glyph_atlas][retry]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            const auto fallback = CompleteUpload(atlas, Key(0), bytes, 1);
            const auto previous = CompleteUpload(atlas, Key(1), bytes, 2);
            REQUIRE(atlas.Discard(previous).HasValue());
            const auto failed = atlas.RequestUpload(Raster(Key(2), bytes));
            REQUIRE(failed.HasValue());
            const auto original = atlas.DescribeUpload(failed.Value());
            REQUIRE(original.HasValue());
            REQUIRE(original.Value().entry.slot != failed.Value().slot);
            REQUIRE(atlas.Fail(failed.Value(), MakeError(UiErrors::GlyphAtlasUploadInvalid)).HasValue());

            auto key = Key(2);
            SECTION("same generation retry") {}
            SECTION("new font revision after eviction") {
                const auto eviction = atlas.Evict({1});
                REQUIRE(eviction.HasValue());
                REQUIRE(eviction.Value().evictedEntries == 1);
                key.fontRevision = RevisionValue<UiFontFaceRevision>(2);
            }

            const auto replacement = CompleteUpload(atlas, key, bytes, 3);
            const auto stale = atlas.Discard(failed.Value());
            const auto frame = atlas.BeginFrame();
            REQUIRE(frame.HasValue());
            const auto lookup = atlas.Resolve(frame.Value(), key);
            REQUIRE(lookup.HasValue());
            CHECK(lookup.Value().resolved == key);
            CHECK(lookup.Value().entry != original.Value().entry);
            RequireError(stale, UiErrors::GlyphAtlasUploadStale);
            REQUIRE(atlas.RetireFrame(frame.Value(), UiGlyphAtlasFrameOutcome::Presented).HasValue());
            REQUIRE(atlas.Discard(replacement).HasValue());
            REQUIRE(atlas.Discard(fallback).HasValue());
        }

        TEST_CASE("Glyph atlas enforces upload, frame, and reset lifecycle ordering", "[runtime_ui][glyph_atlas][lifecycle]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            const auto pending = atlas.RequestUpload(Raster(Key(0), bytes));
            REQUIRE(pending.HasValue());
            REQUIRE(atlas.IsDrained() == false);
            atlas.StopAdmission();
            REQUIRE(atlas.State() == UiGlyphAtlasState::Closed);
            REQUIRE(atlas.IsDrained());
            REQUIRE(atlas.State(pending.Value()).Value() == UiGlyphAtlasUploadState::Cancelled);
            REQUIRE(atlas.Discard(pending.Value()).HasValue());
            RequireError(atlas.BeginFrame(), UiErrors::GlyphAtlasLifecycleUnavailable);

            auto resetAtlas = MakeAtlas();
            const auto submitted = resetAtlas.RequestUpload(Raster(Key(0), bytes));
            REQUIRE(submitted.HasValue());
            REQUIRE(resetAtlas.MarkSubmitted(submitted.Value(), {1, 1}).HasValue());
            RequireError(resetAtlas.Reset(UiGlyphAtlasResetReason::DeviceLost), UiErrors::GlyphAtlasUploadInFlight);
            REQUIRE(resetAtlas.Cancel(submitted.Value()).HasValue());
            REQUIRE(resetAtlas.IsDrained() == false);
            REQUIRE(resetAtlas.Retire(submitted.Value()).HasValue());
            REQUIRE(resetAtlas.IsDrained());
            REQUIRE(resetAtlas.Discard(submitted.Value()).HasValue());
        }

        TEST_CASE("Glyph atlas reset advances page and upload generations and requires fallback reconstruction",
                  "[runtime_ui][glyph_atlas][reset]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            const auto fallbackUpload = CompleteUpload(atlas, Key(0), bytes, 1);
            const auto oldPage = atlas.Pages().front();
            const auto oldRevision = atlas.Revision();
            const auto reset = atlas.Reset(UiGlyphAtlasResetReason::Reload);
            REQUIRE(reset.HasValue());
            REQUIRE(reset.Value().previousRevision == oldRevision);
            REQUIRE(reset.Value().revision.Value() == oldRevision.Value() + 1);
            REQUIRE(reset.Value().invalidatedEntries == 1);
            REQUIRE(reset.Value().requiresFallbackUpload);
            REQUIRE(atlas.Pages().front().generation != oldPage.generation);
            RequireError(atlas.State(fallbackUpload), UiErrors::GlyphAtlasUploadStale);

            const auto frame = atlas.BeginFrame();
            REQUIRE(frame.HasValue());
            RequireError(atlas.Resolve(frame.Value(), Key(5)), UiErrors::GlyphAtlasFallbackUnavailable);
            REQUIRE(atlas.RetireFrame(frame.Value(), UiGlyphAtlasFrameOutcome::DeviceLost).HasValue());

            const auto newFallback = atlas.RequestUpload(Raster(Key(0), bytes));
            REQUIRE(newFallback.HasValue());
            REQUIRE(atlas.MarkSubmitted(newFallback.Value(), {1, 2}).HasValue());
            REQUIRE(atlas.Complete(newFallback.Value()).HasValue());
            const auto resolvedFrame = atlas.BeginFrame();
            REQUIRE(resolvedFrame.HasValue());
            REQUIRE(atlas.Resolve(resolvedFrame.Value(), Key(5)).Value().state == UiGlyphAtlasResolutionState::Fallback);
            REQUIRE(atlas.RetireFrame(resolvedFrame.Value(), UiGlyphAtlasFrameOutcome::Presented).HasValue());
        }

        TEST_CASE("Glyph atlas rejects malformed descriptors and stale lifecycle identities", "[runtime_ui][glyph_atlas][validation]") {
            auto invalid = Descriptor();
            invalid.pageExtent.width = 7;
            RequireError(UiGlyphAtlas::Create(invalid), UiErrors::GlyphAtlasInputInvalid);

            auto atlas = MakeAtlas();
            RequireError(atlas.Resolve({}, Key(1)), UiErrors::GlyphAtlasFrameInvalid);
            RequireError(atlas.Evict({0}), UiErrors::GlyphAtlasEvictionInvalid);
            RequireError(atlas.Reset(static_cast<UiGlyphAtlasResetReason>(255)), UiErrors::GlyphAtlasResetInvalid);
        }

        TEST_CASE("Sealed atlas pins survive presentation and reject raw retirement until completion",
                  "[runtime_ui][glyph_atlas][submission_lifetime]") {
            auto atlas = MakeAtlas();
            std::array<std::byte, 16> bytes{};
            static_cast<void>(CompleteUpload(atlas, Key(1), bytes, 1));
            const auto frame = atlas.BeginFrame().Value();
            REQUIRE(atlas.Resolve(frame, Key(1)).HasValue());
            auto sealed = std::as_const(atlas).SealFrame(frame);
            REQUIRE(sealed.HasValue());
            auto lease = std::move(sealed).Value();
            REQUIRE(lease.Frame() == frame);
            REQUIRE(lease.Revision() == atlas.Revision());
            RequireError(atlas.RetireFrame(frame, UiGlyphAtlasFrameOutcome::Presented), UiErrors::GlyphAtlasFrameInvalid);
            RequireError(atlas.Resolve(frame, Key(1)), UiErrors::GlyphAtlasFrameInvalid);
            RequireError(atlas.SealFrame(frame), UiErrors::GlyphAtlasFrameInvalid);
            RequireError(atlas.Reset(UiGlyphAtlasResetReason::DeviceLost), UiErrors::GlyphAtlasResetBusy);
            REQUIRE(atlas.Evict({1}).Value().evictedEntries == 0);
            lease = {};
            REQUIRE(atlas.IsDrained());
            REQUIRE(atlas.Evict({1}).Value().evictedEntries == 1);
            RequireError(atlas.SealFrame(frame), UiErrors::GlyphAtlasFrameInvalid);
            REQUIRE(atlas.Reset(UiGlyphAtlasResetReason::Reload).HasValue());
        }

        TEST_CASE("Atlas submission lease owns old storage across shutdown and facade replacement",
                  "[runtime_ui][glyph_atlas][submission_lifetime]") {
            UiGlyphAtlas::FrameLease retained;
            UiGlyphAtlasFrameId oldFrame;
            {
                auto atlas = MakeAtlas();
                std::array<std::byte, 16> bytes{};
                static_cast<void>(CompleteUpload(atlas, Key(1), bytes, 1));
                oldFrame = atlas.BeginFrame().Value();
                REQUIRE(atlas.Resolve(oldFrame, Key(1)).HasValue());
                retained = std::move(atlas.SealFrame(oldFrame)).Value();
                atlas.Shutdown();
                REQUIRE_FALSE(atlas.IsDrained());
                atlas = MakeAtlas();
                REQUIRE(atlas.IsDrained());
                REQUIRE(retained.Frame() == oldFrame);
            }
            REQUIRE(retained.Revision().IsValid());
            auto transferred = std::move(retained);
            REQUIRE_FALSE(retained.Frame().IsValid());
            REQUIRE(transferred.Frame() == oldFrame);
            transferred = {};
            REQUIRE_FALSE(transferred.Revision().IsValid());
        }
    }  // namespace
}  // namespace Horo::Runtime::Ui
