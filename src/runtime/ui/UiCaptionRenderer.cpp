#include "Horo/Runtime/Ui/UiCaptionRenderer.h"

#include "Horo/Runtime/Ui/UiErrors.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

namespace Horo::Runtime::Ui {
    namespace {
        /** @brief Decodes an already validated encoded sRGB component for canonical linear UI paint. */
        float DecodeSrgb(const float value) noexcept {
            return value <= 0.04045F ? value / 12.92F : std::pow((value + 0.055F) / 1.055F, 2.4F);
        }

        /** @brief Preserves alpha while decoding a validated appearance color. */
        UiLinearColor LinearColor(const std::array<float, 4> &color) noexcept {
            return {DecodeSrgb(color[0]), DecodeSrgb(color[1]), DecodeSrgb(color[2]), color[3]};
        }

        /** @brief Finds the exact generation of a font; the table contains only FontFace entries. */
        std::uint32_t FindFont(const std::span<const UiRenderResourceReference> fonts, const UiRenderResourceReference &font) noexcept {
            const auto found = std::ranges::find_if(fonts, [&font](const UiRenderResourceReference &candidate) {
                return candidate.asset == font.asset && candidate.revision == font.revision;
            });
            return found == fonts.end() ? static_cast<std::uint32_t>(fonts.size()) : static_cast<std::uint32_t>(found - fonts.begin());
        }

        /** @brief Checks that a cue-local glyph fits inside its placed bounds. */
        bool GlyphFits(const UiPositionedGlyph &glyph, const UiLogicalExtent extent) noexcept {
            return glyph.extent.IsValid() && glyph.origin.x >= 0 && glyph.origin.y >= 0 &&
                   static_cast<std::int64_t>(glyph.origin.x) + glyph.extent.width <= extent.width &&
                   static_cast<std::int64_t>(glyph.origin.y) + glyph.extent.height <= extent.height;
        }

        /** @brief Validate every quad and require a positive-area glyph in at least one referenced range. */
        bool HasValidText(const CaptionPaintCue &cue, const UiLogicalExtent extent, std::span<std::uint32_t> drawablePrefix) noexcept {
            // A prefix count keeps overlapping and out-of-order runs linear in the supplied glyph and run counts.
            if (drawablePrefix.size() <= cue.glyphs.size())
                return false;
            drawablePrefix[0] = 0;
            for (std::size_t i = 0; i < cue.glyphs.size(); ++i) {
                const auto &glyph = cue.glyphs[i];
                if (!GlyphFits(glyph, extent))
                    return false;
                const bool drawable = glyph.extent.width > 0 && glyph.extent.height > 0;
                drawablePrefix[i + 1] = drawablePrefix[i] + (drawable ? 1U : 0U);
            }
            bool hasDrawable = false;
            for (const auto &run : cue.runs) {
                if (run.fontResource >= cue.resources.size() || run.firstGlyph > cue.glyphs.size() ||
                    run.glyphCount > cue.glyphs.size() - run.firstGlyph)
                    return false;
                hasDrawable = hasDrawable || drawablePrefix[run.firstGlyph + run.glyphCount] != drawablePrefix[run.firstGlyph];
            }
            return hasDrawable;
        }

        /** @brief Applies only semantic time and caption-owned display preferences, never audio/device/backend state. */
        bool Visible(const CaptionActiveCue &active, const CaptionTimeline &timeline, const CaptionAppearance &appearance) noexcept {
            return appearance.enabled && active.cue.startTick <= timeline.Tick() &&
                   timeline.Tick() - active.cue.startTick < active.cue.durationTicks &&
                   (active.cue.kind == CaptionCueKind::Dialogue || appearance.showSoundDescriptions);
        }

        /** @brief Validate all supplied sources before visibility filtering or safe-area placement can skip them. */
        Result<void> ValidatePreparedSources(const UiElementTree &tree, const CaptionTimeline &timeline,
                                             const CaptionAppearance &appearance, const Sha256Digest &localization,
                                             const std::span<const CaptionPaintCue> prepared, const std::uint32_t resourceLimit) {
            for (std::size_t i = 0; i < prepared.size(); ++i) {
                const auto &entry = prepared[i];
                const auto active = std::ranges::find_if(timeline.Cues(), [&](const auto &value) {
                    return value.cue.id == entry.measured.cue;
                });
                if (active == timeline.Cues().end() || !entry.catalog || entry.catalog != active->catalog ||
                    entry.appearance != appearance || entry.localization != localization)
                    return Result<void>::Failure(MakeError(UiErrors::CaptionInvalid));
                for (std::size_t j = 0; j < i; ++j)
                    if (prepared[j].measured.cue == entry.measured.cue)
                        return Result<void>::Failure(MakeError(UiErrors::CaptionInvalid));
                if (tree.Get(entry.element).HasError())
                    return Result<void>::Failure(MakeError(UiErrors::RenderCommandInvalid));
                if (entry.resources.size() > resourceLimit)
                    return Result<void>::Failure(MakeError(UiErrors::CapacityExceeded));
                for (const auto &font : entry.resources)
                    if (font.role != UiRenderResourceRole::FontFace || !font.asset.IsValid() || !font.revision.IsValid())
                        return Result<void>::Failure(MakeError(UiErrors::RenderResourceReferenceInvalid));
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc CaptionRenderer::CaptionRenderer */
    CaptionRenderer::CaptionRenderer(UiRenderExtractor extractor, const UiRenderSnapshotLimits limits)
        : extractor_(std::move(extractor)), limits_(limits) {
        commands_.reserve(limits.commands);
        runs_.reserve(limits.textRuns);
        glyphs_.reserve(limits.glyphs);
        drawablePrefix_.resize(static_cast<std::size_t>(limits.glyphs) + 1);
        resources_.reserve(limits.resources);
    }

    /** @copydoc CaptionRenderer::Create */
    Result<CaptionRenderer> CaptionRenderer::Create(const UiRenderExtractorDescriptor &descriptor) {
        auto extractor = UiRenderExtractor::Create(descriptor);
        if (extractor.HasError())
            return Result<CaptionRenderer>::Failure(extractor.ErrorValue());
        if (descriptor.limits.commands < 2 || descriptor.limits.textRuns == 0 || descriptor.limits.glyphs == 0 ||
            descriptor.limits.resources == 0 || descriptor.limits.clips == 0)
            return Result<CaptionRenderer>::Failure(MakeError(UiErrors::CapacityExceeded));
        try {
            return Result<CaptionRenderer>::Success(CaptionRenderer{std::move(extractor).Value(), descriptor.limits});
        } catch (const std::bad_alloc &) {
            return Result<CaptionRenderer>::Failure(MakeError(UiErrors::CaptionCapacityExceeded));
        }
    }

    /** @copydoc CaptionRenderer::RegisterFonts */
    Result<void> CaptionRenderer::RegisterFonts(const std::span<const UiRenderResourceReference> fonts) {
        for (const auto &font : fonts) {
            if (FindFont(resources_, font) < resources_.size())
                continue;
            if (resources_.size() == limits_.resources)
                return Result<void>::Failure(MakeError(UiErrors::CapacityExceeded));
            resources_.push_back(font);
        }
        return Result<void>::Success();
    }

    /** @copydoc CaptionRenderer::AppendCue */
    Result<void> CaptionRenderer::AppendCue(const CaptionPaintCue &cue, const CaptionPlacement &placement, const UiLinearColor text,
                                            const UiLinearColor background) {
        if (cue.runs.size() >= limits_.commands - commands_.size() || cue.runs.size() > limits_.textRuns - runs_.size() ||
            cue.glyphs.size() > limits_.glyphs - glyphs_.size())
            return Result<void>::Failure(MakeError(UiErrors::CapacityExceeded));
        if (!HasValidText(cue, placement.bounds.extent, drawablePrefix_))
            return Result<void>::Failure(MakeError(UiErrors::CaptionInvalid));
        if (auto registered = RegisterFonts(cue.resources); registered.HasError())
            return registered;
        const auto glyphOffset = static_cast<std::uint32_t>(glyphs_.size());
        for (auto glyph : cue.glyphs) {
            glyph.origin.x += placement.bounds.origin.x;
            glyph.origin.y += placement.bounds.origin.y;
            glyphs_.push_back(glyph);
        }
        commands_.push_back({cue.element, placement.bounds, 0, 0, NoUiRenderIndex, 1, UiSolidDraw{background}});
        for (auto run : cue.runs) {
            run.firstGlyph += glyphOffset;
            run.fontResource = FindFont(resources_, cue.resources[run.fontResource]);
            run.color = text;
            const auto runIndex = static_cast<std::uint32_t>(runs_.size());
            runs_.push_back(run);
            commands_.push_back({cue.element, placement.bounds, 0, 0, NoUiRenderIndex, 1, UiTextDraw{runIndex}});
        }
        return Result<void>::Success();
    }

    /** @copydoc CaptionRenderer::Render */
    Result<CaptionRenderFrame> CaptionRenderer::Render(const UiElementTree &tree, const UiRenderSnapshotDescriptor &descriptor,
                                                       const UiLogicalRect viewport, const CaptionTimeline &timeline,
                                                       const CaptionAppearance &appearance, const Sha256Digest &localization,
                                                       const std::span<const CaptionPaintCue> prepared,
                                                       const UiAnimationFrameLease *frame) {
        using Output = Result<CaptionRenderFrame>;
        if (prepared.size() > MaximumCaptionCues || !appearance.IsValid() || (appearance.enabled && localization == Sha256Digest{}))
            return Output::Failure(MakeError(UiErrors::CaptionInvalid));
        std::array<CaptionMeasuredCue, MaximumCaptionCues> measured{};
        std::size_t visibleCount = 0;
        if (appearance.enabled) {
            const auto sources = ValidatePreparedSources(tree, timeline, appearance, localization, prepared, limits_.resources);
            if (sources.HasError())
                return Output::Failure(sources.ErrorValue());
            for (const auto &active : timeline.Cues()) {
                if (!Visible(active, timeline, appearance))
                    continue;
                const auto text = std::ranges::find_if(prepared, [&](const auto &entry) {
                    return entry.measured.cue == active.cue.id;
                });
                if (text == prepared.end())
                    return Output::Failure(MakeError(UiErrors::CaptionInvalid));
                measured[visibleCount++] = text->measured;
            }
        }
        auto arranged = ArrangeCaptions(viewport, appearance, std::span(measured).first(visibleCount));
        if (arranged.HasError())
            return Output::Failure(arranged.ErrorValue());
        commands_.clear();
        runs_.clear();
        glyphs_.clear();
        resources_.clear();
        const auto textColor = LinearColor(appearance.textColor);
        auto background = LinearColor(appearance.backgroundColor);
        background.alpha *= appearance.backgroundOpacity;
        for (const auto &placement : std::span(arranged.Value().placements).first(arranged.Value().count)) {
            const auto text = std::ranges::find_if(prepared, [&](const auto &entry) {
                return entry.measured.cue == placement.cue;
            });
            if (const auto appended = AppendCue(*text, placement, textColor, background); appended.HasError())
                return Output::Failure(appended.ErrorValue());
        }
        const std::array transforms{UiLogicalTransform{}};
        const std::array clips{UiClip{arranged.Value().safeArea}};
        const UiRenderProjection projection{commands_, runs_, glyphs_, clips, {}, transforms, resources_, {}};
        auto snapshot = frame ? extractor_.Extract(tree, descriptor, projection, *frame) : extractor_.Extract(tree, descriptor, projection);
        if (snapshot.HasError())
            return Output::Failure(snapshot.ErrorValue());
        return Output::Success({arranged.Value(), std::move(snapshot).Value(), localization});
    }
}  // namespace Horo::Runtime::Ui
