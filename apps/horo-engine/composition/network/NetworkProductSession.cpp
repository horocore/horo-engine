#include "NetworkProductSession.h"

#include "Horo/Network/NetworkErrors.h"
#include "NetworkModeHostAccess.h"

#include <utility>

namespace Horo::Application::Internal {
    namespace {
        /** @brief Preserve exact typed transport identity without forwarding backend text. */
        bool Matches(const ErrorCodeDescriptor *actual, const ErrorCodeDescriptor &expected) noexcept {
            return actual && actual->domain.Value() == expected.domain.Value() && actual->code.Value() == expected.code.Value();
        }
    }  // namespace

    /** @copydoc NetworkProductSessionClock::NetworkProductSessionClock */
    NetworkProductSessionClock::NetworkProductSessionClock(std::shared_ptr<Clock> source, const Duration tickDuration, const Duration epoch)
        : source_(std::move(source)), tickDuration_(tickDuration), epoch_(epoch) {}

    /** @copydoc NetworkProductSessionClock::Validate */
    Result<void> NetworkProductSessionClock::Validate() const {
        if (std::this_thread::get_id() != owner_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkIoWrongThread));
        if (!source_ || tickDuration_.ToNanoseconds() <= 0 || epoch_.ToNanoseconds() < 0)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleInvalid, "Invalid product session clock."));
        return Result<void>::Success();
    }

    /** @copydoc NetworkProductSessionClock::Sample */
    Result<std::uint64_t> NetworkProductSessionClock::Sample() {
        if (std::this_thread::get_id() != owner_)
            return Result<std::uint64_t>::Failure(MakeError(Network::NetworkErrors::NetworkIoWrongThread));
        if (failure_)
            return Result<std::uint64_t>::Failure(*failure_);
        if (const auto valid = Validate(); valid.HasError())
            return Result<std::uint64_t>::Failure(valid.ErrorValue());
        const Duration sample = source_->MonotonicNow();
        if (sample < epoch_ || (lastSample_ && sample < *lastSample_)) {
            failure_ = MakeError(Network::NetworkErrors::NetworkLifecycleInvalid, "Product session clock moved backwards.");
            pollTick_ = 0;
            return Result<std::uint64_t>::Failure(*failure_);
        }
        lastSample_ = sample;
        return Result<std::uint64_t>::Success(
            static_cast<std::uint64_t>((sample - epoch_).ToNanoseconds() / tickDuration_.ToNanoseconds()) + 1);
    }

    /** @copydoc NetworkProductSessionClock::BeginPoll */
    Result<std::uint64_t> NetworkProductSessionClock::BeginPoll() {
        auto sampled = Sample();
        if (sampled.HasValue())
            pollTick_ = sampled.Value();
        return sampled;
    }

    /** @copydoc NetworkProductSessionClock::PollTick */
    Result<std::uint64_t> NetworkProductSessionClock::PollTick() const {
        if (std::this_thread::get_id() != owner_)
            return Result<std::uint64_t>::Failure(MakeError(Network::NetworkErrors::NetworkIoWrongThread));
        if (failure_)
            return Result<std::uint64_t>::Failure(*failure_);
        if (pollTick_ == 0)
            return Result<std::uint64_t>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleInvalid));
        return Result<std::uint64_t>::Success(pollTick_);
    }

    /** @copydoc ClientSessionOwner::ClientSessionOwner */
    ClientSessionOwner::ClientSessionOwner(std::shared_ptr<NetworkProductSessionClock> clock) : clock_(std::move(clock)) {}

    /** @copydoc ClientSessionOwner::Validate */
    Result<void> ClientSessionOwner::Validate() const {
        if (stopped_ || mode_ || transportRetired_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleOperationStale));
        if (!clock_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleInvalid));
        return clock_->Validate();
    }

    /** @copydoc ClientSessionOwner::AttachTransport */
    Result<void> ClientSessionOwner::AttachTransport(Network::INetworkTransport &transport) {
        if (stopped_ || transportRetired_ || (transport_ && transport_ != &transport))
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleOperationStale));
        transport_ = &transport;
        return Result<void>::Success();
    }

    /** @copydoc ClientSessionOwner::ObserveListener */
    void ClientSessionOwner::ObserveListener(Network::ListenerHandle listener,
                                             const std::shared_ptr<Network::NetworkAdmissionController> &admission) noexcept {
        if (transport_ && !listener_.IsValid() && listener.IsValid()) {
            listener_ = listener;
            server_ = admission;
        }
    }

    /** @copydoc ClientSessionOwner::StopAccepting */
    void ClientSessionOwner::StopAccepting() noexcept {
        stopRequested_.store(true);
        if (const auto server = server_.lock())
            server->StopAccepting();
    }

    /** @copydoc ClientSessionOwner::AcceptingSessions */
    bool ClientSessionOwner::AcceptingSessions() const noexcept {
        return !stopRequested_.load() && mode_ && mode_->ServicesStarted() && !stopped_ && !transportRetired_;
    }

    /** @copydoc ClientSessionOwner::BeginConnectionAttempt */
    Result<void> ClientSessionOwner::BeginConnectionAttempt(const Network::ConnectionHandle connection) {
        if (stopped_ || transportRetired_ || !transport_ || !clock_ || !connection.IsValid() || pendingConnection_.IsValid() ||
            connectionTerminal_ || peer_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleOperationStale));
        if (auto valid = clock_->Validate(); valid.HasError())
            return valid;
        pendingConnection_ = connection;
        return Result<void>::Success();
    }

    /** @copydoc ClientSessionOwner::ConnectionAttemptTerminal */
    const ClientConnectionAttemptTerminal *ClientSessionOwner::ConnectionAttemptTerminal() const noexcept {
        return connectionTerminal_ ? &*connectionTerminal_ : nullptr;
    }

    /** @copydoc ClientSessionOwner::EndConnectionAttempt */
    void ClientSessionOwner::EndConnectionAttempt(const ErrorCodeDescriptor &failure) noexcept {
        if (!pendingConnection_.IsValid())
            return;
        if (!connectionTerminal_)
            connectionTerminal_ = ClientConnectionAttemptTerminal{pendingConnection_, &failure};
        pendingConnection_ = {};
    }

    /** @copydoc ClientSessionOwner::DetachTransport */
    void ClientSessionOwner::DetachTransport(const Network::INetworkTransport &transport) noexcept {
        if (transport_ != &transport)
            return;
        EndConnectionAttempt(Network::NetworkErrors::TransportCapabilityUnavailable);
        TransportEnded();
        transport_ = nullptr;
        transportRetired_ = true;
    }

    /** @copydoc ClientSessionOwner::PollTick */
    Result<std::uint64_t> ClientSessionOwner::PollTick() const {
        if (stopped_ || transportRetired_ || !clock_)
            return Result<std::uint64_t>::Failure(MakeError(Network::NetworkErrors::SessionShuttingDown));
        return clock_->PollTick();
    }

    /** @copydoc ClientSessionOwner::TransportEnded */
    void ClientSessionOwner::TransportEnded(const Network::NetworkFailureKind failure) noexcept {
        if (!peer_)
            return;
        try {
            if (!peer_->Terminal())
                (void)peer_->FailTransport(connection_, generation_, failure, lastTick_);
            if (admitted_)
                (void)Revoke();
        } catch (...) {
            // No provider text or exception crosses the noexcept ingress observer.
            ingressFailed_ = true;
        }
    }

    /** @copydoc ClientSessionOwner::ObserveListenerEvent */
    void ClientSessionOwner::ObserveListenerEvent(Network::NetworkTransportEventKind kind) noexcept {
        using enum Network::NetworkTransportEventKind;
        if (kind == ListenerReady && !listenerFailed_)
            listening_ = true;
        if (kind == Failed || kind == Closed) {
            listening_ = false;
            listenerFailed_ = true;
            StopAccepting();
        }
    }

    /** @copydoc ClientSessionOwner::ObserveConnectionEnd */
    void ClientSessionOwner::ObserveConnectionEnd(const Network::NetworkTransportEvent &event) noexcept {
        if (event.connection == pendingConnection_)
            EndConnectionAttempt(event.failure ? *event.failure : Network::NetworkErrors::TransportConnectionFailed);
        if (peer_ && event.connection == connection_) {
            auto failure = Network::NetworkFailureKind::TransportUnavailable;
            if (Matches(event.failure, Network::NetworkErrors::NameResolutionFailed))
                failure = Network::NetworkFailureKind::NameResolutionFailed;
            else if (Matches(event.failure, Network::NetworkErrors::TransportReliableBackpressure))
                failure = Network::NetworkFailureKind::TransportSaturated;
            TransportEnded(failure);
        }
    }

    /** @copydoc ClientSessionOwner::OnTransportEvent */
    void ClientSessionOwner::OnTransportEvent(const Network::NetworkTransportEvent &event) noexcept {
        if (stopped_ || !transport_)
            return;
        using enum Network::NetworkTransportEventKind;
        if (!event.connection.IsValid() && listener_.IsValid() && event.listener == listener_)
            return ObserveListenerEvent(event.kind);
        if (event.kind == Closed || event.kind == Failed)
            return ObserveConnectionEnd(event);
        if ((event.kind == Accepted || event.kind == Connected) && (!admitted_ || event.connection != connection_)) {
            try {
                (void)transport_->Close(event.connection);
            } catch (...) {
                ingressFailed_ = true;
            }
        }
    }

    /** @copydoc ClientSessionOwner::CanPrepareClient */
    bool ClientSessionOwner::CanPrepareClient(const Network::PeerSessionLifecycle &peer,
                                              Network::NetworkOperationGeneration generation) const noexcept {
        if (!AcceptingSessions() || !clock_ || admitted_ || connectionTerminal_)
            return false;
        if ((peer_ && !peer_->Terminal()) || !generation.IsValid() || (generation_.IsValid() && generation <= generation_))
            return false;
        return peer.State() == Network::PeerSessionState::Negotiating &&
               (!pendingConnection_.IsValid() || pendingConnection_ == peer.Connection());
    }

    /** @copydoc ClientSessionOwner::OnSessionPrepared */
    Result<void> ClientSessionOwner::OnSessionPrepared(const Network::AdmissionEndpoint endpoint,
                                                       const std::shared_ptr<Network::PeerSessionLifecycle> &lifecycle,
                                                       const Network::NetworkOperationGeneration generation, const std::uint64_t nowTick) {
        if (endpoint == Network::AdmissionEndpoint::Server) {
            // Preparation observes an inert negotiating candidate; binding requires Active.
            if (!AcceptingSessions())
                return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkModeUnavailable));
            return Result<void>::Success();
        }
        if (endpoint != Network::AdmissionEndpoint::Client || !lifecycle || !CanPrepareClient(*lifecycle, generation))
            return Result<void>::Failure(MakeError(Network::NetworkErrors::AdmissionBindingInvalid));
        const auto tick = clock_->PollTick();
        if (tick.HasError())
            return Result<void>::Failure(tick.ErrorValue());
        if (tick.Value() != nowTick)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::AdmissionBindingInvalid));
        lastTick_ = nowTick;
        pendingConnection_ = {};
        peer_ = lifecycle;
        connection_ = lifecycle->Connection();
        generation_ = generation;
        return Result<void>::Success();
    }

    /** @copydoc ClientSessionOwner::OnSessionActivated */
    Result<void> ClientSessionOwner::OnSessionActivated(const Network::AdmissionEndpoint endpoint,
                                                        const std::shared_ptr<Network::PeerSessionLifecycle> &lifecycle,
                                                        const Network::NetworkOperationGeneration generation, const std::uint64_t nowTick) {
        if (endpoint == Network::AdmissionEndpoint::Server) {
            if (!AcceptingSessions())
                return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkModeUnavailable));
            if (auto binding = binding_.lock())
                return binding->BindPeer(endpoint, lifecycle, generation, nowTick);
            return Result<void>::Success();
        }
        if (endpoint != Network::AdmissionEndpoint::Client || !lifecycle)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::AdmissionBindingInvalid));
        return Admit(Network::NetworkModeWorldKind::Client, lifecycle, lifecycle->Connection(), generation, nowTick);
    }

    /** @copydoc ClientSessionOwner::Bind */
    void ClientSessionOwner::Bind(Network::NetworkModeComposition &mode) noexcept {
        mode_ = &mode;
        binding_ = Network::NetworkModeHostAccess::Binding(mode);
    }

    /** @copydoc ClientSessionOwner::Admit */
    Result<void> ClientSessionOwner::Admit(const Network::NetworkModeWorldKind world, std::shared_ptr<Network::PeerSessionLifecycle> peer,
                                           const Network::ConnectionHandle connection, const Network::NetworkOperationGeneration generation,
                                           const std::optional<std::uint64_t> publishedTick) {
        if (stopped_ || transportRetired_ || !mode_ || !mode_->ServicesStarted())
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkModeUnavailable));
        if (pendingConnection_.IsValid() || connectionTerminal_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::AdmissionBindingInvalid));
        if (!peer || !clock_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleInvalid));
        // Native terminal events carry a connection generation, not a session generation.
        // A replacement session must therefore use a distinct transport handle.
        if (peer_ && ((generation == generation_ && (peer != peer_ || connection != connection_)) ||
                      (generation != generation_ && connection == connection_)))
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkLifecycleOperationStale));
        auto now = publishedTick.has_value() ? clock_->PollTick() : Sample(false);
        if (publishedTick.has_value() && now.HasValue() && now.Value() != *publishedTick)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::AdmissionBindingInvalid));
        if (now.HasError())
            return Result<void>::Failure(now.ErrorValue());
        if (auto admitted = mode_->AdmitClientSession(world, peer, connection, generation, now.Value()); admitted.HasError())
            return admitted;
        if (peer_ && peer_ != peer && !peer_->Terminal())
            (void)peer_->Cancel(connection_, generation_, now.Value());
        peer_ = std::move(peer);
        connection_ = connection;
        generation_ = generation;
        admitted_ = true;
        return Result<void>::Success();
    }

    /** @copydoc ClientSessionOwner::SampleClientLatency */
    void ClientSessionOwner::SampleClientLatency() const noexcept {
        if (!clock_ || std::this_thread::get_id() != clock_->owner_ || !transport_ || !admitted_ ||
            peer_->State() != Network::PeerSessionState::Active)
            return;
        try {
            // The product metric decorator records only measured RTTs, including a real zero.
            (void)transport_->ConnectionStats(connection_);
        } catch (...) {
            // An optional provider diagnostic must never fail a gameplay poll.
        }
    }

    /** @copydoc ClientSessionOwner::BeginPoll */
    Result<void> ClientSessionOwner::BeginPoll() {
        if (transportRetired_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::SessionShuttingDown));
        if (!clock_)
            return Result<void>::Success();
        auto now = Sample(true);
        if (now.HasError())
            return Result<void>::Failure(now.ErrorValue());
        if (admitted_)
            (void)peer_->Expire(now.Value());
        if (auto binding = binding_.lock()) {
            if (auto reconciled = binding->Reconcile(now.Value()); reconciled.HasError())
                return reconciled;
        }
        return Reconcile();
    }

    /** @copydoc ClientSessionOwner::Reconcile */
    Result<void> ClientSessionOwner::Reconcile() {
        if (clock_ && std::this_thread::get_id() != clock_->owner_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkIoWrongThread));
        if (connectionTerminal_)
            return Result<void>::Failure(MakeError(*connectionTerminal_->failure));
        if (clock_ && clock_->failure_)
            return Result<void>::Failure(*clock_->failure_);
        if (ingressFailed_) {
            if (admitted_)
                (void)Revoke();
            return Result<void>::Failure(MakeError(Network::NetworkErrors::TransportNativeUnavailable));
        }
        if (auto binding = binding_.lock()) {
            if (auto reconciled = binding->Reconcile(lastTick_); reconciled.HasError())
                return reconciled;
        }
        if (admitted_ && peer_->State() != Network::PeerSessionState::Active)
            return Revoke();
        return Result<void>::Success();
    }

    /** @copydoc ClientSessionOwner::Disconnect */
    Result<void> ClientSessionOwner::Disconnect(const Network::NetworkModeWorldKind world,
                                                const Network::NetworkOperationGeneration generation) {
        if (!admitted_ || generation != generation_)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkModeStale));
        if (world != Network::NetworkModeWorldKind::Client)
            return Result<void>::Failure(MakeError(Network::NetworkErrors::NetworkModeInvalid));
        auto now = Sample(false);
        if (now.HasError())
            return Result<void>::Failure(now.ErrorValue());
        auto revoked = Revoke();
        if (!peer_->Terminal())
            (void)peer_->Cancel(connection_, generation_, now.Value());
        return revoked;
    }

    /** @copydoc ClientSessionOwner::Terminal */
    const Network::PeerSessionTerminalSnapshot *ClientSessionOwner::Terminal() const noexcept {
        return peer_ ? peer_->Terminal() : nullptr;
    }

    /** @copydoc ClientSessionOwner::Shutdown */
    void ClientSessionOwner::Shutdown() noexcept {
        if (stopped_)
            return;
        StopAccepting();
        EndConnectionAttempt(Network::NetworkErrors::SessionShuttingDown);
        if (admitted_)
            (void)Revoke();
        // Observers borrowed by the canonical lifecycle still exist before service teardown.
        if (peer_)
            (void)peer_->Shutdown(lastTick_);
        stopped_ = true;
        mode_ = nullptr;
    }

    /** @copydoc ClientSessionOwner::Revoke */
    Result<void> ClientSessionOwner::Revoke() {
        admitted_ = false;
        return mode_->DisconnectClient(Network::NetworkModeWorldKind::Client, generation_);
    }

    /** @copydoc ClientSessionOwner::Sample */
    Result<std::uint64_t> ClientSessionOwner::Sample(const bool poll) {
        auto now = poll ? clock_->BeginPoll() : clock_->Sample();
        if (now.HasValue()) {
            lastTick_ = now.Value();
        } else if (peer_ && std::this_thread::get_id() == clock_->owner_) {
            if (admitted_)
                (void)Revoke();
            if (!peer_->Terminal())
                (void)peer_->Cancel(connection_, generation_, lastTick_);
        }
        return now;
    }

}  // namespace Horo::Application::Internal
