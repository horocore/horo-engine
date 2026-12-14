#include "ImmersiveCommandEnvelope.h"

#include "Horo/XR/XRSpatialHitTest.h"

#include <algorithm>
#include <cmath>
#include <new>
#include <utility>

namespace Horo::Editor {
    /** @copydoc ImmersivePointingPressEdge::Observe */
    ImmersivePointingPressEdge::Outcome ImmersivePointingPressEdge::Observe(const std::uint64_t captureGeneration, const bool down,
                                                                            const Route route) noexcept {
        const bool pressed = captureGeneration != 0 && generation_ == captureGeneration && !down_ && down;
        generation_ = captureGeneration;
        down_ = down;
        if (!pressed)
            return Outcome::Ignored;
        if (route == Route::Unresolved)
            return Outcome::Unresolved;
        return route == Route::Scene ? Outcome::Scene : Outcome::Ignored;
    }

    /** @copydoc ImmersivePointingPressEdge::Reset */
    void ImmersivePointingPressEdge::Reset() noexcept {
        generation_ = 0;
        down_ = false;
    }

    namespace {
        using enum ImmersiveCommandStatus;

        /** @brief Requires a committed tracking publication even for a speech-only XR command. */
        bool ValidCutoff(const XR::XRInteractionCutoff &cutoff, const XR::XRSessionId session) noexcept {
            return cutoff.session == session && cutoff.origin.IsValid() && cutoff.tracking.IsValid() && cutoff.sampledAt.IsValid();
        }

        /** @brief Rejects observations across XR session, origin, binding or publication boundaries. */
        bool BelongsToHistory(const XR::XRInteractionCutoff &sample, const XR::XRInteractionCutoff &current) noexcept {
            return current.origin.IsValid() && sample.session == current.session && sample.origin == current.origin &&
                   sample.bindingRevision == current.bindingRevision && sample.tracking.IsValid() && sample.tracking <= current.tracking &&
                   sample.sampledAt.IsValid() && sample.sampledAt <= current.sampledAt &&
                   (sample.tracking == current.tracking) == (sample.sampledAt == current.sampledAt);
        }

        /** @brief Rejects malformed geometry before retaining it as local spatial evidence. */
        bool ValidGeometry(const XR::XRInteractionShape &shape) noexcept {
            if (const auto *point = std::get_if<Math::Vec3>(&shape))
                return Math::IsFinite(*point);
            if (const auto *sphere = std::get_if<Math::BoundingSphere>(&shape))
                return Math::IsFinite(sphere->center) && std::isfinite(sphere->radius) && sphere->radius > 0.0F;
            const auto *ray = std::get_if<Math::Ray>(&shape);
            return ray && ray->minimumDistance < ray->maximumDistance &&
                   Math::TryMakeRay(ray->origin, ray->direction, ray->minimumDistance, ray->maximumDistance).HasValue();
        }

        /** @brief Admits only a published controller pose or anatomical hand joint. */
        bool ValidInteractionPose(const XR::XRInteractionPose &pose) noexcept {
            if (const auto *controller = std::get_if<XR::XRControllerInteractionPose>(&pose))
                return *controller == XR::XRControllerInteractionPose::Aim || *controller == XR::XRControllerInteractionPose::Grip;
            const auto *joint = std::get_if<XR::XRHandJoint>(&pose);
            return joint && *joint < XR::XRHandJoint::Count;
        }

        /** @brief Verifies copied candidate identity, confidence and canonical World space. */
        bool ValidCandidate(const XR::XRInteractionCandidate &candidate, const XR::XRInteractionCutoff &cutoff) noexcept {
            return candidate.device.IsValid() && candidate.device.session == cutoff.session && candidate.space.id.IsValid() &&
                   candidate.space.id.session == cutoff.session && candidate.space.kind == XR::XRSpaceKind::World &&
                   candidate.space.worldOriginRevision == cutoff.origin && candidate.confidence > XR::XRTrackingConfidence::None &&
                   candidate.confidence <= XR::XRTrackingConfidence::High && ValidInteractionPose(candidate.pose) &&
                   ValidGeometry(candidate.shape);
        }

        /** @brief Checks source scope and the host-supplied measurement interval without doing a clock conversion. */
        bool ValidObservation(const ImmersiveSpatialObservation &sample, const std::uint64_t clockDomain) noexcept {
            return sample.earliest.clockDomain == clockDomain && sample.latest.clockDomain == clockDomain &&
                   sample.earliest.nanoseconds <= sample.latest.nanoseconds && ValidCandidate(sample.candidate, sample.cutoff);
        }

        /** @brief The independently measured action transition uses one ordered Audio clock interval. */
        bool ValidPress(const ImmersiveControllerPress &press, const std::uint64_t clockDomain) noexcept {
            return press.earliest.clockDomain == clockDomain && press.latest.clockDomain == clockDomain &&
                   press.earliest.nanoseconds <= press.latest.nanoseconds;
        }

        /** @brief A spatial pose alone cannot authorize a Scene or room-surface lookup. */
        bool IsPressedRay(const ImmersiveSpatialObservation &observation) noexcept {
            return observation.controllerPress && std::holds_alternative<Math::Ray>(observation.candidate.shape) &&
                   std::holds_alternative<XR::XRControllerInteractionPose>(observation.candidate.pose);
        }

        /** @brief Requires an authored object and finite press-time geometry in world units. */
        bool ValidPointingHit(const ImmersivePointingHits::Hit &hit) noexcept {
            return hit.object.IsValid() && Math::IsFinite(hit.worldPosition) && std::isfinite(hit.distanceMeters) &&
                   hit.distanceMeters >= 0.0F;
        }

        /** @brief Checks a point and its distance against a normalized, bounded press ray. */
        bool PointMatchesRay(const Math::Ray &segment, const Math::Vec3 point, const float distance) noexcept {
            return distance >= segment.minimumDistance - Math::DefaultEpsilon &&
                   distance <= segment.maximumDistance + Math::DefaultEpsilon &&
                   Math::NearlyEqual(point, segment.origin + segment.direction * distance);
        }

        /** @brief Matches copied Scene hits to the world-space segment used by the geometry query. */
        bool MatchesPointingRay(const ImmersivePointingHits &hits, const Math::Ray &ray) noexcept {
            const auto segment = Math::TryMakeRay(ray.origin, ray.direction, ray.minimumDistance, ray.maximumDistance);
            if (segment.HasError() || ray.minimumDistance >= ray.maximumDistance || hits.count > hits.hits.size() || hits.hasMissedPress)
                return false;
            const auto &measured = segment.Value();
            return std::ranges::all_of(std::span{hits.hits}.first(hits.count), [&measured](const auto &hit) {
                return ValidPointingHit(hit) && PointMatchesRay(measured, hit.worldPosition, hit.distanceMeters);
            });
        }

        /** @brief Verifies that copied room hits are reachable along the ray used for the plane query. */
        bool MatchesSurfaceRay(const ImmersiveSurfaceHits &hits, const Math::Ray &ray) noexcept {
            const auto segment = Math::TryMakeRay(ray.origin, ray.direction, ray.minimumDistance, ray.maximumDistance);
            if (segment.HasError() || ray.minimumDistance >= ray.maximumDistance || hits.count > hits.hits.size() || hits.hasMissedPress)
                return false;
            const auto &measured = segment.Value();
            return std::ranges::all_of(std::span{hits.hits}.first(hits.count), [&](const auto &hit) {
                return hit.plane.IsValid() && hit.plane.session == hits.scope.session &&
                       hit.classification < XR::XRPlaneClassification::Count && Math::IsFinite(hit.worldPosition) &&
                       std::isfinite(hit.distanceMeters) && hit.distanceMeters >= 0.0F &&
                       PointMatchesRay(measured, hit.worldPosition, hit.distanceMeters);
            });
        }

        /** @brief Binds a room query to its own measured press and rejects invalid or foreign plane identities. */
        bool ValidSurfaceReceipt(const ImmersiveSpatialObservation &sample, const ImmersiveSurfaceHits &hits,
                                 const std::uint64_t world) noexcept {
            return hits.worldGeneration == world && hits.scope.session == sample.cutoff.session &&
                   hits.scope.space == sample.candidate.space && hits.scope.grant.IsValid() && hits.sampledAt.IsValid() &&
                   hits.sampledAt <= sample.cutoff.sampledAt && MatchesSurfaceRay(hits, std::get<Math::Ray>(sample.candidate.shape));
        }

        /** @brief Admits only bounded lookup receipts owned by this press and World generation. */
        bool ValidLookupReceipts(const ImmersiveSpatialObservation &sample, const std::uint64_t world) noexcept {
            if ((sample.pointing || sample.surfaces) && !IsPressedRay(sample))
                return false;
            if (const auto &hits = sample.pointing; hits && (hits->worldGeneration != world || hits->structuralRevision == 0 ||
                                                             !MatchesPointingRay(*hits, std::get<Math::Ray>(sample.candidate.shape))))
                return false;
            const auto &surfaces = sample.surfaces;
            return !surfaces || ValidSurfaceReceipt(sample, *surfaces, world);
        }

        /** @brief A replacement retires the old source even when the new press has no pose. */
        bool ConsistentDeviceSources(const ImmersiveSpatialHistoryView &history) noexcept {
            std::array<XR::XRDeviceId, ImmersiveCommandEnvelope::MaximumObservations> devices{};
            std::size_t count{};
            const auto admit = [&](const XR::XRDeviceId &device) {
                const auto known = std::span{devices}.first(count);
                const auto found = std::ranges::find_if(known, [&](const auto &prior) {
                    return prior.slot.index == device.slot.index;
                });
                if (found != known.end())
                    return *found == device;
                devices[count++] = device;
                return true;
            };
            for (const auto &sample : history.observations)
                if (!admit(sample.candidate.device))
                    return false;
            for (const auto &press : history.unlocatedPresses)
                if (!admit(press.device))
                    return false;
            return true;
        }

        /** @brief Tracking publications share one timeline even when different controllers supplied their evidence. */
        bool OrderedCutoffs(const XR::XRInteractionCutoff &prior, const XR::XRInteractionCutoff &next) noexcept {
            return prior == next || (prior.tracking < next.tracking && prior.sampledAt < next.sampledAt);
        }

        /** @brief Requires a single unambiguous order in both the capture and XR clocks. */
        bool Follows(const ImmersiveSpatialObservation &sample, const ImmersiveSpatialObservation &previous) noexcept {
            if (sample.cutoff == previous.cutoff)
                return sample.earliest.nanoseconds == previous.earliest.nanoseconds &&
                       sample.latest.nanoseconds == previous.latest.nanoseconds;
            return previous.latest.nanoseconds < sample.earliest.nanoseconds && OrderedCutoffs(previous.cutoff, sample.cutoff);
        }

        /** @brief Validates both source clocks and the exact XR publication scope before alignment. */
        ImmersiveCommandStatus CheckObservation(const ImmersiveSpatialObservation &sample, const ImmersiveSpatialObservation *previous,
                                                const ImmersiveSpatialHistoryView &history, const std::uint64_t clockDomain) noexcept {
            if (!BelongsToHistory(sample.cutoff, history.cutoff))
                return StaleEvidence;
            const auto &identity = history.context.Identity();
            if (sample.candidate.space.id != identity.referenceSpace || !ValidObservation(sample, clockDomain) ||
                !ValidLookupReceipts(sample, identity.worldGeneration))
                return InvalidSpatialEvidence;
            if (sample.controllerPress &&
                (sample.cutoff.bindingRevision == 0 || !std::holds_alternative<XR::XRControllerInteractionPose>(sample.candidate.pose) ||
                 !ValidPress(*sample.controllerPress, clockDomain)))
                return InvalidSpatialEvidence;
            if (previous && !Follows(sample, *previous))
                return AmbiguousTiming;
            return Aligned;
        }

        /** @brief Classifies the closed measurement interval against the half-open phrase window. */
        ImmersiveCommandStatus Overlap(const Audio::AudioMonotonicTimestamp earliest, const Audio::AudioMonotonicTimestamp latest,
                                       const SpeechHypothesisView &phrase) noexcept {
            if (latest.nanoseconds < phrase.start.nanoseconds || earliest.nanoseconds >= phrase.end.nanoseconds)
                return SpeechOnly;
            if (earliest.nanoseconds < phrase.start.nanoseconds || latest.nanoseconds >= phrase.end.nanoseconds)
                return AmbiguousTiming;
            return Aligned;
        }

        /** @brief A press that may belong to the phrase requires a usable pose in the same phrase. */
        ImmersiveCommandStatus ObservationOverlap(const ImmersiveSpatialObservation &sample, const SpeechHypothesisView &phrase) noexcept {
            const auto pose = Overlap(sample.earliest, sample.latest, phrase);
            if (!sample.controllerPress)
                return pose;
            const auto press = Overlap(sample.controllerPress->earliest, sample.controllerPress->latest, phrase);
            if (press != Aligned)
                return press;
            return pose == SpeechOnly ? AmbiguousTiming : pose;
        }

        /** @brief Orders intervals for one controller, allowing identical timing for a shared cutoff. */
        bool PressFollows(const ImmersiveUnlocatedPress &press, const ImmersiveUnlocatedPress &prior) noexcept {
            if (!OrderedCutoffs(prior.cutoff, press.cutoff))
                return false;
            if (press.device != prior.device)
                return true;
            if (press.cutoff == prior.cutoff)
                return prior.interval.earliest.nanoseconds == press.interval.earliest.nanoseconds &&
                       prior.interval.latest.nanoseconds == press.interval.latest.nanoseconds;
            return prior.interval.latest.nanoseconds < press.interval.earliest.nanoseconds;
        }

        /** @brief Orders captured press intervals per device while permitting one cutoff to share a press. */
        bool FollowsPreviousPress(const ImmersiveSpatialObservation &sample,
                                  const std::span<const ImmersiveSpatialObservation> earlier) noexcept {
            if (!sample.controllerPress)
                return true;
            const auto previous = std::find_if(earlier.rbegin(), earlier.rend(), [&sample](const auto &observation) {
                return observation.controllerPress && observation.candidate.device == sample.candidate.device;
            });
            return previous == earlier.rend() || PressFollows({sample.cutoff, sample.candidate.device, *sample.controllerPress},
                                                              {previous->cutoff, previous->candidate.device, *previous->controllerPress});
        }

        /** @brief Merges chronology across evidence types by cutoff without requiring combined storage. */
        bool AgreesWithLocatedPress(const ImmersiveUnlocatedPress &press, const ImmersiveSpatialObservation &sample) noexcept {
            if (!sample.controllerPress)
                return OrderedCutoffs(sample.cutoff, press.cutoff) || OrderedCutoffs(press.cutoff, sample.cutoff);
            const ImmersiveUnlocatedPress located{sample.cutoff, sample.candidate.device, *sample.controllerPress};
            return located.cutoff.tracking <= press.cutoff.tracking ? PressFollows(press, located) : PressFollows(located, press);
        }

        /** @brief Validates the order of all timing-only presses before considering phrase overlap. */
        ImmersiveCommandStatus CheckUnlocatedPresses(const ImmersiveSpatialHistoryView &history, const std::uint64_t clockDomain) noexcept {
            for (std::size_t index = 0; index < history.unlocatedPresses.size(); ++index) {
                const auto &press = history.unlocatedPresses[index];
                if (!BelongsToHistory(press.cutoff, history.cutoff))
                    return StaleEvidence;
                if (!press.device.IsValid() || press.device.session != press.cutoff.session || press.cutoff.bindingRevision == 0 ||
                    !ValidPress(press.interval, clockDomain))
                    return InvalidSpatialEvidence;
                const auto earlier = history.unlocatedPresses.first(index);
                if (!std::ranges::all_of(earlier,
                                         [&press](const auto &prior) {
                    return PressFollows(press, prior);
                }) ||
                    !std::ranges::all_of(history.observations, [&press](const auto &sample) {
                    return AgreesWithLocatedPress(press, sample);
                }))
                    return AmbiguousTiming;
            }
            return Aligned;
        }

        /** @brief Adds verified hits without picking a preferred hit. */
        bool AppendPointingHits(ImmersivePointingHits &output, const ImmersivePointingHits &source,
                                const ImmersivePointingReviewKind kind) noexcept {
            for (const auto &hit : std::span{source.hits}.first(source.count)) {
                const auto previous = std::span{output.hits}.first(output.count);
                const auto sameHit = [&](const ImmersivePointingHits::Hit &prior) {
                    return prior.object == hit.object &&
                           (kind == ImmersivePointingReviewKind::Objects || prior.worldPosition == hit.worldPosition);
                };
                if (std::ranges::any_of(previous, sameHit))
                    continue;
                if (output.count == output.hits.size())
                    return false;
                output.hits[output.count++] = hit;
            }
            return true;
        }

        /** @brief All pointing receipts must come from one live scene revision and draw source. */
        bool MatchesPointingScope(const ImmersivePointingHits &result, const ImmersivePointingHits &hits) noexcept {
            if (hits.worldGeneration != result.worldGeneration || hits.structuralRevision == 0)
                return false;
            return result.structuralRevision == 0 ||
                   (result.structuralRevision == hits.structuralRevision && result.mounted == hits.mounted);
        }

        /** @brief Checks the recorded point in the live plane's finite local rectangle without moving the point. */
        bool ContainsCapturedPoint(const XR::XRPlaneObservation &plane, const Math::Vec3 point) noexcept {
            const auto offset = point - plane.centerMeters;
            const auto localX = Math::Dot(offset, plane.orientation.Rotate({1.0F, 0.0F, 0.0F}));
            const auto localY = Math::Dot(offset, plane.orientation.Rotate({0.0F, 1.0F, 0.0F}));
            const auto localZ = Math::Dot(offset, plane.orientation.Rotate({0.0F, 0.0F, 1.0F}));
            return Math::NearlyEqual(localY, 0.0F) && std::abs(localX) <= plane.extentMeters.x * 0.5F + Math::DefaultEpsilon &&
                   std::abs(localZ) <= plane.extentMeters.y * 0.5F + Math::DefaultEpsilon;
        }

        /** @brief Checks the copied press-time coordinates and classification against the current plane inventory. */
        bool ValidSurfaceHit(const ImmersiveSurfaceHits::Hit &hit, std::span<const XR::XRPlaneObservation> current) noexcept {
            const auto plane = std::ranges::find(current, hit.plane, &XR::XRPlaneObservation::id);
            return plane != current.end() && plane->classification == hit.classification &&
                   ContainsCapturedPoint(*plane, hit.worldPosition);
        }

        /** @brief Copies distinct current surface candidates or rejects the entire incomplete review. */
        bool AppendSurfaceHits(ImmersiveSurfaceHits &output, const ImmersiveSurfaceHits &source,
                               const std::span<const XR::XRPlaneObservation> current) noexcept {
            for (const auto &hit : std::span{source.hits}.first(source.count)) {
                if (!ValidSurfaceHit(hit, current))
                    return false;
                const auto previous = std::span{output.hits}.first(output.count);
                if (std::ranges::any_of(previous, [&](const ImmersiveSurfaceHits::Hit &prior) {
                    return prior.plane == hit.plane && prior.worldPosition == hit.worldPosition;
                }))
                    continue;
                if (output.count == output.hits.size())
                    return false;
                output.hits[output.count++] = hit;
            }
            return true;
        }

        /** @brief Checks the complete ordered plane list even when the press and snapshot share a timestamp. */
        bool MatchesCurrentSurfaces(const XR::XRPlaneSnapshot &current, const Math::Ray &ray,
                                    const ImmersiveSurfaceHits &captured) noexcept {
            try {
                const auto hits = XR::QueryXRPlaneHits(current, {current.Scope(), ray, current.ReadAt(), current.MaximumAge(),
                                                                 ImmersiveSurfaceHits::MaximumHits});
                return hits.HasValue() && hits.Value().IsRetained() &&
                       std::ranges::equal(hits.Value().Hits(), std::span{captured.hits}.first(captured.count), {}, &XR::XRSpatialHit::plane,
                                          &ImmersiveSurfaceHits::Hit::plane);
            } catch (const std::bad_alloc &) {
                return false;
            }
        }
    }  // namespace

    /** @copydoc CollectImmersiveSurfaceHits */
    std::optional<ImmersiveSurfaceHits> CollectImmersiveSurfaceHits(const std::span<const ImmersiveSpatialObservation> aligned,
                                                                    const std::uint64_t worldGeneration,
                                                                    const XR::XRPlaneSnapshot &current) noexcept {
        if (!current.IsRetained())
            return std::nullopt;
        ImmersiveSurfaceHits result{.scope = current.Scope(), .sampledAt = current.SampledAt(), .worldGeneration = worldGeneration};
        bool queried{};
        for (const auto &observation : aligned) {
            if (!IsPressedRay(observation)) {
                if (observation.pointing || observation.surfaces)
                    return std::nullopt;
                continue;
            }
            const auto &surfaces = observation.surfaces;
            if (!surfaces || surfaces->scope != result.scope || !ValidSurfaceReceipt(observation, *surfaces, worldGeneration) ||
                !current.RetainsObservation(surfaces->sampledAt) || !AppendSurfaceHits(result, *surfaces, current.Planes()))
                return std::nullopt;
            if (!MatchesCurrentSurfaces(current, std::get<Math::Ray>(observation.candidate.shape), *surfaces))
                return std::nullopt;
            result.hasMissedPress |= surfaces->count == 0;
            result.sampledAt = std::min(result.sampledAt, surfaces->sampledAt);
            queried = true;
        }
        return queried && current.RetainsObservation(result.sampledAt) ? std::optional{result} : std::nullopt;
    }

    /** @copydoc CollectImmersivePointingHits */
    std::optional<ImmersivePointingHits> CollectImmersivePointingHits(const std::span<const ImmersiveSpatialObservation> aligned,
                                                                      const std::uint64_t worldGeneration,
                                                                      const ImmersivePointingReviewKind kind) noexcept {
        ImmersivePointingHits result{.worldGeneration = worldGeneration};
        for (const auto &observation : aligned) {
            if (!IsPressedRay(observation)) {
                if (observation.pointing || observation.surfaces)
                    return std::nullopt;
                continue;
            }
            const auto &hits = observation.pointing;
            if (!hits || !MatchesPointingScope(result, *hits) ||
                !MatchesPointingRay(*hits, std::get<Math::Ray>(observation.candidate.shape)))
                return std::nullopt;
            if (!AppendPointingHits(result, *hits, kind))
                return std::nullopt;
            result.hasMissedPress |= hits->count == 0;
            result.structuralRevision = hits->structuralRevision;
            result.mounted = hits->mounted;
        }
        return result.structuralRevision != 0 ? std::optional{result} : std::nullopt;
    }

    /** @copydoc ImmersiveCommandEnvelope::IsCurrent */
    bool ImmersiveCommandEnvelope::IsCurrent() const noexcept {
        return count_ == 0 && speech_.IsCurrent();
    }

    /** @copydoc ImmersiveCommandEnvelope::IsCurrent */
    bool ImmersiveCommandEnvelope::IsCurrent(const XR::XRInteractionCutoff &cutoff) const noexcept {
        return speech_.IsCurrent() && ValidCutoff(cutoff, speech_.Context().Identity().xrSession) &&
               (count_ == 0 || (!spatialLifetime_.IsCancellationRequested() && BelongsToHistory(cutoff_, cutoff)));
    }

    /** @copydoc ImmersiveCommandEnvelope::DiscardRetiredSpatial */
    void ImmersiveCommandEnvelope::DiscardRetiredSpatial() noexcept {
        if (!spatialLifetime_.IsCancellationRequested())
            return;
        std::ranges::fill(std::span{observations_}.first(count_), ImmersiveSpatialObservation{});
        cutoff_ = {};
        count_ = 0;
        spatialLifetime_ = {};
    }

    /** @copydoc ImmersiveCommandEnvelope::Assemble */
    ImmersiveCommandAssembly ImmersiveCommandEnvelope::Assemble(const ImmersivePlanningContext &current,
                                                                const ImmersiveSpeechEvidence &speech,
                                                                const std::optional<ImmersiveSpatialHistoryView> history) noexcept {
        const auto phrase = speech.Hypothesis();
        if (!speech.IsCurrent() || !current.SharesGeneration(speech.Context()))
            return {StaleEvidence, {}};
        if (phrase.kind != SpeechHypothesisKind::Final)
            return {PartialSpeech, {}};

        ImmersiveCommandEnvelope result{speech};
        const auto status = history ? result.AppendSpatial(*history, phrase) : SpeechOnly;
        if (!speech.IsCurrent())
            return {StaleEvidence, {}};
        if (status != Aligned && status != SpeechOnly)
            return {status, {}};
        return {status, std::move(result)};
    }

    /** @copydoc ImmersiveCommandEnvelope::AppendSpatial */
    ImmersiveCommandStatus ImmersiveCommandEnvelope::AppendSpatial(const ImmersiveSpatialHistoryView &history,
                                                                   const SpeechHypothesisView &phrase) noexcept {
        if (history.observations.size() > MaximumObservations ||
            history.unlocatedPresses.size() > MaximumObservations - history.observations.size())
            return CapacityExceeded;
        if (history.lifetime.IsCancellationRequested())
            return InvalidSpatialEvidence;
        if (!speech_.Context().SharesGeneration(history.context) || !ValidCutoff(history.cutoff, history.context.Identity().xrSession))
            return StaleEvidence;
        const ImmersiveSpatialObservation *previous = nullptr;
        for (std::size_t index = 0; index < history.observations.size(); ++index) {
            const auto &sample = history.observations[index];
            if (const auto status = CheckObservation(sample, previous, history, phrase.start.clockDomain); status != Aligned)
                return status;
            if (!FollowsPreviousPress(sample, history.observations.first(index)))
                return AmbiguousTiming;
            previous = &sample;
        }
        if (const auto status = CheckUnlocatedPresses(history, phrase.start.clockDomain); status != Aligned)
            return status;
        if (!ConsistentDeviceSources(history))
            return StaleEvidence;
        for (const auto &press : history.unlocatedPresses) {
            if (Overlap(press.interval.earliest, press.interval.latest, phrase) != SpeechOnly)
                return AmbiguousTiming;
        }
        for (const auto &sample : history.observations) {
            const auto overlap = ObservationOverlap(sample, phrase);
            if (overlap == AmbiguousTiming)
                return AmbiguousTiming;
            if (overlap != Aligned)
                continue;
            observations_[count_++] = sample;
        }
        if (history.lifetime.IsCancellationRequested())
            return InvalidSpatialEvidence;
        cutoff_ = history.cutoff;
        spatialLifetime_ = history.lifetime;
        return count_ ? Aligned : SpeechOnly;
    }

    /** @copydoc ImmersiveSpatialCapture::~ImmersiveSpatialCapture */
    ImmersiveSpatialCapture::~ImmersiveSpatialCapture() {
        RevokeSpatialLifetime();
    }

    /** @copydoc ImmersiveSpatialCapture::RevokeSpatialLifetime */
    void ImmersiveSpatialCapture::RevokeSpatialLifetime() noexcept {
        if (spatialLifetime_)
            spatialLifetime_->RequestCancellation();
        spatialLifetime_.reset();
    }

    /** @copydoc ImmersiveSpatialCapture::Begin */
    void ImmersiveSpatialCapture::Begin(const ImmersivePlanningContext &context) noexcept {
        Reset();
        if (context.IsCurrent())
            context_ = context;
    }

    /** @copydoc ImmersiveSpatialCapture::Record */
    ImmersiveSpatialCaptureStatus ImmersiveSpatialCapture::Record(
        const ImmersivePlanningContext &context, const std::span<const ImmersiveSpatialObservation> observations) noexcept {
        using Status = ImmersiveSpatialCaptureStatus;
        if (!context_ || sealed_)
            return Status::Closed;
        if (!context_->SharesGeneration(context) || !context.IsCurrent())
            return Status::StaleContext;
        if (failure_)
            return *failure_;
        if (observations.size() > observations_.size() - count_ - unlocatedCount_) {
            failure_ = Status::CapacityExceeded;
            return Status::CapacityExceeded;
        }
        // Separate histories lose their interleaving at seal. Check the other stream before copying this batch.
        if (!observations.empty() && unlocatedCount_ &&
            !OrderedCutoffs(unlocatedPresses_[unlocatedCount_ - 1].cutoff, observations.front().cutoff)) {
            failure_ = Status::OutOfOrder;
            return *failure_;
        }
        std::ranges::copy(observations, std::span{observations_}.subspan(count_).begin());
        count_ += observations.size();
        return Status::Recorded;
    }

    /** @copydoc ImmersiveSpatialCapture::AdmitPress */
    ImmersiveSpatialCaptureStatus ImmersiveSpatialCapture::AdmitPress(const XR::XRInteractionCutoff &cutoff) const noexcept {
        using Status = ImmersiveSpatialCaptureStatus;
        if (!context_ || sealed_)
            return Status::Closed;
        if (!context_->IsCurrent() || context_->Identity().xrSession != cutoff.session)
            return Status::StaleContext;
        return failure_.value_or(Status::Recorded);
    }

    /** @copydoc ImmersiveSpatialCapture::RecordPointing */
    ImmersiveSpatialCaptureStatus ImmersiveSpatialCapture::RecordPointing(const ImmersiveSpatialObservation &observation) noexcept {
        if (!observation.controllerPress)
            return RecordUnlocatedPress(observation.cutoff, observation.candidate.device, {});
        if (const auto admitted = AdmitPress(observation.cutoff); admitted != ImmersiveSpatialCaptureStatus::Recorded)
            return admitted;
        return Record(*context_, std::span{&observation, 1});
    }

    /** @copydoc ImmersiveSpatialCapture::RecordUnlocatedPress */
    ImmersiveSpatialCaptureStatus ImmersiveSpatialCapture::RecordUnlocatedPress(
        const XR::XRInteractionCutoff &cutoff, const XR::XRDeviceId device,
        const std::optional<ImmersiveControllerPress> &interval) noexcept {
        using Status = ImmersiveSpatialCaptureStatus;
        if (const auto admitted = AdmitPress(cutoff); admitted != Status::Recorded)
            return admitted;
        if (!interval) {
            failure_ = Status::UnmeasuredPress;
            return *failure_;
        }
        if (count_ + unlocatedCount_ == observations_.size()) {
            failure_ = Status::CapacityExceeded;
            return *failure_;
        }
        if (count_ && !OrderedCutoffs(observations_[count_ - 1].cutoff, cutoff)) {
            failure_ = Status::OutOfOrder;
            return *failure_;
        }
        unlocatedPresses_[unlocatedCount_++] = {cutoff, device, *interval};
        return Status::Recorded;
    }

    /** @copydoc ImmersiveSpatialCapture::Seal */
    void ImmersiveSpatialCapture::Seal() noexcept {
        if (sealed_)
            return;
        sealed_ = true;
        if ((count_ == 0 && unlocatedCount_ == 0) || failure_)
            return;
        try {
            spatialLifetime_.emplace();
        } catch (const std::bad_alloc &) {
            failure_ = ImmersiveSpatialCaptureStatus::CapacityExceeded;
        }
    }

    /** @copydoc ImmersiveSpatialCapture::RetirePointingSource */
    void ImmersiveSpatialCapture::RetirePointingSource() noexcept {
        if (count_ == 0 && unlocatedCount_ == 0)
            return;
        RevokeSpatialLifetime();
        ClearRecordedEvidence();
        failure_ = ImmersiveSpatialCaptureStatus::PointingSourceRetired;
    }

    /** @copydoc ImmersiveSpatialCapture::PointingSourceRetired */
    bool ImmersiveSpatialCapture::PointingSourceRetired() const noexcept {
        return failure_ == ImmersiveSpatialCaptureStatus::PointingSourceRetired;
    }

    /** @copydoc ImmersiveSpatialCapture::Assemble */
    ImmersiveCommandAssembly ImmersiveSpatialCapture::Assemble(const ImmersiveSpeechEvidence &speech,
                                                               const XR::XRInteractionCutoff &cutoff) const noexcept {
        if (!context_ || !context_->IsCurrent())
            return {StaleEvidence, {}};
        if (!sealed_)
            return {SpatialCaptureOpen, {}};
        if (failure_ == ImmersiveSpatialCaptureStatus::CapacityExceeded)
            return {CapacityExceeded, {}};
        if (failure_ == ImmersiveSpatialCaptureStatus::UnmeasuredPress || failure_ == ImmersiveSpatialCaptureStatus::OutOfOrder)
            return {AmbiguousTiming, {}};
        if (PointingSourceRetired())
            return {InvalidSpatialEvidence, {}};
        if (count_ == 0 && unlocatedCount_ == 0) {
            // Speech alone may omit XR evidence. A supplied publication must still belong to this session.
            if (cutoff != XR::XRInteractionCutoff{} && !ValidCutoff(cutoff, context_->Identity().xrSession))
                return {StaleEvidence, {}};
            return ImmersiveCommandEnvelope::Assemble(*context_, speech);
        }
        // A sealed, nonempty batch gets its own lifetime before it can be published.
        return ImmersiveCommandEnvelope::Assemble(*context_, speech,
                                                  ImmersiveSpatialHistoryView{*context_, cutoff, std::span{observations_}.first(count_),
                                                                              spatialLifetime_->Token(),
                                                                              std::span{unlocatedPresses_}.first(unlocatedCount_)});
    }

    /** @copydoc ImmersiveSpatialCapture::AssemblePreview */
    ImmersiveCommandAssembly ImmersiveSpatialCapture::AssemblePreview(const ImmersiveSpeechEvidence &speech,
                                                                      const XR::XRInteractionCutoff &cutoff) const noexcept {
        if (!context_ || !ValidCutoff(cutoff, context_->Identity().xrSession))
            return {StaleEvidence, {}};
        auto preview = Assemble(speech, cutoff);
        switch (preview.status) {
            case StaleEvidence:
            case InvalidSpatialEvidence:
            case AmbiguousTiming:
            case CapacityExceeded:
                // Revalidate the speech lease and planning generation independently of the rejected spatial history.
                if (auto speechOnly = ImmersiveCommandEnvelope::Assemble(*context_, speech); speechOnly.envelope)
                    return {SpeechOnlySpatialRejected, std::move(speechOnly.envelope)};
                break;
            default:
                break;
        }
        return preview;
    }

    /** @copydoc ImmersiveSpatialCapture::ClearRecordedEvidence */
    void ImmersiveSpatialCapture::ClearRecordedEvidence() noexcept {
        std::ranges::fill(std::span{observations_}.first(count_), ImmersiveSpatialObservation{});
        std::ranges::fill(std::span{unlocatedPresses_}.first(unlocatedCount_), ImmersiveUnlocatedPress{});
        count_ = 0;
        unlocatedCount_ = 0;
    }

    /** @copydoc ImmersiveSpatialCapture::Reset */
    void ImmersiveSpatialCapture::Reset() noexcept {
        RevokeSpatialLifetime();
        ClearRecordedEvidence();
        context_.reset();
        failure_.reset();
        sealed_ = false;
    }
}  // namespace Horo::Editor
