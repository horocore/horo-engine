#include "Horo/Network/NetworkErrors.h"
#include "Horo/Network/NetworkModeComposition.h"
#include "NetworkWorldBindingController.h"

#include <algorithm>
#include <functional>
#include <utility>

namespace Horo::Network {
    namespace {
        /** @brief Prevent a nested factory or service callback from superseding an in-flight generation. */
        struct TravelPreparation final {
            explicit TravelPreparation(bool &flag) noexcept : active(flag) {
                active = true;
            }

            ~TravelPreparation() {
                active = false;
            }

            TravelPreparation(const TravelPreparation &) = delete;
            TravelPreparation &operator=(const TravelPreparation &) = delete;
            bool &active;
        };

        /** @brief Check fresh, distinct Scene generations after matching the complete mode topology. */
        bool FreshScenes(const NetworkModePlan &plan, std::span<const NetworkModeWorld> requested) noexcept {
            for (std::size_t index = 0; index < requested.size(); ++index) {
                const auto scene = requested[index].scene;
                if (!scene.IsValid() || scene.value <= plan.worlds[index].scene.value)
                    return false;
            }
            return requested.size() < 2 || requested.front().scene != requested.back().scene;
        }

        /** @brief Report synchronous shutdown during replacement setup. */
        Error TravelStopped() {
            return MakeError(NetworkErrors::NetworkModeShuttingDown, "The host stopped while preparing replacement worlds.");
        }

        Result<void> Invalid(const char *message) {
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkModeInvalid, message));
        }

        Result<void> Unavailable(const char *message) {
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkModeUnavailable, message));
        }

        Result<void> Stale(const char *message) {
            return Result<void>::Failure(MakeError(NetworkErrors::NetworkModeStale, message));
        }
    }  // namespace

    Result<void> NetworkModeComposition::AppendTravelEntry(std::array<Entry, 5> &prepared, std::size_t &count,
                                                           const NetworkModeServiceRequest &request) {
        auto created = factories_.services[static_cast<std::size_t>(request.service)](request);
        if (created.HasError())
            return Result<void>::Failure(created.ErrorValue());
        if (created.Value() == nullptr)
            return Unavailable("A travel factory returned no world service.");
        prepared[count++] = {.request = request, .service = std::move(created).Value()};
        if (stopped_)
            return Result<void>::Failure(TravelStopped());
        return Result<void>::Success();
    }

    void NetworkModeComposition::DiscardTravelEntries(std::array<Entry, 5> &prepared, std::size_t count) noexcept {
        while (count != 0) {
            auto &entry = prepared[--count];
            if (entry.service != nullptr)
                entry.service->Shutdown();
        }
    }

    Result<std::size_t> NetworkModeComposition::PrepareTravelEntries(const std::span<const NetworkModeWorld> replacements,
                                                                     std::array<Entry, 5> &prepared) {
        std::size_t count = 0;
        for (std::size_t index = 0; index < plan_.worldCount; ++index) {
            for (const auto service : {NetworkModeServiceKind::Scene, NetworkModeServiceKind::Physics}) {
                auto added = AppendTravelEntry(prepared, count, Request(plan_, service, &replacements[index]));
                if (added.HasError()) {
                    DiscardTravelEntries(prepared, count);
                    return Result<std::size_t>::Failure(added.ErrorValue());
                }
            }
        }
        if (plan_.presentation.localPlayer) {
            auto added = AppendTravelEntry(prepared, count,
                                           Request(plan_, NetworkModeServiceKind::LocalPlayer, &replacements[plan_.worldCount - 1]));
            if (added.HasError()) {
                DiscardTravelEntries(prepared, count);
                return Result<std::size_t>::Failure(added.ErrorValue());
            }
        }
        if (auto activated = ActivateTravelServices(std::span{prepared}.first(count)); activated.HasError()) {
            DiscardTravelEntries(prepared, count);
            return Result<std::size_t>::Failure(std::move(activated).ErrorValue());
        }
        return Result<std::size_t>::Success(count);
    }

    /** @copydoc NetworkModeComposition::ActivateTravelServices */
    Result<void> NetworkModeComposition::ActivateTravelServices(std::span<Entry> entries) {
        for (const auto step : {&INetworkModeService::Prepare, &INetworkModeService::Activate}) {
            for (auto &entry : entries) {
                auto result = std::invoke(step, entry.service);
                if (stopped_)
                    return Result<void>::Failure(TravelStopped());
                if (result.HasError())
                    return result;
            }
        }
        return Result<void>::Success();
    }

    void NetworkModeComposition::CommitTravelEntries(const std::span<const NetworkModeWorld> replacements, std::array<Entry, 5> &prepared,
                                                     const std::size_t count) noexcept {
        // Owner-thread safe-point publication has no failing step after preparation.
        // Hide the old role views before swapping either member of a listen pair.
        started_ = false;
        std::array<std::unique_ptr<INetworkModeService>, 5> oldServices{};
        for (std::size_t replacement = 0; replacement < count; ++replacement) {
            for (std::size_t current = 0; current < entryCount_; ++current) {
                if (entries_[current].request.service == prepared[replacement].request.service &&
                    entries_[current].request.world == prepared[replacement].request.world) {
                    oldServices[replacement] = std::move(entries_[current].service);
                    entries_[current] = std::move(prepared[replacement]);
                    break;
                }
            }
        }
        std::ranges::copy(replacements, plan_.worlds.begin());
        for (std::size_t index = count; index != 0; --index)
            oldServices[index - 1]->Shutdown();
        started_ = !stopped_;
    }

    /** @copydoc NetworkModeComposition::ValidateTravel */
    Result<void> NetworkModeComposition::ValidateTravel(const std::span<const NetworkModeWorld> requested,
                                                        const Runtime::RuntimePhase phase,
                                                        const std::optional<NetworkOperationGeneration> admittedClientSession) const {
        if (!started_ || stopped_)
            return Unavailable("Mode worlds are not published.");
        if (phase != Runtime::RuntimePhase::CommitDeferredLifecycleChanges || !WorldShapeMatches(plan_.mode, requested))
            return Invalid("Travel must replace the entire mode world set at the canonical lifecycle safe point.");
        if (!FreshScenes(plan_, requested))
            return Invalid("Travel must supply fresh distinct local Scene generations.");
        if (const auto clientIndex = WorldIndex(NetworkModeWorldKind::Client);
            clientIndex != plan_.worldCount && (!admittedClientSession.has_value() || sessions_[clientIndex] != admittedClientSession))
            return Stale("Client travel requires the current admitted session generation.");
        if (preparingTravel_ || travelPending_ || travelFailure_)
            return Unavailable("A travel candidate or unconsumed travel failure already exists.");
        return Result<void>::Success();
    }

    /** @copydoc NetworkModeComposition::Travel */
    Result<void> NetworkModeComposition::Travel(const std::span<const NetworkModeWorld> requested, const Runtime::RuntimePhase phase,
                                                const std::optional<NetworkOperationGeneration> admittedClientSession) {
        if (auto valid = ValidateTravel(requested, phase, admittedClientSession); valid.HasError())
            return valid;
        // Factories can edit the caller's next travel request. All participants must use this validated cut.
        auto frozen = plan_.worlds;
        std::ranges::copy(requested, frozen.begin());
        const auto replacements = std::span<const NetworkModeWorld>{frozen}.first(requested.size());
        const TravelPreparation preparation{preparingTravel_};
        std::array<Entry, 5> prepared{};
        auto ready = PrepareTravelEntries(replacements, prepared);
        if (ready.HasError())
            return Result<void>::Failure(ready.ErrorValue());
        if (binding_) {
            auto staged = StageBoundWorlds({prepared.data(), ready.Value()}, replacements);
            if (staged.HasError() || stopped_) {
                DiscardTravelEntries(prepared, ready.Value());
                return stopped_ ? Result<void>::Failure(TravelStopped()) : staged;
            }
            travelEntries_ = std::move(prepared);
            travelEntryCount_ = ready.Value();
            std::ranges::copy(replacements, travelWorlds_.begin());
            travelPending_ = true;
        } else {
            CommitTravelEntries(replacements, prepared, ready.Value());
        }
        return Result<void>::Success();
    }

    Result<void> NetworkModeComposition::AdvanceTravel(const Runtime::RuntimePhase phase, std::uint64_t localSimulationTick,
                                                       const CancellationToken &cancellation) {
        if (auto pending = binding_->ReconcileTravel(cancellation); pending.HasError())
            return pending;
        if (!binding_->TravelReady())
            return Result<void>::Success();
        if (auto committed = binding_->Commit(phase, localSimulationTick, cancellation); committed.HasError())
            return committed;
        // Every service and both detached world lifecycles are ready. The remaining
        // swap cannot fail and no external callback observes half a listen aggregate.
        CommitTravelEntries({travelWorlds_.data(), plan_.worldCount}, travelEntries_, travelEntryCount_);
        travelEntryCount_ = 0;
        travelPending_ = false;
        return Result<void>::Success();
    }

    /** @copydoc NetworkModeComposition::TakeTravelFailure */
    std::optional<Error> NetworkModeComposition::TakeTravelFailure() {
        return std::exchange(travelFailure_, std::nullopt);
    }

}  // namespace Horo::Network
