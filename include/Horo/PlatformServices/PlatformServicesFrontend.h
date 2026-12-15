#pragma once

/**
 * @file PlatformServicesFrontend.h
 * @brief Backend-neutral Platform Services capability routing and admission validation.
 */

#include "Horo/PlatformServices/PlatformServicesBackend.h"

#include <array>
#include <functional>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>

namespace Horo::PlatformServices {
    /** @brief Frozen product policy that may deny otherwise available service operations. */
    struct PlatformServicesOperationPolicy final {
        std::array<bool, static_cast<std::size_t>(PlatformServiceKind::Count)> deniedServices{};
    };

    /** @brief Stable errors owned by frontend composition and pre-admission validation. */
    namespace FrontendErrors {
        /** @brief Frontend composition inputs are missing, malformed, or generation-incompatible. */
        extern const ErrorCodeDescriptor InvalidComposition;
        /** @brief The frontend has closed admission before backend shutdown. */
        extern const ErrorCodeDescriptor Unavailable;
        /** @brief A request contains an invalid stable identity, bound, or payload. */
        extern const ErrorCodeDescriptor InvalidRequest;
        /** @brief Frozen product policy denies the requested service. */
        extern const ErrorCodeDescriptor OperationDenied;
        /** @brief Compatibility alias for the canonical explicit-Null rejection descriptor. */
        extern const ErrorCodeDescriptor &NullProvider;
        /** @brief A backend returned successful but malformed request identity evidence. */
        extern const ErrorCodeDescriptor InvalidDispatchResult;
    }  // namespace FrontendErrors

    /**
     * @brief Sole backend-neutral request surface for one active provider and session generation.
     * @details The frontend owns a strong backend lease and copied immutable capability/session snapshots. Rejected requests never
     *          invoke the backend. Close stops admission before invoking backend shutdown and is idempotent. Routing and Close are
     *          serialized by the composition owner's lane; concurrent entry is not supported by this slice. One small issuance
     *          authority is allocated per frontend; weak capabilities on returned handles prevent cross-frontend cancellation
     *          when backend numeric IDs/generations coincide, without retaining request or provider resources.
     */
    class PlatformServicesFrontend final {
    public:
        /**
         * @brief Creates one generation-fenced frontend over an already activated backend.
         * @param backend Strong lease to the active backend; retained for the complete frontend lifetime.
         * @param capabilities Exact validated capability snapshot returned by backend activation.
         * @param session Immutable session snapshot for the same provider generation.
         * @param policy Frozen product operation policy.
         * @return Frontend or typed composition/inspection failure.
         */
        [[nodiscard]] static Result<PlatformServicesFrontend> Create(std::shared_ptr<IPlatformServicesBackend> backend,
                                                                     PlatformServiceCapabilitySnapshot capabilities,
                                                                     PlatformSessionSnapshot session,
                                                                     PlatformServicesOperationPolicy policy = {});

        PlatformServicesFrontend(const PlatformServicesFrontend &) = delete;
        PlatformServicesFrontend &operator=(const PlatformServicesFrontend &) = delete;
        ~PlatformServicesFrontend();
        PlatformServicesFrontend(PlatformServicesFrontend &&other) noexcept;
        PlatformServicesFrontend &operator=(PlatformServicesFrontend &&) noexcept = delete;

        /** @brief Validates and routes one achievement unlock. @param request Owned typed intent. @return Backend request handle or
         * pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<void>> UnlockAchievement(AchievementUnlockRequest request) const;
        /** @brief Validates and routes one leaderboard score submission. @param request Owned typed intent. @return Backend request
         * handle or pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<void>> SubmitScore(LeaderboardScoreRequest request) const;
        /** @brief Validates and routes one finite ranked page. @param query Explicit zero-based offset and page size. @return Page request
         * or typed failure. */
        [[nodiscard]] Result<PlatformRequestHandle<LeaderboardEntriesPage>> QueryRankedLeaderboard(
            const LeaderboardRankedQuery &query) const;
        /** @brief Validates and routes one bounded window around the current subject. @param query Explicit before/after limits. @return
         * Window request or typed failure. */
        [[nodiscard]] Result<PlatformRequestHandle<LeaderboardAroundSubjectResult>> QueryLeaderboardAroundSubject(
            const LeaderboardAroundSubjectQuery &query) const;
        /** @brief Validates and routes one finite friends page. @param query Explicit zero-based offset and page size. @return Page request
         * or typed failure. */
        [[nodiscard]] Result<PlatformRequestHandle<LeaderboardEntriesPage>> QueryFriendsLeaderboard(
            const LeaderboardFriendsQuery &query) const;
        /** @brief Validates and routes one persistent-stat write. @param request Owned typed intent. @return Backend request handle or
         * pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<void>> WriteStat(StatWriteRequest request) const;
        /** @brief Validates and routes one cloud object read. @param request Owned typed address. @return Backend request handle or
         * pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<CloudReadResult>> ReadCloudObject(CloudReadRequest request) const;
        /** @brief Validates and routes one bounded opaque cloud metadata page request. @param request Session-partitioned page query.
         * @return Backend request handle or pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<CloudObjectPage>> ListCloudObjects(CloudListRequest request) const;
        /** @brief Validates and routes one complete opaque cloud read. @param request Session-partitioned bounded read.
         * @return Backend request handle or pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<CloudBlobReadResult>> ReadCloudObject(CloudBlobReadRequest request) const;
        /** @brief Admits one conditional atomic write. @param request Immutable bounded intent. @return Typed mutation request or failure.
         */
        [[nodiscard]] Result<PlatformRequestHandle<CloudMutationResult>> WriteCloudObject(CloudBlobWriteRequest request) const;
        /** @brief Admits one revision-matched atomic delete. @param request Exact deletion intent. @return Typed mutation request or
         * failure. */
        [[nodiscard]] Result<PlatformRequestHandle<CloudMutationResult>> DeleteCloudObject(CloudBlobDeleteRequest request) const;
        /** @brief Queries advisory usage without reserving quota. @param subject Current subject. @return Admitted query or failure. */
        [[nodiscard]] Result<PlatformRequestHandle<CloudQuotaObservation>> QueryCloudQuota(PlatformSubjectHandle subject) const;
        /** @brief Validates and routes one bounded presence update. @param request Owned typed presence. @return Backend request handle
         * or pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<void>> SetPresence(PresenceUpdateRequest request) const;
        /** @brief Validates and routes one presence clear. @param subject Current opaque subject capability. @return Backend request
         * handle or pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<void>> ClearPresence(PlatformSubjectHandle subject) const;
        /** @brief Validates and routes one bounded friends query. @param query Owned typed page query. @return Backend request handle or
         * pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<FriendsPage>> QueryFriends(FriendsQuery query) const;
        /** @brief Routes one current-session query without requiring an already active subject. @return Backend request handle or
         * pre-admission failure. */
        [[nodiscard]] Result<PlatformRequestHandle<PlatformSessionSnapshot>> QueryCurrentSession() const;

        /** @brief Checks that a terminal observation came from the current frontend's exact admitted request.
         * @param request Handle captured at admission. @param observation Terminal snapshot received from the store.
         * @return True only while the issuing frontend and store are live and all identity evidence matches.
         */
        template <typename T>
        [[nodiscard]] bool OwnsObservation(const PlatformRequestHandle<T> &request,
                                           const PlatformRequestSnapshot<T> &observation) const noexcept {
            if (!open_ || !request.IsValid() || !observation.terminal || !OwnsRequest(request.frontendAuthority_) ||
                request.store_.expired())
                return false;
            const auto &store = observation.terminal->store_;
            return !request.store_.owner_before(store) && !store.owner_before(request.store_) && observation.id == request.Id() &&
                   observation.generation == request.Generation();
        }

        /**
         * @brief Requests best-effort cancellation of one admitted typed request.
         * @tparam T Request result type.
         * @param request Frontend-issued request handle.
         * @return Cancellation acknowledgement or a typed lifecycle/stale failure.
         * @details Cancellation is intent only; the request retains its ADR-130 terminal semantics. Handles issued by another
         * frontend or obtained directly from a backend/store fail stale before the backend is called. Moving this frontend
         * transfers its issuance authority and preserves its admitted handles.
         */
        template <typename T> [[nodiscard]] Result<void> RequestCancel(const PlatformRequestHandle<T> &request) const {
            if (!open_)
                return Result<void>::Failure(MakeError(FrontendErrors::Unavailable));
            if (!request.IsValid())
                return Result<void>::Failure(MakeError(FrontendErrors::InvalidRequest));
            if (!OwnsRequest(request.frontendAuthority_))
                return Result<void>::Failure(MakeError(RequestErrors::Stale));
            try {
                return backend_->RequestCancel(request.Id(), request.Generation());
            } catch (...) {  // NOSONAR: backend adapters are an extension boundary and may throw non-standard exceptions.
                return Result<void>::Failure(MakeError(BackendErrors::ServiceUnavailable));
            }
        }

        /**
         * @brief Registers one deferred observer for an admitted opaque cloud request.
         * @tparam T Cloud list, complete read, or mutation result.
         * @param request Handle issued by this frontend.
         * @param observer Callback for the terminal result on the request store's owner lane.
         * @return A suppression token or typed admission failure.
         * @details Retain the token for delivery. Closing the frontend revokes observation before backend shutdown begins.
         */
        template <typename T>
            requires(std::is_same_v<T, CloudObjectPage> || std::is_same_v<T, CloudBlobReadResult> || std::is_same_v<T, CloudMutationResult>)
        [[nodiscard]] Result<PlatformRequestSubscription> OnCloudComplete(
            const PlatformRequestHandle<T> &request,
            std::type_identity_t<std::function<void(const PlatformRequestSnapshot<T> &)>> observer) const {
            using Response = Result<PlatformRequestSubscription>;
            if (!open_)
                return Response::Failure(MakeError(FrontendErrors::Unavailable));
            if (!request.IsValid() || !observer)
                return Response::Failure(MakeError(FrontendErrors::InvalidRequest));
            if (!OwnsRequest(request.frontendAuthority_))
                return Response::Failure(MakeError(RequestErrors::Stale));
            return PlatformRequestStore::ObserveAdmitted<T>(request, [authority = request.frontendAuthority_,
                                                                      observer = std::move(observer)](const auto &snapshot) {
                if (!authority.expired())
                    observer(snapshot);
            });
        }

        /**
         * @brief Returns public finite limits for one available policy-admitted service without exposing its private binding.
         * @param service Known Horo service kind.
         * @return Copied limits or a typed lifecycle, policy, or availability failure.
         */
        [[nodiscard]] Result<PlatformServiceLimits> ServiceLimits(PlatformServiceKind service) const;

        /** @brief Returns the byte ceiling for an authorized conditional cloud write.
         * @param subject Exact authenticated account binding.
         * @return Finite write bound or a typed stale, unavailable, or unsupported capability failure.
         * @details Reads cached capability evidence. The result reserves no quota and contacts no provider.
         */
        [[nodiscard]] Result<std::uint64_t> CloudWriteByteLimit(const PlatformSubjectHandle &subject) const;

        /**
         * @brief Idempotently closes admission before invoking backend shutdown exactly once.
         * @return The first shutdown result; repeated calls preserve an earlier failure without reinvocation.
         */
        [[nodiscard]] Result<void> Close();
        /** @brief Reports whether new request admission remains open. @return True before Close begins. */
        [[nodiscard]] bool IsOpen() const noexcept;

    private:
        struct RequestAuthority final {};

        /** @brief Checks cancellation provenance without retaining the request or provider.
         * @param authority Weak issuance capability captured by a returned handle. @return True for this exact frontend lifetime. */
        [[nodiscard]] bool OwnsRequest(const std::weak_ptr<const void> &authority) const noexcept;
        /** @brief Validates the session and the provider guarantees required for an automatic mutation. */
        [[nodiscard]] Result<const PlatformServiceCapability *> ValidateCloudMutationService(const PlatformSubjectHandle &subject) const;

        /** @brief Binds a successful backend handle to this frontend's cancellation lifetime without duplicating request state. */
        template <typename T> [[nodiscard]] Result<PlatformRequestHandle<T>> BindDispatch(Result<PlatformRequestHandle<T>> result) const {
            if (result.HasError() || !result.Value().IsValid())
                return result;
            auto handle = std::move(result).Value();
            handle.frontendAuthority_ = requestAuthority_;
            return Result<PlatformRequestHandle<T>>::Success(std::move(handle));
        }

        PlatformServicesFrontend(std::shared_ptr<IPlatformServicesBackend> backend, PlatformServiceCapabilitySnapshot capabilities,
                                 PlatformSessionSnapshot session, PlatformServicesOperationPolicy policy,
                                 std::shared_ptr<const RequestAuthority> requestAuthority) noexcept;

        [[nodiscard]] Result<const PlatformServiceCapability *> ValidateService(PlatformServiceKind service) const;
        [[nodiscard]] Result<const PlatformServiceCapability *> ValidateSubjectService(PlatformServiceKind service,
                                                                                       const PlatformSubjectHandle &subject) const;
        /** @brief Shares stable-identity and subject admission for leaderboard/stat requests. */
        [[nodiscard]] Result<void> ValidateLeaderboardOrStat(bool identityValid, const PlatformSubjectHandle &subject) const;

        std::shared_ptr<IPlatformServicesBackend> backend_;
        PlatformServiceCapabilitySnapshot capabilities_;
        PlatformSessionSnapshot session_;
        std::shared_ptr<const RequestAuthority> requestAuthority_;
        PlatformServicesOperationPolicy policy_;
        bool open_{true};
        bool shutdownInvoked_{};
        std::optional<Error> closeError_;
    };
}  // namespace Horo::PlatformServices
