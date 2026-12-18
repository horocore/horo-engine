#include "DirectionalShadowInternal.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Horo::Render {
    namespace DirectionalShadowErrors {
        namespace {
            const ErrorDomainId Domain{"render.directional_shadow"};
        }

        const ErrorCodeDescriptor InvalidProfile{Domain, ErrorCode{"render.directional_shadow.invalid_profile"}, ErrorSeverity::Error,
                                                 "Directional shadow profile exceeds its finite budget.",
                                                 "Use one to four guarded tiles and finite supported filter and split settings."};
        const ErrorCodeDescriptor InvalidScene{Domain, ErrorCode{"render.directional_shadow.invalid_scene"}, ErrorSeverity::Error,
                                               "Directional shadow input scene or camera is invalid.",
                                               "Submit validated camera, lights and caster transforms."};
        const ErrorCodeDescriptor InvalidCoordinates{Domain, ErrorCode{"render.directional_shadow.invalid_coordinates"},
                                                     ErrorSeverity::Error, "Directional shadow coordinates cannot be represented.",
                                                     "Rebase the scene or reduce the admitted shadow distance."};
        const ErrorCodeDescriptor InvalidCache{Domain, ErrorCode{"render.directional_shadow.invalid_cache"}, ErrorSeverity::Error,
                                               "Directional shadow cache identity cannot advance.",
                                               "Provide a live resource incarnation and valid completed frame."};

    }  // namespace DirectionalShadowErrors

    namespace {
        Result<std::optional<DirectionalShadowFrame>> BuildSelected(const RenderSceneView &scene, float aspect,
                                                                    Math::ClipDepthRange depthRange,
                                                                    const DirectionalShadowProfile &profile, std::size_t lightIndex) {
            using Outcome = Result<std::optional<DirectionalShadowFrame>>;
            const auto basis = DirectionalShadowDetail::CameraBasis(scene.camera);
            if (basis.HasError())
                return Outcome::Failure(basis.ErrorValue());
            const auto caster = DirectionalShadowDetail::CasterDepth(scene, scene.lights[lightIndex].direction);
            if (caster.HasError())
                return Outcome::Failure(caster.ErrorValue());
            const auto atlas = ComputeDirectionalShadowAtlasExtent(profile);
            DirectionalShadowFrame frame{.cascadeCount = profile.cascadeCount,
                                         .lightIndex = lightIndex,
                                         .atlasWidth = atlas.Value().width,
                                         .atlasHeight = atlas.Value().height,
                                         .cameraOrigin = scene.camera.position,
                                         .profile = profile};
            for (std::uint32_t index = 0; index < profile.cascadeCount; ++index) {
                auto cascade = DirectionalShadowDetail::FitCascade(scene, basis.Value(), scene.lights[lightIndex].direction, caster.Value(),
                                                                   aspect, depthRange, profile, index, atlas.Value());
                if (cascade.HasError())
                    return Outcome::Failure(cascade.ErrorValue());
                frame.cascades[index] = std::move(cascade).Value();
            }
            frame.fingerprint = DirectionalShadowDetail::Fingerprint(scene, aspect, depthRange, frame);
            if (!frame.IsValid(scene))
                return Outcome::Failure(MakeError(DirectionalShadowErrors::InvalidCoordinates));
            return Outcome::Success(frame);
        }

        bool Range(float value, float minimum, float maximum) noexcept {
            return std::isfinite(value) && value >= minimum && value <= maximum;
        }

        bool SceneParameters(const RenderSceneView &scene, float aspect, Math::ClipDepthRange depthRange) noexcept {
            return scene.IsValid() && Range(aspect, 0.001F, 1000.0F) &&
                   (depthRange == Math::ClipDepthRange::NegativeOneToOne || depthRange == Math::ClipDepthRange::ZeroToOne);
        }

        bool SplitSettings(const DirectionalShadowProfile &profile) noexcept {
            return (profile.splitMode == DirectionalShadowSplitMode::Mixed ||
                    profile.splitMode == DirectionalShadowSplitMode::Logarithmic) &&
                   Range(profile.maximumDistance, 0.01F, 100000.0F) && Range(profile.splitLambda, 0.0F, 1.0F) &&
                   Range(profile.blendFraction, 0.0F, 0.5F);
        }

        bool BiasSettings(const DirectionalShadowProfile &profile) noexcept {
            return Range(profile.depthBias, 0.0F, 0.1F) && Range(profile.slopeBias, 0.0F, 0.1F) && Range(profile.normalBias, 0.0F, 10.0F);
        }

        DirectionalShadowAtlasExtent AtlasExtent(const DirectionalShadowProfile &profile) noexcept {
            return {std::min(profile.cascadeCount, 2U) * profile.tileResolution,
                    ((profile.cascadeCount + 1U) / 2U) * profile.tileResolution};
        }

        bool ValidTile(const DirectionalShadowFrame &frame, std::uint32_t index) noexcept {
            DirectionalShadowCascade expected;
            DirectionalShadowDetail::SetAtlasTile(expected, index, frame.profile, {frame.atlasWidth, frame.atlasHeight});
            const auto &actual = frame.cascades[index];
            const auto &rect = actual.viewport;
            const auto &uv = actual.atlasScaleBias;
            return rect.x == expected.viewport.x && rect.y == expected.viewport.y && rect.width == expected.viewport.width &&
                   rect.height == expected.viewport.height && uv.x == expected.atlasScaleBias.x && uv.y == expected.atlasScaleBias.y &&
                   uv.z == expected.atlasScaleBias.z && uv.w == expected.atlasScaleBias.w;
        }

        bool ValidCascade(const DirectionalShadowCascade &cascade) noexcept {
            return Math::IsFinite(cascade.viewProjection) && Math::IsFinite(cascade.cameraRelativeViewProjection) &&
                   std::isfinite(cascade.splitFar) && cascade.splitNear > 0 && cascade.splitNear < cascade.splitFar &&
                   Range(cascade.blendStart, cascade.splitNear, cascade.splitFar) &&
                   Range(cascade.worldUnitsPerTexel, std::numeric_limits<float>::min(), 100000.0F);
        }

        bool CompleteFamily(const DirectionalShadowFrame &frame) noexcept {
            if (!frame.profile.IsValid() || !frame.profile.enabled || frame.cascadeCount != frame.profile.cascadeCount ||
                frame.fingerprint == 0 || !Math::IsFinite(frame.cameraOrigin))
                return false;
            if (AtlasExtent(frame.profile) != DirectionalShadowAtlasExtent{frame.atlasWidth, frame.atlasHeight})
                return false;
            for (std::uint32_t index = 0; index < frame.cascadeCount; ++index) {
                const auto &cascade = frame.cascades[index];
                if (!ValidCascade(cascade) || !ValidTile(frame, index))
                    return false;
                if (index && cascade.splitNear != frame.cascades[index - 1].splitFar)
                    return false;
            }
            return true;
        }

        Result<std::optional<DirectionalShadowFrame>> InvalidFrame(const ErrorCodeDescriptor &error) {
            return Result<std::optional<DirectionalShadowFrame>>::Failure(MakeError(error));
        }
    }  // namespace

    bool DirectionalShadowProfile::IsValid() const noexcept {
        const bool tile = tileResolution >= 64 && tileResolution <= 2048 && (tileResolution & (tileResolution - 1)) == 0;
        return cascadeCount >= 1 && cascadeCount <= MaximumDirectionalShadowCascades && tile &&
               filterRadius <= DirectionalShadowGuardPixels && SplitSettings(*this) && BiasSettings(*this);
    }

    DirectionalShadowProfile MakeDirectionalShadowProfile(DirectionalShadowQuality quality) noexcept {
        DirectionalShadowProfile profile;
        switch (quality) {
            using enum Horo::Render::DirectionalShadowQuality;
            case Off:
                profile.enabled = false;
                break;
            case Low:
                profile.cascadeCount = 1;
                profile.tileResolution = 1024;
                profile.filterRadius = 0;
                break;
            case Medium:
                profile.cascadeCount = 2;
                profile.tileResolution = 1024;
                break;
            case High:
                break;
            case Ultra:
                profile.tileResolution = 2048;
                profile.filterRadius = 2;
                break;
            default:
                profile.cascadeCount = 0;  // Unknown enum values cannot silently select a valid budget.
                break;
        }
        return profile;
    }

    Result<DirectionalShadowAtlasExtent> ComputeDirectionalShadowAtlasExtent(const DirectionalShadowProfile &profile) {
        if (!profile.IsValid())
            return Result<DirectionalShadowAtlasExtent>::Failure(MakeError(DirectionalShadowErrors::InvalidProfile));
        if (!profile.enabled)
            return Result<DirectionalShadowAtlasExtent>::Success({});
        return Result<DirectionalShadowAtlasExtent>::Success(AtlasExtent(profile));
    }

    bool DirectionalShadowFrame::IsValid(const RenderSceneView &scene) const noexcept {
        return lightIndex < scene.lights.size() && scene.lights[lightIndex].kind == RenderLightKind::Directional &&
               scene.lights[lightIndex].intensity > Math::DefaultEpsilon && CompleteFamily(*this);
    }

    Result<std::optional<DirectionalShadowFrame>> BuildDirectionalShadowFrame(const RenderSceneView &scene, float aspect,
                                                                              Math::ClipDepthRange depthRange,
                                                                              const DirectionalShadowProfile &profile) {
        using Outcome = Result<std::optional<DirectionalShadowFrame>>;
        if (!profile.IsValid())
            return InvalidFrame(DirectionalShadowErrors::InvalidProfile);
        if (!SceneParameters(scene, aspect, depthRange))
            return InvalidFrame(DirectionalShadowErrors::InvalidScene);
        if (!profile.enabled || scene.instances.empty())
            return Outcome::Success(std::nullopt);
        const auto light = std::ranges::find_if(scene.lights, [](const auto &value) {
            return value.kind == RenderLightKind::Directional && value.intensity > Math::DefaultEpsilon;
        });
        if (light == scene.lights.end())
            return Outcome::Success(std::nullopt);
        if (profile.maximumDistance <= scene.camera.projection.nearPlane)
            return InvalidFrame(DirectionalShadowErrors::InvalidProfile);
        return BuildSelected(scene, aspect, depthRange, profile, static_cast<std::size_t>(light - scene.lights.begin()));
    }

    bool DirectionalShadowRenderRequired(const DirectionalShadowFrame &frame, std::uint64_t resourceIncarnation,
                                         const DirectionalShadowCacheState &cache) noexcept {
        return !frame.cacheable || !cache.valid || cache.fingerprint != frame.fingerprint ||
               cache.resourceIncarnation != resourceIncarnation;
    }

    Result<DirectionalShadowCacheState> CommitDirectionalShadowRender(const DirectionalShadowFrame &frame,
                                                                      std::uint64_t resourceIncarnation,
                                                                      const DirectionalShadowCacheState &previous) {
        using Outcome = Result<DirectionalShadowCacheState>;
        if (resourceIncarnation == 0 || !CompleteFamily(frame))
            return Outcome::Failure(MakeError(DirectionalShadowErrors::InvalidCache));
        if (!DirectionalShadowRenderRequired(frame, resourceIncarnation, previous))
            return Outcome::Success(previous);
        if (previous.generation == std::numeric_limits<std::uint64_t>::max())
            return Outcome::Failure(MakeError(DirectionalShadowErrors::InvalidCache));
        return Outcome::Success({frame.fingerprint, resourceIncarnation, previous.generation + 1, frame.cacheable});
    }
}  // namespace Horo::Render
