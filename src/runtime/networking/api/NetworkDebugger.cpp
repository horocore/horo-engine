#include "Horo/Network/NetworkDebugger.h"

#include "Horo/Network/NetworkInputLimits.h"

#include <algorithm>
#include <limits>
#include <tuple>

namespace Horo::Network {
    namespace {
        /** @brief Saturates overflow accounting rather than wrapping it back to zero. */
        void Increment(std::uint64_t &count) noexcept {
            if (count != std::numeric_limits<std::uint64_t>::max())
                ++count;
        }

        /** @brief Sequence one names the first granted tick. A reported gap must belong to this stream. */
        bool ValidInterval(const NetworkPredictionDivergence &record) noexcept {
            const auto tick = record.comparison.tick;
            if (!record.firstSequence || record.firstSequence > record.lastSequence || record.lastSequence > tick)
                return false;
            // The interval is inclusive. Subtract ordered endpoints so a terminal sequence cannot wrap.
            if (record.lastSequence - record.firstSequence >= MaximumNetworkInputWindow)
                return false;
            return !record.latestMissingTick || (record.latestMissingTick > tick - record.lastSequence && record.latestMissingTick <= tick);
        }

        /** @brief One autonomous owner holds a stream for an exact object and role publication. */
        auto InputStreamIdentity(const NetworkPredictionDivergence &record) noexcept {
            return std::tie(record.session, record.object, record.ownership, record.schema, record.schemaVersion, record.inputStream);
        }

        /** @brief Intermediate receipts may have no mismatches. Their decisions still advance the same cumulative prefix. */
        bool CompatibleReceipts(const NetworkPredictionDivergence &earlier, const NetworkPredictionDivergence &later) noexcept {
            return earlier.comparison.tick - earlier.lastSequence == later.comparison.tick - later.lastSequence &&
                   earlier.lastSequence < later.firstSequence &&
                   (earlier.latestMissingTick == later.latestMissingTick || later.latestMissingTick > earlier.comparison.tick);
        }

        /** @brief A diagnostic mismatch requires a known field, category and two distinct measured digests. */
        bool MeasuredMismatch(const NetworkPredictionComparison &state) noexcept {
            return state.field.IsValid() && state.category != NetworkPredictionCategory::Unavailable &&
                   state.category < NetworkPredictionCategory::Count && state.predicted != Sha256Digest{} &&
                   state.authoritative != Sha256Digest{} && state.predicted != state.authoritative;
        }

        /** @brief An unlabelled observation cannot establish or override a stream's recipient. */
        bool CompatibleRecipient(const NetworkPredictionDivergence &retained, const NetworkPredictionDivergence &candidate) noexcept {
            return !retained.recipient.IsValid() || !candidate.recipient.IsValid() || retained.recipient == candidate.recipient;
        }

        /** @brief Check in simulation order even when comparisons are reported late. */
        bool CompatibleObservation(const NetworkPredictionDivergence &retained, const NetworkPredictionDivergence &candidate) noexcept {
            if (InputStreamIdentity(retained) != InputStreamIdentity(candidate))
                return true;
            if (!CompatibleRecipient(retained, candidate))
                return false;
            if (retained.comparison.tick < candidate.comparison.tick)
                return CompatibleReceipts(retained, candidate);
            if (candidate.comparison.tick < retained.comparison.tick)
                return CompatibleReceipts(candidate, retained);
            const bool distinct =
                retained.comparison.field != candidate.comparison.field || retained.comparison.category != candidate.comparison.category;
            return distinct && retained.firstSequence == candidate.firstSequence && retained.lastSequence == candidate.lastSequence &&
                   retained.latestMissingTick == candidate.latestMissingTick;
        }

        /** @brief The first mismatch pins ownership without extending the rolling duplicate window. */
        bool CompatibleHistory(const NetworkDebuggerSnapshot &snapshot, const NetworkPredictionDivergence &record) noexcept {
            const auto &first = snapshot.firstDivergence;
            if (first && InputStreamIdentity(*first) == InputStreamIdentity(record) && !CompatibleRecipient(*first, record))
                return false;
            const auto &history = snapshot.divergence;
            for (std::size_t i = 0; i < history.size; ++i)
                if (!CompatibleObservation(history.records[i], record))
                    return false;
            return true;
        }

        /** @brief Retains a finite prefix; excess incoming records never grow storage. */
        template <typename T, std::size_t N> void Retain(NetworkDiagnosticHistory<T, N> &history, const T &record) noexcept {
            if (history.size == N)
                Increment(history.dropped);
            else
                history.records[history.size++] = record;
        }

        /** @brief Keeps recent current evidence with bounded work and explicit eviction accounting. */
        template <typename T, std::size_t N> void Recent(NetworkDiagnosticHistory<T, N> &history, const T &record) noexcept {
            if (history.size == N) {
                std::move(history.records.begin() + 1, history.records.end(), history.records.begin());
                history.records.back() = record;
                Increment(history.dropped);
            } else
                Retain(history, record);
        }

        /** @brief Derive a window only when both endpoint snapshots are strictly ordered and unsaturated. */
        NetworkTrafficWindow Traffic(const NetworkDebuggerSnapshot &previous, const NetworkMetricSnapshot &next,
                                     std::uint64_t now) noexcept {
            const auto &prior = previous.metrics;
            if (!previous.metricNanoseconds || now <= previous.metricNanoseconds || !prior.enabled || !next.enabled || prior.saturated ||
                next.saturated || next.closed)
                return {};
            constexpr auto sent = static_cast<std::size_t>(NetworkMetricDirection::Sent);
            constexpr auto received = static_cast<std::size_t>(NetworkMetricDirection::Received);
            constexpr auto wire = static_cast<std::size_t>(NetworkMetricCategory::Transport);
            if (next.bytes[sent][wire] < prior.bytes[sent][wire] || next.bytes[received][wire] < prior.bytes[received][wire])
                return {};
            return {now - previous.metricNanoseconds, next.bytes[sent][wire] - prior.bytes[sent][wire],
                    next.bytes[received][wire] - prior.bytes[received][wire]};
        }

        /** @brief Sum consecutive, non-overlapping deltas. Each sum is bounded by the latest cumulative counter. */
        template <std::size_t N>
        void UpdateTraffic(NetworkDebuggerSnapshot &snapshot, NetworkDiagnosticHistory<NetworkTrafficWindow, N> &intervals) noexcept {
            if (snapshot.traffic.elapsedNanoseconds)
                Recent(intervals, snapshot.traffic);
            else
                intervals = {};
            snapshot.recentIntervals = intervals.size;
            snapshot.recentTraffic = {};
            for (std::size_t i = 0; i < intervals.size; ++i) {
                const auto &interval = intervals.records[i];
                snapshot.recentTraffic.elapsedNanoseconds += interval.elapsedNanoseconds;
                snapshot.recentTraffic.sentBytes += interval.sentBytes;
                snapshot.recentTraffic.receivedBytes += interval.receivedBytes;
            }
        }

        /** @brief Keep requested pagination only for the same recipient and a valid offset. */
        bool RetainOffset(const NetworkDebuggerSnapshot &current, const NetworkDebuggerSnapshot &previous, std::size_t offset) noexcept {
            return current.objects.session == previous.objects.session && current.objects.recipient == previous.objects.recipient &&
                   offset < current.objects.total;
        }

        /** @brief Reject foreign, regressing and reopened transport publications before processing any command. */
        bool AcceptsMetrics(const NetworkDebuggerSnapshot &snapshot, const NetworkMetricSnapshot &metrics) noexcept {
            const auto &prior = snapshot.metrics;
            return metrics.ownerGeneration == snapshot.source.session && metrics.schemaVersion == prior.schemaVersion && metrics.revision &&
                   metrics.revision >= prior.revision && (!prior.closed || metrics.closed);
        }

        /** @brief Apply one queued action under the publication lock, leaving transport counters intact. */
        void ApplyCaptureAction(NetworkDebuggerSnapshot &snapshot, NetworkCaptureAction action) noexcept {
            using enum NetworkCaptureAction;
            switch (action) {
                case Pause:
                    snapshot.capturePaused = true;
                    break;
                case Resume:
                    snapshot.capturePaused = false;
                    break;
                case Clear:
                    snapshot.lastClearRevision = snapshot.revision + 1;
                    snapshot.connections = {};
                    snapshot.replication = {};
                    snapshot.rpc = {};
                    snapshot.rpcEvents = {};
                    snapshot.objects = {};
                    snapshot.prediction = {};
                    snapshot.divergence = {};
                    snapshot.firstDivergence.reset();
                    snapshot.scheduling = {};
                    snapshot.interest = {};
                    snapshot.capture = {};
                    break;
            }
        }

        /** @brief Only a session lifecycle can confirm admission. Byte counts belong to received packets. */
        bool ValidConnection(const NetworkConnectionRecord &record) noexcept {
            using enum NetworkTransportEventKind;
            if (!record.connection.IsValid() || record.event == ListenerReady || record.event > Failed)
                return false;
            if (record.event != PacketReceived && record.bytes)
                return false;
            if (record.gameplayAdmitted && (!record.peerSessionGeneration || record.event != Connected))
                return false;
            return record.protocol.IsValid() == record.version.IsValid() && (!record.protocol.IsValid() || record.peerSessionGeneration);
        }
    }  // namespace

    /** @copydoc NetworkDiagnosticSource::Valid */
    bool NetworkDiagnosticSource::Valid() const noexcept {
        return process && session && scene && sceneGeneration;
    }

    NetworkDebugger::NetworkDebugger() : owner_(std::this_thread::get_id()) {}

    /** @copydoc NetworkDebugger::Begin */
    bool NetworkDebugger::Begin(const NetworkDiagnosticSource &source, const bool enabled, const NetworkDiagnosticProvider provider) {
        if (std::this_thread::get_id() != owner_ || !source.Valid() || provider > NetworkDiagnosticProvider::Other ||
            (current_.source.Valid() && std::tie(source.process, source.session, source.sceneGeneration) <=
                                            std::tie(current_.source.process, current_.source.session, current_.source.sceneGeneration)) ||
            current_.revision == std::numeric_limits<std::uint64_t>::max())
            return false;
        const auto revision = current_.revision;
        current_ = {};
        current_.source = source;
        current_.provider = enabled ? provider : NetworkDiagnosticProvider::Unavailable;
        current_.revision = revision + 1;
        current_.attached = true;
        current_.enabled = enabled;
        sequence_ = 0;
        trafficIntervals_ = {};
        std::scoped_lock lock{mutex_};
        commandCount_ = 0;
        objectOffset_ = 0;
        published_ = current_;
        return true;
    }

    /** @copydoc NetworkDebugger::Source */
    NetworkDiagnosticSource NetworkDebugger::Source() const noexcept {
        return std::this_thread::get_id() == owner_ ? current_.source : NetworkDiagnosticSource{};
    }

    /** @copydoc NetworkDebugger::Admits */
    bool NetworkDebugger::Admits(const NetworkDiagnosticSource &source) const noexcept {
        return std::this_thread::get_id() == owner_ && current_.attached && current_.enabled && source == current_.source;
    }

    /** @brief Captures fixed metadata under the elected capture pause policy. */
    void NetworkDebugger::Capture(const NetworkCaptureKind kind, const ConnectionHandle connection, const std::uint64_t amount) noexcept {
        if (current_.capturePaused)
            return;
        Increment(sequence_);
        Retain(current_.capture, NetworkCaptureRecord{sequence_, kind, connection, amount});
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkConnectionRecord &record) noexcept {
        if (!Admits(source) || !ValidConnection(record))
            return false;
        Recent(current_.connections, record);
        Capture(NetworkCaptureKind::Connection, record.connection, record.bytes);
        return true;
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkReplicationRecord &record) noexcept {
        if (!Admits(source))
            return false;
        Recent(current_.replication, record);
        Capture(NetworkCaptureKind::Replication, {}, record.published);
        return true;
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkRpcRecord &record) noexcept {
        if (!Admits(source))
            return false;
        Recent(current_.rpc, record);
        Capture(NetworkCaptureKind::Rpc, {}, record.accepted);
        return true;
    }

    namespace {
        /** @brief Only receipt failures before decoding may omit invocation identity. */
        bool ValidRpcReceipt(const NetworkRpcEvent &event) noexcept {
            using enum NetworkRpcOutcome;
            if (event.outcome == Executed || event.outcome == HandlerFailed)
                return false;
            if (event.id.IsValid())
                return true;
            return event.outcome != Queued && event.outcome != Duplicate && event.outcome != Target;
        }

        /** @brief Keep local transport results separate from receipt and gameplay decisions. */
        bool ValidRpcPhase(const NetworkRpcEvent &event) noexcept {
            using enum NetworkRpcOutcome;
            const auto result = event.outcome;
            const bool submission = result == Submitted || result == TransportFailed;
            if (event.phase == NetworkRpcPhase::Send)
                return event.target != RpcTarget::Count && (submission || result == Capacity);
            if (submission)
                return false;
            if (event.phase == NetworkRpcPhase::Receive)
                return ValidRpcReceipt(event);
            if (!event.id.IsValid())
                return false;
            if (event.phase == NetworkRpcPhase::Retired)
                return result == Cancelled;
            return event.phase == NetworkRpcPhase::Execute && result != Queued && result != Duplicate;
        }

        /** @brief An unvalidated destination must not name a peer. Authority routes have no recipient field. */
        bool ValidRpcDestination(const NetworkRpcEvent &event) noexcept {
            if (event.target == RpcTarget::Count)
                return !event.recipient.IsValid();
            if (!event.id.IsValid() || event.target > RpcTarget::Count)
                return false;
            if (event.direction == RpcDirection::ClientToAuthority)
                return event.target == RpcTarget::Authority && !event.recipient.IsValid();
            return event.target != RpcTarget::Authority && event.recipient.IsValid();
        }
    }  // namespace

    /** @copydoc NetworkRpcEvent::IsValid */
    bool NetworkRpcEvent::IsValid() const noexcept {
        if (!connection.IsValid() || !peerSessionGeneration || !tick || !sender.IsValid())
            return false;
        if (direction >= RpcDirection::Count || delivery >= DeliveryPolicy::Count || outcome >= NetworkRpcOutcome::Count)
            return false;
        if (id.IsValid() != object.IsValid() || id.IsValid() != (invocation != 0))
            return false;
        return ValidRpcPhase(*this) && ValidRpcDestination(*this);
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkRpcEvent &event) noexcept {
        if (!Admits(source) || !event.IsValid())
            return false;
        Recent(current_.rpcEvents, event);
        return true;
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkPredictionRecord &record) noexcept {
        const bool attributed = record.connection.IsValid();
        if (!Admits(source) || attributed != (record.peerSessionGeneration != 0) || attributed != (record.clockEpoch != 0))
            return false;
        Recent(current_.prediction, record);
        Capture(NetworkCaptureKind::Prediction, {}, record.localTick);
        return true;
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkPredictionDivergence &record) noexcept {
        if (!Admits(source) || !record.session.IsValid() || !record.object.IsValid() || !record.ownership.IsValid() ||
            !record.schema.IsValid() || !record.schemaVersion.IsValid() || !record.inputStream)
            return false;
        const auto &state = record.comparison;
        if (!MeasuredMismatch(state))
            return false;
        if (!ValidInterval(record) || !CompatibleHistory(current_, record))
            return false;
        if (!current_.firstDivergence)
            current_.firstDivergence = record;
        Recent(current_.divergence, record);
        Capture(NetworkCaptureKind::Prediction, {}, state.tick);
        return true;
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkInterestRecord &record) noexcept {
        if (!Admits(source) || record.outcome >= NetworkInterestOutcome::Count)
            return false;
        if (record.outcome != NetworkInterestOutcome::Aggregate &&
            (!record.session.IsValid() || !record.recipient.IsValid() || !record.object.IsValid()))
            return false;
        Recent(current_.interest, record);
        Capture(NetworkCaptureKind::Interest, {}, record.relevant);
        return true;
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkScheduleRecord &record) noexcept {
        if (!Admits(source) || !record.session.IsValid() || !record.recipient.IsValid() || !record.object.IsValid() || !record.bytes ||
            record.reason == NetworkBudgetOutcome::Unavailable || record.reason >= NetworkBudgetOutcome::Count)
            return false;
        Recent(current_.scheduling, record);
        return true;
    }

    /** @copydoc NetworkDebugger::Observe */
    bool NetworkDebugger::Observe(const NetworkDiagnosticSource &source, const NetworkObjectPage &page) noexcept {
        if (!Admits(source) || !page.session.IsValid() || !page.recipient.IsValid() || !page.mappingRevision || page.first > page.total ||
            page.first % page.records.size() != 0 || page.size != std::min(page.records.size(), page.total - page.first))
            return false;
        for (std::size_t i = 0; i < page.size; ++i) {
            const auto &r = page.records[i];
            if (!r.object.IsValid() || !r.schema.IsValid() || !r.version.IsValid() || !r.entityGeneration ||
                r.cadence >= NetworkObjectCadence::Count || r.role > ReplicationExecutionRole::Count ||
                (!r.descriptorKnown && r.fieldCount) ||
                (i && (r.object.Epoch() != page.records[0].object.Epoch() || r.object.Slot() <= page.records[i - 1].object.Slot())))
                return false;
            for (std::size_t j = 0; j < std::min(r.fieldCount, r.fields.size()); ++j)
                if (!r.fields[j].IsValid() || (j && r.fields[j] <= r.fields[j - 1]))
                    return false;
        }
        current_.objects = page;
        return true;
    }

    /** @copydoc NetworkDebugger::RequestObjects */
    bool NetworkDebugger::RequestObjects(const NetworkDiagnosticSource &source, std::uint64_t revision, bool next) {
        std::scoped_lock lock{mutex_};
        const auto &page = published_.objects;
        if (!published_.attached || !published_.enabled || published_.source != source || published_.revision != revision || !page.size)
            return false;
        if (next ? page.size >= page.total - page.first : page.first == 0)
            return false;
        objectOffset_ = next ? page.first + page.size : page.first - page.records.size();
        return true;
    }

    /** @copydoc NetworkDebugger::ObjectOffset */
    std::size_t NetworkDebugger::ObjectOffset(NetworkSessionGeneration session, NetworkPeerId recipient) const {
        std::scoped_lock lock{mutex_};
        const auto &page = published_.objects;
        return page.session == session && page.recipient == recipient ? objectOffset_ : 0;
    }

    /** @copydoc NetworkDebugger::Publish */
    bool NetworkDebugger::Publish(const NetworkDiagnosticSource &source, const std::uint64_t now,
                                  const NetworkMetricSnapshot *metrics) noexcept {
        if (std::this_thread::get_id() != owner_ || !current_.attached || source != current_.source || now == 0 ||
            now < current_.publishedNanoseconds || current_.revision == std::numeric_limits<std::uint64_t>::max() ||
            (metrics && !AcceptsMetrics(current_, *metrics)))
            return false;
        std::scoped_lock lock{mutex_};
        for (std::size_t i = 0; i < commandCount_; ++i)
            if (commands_[i].source == source)
                ApplyCaptureAction(current_, commands_[i].action);
        commandCount_ = 0;
        if (metrics && current_.enabled && metrics->revision > current_.metrics.revision) {
            current_.traffic = Traffic(current_, *metrics, now);
            UpdateTraffic(current_, trafficIntervals_);
            current_.metrics = *metrics;
            current_.metricNanoseconds = now;
        }
        current_.publishedNanoseconds = now;
        ++current_.revision;
        if (!RetainOffset(current_, published_, objectOffset_))
            objectOffset_ = current_.objects.first;
        published_ = current_;
        current_.objects = {};
        return true;
    }

    /** @copydoc NetworkDebugger::Snapshot */
    NetworkDebuggerSnapshot NetworkDebugger::Snapshot() const {
        std::scoped_lock lock{mutex_};
        return published_;
    }

    /** @copydoc NetworkDebugger::Request */
    bool NetworkDebugger::Request(const NetworkDiagnosticSource &source, const std::uint64_t revision, const NetworkCaptureAction action) {
        std::scoped_lock lock{mutex_};
        if (!published_.attached || !published_.enabled || source != published_.source || revision != published_.revision ||
            action > NetworkCaptureAction::Clear || commandCount_ == commands_.size())
            return false;
        commands_[commandCount_++] = {source, action};
        return true;
    }

    /** @copydoc NetworkDebugger::Detach */
    void NetworkDebugger::Detach() noexcept {
        if (std::this_thread::get_id() != owner_)
            return;
        current_.attached = false;
        if (current_.revision != std::numeric_limits<std::uint64_t>::max())
            ++current_.revision;
        std::scoped_lock lock{mutex_};
        commandCount_ = 0;
        objectOffset_ = 0;
        published_ = current_;
    }
}  // namespace Horo::Network
