#include "host/XRTrackingPublication.h"

#include <algorithm>
#include <limits>
#include <memory>

namespace Horo::XR::RuntimeInternal {
    namespace {
        constexpr std::size_t MaximumSources = 7;  // Head, two Grip/Aim pairs and two Palms.

        /** @brief Keeps a session space slot bound to a single live generation and meaning throughout one cutoff. */
        struct CutoffSpaces final {
            std::array<const XRCoordinateSpace *, 2 * (MaximumSources + XRHandTrackingHardLimits::MaximumJoints)> slots{};
            std::size_t count{};

            /** @brief Borrows only validated packet fields until the synchronous check finishes. */
            bool Admit(const XRCoordinateSpace &space) noexcept {
                for (const auto *prior : std::span{slots}.first(count))
                    if (prior->id.slot.index == space.id.slot.index)
                        return *prior == space;
                if (count == slots.size())
                    return false;
                slots[count++] = &space;
                return true;
            }
        };

        bool IsHand(const XRTrackedDeviceRole role) noexcept {
            return role == XRTrackedDeviceRole::LeftHand || role == XRTrackedDeviceRole::RightHand;
        }

        /** @brief Maps admitted anatomical hand identities to independent canonical roles. */
        XRTrackedDeviceRole HandRole(const TrackingHandSourceEvidence &hand) noexcept {
            return hand.hand == XRHandedness::Left ? XRTrackedDeviceRole::LeftHand : XRTrackedDeviceRole::RightHand;
        }

        bool CapabilitiesMatch(const XRTrackedDeviceRole role, const XRTrackedDeviceCapabilities &capabilities) {
            using enum Horo::XR::XRTrackedDeviceCapability;
            XRTrackedDeviceCapabilities expected;
            if (role == XRTrackedDeviceRole::Head)
                expected.values[static_cast<std::size_t>(HeadPose)] = true;
            else if (IsHand(role)) {
                expected.values[static_cast<std::size_t>(HandJoints)] = true;
                expected.values[static_cast<std::size_t>(PalmPose)] = capabilities.Has(PalmPose);
            } else {
                expected.values[static_cast<std::size_t>(GripPose)] = capabilities.Has(GripPose);
                expected.values[static_cast<std::size_t>(AimPose)] = capabilities.Has(AimPose);
                if (!capabilities.Has(GripPose) && !capabilities.Has(AimPose))
                    return false;
            }
            return expected == capabilities;
        }

        bool ValidPublicationLimits(const XRTrackingSnapshotLimits &limits) noexcept {
            return limits.maximumDevices > 0 && limits.maximumDevices <= 5 && limits.maximumPoses > 0 &&
                   limits.maximumPoses <= XRTrackingSnapshotHardLimits::MaximumPoses &&
                   limits.maximumActions <= XRTrackingSnapshotHardLimits::MaximumActions &&
                   limits.maximumHandJoints <= XRHandTrackingHardLimits::MaximumJoints;
        }

        /** @brief Maps only the supported normalized physical role/pose pairs, never a default capability. */
        std::optional<XRTrackedDeviceCapability> SourceCapability(const TrackingSourceEvidence &source) noexcept {
            using enum Horo::XR::XRTrackedDeviceCapability;
            if (source.role == XRTrackedDeviceRole::Head && source.kind == XRTrackedPoseKind::Head)
                return HeadPose;
            if (source.role == XRTrackedDeviceRole::LeftController || source.role == XRTrackedDeviceRole::RightController) {
                if (source.kind == XRTrackedPoseKind::Grip)
                    return GripPose;
                if (source.kind == XRTrackedPoseKind::Aim)
                    return AimPose;
            }
            if (IsHand(source.role) && source.kind == XRTrackedPoseKind::Palm)
                return PalmPose;
            return std::nullopt;
        }

        bool Located(const XRPoseDescriptor &pose) noexcept {
            return pose.components.positionMeters.validity != XRPoseComponentValidity::Invalid ||
                   pose.components.orientation.validity != XRPoseComponentValidity::Invalid;
        }

        bool Velocity(const XRPoseDescriptor &pose) noexcept {
            return pose.components.linearVelocityMetersPerSecond.validity != XRPoseComponentValidity::Invalid ||
                   pose.components.angularVelocityRadiansPerSecond.validity != XRPoseComponentValidity::Invalid;
        }

        bool ValidSourceShape(const TrackingSourceEvidence &source) noexcept {
            return SourceCapability(source).has_value() && (source.active || (!Located(source.pose) && !Velocity(source.pose))) &&
                   (source.role != XRTrackedDeviceRole::Head || source.active == Located(source.pose));
        }

        /** @brief Requires a runtime sample and simulation stamp without presentation prediction. */
        bool ValidSimulationTime(const XRTimeEvidence &time) noexcept {
            return time.runtimeSample.IsValid() && time.simulation && time.simulation->IsValid() && !time.renderPrediction;
        }

        /** @brief Verifies that an observation belongs to the exact simulation cutoff. */
        Result<void> ValidateObservedPose(const XRPoseDescriptor &pose, const XRTimeEvidence &time, const XRSessionId &session,
                                          const XRWorldOriginRevision origin) {
            if (pose.purpose != XRPosePurpose::SimulationInput || pose.time != time)
                return Result<void>::Failure(MakeError(XRErrors::TimeDomainIncompatible));
            const auto admitted = XRPoseSample::Create(pose, session, origin);
            return admitted.HasValue() ? Result<void>::Success() : Result<void>::Failure(admitted.ErrorValue());
        }

        /** @brief Validates a complete normalized packet before any canonical device generation can change.
         * @param time Exact validated simulation cutoff. @param sources Bounded same-cutoff physical observations. @param session Exact
         * active owner.
         * @param origin Exact current reference-space origin. @return Original typed failure or complete admission.
         */
        Result<void> ValidateSourceEvidence(const XRTimeEvidence &time, const std::span<const TrackingSourceEvidence> sources,
                                            const XRSessionId &session, const XRWorldOriginRevision origin) {
            for (std::size_t index = 0; index < sources.size(); ++index) {
                const auto &source = sources[index];
                if (!ValidSourceShape(source))
                    return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
                if (std::ranges::any_of(sources.first(index), [&](const TrackingSourceEvidence &prior) {
                    return prior.role == source.role && prior.kind == source.kind;
                }))
                    return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
                if (const auto valid = ValidateObservedPose(source.pose, time, session, origin); valid.HasError())
                    return valid;
            }
            return Result<void>::Success();
        }

        /** @brief Validates distinct located hand witnesses before any device or capability is changed. */
        Result<void> ValidateHandSourceEvidence(const XRTimeEvidence &time, std::span<const TrackingSourceEvidence> sources,
                                                std::span<const TrackingHandSourceEvidence> hands, const XRSessionId &session,
                                                const XRWorldOriginRevision origin) {
            std::array<bool, XRHandTrackingHardLimits::MaximumHands> seen{};
            for (const auto &hand : hands) {
                if (hand.hand >= XRHandedness::Count || hand.joint >= XRHandJoint::Count || !Located(hand.pose) ||
                    (hand.joint == XRHandJoint::Palm && !hand.supportsPalmPose))
                    return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
                const auto index = static_cast<std::size_t>(hand.hand);
                if (seen[index] || std::ranges::find(sources, HandRole(hand), &TrackingSourceEvidence::role) != sources.end())
                    return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
                if (const auto valid = ValidateObservedPose(hand.pose, time, session, origin); valid.HasError())
                    return valid;
                seen[index] = true;
            }
            return Result<void>::Success();
        }

        struct DeviceUpdate final {
            XRTrackedDeviceRole role;
            XRTrackedDeviceState state;
            XRTrackedDeviceCapabilities capabilities;
        };

        struct CollectedRole final {
            XRTrackedDeviceCapabilities capabilities;
            bool observed{};
            bool located{};
        };

        CollectedRole CollectRole(const std::span<const TrackingSourceEvidence> sources, const XRTrackedDeviceRole role,
                                  XRTrackedDeviceCapabilities capabilities) {
            CollectedRole result{capabilities};
            for (const auto &source : sources) {
                if (source.role != role || !source.active)
                    continue;
                result.capabilities.values[static_cast<std::size_t>(*SourceCapability(source))] = true;
                result.observed = true;
                result.located |= Located(source.pose);
            }
            return result;
        }

        std::optional<DeviceUpdate> CollectDeviceUpdate(const std::span<const TrackingSourceEvidence> sources,
                                                        std::span<const TrackingHandSourceEvidence> hands, const XRTrackedDeviceRole role,
                                                        const XRTrackedDeviceRecord *prior) {
            // Only temporary tracking loss can retain capabilities across observations.
            const bool retained = prior && prior->state != XRTrackedDeviceState::Disconnected;
            auto collected = CollectRole(sources, role, retained ? prior->capabilities : XRTrackedDeviceCapabilities{});
            if (IsHand(role)) {
                if (const auto hand = std::ranges::find(hands, role, HandRole); hand != hands.end()) {
                    collected.observed = true;
                    collected.located = true;
                    collected.capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::PalmPose)] |= hand->supportsPalmPose;
                }
                collected.capabilities.values[static_cast<std::size_t>(XRTrackedDeviceCapability::HandJoints)] = true;
            }
            if (!collected.observed && !retained)
                return std::nullopt;
            const auto state = collected.located ? XRTrackedDeviceState::Tracked : XRTrackedDeviceState::TrackingLost;
            return DeviceUpdate{role, state, collected.capabilities};
        }

        bool Replaced(const XRTrackedDeviceRecord &prior, const XRTrackedDeviceState state,
                      const XRTrackedDeviceCapabilities &capabilities) noexcept {
            return prior.capabilities != capabilities ||
                   (prior.state == XRTrackedDeviceState::Disconnected && state != XRTrackedDeviceState::Disconnected);
        }

        Result<XRDeviceId> UpdateDevice(XRTrackedDeviceRecord &record, const XRTrackedDeviceState state,
                                        const XRTrackedDeviceCapabilities capabilities) {
            const bool replaced = Replaced(record, state, capabilities);
            if (replaced && record.id.slot.generation == std::numeric_limits<std::uint32_t>::max())
                return Result<XRDeviceId>::Failure(MakeError(XRErrors::IdentityStale));
            if (replaced)
                ++record.id.slot.generation;
            record.state = state;
            record.capabilities = capabilities;
            return Result<XRDeviceId>::Success(record.id);
        }

        struct DeviceUpdates final {
            std::array<DeviceUpdate, 5> values{};
            std::size_t count{};
            std::size_t newCount{};
        };

        Result<DeviceUpdates> PrepareDeviceUpdates(const std::span<const TrackingSourceEvidence> sources,
                                                   std::span<const TrackingHandSourceEvidence> hands,
                                                   const std::span<const XRTrackedDeviceRecord> existing) {
            using enum Horo::XR::XRTrackedDeviceRole;
            DeviceUpdates result;
            constexpr std::array roles{Head, LeftController, RightController, LeftHand, RightHand};
            for (const auto role : roles) {
                const auto prior = std::ranges::find(existing, role, &XRTrackedDeviceRecord::role);
                const auto update = CollectDeviceUpdate(sources, hands, role, prior == existing.end() ? nullptr : std::to_address(prior));
                if (!update)
                    continue;
                if (prior == existing.end())
                    ++result.newCount;
                else if (Replaced(*prior, update->state, update->capabilities) &&
                         prior->id.slot.generation == std::numeric_limits<std::uint32_t>::max())
                    return Result<DeviceUpdates>::Failure(MakeError(XRErrors::IdentityStale));
                result.values[result.count++] = *update;
            }
            return Result<DeviceUpdates>::Success(result);
        }

        Result<void> ApplyDeviceUpdates(XRTrackingPublication &owner, const DeviceUpdates &updates) {
            for (const auto &update : std::span{updates.values}.first(updates.count)) {
                if (auto result = owner.ObserveDevice(update.role, update.state, update.capabilities); result.HasError())
                    return Result<void>::Failure(result.ErrorValue());
            }
            return Result<void>::Success();
        }

        /** @brief Checks cross-device space consistency and exact joint time after per-device snapshot validation. */
        Result<void> ValidatePublishedSamples(const XRTrackingSnapshot &snapshot, const XRTimeEvidence &time) {
            CutoffSpaces spaces;
            const auto compatible = [&spaces](const XRPoseSample &sample) {
                return spaces.Admit(sample.Source()) && spaces.Admit(sample.Target());
            };
            for (const auto &pose : snapshot.Poses())
                if (!compatible(pose.sample))
                    return Result<void>::Failure(MakeError(XRErrors::CoordinateSpaceIncompatible));
            for (const auto &joint : snapshot.HandJoints()) {
                if (joint.sample->Time() != time)
                    return Result<void>::Failure(MakeError(XRErrors::TimeDomainIncompatible));
                if (!compatible(*joint.sample))
                    return Result<void>::Failure(MakeError(XRErrors::CoordinateSpaceIncompatible));
            }
            return Result<void>::Success();
        }

        /** @brief Checks the publication cutoff against the current owner lifecycle and origin. */
        bool ValidPublicationCutoff(const TrackingPublicationRequest &request, const XRSessionSnapshot &lifecycle,
                                    const XRWorldOriginRevision origin, const std::uint64_t revision) noexcept {
            const auto visibility = lifecycle.state == XRSessionState::Focused || lifecycle.state == XRSessionState::Visible
                                        ? XRTrackingVisibilityState::Visible
                                        : XRTrackingVisibilityState::Hidden;
            return (request.focus == XRTrackingFocusState::Focused) == lifecycle.admitsActions && request.visibility == visibility &&
                   ValidSimulationTime(request.time) && request.origin == origin && revision != std::numeric_limits<std::uint64_t>::max();
        }
    }  // namespace

    /** @copydoc XRTrackingPublication::XRTrackingPublication */
    XRTrackingPublication::XRTrackingPublication(XRSessionLifecycle &lifecycle) noexcept : lifecycle_(&lifecycle) {}

    /** @copydoc XRTrackingPublication::Lane */
    Result<void> XRTrackingPublication::Lane() const {
        if (std::this_thread::get_id() != lane_)
            return Result<void>::Failure(MakeError(XRErrors::OperationIncompatible));
        return Result<void>::Success();
    }

    /** @copydoc XRTrackingPublication::Bind */
    Result<void> XRTrackingPublication::Bind(const XRSessionId &candidate, const XRTrackingSnapshotLimits limits,
                                             const XRWorldOriginRevision origin) {
        if (auto lane = Lane(); lane.HasError())
            return lane;
        if (session_.IsValid() || !candidate.IsValid() || !origin.IsValid())
            return Result<void>::Failure(MakeError(XRErrors::IdentityInvalid));
        if (!ValidPublicationLimits(limits))
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        poses_.reserve(limits.maximumPoses);
        session_ = candidate;
        limits_ = limits;
        origin_ = origin;
        return Result<void>::Success();
    }

    /** @copydoc XRTrackingPublication::ObserveDevice */
    Result<XRDeviceId> XRTrackingPublication::ObserveDevice(const XRTrackedDeviceRole role, const XRTrackedDeviceState state,
                                                            const XRTrackedDeviceCapabilities capabilities) {
        using Outcome = Result<XRDeviceId>;
        if (const auto lane = Lane(); lane.HasError())
            return Outcome::Failure(lane.ErrorValue());
        current_.reset();
        if (auto valid = ValidateDevice(role, state, capabilities); valid.HasError())
            return Outcome::Failure(valid.ErrorValue());
        const auto records = std::span{devices_}.first(deviceCount_);
        const auto found = std::ranges::find(records, role, &XRTrackedDeviceRecord::role);
        if (found == records.end()) {
            if (deviceCount_ == limits_.maximumDevices)
                return Outcome::Failure(MakeError(XRErrors::CapacityExceeded));
            current_.reset();
            auto &record = devices_[deviceCount_];
            record = {{session_, {static_cast<std::uint32_t>(deviceCount_), 1}}, role, state, capabilities};
            ++deviceCount_;
            return Outcome::Success(record.id);
        }
        return UpdateDevice(*found, state, capabilities);
    }

    Result<void> XRTrackingPublication::ValidateDevice(const XRTrackedDeviceRole role, const XRTrackedDeviceState state,
                                                       const XRTrackedDeviceCapabilities capabilities) const {
        if (!session_.IsValid() || role >= XRTrackedDeviceRole::Count || role == XRTrackedDeviceRole::GenericTracker ||
            state >= XRTrackedDeviceState::Count || !CapabilitiesMatch(role, capabilities))
            return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        return IsHand(role) ? AdmitHands() : Result<void>::Success();
    }

    Result<void> XRTrackingPublication::AdmitSources(const std::span<const TrackingSourceEvidence> sources,
                                                     std::span<const TrackingHandSourceEvidence> hands) const {
        if (!hands.empty() || std::ranges::any_of(sources, [](const auto &source) {
            return IsHand(source.role);
        }))
            return AdmitHands();
        return Result<void>::Success();
    }

    /** @copydoc XRTrackingPublication::ObserveSources(const XRTimeEvidence&, std::span<const TrackingSourceEvidence>) */
    Result<void> XRTrackingPublication::ObserveSources(const XRTimeEvidence &time, const std::span<const TrackingSourceEvidence> sources) {
        return ObserveSources(time, sources, {});
    }

    /** @copydoc XRTrackingPublication::ObserveSources(const XRTimeEvidence&, std::span<const TrackingSourceEvidence>, std::span<const
     * TrackingHandSourceEvidence>) */
    Result<void> XRTrackingPublication::ObserveSources(const XRTimeEvidence &time, const std::span<const TrackingSourceEvidence> sources,
                                                       std::span<const TrackingHandSourceEvidence> hands) {
        if (auto lane = Lane(); lane.HasError())
            return lane;
        current_.reset();
        if (auto admitted = lifecycle_->Admit(session_, true); admitted.HasError())
            return admitted;
        if (!ValidSimulationTime(time) || time.runtimeSample < lastRuntimeSample_ || *time.simulation < lastSimulationSample_)
            return Result<void>::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if (sources.size() > MaximumSources || hands.size() > XRHandTrackingHardLimits::MaximumHands ||
            hands.size() > MaximumSources - sources.size())
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        if (auto valid = ValidateSourceEvidence(time, sources, session_, origin_); valid.HasError())
            return valid;
        if (auto valid = ValidateHandSourceEvidence(time, sources, hands, session_, origin_); valid.HasError())
            return valid;
        CutoffSpaces spaces;
        const auto compatible = [&spaces](const auto &source) {
            return spaces.Admit(source.pose.source) && spaces.Admit(source.pose.target);
        };
        if (!std::ranges::all_of(sources, compatible) || !std::ranges::all_of(hands, compatible))
            return Result<void>::Failure(MakeError(XRErrors::CoordinateSpaceIncompatible));
        if (auto admitted = AdmitSources(sources, hands); admitted.HasError())
            return admitted;
        const auto prepared = PrepareDeviceUpdates(sources, hands, Devices());
        if (prepared.HasError())
            return Result<void>::Failure(prepared.ErrorValue());
        if (deviceCount_ > limits_.maximumDevices || prepared.Value().newCount > limits_.maximumDevices - deviceCount_)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        if (auto applied = ApplyDeviceUpdates(*this, prepared.Value()); applied.HasError())
            return applied;
        lastRuntimeSample_ = time.runtimeSample;
        lastSimulationSample_ = *time.simulation;
        return Result<void>::Success();
    }

    /** @copydoc XRTrackingPublication::Devices */
    std::span<const XRTrackedDeviceRecord> XRTrackingPublication::Devices() const noexcept {
        if (std::this_thread::get_id() != lane_)
            return {};
        return std::span{devices_}.first(deviceCount_);
    }

    Result<void> XRTrackingPublication::AdmitHands() const {
        const auto plan = lifecycle_->AcceptedPlan();
        if (!plan || limits_.maximumHandJoints == 0)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
        if (const auto decision = plan->Decision(XRCapability::HandTracking).state;
            decision != XRFeatureDecisionState::Required && decision != XRFeatureDecisionState::OptionalEnabled)
            return Result<void>::Failure(MakeError(XRErrors::OperationUnsupported));
        return Result<void>::Success();
    }

    Result<void> XRTrackingPublication::AdmitJointRecords(const std::span<const XRHandJointRecord> joints) const {
        return joints.empty() ? Result<void>::Success() : AdmitHands();
    }

    /** @copydoc XRTrackingPublication::PreparePoses */
    Result<void> XRTrackingPublication::PreparePoses(const TrackingPublicationRequest &request) {
        poses_.clear();
        if (request.poses.size() > limits_.maximumPoses)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        for (const auto &evidence : request.poses) {
            if (evidence.pose.time != request.time)
                return Result<void>::Failure(MakeError(XRErrors::TimeDomainIncompatible));
            auto sample = XRPoseSample::Create(evidence.pose, session_, origin_);
            if (sample.HasError())
                return Result<void>::Failure(sample.ErrorValue());
            poses_.emplace_back(evidence.device, evidence.kind, std::move(sample).Value());
        }
        std::ranges::sort(poses_, {}, [](const XRTrackedPoseRecord &pose) {
            return std::pair{pose.device, pose.kind};
        });
        return Result<void>::Success();
    }

    /** @copydoc XRTrackingPublication::Publish */
    Result<void> XRTrackingPublication::Publish(const TrackingPublicationRequest &request) {
        if (auto lane = Lane(); lane.HasError())
            return lane;
        current_.reset();
        if (auto admitted = lifecycle_->Admit(session_, request.focus == XRTrackingFocusState::Focused); admitted.HasError())
            return admitted;
        const auto continuity = lifecycle_->trackingContinuity_;
        if (continuity == 0)
            return Result<void>::Failure(MakeError(XRErrors::CapacityExceeded));
        if (!ValidPublicationCutoff(request, lifecycle_->Snapshot(), origin_, revision_))
            return Result<void>::Failure(MakeError(XRErrors::TrackingSnapshotInvalid));
        if (request.time.runtimeSample < lastRuntimeSample_ || *request.time.simulation < lastSimulationSample_)
            return Result<void>::Failure(MakeError(XRErrors::TimeDomainIncompatible));
        if (auto hands = AdmitJointRecords(request.handJoints); hands.HasError())
            return hands;
        if (auto prepared = PreparePoses(request); prepared.HasError())
            return prepared;
        auto revision = XRTrackingSnapshotRevision::Create(revision_ + 1);
        if (revision.HasError())
            return Result<void>::Failure(revision.ErrorValue());
        const bool unavailable = request.state == XRTrackingState::PermissionLost || request.state == XRTrackingState::SessionLost;
        const auto devices = unavailable ? std::span<const XRTrackedDeviceRecord>{} : Devices();
        auto candidate = XRTrackingSnapshot::Create({.session = session_,
                                                     .revision = revision.Value(),
                                                     .sequence = revision_ + 1,
                                                     .sampledAt = request.time.runtimeSample,
                                                     .worldOriginRevision = origin_,
                                                     .focus = request.focus,
                                                     .visibility = request.visibility,
                                                     .state = request.state,
                                                     .limits = limits_,
                                                     .devices = devices,
                                                     .poses = poses_,
                                                     .bindingRevision = request.bindingRevision,
                                                     .actions = request.actions,
                                                     .handJoints = request.handJoints},
                                                    session_, origin_);
        if (candidate.HasError())
            return Result<void>::Failure(candidate.ErrorValue());
        if (auto samples = ValidatePublishedSamples(candidate.Value(), request.time); samples.HasError())
            return samples;
        current_.emplace(std::move(candidate).Value());
        lastRuntimeSample_ = request.time.runtimeSample;
        lastSimulationSample_ = *request.time.simulation;
        publishedContinuity_ = continuity;
        ++revision_;
        return Result<void>::Success();
    }

    /** @copydoc XRTrackingPublication::Current */
    const XRTrackingSnapshot *XRTrackingPublication::Current() const noexcept {
        if (std::this_thread::get_id() != lane_ || !current_)
            return nullptr;
        if (lifecycle_->Snapshot().session != session_ || lifecycle_->trackingContinuity_ != publishedContinuity_)
            return nullptr;
        return &*current_;
    }

    /** @copydoc XRTrackingPublication::Close */
    void XRTrackingPublication::Close(const XRSessionId &session) noexcept {
        if (std::this_thread::get_id() != lane_ || session != session_)
            return;
        current_.reset();
        poses_.clear();
        devices_ = {};
        deviceCount_ = 0;
        session_ = {};
        limits_ = {};
        origin_ = {};
        lastRuntimeSample_ = {};
        lastSimulationSample_ = {};
    }

    /** @copydoc XRTrackingPublication::Revoke */
    void XRTrackingPublication::Revoke() noexcept {
        if (std::this_thread::get_id() == lane_)
            current_.reset();
    }
}  // namespace Horo::XR::RuntimeInternal
