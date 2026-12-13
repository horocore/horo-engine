#include "Horo/Gameplay/PerceptionEventSource.h"

#include "Horo/AI/AIErrors.h"
#include "Horo/Runtime/FrameScheduler.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <tuple>
#include <utility>

namespace Horo::Gameplay {
    namespace {
        /** @brief Checks acoustic metadata before evaluating radius or timing. */
        [[nodiscard]] bool ValidHearing(const AI::HearingPerceptionEvent &event) noexcept {
            return std::isfinite(event.intensity) && event.intensity > 0 && event.intensity <= 1 && std::isfinite(event.radiusMeters) &&
                   event.radiusMeters > 0 && event.lifetimeTicks != 0;
        }

        /** @brief Checks the exclusive upper bound without overflowing on long lifetimes. */
        [[nodiscard]] bool HearingActiveAt(const AI::HearingPerceptionEvent &event, std::uint64_t tick) noexcept {
            return tick >= event.emittedTick && tick - event.emittedTick < event.lifetimeTicks;
        }

        /** @brief Validates source generations against the current scene without granting a mutation capability. */
        struct EventValidation final {
            Runtime::RuntimeSceneView scene;
            std::uint64_t tick;

            [[nodiscard]] Result<void> Source(const AI::PerceptionSourceRef source) const {
                if (!source.IsValid() || source.sceneIncarnation != scene.RuntimeId().value)
                    return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
                if (const Runtime::EntityRef entity{scene.RuntimeId(), {source.slot, source.generation}}; scene.Get(entity).HasError())
                    return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
                return Result<void>::Success();
            }

            [[nodiscard]] Result<void> operator()(const AI::DamagePerceptionEvent &event) const {
                if (!std::isfinite(event.amount) || event.amount <= 0)
                    return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
                return Source(event.instigator);
            }

            [[nodiscard]] Result<void> operator()(const AI::ProximityPerceptionEvent &event) const {
                return Source(event.other);
            }

            [[nodiscard]] Result<void> operator()(const AI::TeamMessagePerceptionEvent &event) const {
                if (event.deliveryId == 0)
                    return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
                if (const auto valid = Source(event.sender); valid.HasError())
                    return valid;
                return Source(event.subject);
            }

            [[nodiscard]] Result<void> operator()(const AI::HearingPerceptionEvent &event) const {
                if (!ValidHearing(event) || tick < event.emittedTick)
                    return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
                if (!HearingActiveAt(event, tick))
                    return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
                return Source(event.source);
            }
        };

        /** @brief Rejects malformed or stale proposals before touching the inactive batch. */
        [[nodiscard]] Result<void> ValidateHearingBatch(const Runtime::RuntimeSceneView &scene, const std::uint64_t tick,
                                                       const std::span<const GameplayHearingDelivery> deliveries) {
            const EventValidation validation{scene, tick};
            for (const auto &delivery : deliveries) {
                if (!delivery.recipient.IsValid() || !delivery.listener.IsValid() || !ValidHearing(delivery.sound))
                    return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
                if (const auto source = validation.Source(delivery.sound.source); source.HasError())
                    return source;
            }
            return Result<void>::Success();
        }

        /** @brief Computes a distance from exact global positions, preserving nearby differences at extreme coordinates. */
        [[nodiscard]] double DistanceMeters(const Math::WorldCoordinate64 &left, const Math::WorldCoordinate64 &right) {
            const auto a = left.Millimeters();
            const auto b = right.Millimeters();
            const auto separation = [](const std::int64_t x, const std::int64_t y) {
                const auto low = static_cast<std::uint64_t>(x < y ? x : y);
                const auto high = static_cast<std::uint64_t>(x < y ? y : x);
                return static_cast<double>(high - low);
            };
            // Squared uint64 deltas fit in double's exponent range. Convert once so exact millimeter radii stay inclusive.
            const auto x = separation(a[0], b[0]);
            const auto y = separation(a[1], b[1]);
            const auto z = separation(a[2], b[2]);
            return std::sqrt(x * x + y * y + z * z) / 1000.0;
        }

        /** @brief Applies the captured recipient policy to each typed event's provenance. */
        struct EventFilter final {
            const AI::PerceptionSpatialSnapshot &snapshot;
            Runtime::EntityRef listener;

            [[nodiscard]] bool Allows(const AI::PerceptionSourceRef source, const AI::SenseTypeId sense) const {
                return snapshot.Allows(listener, {listener.runtime, {source.slot, source.generation}}, sense);
            }

            [[nodiscard]] bool operator()(const AI::DamagePerceptionEvent &event) const {
                return Allows(event.instigator, AI::SenseTypeIds::Damage);
            }

            [[nodiscard]] bool operator()(const AI::ProximityPerceptionEvent &event) const {
                return Allows(event.other, AI::SenseTypeIds::Touch);
            }

            [[nodiscard]] bool operator()(const AI::TeamMessagePerceptionEvent &event) const {
                return Allows(event.subject, AI::SenseTypeIds::Team) && Allows(event.sender, AI::SenseTypeIds::Team);
            }

            [[nodiscard]] bool operator()(const AI::HearingPerceptionEvent &event) const {
                const auto position = snapshot.ListenerPosition(listener);
                return Allows(event.source, AI::SenseTypeIds::Hearing) && position.HasValue() &&
                       DistanceMeters(event.location, position.Value()) <= event.radiusMeters;
            }
        };

        /** @brief Private AI knowledge is admitted only in the host's current authoritative world. */
        [[nodiscard]] bool Authoritative(const Network::NetworkModeRoleView &role) noexcept {
            return role.role == Network::ReplicationExecutionRole::Standalone ||
                   role.role == Network::ReplicationExecutionRole::AuthorityServer;
        }

        /** @brief Individual bad input is drops-only. Invalidating the authority still fails the sensing window. */
        [[nodiscard]] bool IsRejectedDelivery(const Error &failure) noexcept {
            const auto code = failure.code.Value();
            return code == AI::AIErrors::PerceptionEventInvalid.code.Value() || code == AI::AIErrors::PerceptionEventFiltered.code.Value() ||
                   code == AI::AIErrors::PerceptionEventStale.code.Value();
        }
    }  // namespace

    PerceptionEventSource::PerceptionEventSource(const Runtime::RuntimeSceneView &scene, const AI::AiSceneRuntime &ai,
                                                 const Network::NetworkModeComposition &host, const CapturedAuthority &authority,
                                                 const AI::PerceptionDescriptorRegistry &registry,
                                                 const AI::PerceptionSpatialBroadphase &filtering,
                                                 const std::span<const CommittedPerceptionDelivery> deliveries)
        : capturedScene_(scene), ai_(&ai), host_(&host), role_(authority.role), binding_(authority.binding), registry_(&registry),
          filtering_(&filtering), filterSnapshot_(filtering.Current()), deliveries_(deliveries.begin(), deliveries.end()) {
        CoalesceHearing();
    }

    /** @copydoc PerceptionEventSource::CoalesceHearing */
    void PerceptionEventSource::CoalesceHearing() {
        static_assert(MaximumDeliveries - 1 <= std::numeric_limits<std::uint8_t>::max());
        std::array<std::uint8_t, MaximumDeliveries> audible;
        std::size_t count{};
        for (std::size_t index = 0; index < deliveries_.size(); ++index) {
            selected_[index] = static_cast<std::uint8_t>(index);
            const auto &record = deliveries_[index];
            const auto &delivery = record.delivery;
            const auto *sound = std::get_if<AI::HearingPerceptionEvent>(&delivery.event);
            if (!sound || record.filter != PerceptionFilterDecision::Accept || !ValidHearing(*sound) ||
                !HearingActiveAt(*sound, delivery.simulationTick))
                continue;
            const auto recipient = ai_->Find(delivery.recipient);
            if (recipient.HasValue() && EventFilter{*filterSnapshot_, recipient.Value().owner}(*sound))
                audible[count++] = selected_[index];
        }

        // Every member shares the same live authority checks. Keep the original batch order for publication and diagnostics.
        const auto group = [&](std::uint8_t index) {
            const auto &delivery = deliveries_[index].delivery;
            return std::tie(delivery.recipient, delivery.listener, delivery.simulationTick,
                            std::get<AI::HearingPerceptionEvent>(delivery.event).source);
        };
        const auto priority = [&](std::uint8_t index) {
            return std::pair{std::get<AI::HearingPerceptionEvent>(deliveries_[index].delivery.event).emittedTick, index};
        };
        auto remaining = std::span{audible}.first(count);
        std::ranges::sort(remaining, {}, group);
        while (!remaining.empty()) {
            const auto window = std::ranges::find_if_not(remaining, [&](auto index) {
                return group(index) == group(remaining.front());
            });
            const auto members = std::span{remaining.begin(), window};
            const auto winner = *std::ranges::max_element(members, {}, priority);
            for (const auto index : members)
                selected_[index] = winner;
            remaining = remaining.subspan(members.size());
        }
    }

    /** @copydoc PerceptionEventSource::Capture */
    Result<PerceptionEventSource> PerceptionEventSource::Capture(const Runtime::RuntimeScene &scene, const AI::AiSceneRuntime &ai,
                                                                 const Network::NetworkModeComposition &host,
                                                                 const Network::NetworkModeWorldKind world,
                                                                 const AI::PerceptionDescriptorRegistry &registry,
                                                                 const AI::PerceptionSpatialBroadphase &filtering,
                                                                 const std::span<const CommittedPerceptionDelivery> deliveries) {
        return Capture(scene.View(), ai, host, world, registry, filtering, deliveries);
    }

    /** @copydoc PerceptionEventSource::Capture */
    Result<PerceptionEventSource> PerceptionEventSource::Capture(const Runtime::RuntimeSceneView &scene, const AI::AiSceneRuntime &ai,
                                                                 const Network::NetworkModeComposition &host,
                                                                 const Network::NetworkModeWorldKind world,
                                                                 const AI::PerceptionDescriptorRegistry &registry,
                                                                 const AI::PerceptionSpatialBroadphase &filtering,
                                                                 const std::span<const CommittedPerceptionDelivery> deliveries) {
        if (deliveries.size() > MaximumDeliveries)
            return Result<PerceptionEventSource>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
        const auto role = host.Role(world, scene.RuntimeId());
        if (role.HasError() || !Authoritative(role.Value()))
            return Result<PerceptionEventSource>::Failure(MakeError(AI::AIErrors::PerceptionEventUnauthorized));
        const auto binding = ai.ActiveBinding(scene);
        if (binding.HasError() || binding.Value().scene != role.Value().scene)
            return Result<PerceptionEventSource>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        if (!filtering.CurrentFor(scene))
            return Result<PerceptionEventSource>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        return Result<PerceptionEventSource>::Success(
            PerceptionEventSource{scene, ai, host, {role.Value(), binding.Value()}, registry, filtering, deliveries});
    }

    /** @copydoc PerceptionEventSource::ValidateCurrent */
    Result<void> PerceptionEventSource::ValidateCurrent() const {
        if (closed_ || host_->ValidateRole(role_).HasError())
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventUnauthorized));
        if (filtering_->Current() != filterSnapshot_)
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        if (const auto binding = ai_->ActiveBinding(capturedScene_); binding.HasError() || binding.Value() != binding_)
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        return Result<void>::Success();
    }

    /** @copydoc PerceptionEventSource::ValidateRecipient */
    Result<void> PerceptionEventSource::ValidateRecipient(const AI::PerceptionEventDelivery &delivery,
                                                          const AI::AIPerceptionMemory &memory) const {
        if (delivery.simulationTick == 0 || delivery.recipient != memory.Agent() || memory.SceneIncarnation() != binding_.scene.value)
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
        const auto recipient = ai_->Find(delivery.recipient);
        if (recipient.HasError())
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        if (recipient.Value().state != AI::AiAgentActivationState::Active ||
            !recipient.Value().stagedCapabilities.Contains(AI::AiCapability::Perception))
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventUnauthorized));
        if (capturedScene_.Get(recipient.Value().owner).HasError())
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        return Result<void>::Success();
    }

    /** @copydoc PerceptionEventSource::Deliver */
    Result<void> PerceptionEventSource::Deliver(const std::size_t index, AI::AIPerceptionMemory &memory) const {
        return DeliverRecord(index, memory, DeliveryMode::ResolveSelected);
    }

    /** @copydoc PerceptionEventSource::DeliverRecord */
    Result<void> PerceptionEventSource::DeliverRecord(const std::size_t index, AI::AIPerceptionMemory &memory, const DeliveryMode mode) const {
        if (index >= deliveries_.size())
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));
        if (const auto current = ValidateCurrent(); current.HasError())
            return current;
        const auto &record = deliveries_[index];
        if (const auto recipient = ValidateRecipient(record.delivery, memory); recipient.HasError())
            return recipient;
        const EventValidation validate{capturedScene_, record.delivery.simulationTick};
        if (const auto event = std::visit(validate, record.delivery.event); event.HasError())
            return event;
        if (record.filter != PerceptionFilterDecision::Accept)
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventFiltered));
        const auto listener = ai_->Find(record.delivery.recipient).Value().owner;
        const EventFilter filter{*filterSnapshot_, listener};
        if (!std::visit(filter, record.delivery.event))
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventFiltered));
        const auto &selected = deliveries_[selected_[index]].delivery;
        if (mode == DeliveryMode::SelectedOnly && &selected != &record.delivery)
            return Result<void>::Success();
        const AI::PerceptionEventAdmission admission{selected, memory};
        return AI::RouteGameplayPerceptionEvent(selected, *registry_, admission, memory);
    }

    /** @copydoc PerceptionEventSource::Feed */
    AI::PerceptionEventFeed PerceptionEventSource::Feed() const & noexcept {
        return {this, *ai_, *filtering_,
                [](const void *owner) { return static_cast<const PerceptionEventSource *>(owner)->ValidateCurrent(); },
                [](const void *owner, std::uint64_t tick, const AI::AiControllerPerceptionEndpoints &endpoints,
                   AI::AIPerceptionMemory &memory) {
                    return static_cast<const PerceptionEventSource *>(owner)->DeliverSensingWindow(tick, endpoints, memory);
                }};
    }

    /** @copydoc PerceptionEventSource::DeliverSensingWindow */
    Result<std::size_t> PerceptionEventSource::DeliverSensingWindow(std::uint64_t tick,
                                                                    const AI::AiControllerPerceptionEndpoints &endpoints,
                                                                    AI::AIPerceptionMemory &memory) const {
        using Outcome = Result<std::size_t>;
        if (const auto current = ValidateCurrent(); current.HasError())
            return Outcome::Failure(current.ErrorValue());
        std::optional<AI::AIPerceptionMemory> candidate;
        std::size_t drops{};
        for (std::size_t index = 0; index < deliveries_.size(); ++index) {
            const auto &delivery = deliveries_[index].delivery;
            if (delivery.simulationTick != tick || delivery.recipient != memory.Agent() ||
                !std::ranges::binary_search(endpoints.listeners, delivery.listener))
                continue;
            if (registry_ != endpoints.registry.get())
                return Outcome::Failure(MakeError(AI::AIErrors::PerceptionDependencyMissing));
            if (!candidate)
                candidate.emplace(memory);
            if (const auto delivered = DeliverRecord(index, *candidate, DeliveryMode::SelectedOnly); delivered.HasError()) {
                if (!IsRejectedDelivery(delivered.ErrorValue()))
                    return Outcome::Failure(delivered.ErrorValue());
                ++drops;
            }
        }
        if (candidate)
            memory = std::move(*candidate);
        return Outcome::Success(drops);
    }

    /** @copydoc PerceptionEventSource::Close */
    void PerceptionEventSource::Close() noexcept {
        closed_ = true;
    }

    /** @copydoc GameplayHearingPublisher::GameplayHearingPublisher */
    GameplayHearingPublisher::GameplayHearingPublisher(Runtime::RuntimeDispatchSource source,
                                                       const Runtime::RuntimeSceneView &scene) noexcept
        : source_(std::move(source)), scene_(scene) {}

    /** @copydoc GameplayHearingPublisher::Prepare */
    Result<void> GameplayHearingPublisher::Prepare(const Runtime::RuntimeSceneView &scene,
                                                    const Runtime::RuntimeDispatchEvidence &evidence,
                                                    const std::span<const GameplayHearingDelivery> deliveries) {
        return Stage(scene, evidence, std::nullopt, deliveries);
    }

    /** @copydoc GameplayHearingPublisher::PrepareForSceneTick */
    Result<void> GameplayHearingPublisher::PrepareForSceneTick(const Runtime::RuntimeSceneView &scene,
                                                                const Runtime::RuntimeDispatchEvidence &evidence,
                                                                const std::uint64_t sceneTick,
                                                                const std::span<const GameplayHearingDelivery> deliveries) {
        return Stage(scene, evidence, sceneTick, deliveries);
    }

    /** @copydoc GameplayHearingPublisher::Stage */
    Result<void> GameplayHearingPublisher::Stage(const Runtime::RuntimeSceneView &scene,
                                                 const Runtime::RuntimeDispatchEvidence &evidence,
                                                 const std::optional<std::uint64_t> sceneTick,
                                                 const std::span<const GameplayHearingDelivery> deliveries) {
        Runtime::RuntimeDispatchFacts facts;
        if (evidence.Read(source_, Runtime::RuntimePhase::FixedUpdate, facts) != Runtime::RuntimeDispatchStatus::Valid ||
            facts.committedAttempt == facts.fixedAttempt)
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventUnauthorized));
        if (!scene.IsCurrent() || !scene_.SameIncarnation(scene) || prepared_.RefersToSameDispatch(evidence))
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        auto &pending = batches_[1 - published_];
        const auto tick = sceneTick.value_or(facts.fixedTick);
        if (tick == 0 || tick > facts.fixedTick || tick == std::numeric_limits<std::uint64_t>::max() ||
            deliveries.size() > pending.records.size())
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventInvalid));

        const auto nextTick = tick + 1;
        if (nextTick <= batches_[published_].sensingTick)
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        if (auto valid = ValidateHearingBatch(scene, nextTick, deliveries); valid.HasError())
            return valid;
        std::ranges::transform(deliveries, pending.records.begin(), [nextTick](const GameplayHearingDelivery &delivery) {
            auto sound = delivery.sound;
            sound.emittedTick = nextTick;
            return CommittedPerceptionDelivery{{delivery.recipient, delivery.listener, sound, nextTick}, delivery.filter};
        });
        pending.count = deliveries.size();
        pending.sensingTick = nextTick;
        prepared_ = evidence;
        return Result<void>::Success();
    }

    /** @copydoc GameplayHearingPublisher::Commit */
    bool GameplayHearingPublisher::Commit(const Runtime::RuntimeDispatchEvidence &evidence) noexcept {
        Runtime::RuntimeDispatchFacts facts;
        if (evidence.Read(source_, Runtime::RuntimePhase::FixedUpdate, facts) != Runtime::RuntimeDispatchStatus::Valid ||
            facts.committedAttempt != facts.fixedAttempt || !prepared_.RefersToSameDispatch(evidence))
            return false;
        published_ = 1 - published_;
        prepared_ = {};
        return true;
    }

    /** @copydoc GameplayHearingPublisher::Abort */
    void GameplayHearingPublisher::Abort(const Runtime::RuntimeDispatchEvidence &evidence) noexcept {
        Runtime::RuntimeDispatchFacts facts;
        const auto status = evidence.Read(source_, Runtime::RuntimePhase::FixedUpdate, facts);
        const bool abortable = status == Runtime::RuntimeDispatchStatus::Retired ||
                               (status == Runtime::RuntimeDispatchStatus::Valid && facts.committedAttempt != facts.fixedAttempt);
        if (abortable && prepared_.RefersToSameDispatch(evidence))
            prepared_ = {};
    }

    /** @copydoc GameplayHearingPublisher::Read */
    Result<std::span<const CommittedPerceptionDelivery>> GameplayHearingPublisher::Read(const Runtime::RuntimeSceneView &scene,
                                                                                       const std::uint64_t tick) const {
        using Batch = Result<std::span<const CommittedPerceptionDelivery>>;
        const auto status = source_.BindingStatus();
        if (status != Runtime::RuntimeDispatchStatus::Valid && status != Runtime::RuntimeDispatchStatus::Reentrant)
            return Batch::Failure(MakeError(AI::AIErrors::PerceptionEventUnauthorized));
        if (!scene.IsCurrent() || !scene_.SameIncarnation(scene))
            return Batch::Failure(MakeError(AI::AIErrors::PerceptionEventStale));
        const auto &current = batches_[published_];
        if (tick != current.sensingTick)
            return Batch::Success({});
        return Batch::Success(std::span{current.records}.first(current.count));
    }

    /** @copydoc PollPerceptionWithGameplay */
    Result<void> PollPerceptionWithGameplay(AI::AiSceneRuntime &ai, const Runtime::RuntimeSceneView &scene,
                                            const AI::PerceptionSpatialBroadphase &spatial, std::uint64_t tick, Duration fixedStep,
                                            const PerceptionEventSourceFactory &producer) {
        if (!producer)
            return ai.PollPerceptionAtSensePoll(scene, spatial, tick, fixedStep);
        const auto admission = ai.NeedsPerceptionPollAtSensePoll(scene, spatial, tick, fixedStep);
        if (admission.HasError())
            return Result<void>::Failure(admission.ErrorValue());
        if (!admission.Value())
            return Result<void>::Success();
        if (!spatial.CurrentFor(scene))
            return Result<void>::Failure(MakeError(AI::AIErrors::PerceptionSpatialStale));
        const auto captured = producer(scene, ai, spatial, tick);
        if (captured.HasError())
            return Result<void>::Failure(captured.ErrorValue());
        if (const auto &window = captured.Value())
            return ai.PollPerceptionAtSensePoll(scene, spatial, tick, fixedStep, window->Feed());
        return ai.PollPerceptionAtSensePoll(scene, spatial, tick, fixedStep);
    }
}  // namespace Horo::Gameplay
