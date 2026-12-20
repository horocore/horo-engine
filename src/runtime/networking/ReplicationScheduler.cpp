#include "Horo/Network/ReplicationScheduler.h"

#include "Horo/Network/ReplicationWorldBudget.h"

#include <algorithm>
#include <tuple>
#include <utility>

namespace Horo::Network {
    namespace {
        /** @brief Reject foreign occurrences and ambiguous multiple records before sorting. */
        bool Valid(const InterestQuery &cut, const std::span<const ReplicationCandidate> records) noexcept {
            std::uint64_t previousSlot{};
            for (const auto &item : records) {
                if (!item.object.IsValid() || item.object.Epoch() != cut.authority || item.object.Slot() <= previousSlot ||
                    item.traffic > ReplicationTraffic::Cosmetic || item.eligibleSince > cut.tick || !item.bytes || !item.workMicros)
                    return false;
                previousSlot = item.object.Slot();
            }
            return true;
        }

        /** @brief Expose only bounded scheduling evidence for one admitted object. */
        NetworkScheduleRecord ScheduleRecord(const ReplicationDecision &decision, const ReplicationCandidate &item) noexcept {
            const auto &cut = decision.cut;
            return {cut.session,  cut.recipient, item.object,    cut.tick,       item.bytes,
                    decision.age, item.priority, item.relevance, decision.reason};
        }

        /** @brief Required classes precede ordinary state. Age breaks persistent competition within each class. */
        auto Rank(const ReplicationCandidate &item, const bool deadline) noexcept {
            const auto group = deadline && item.traffic == ReplicationTraffic::Cosmetic ? ReplicationTraffic::State : item.traffic;
            return std::tuple{group, item.eligibleSince, -item.priority, -item.relevance, item.bytes, item.workMicros, item.object};
        }

        /** @brief Preserve exact eligibility for handoff while limiting reported age to the service deadline. */
        void PrepareDispatch(InterestQuery cut, std::span<const ReplicationCandidate> records, std::span<ReplicationDecision> output,
                             std::uint32_t deadline, bool weighted) {
            for (std::size_t i = 0; i < records.size(); ++i) {
                const auto &item = records[i];
                const auto age = std::min<std::uint64_t>(deadline, cut.tick - item.eligibleSince);
                output[i] = {.object = item.object,
                             .sourceIndex = i,
                             .age = static_cast<std::uint32_t>(age),
                             .cut = cut,
                             .traffic = item.traffic,
                             .eligibleSince = item.eligibleSince};
            }
            std::ranges::sort(output, {}, [&](const ReplicationDecision &decision) {
                return Rank(records[decision.sourceIndex], !weighted && decision.age == deadline);
            });
        }

        /** @brief Merge two sorted class queues after strict lifecycle priority, using caller storage only. */
        struct DispatchQueues {
            std::span<ReplicationDecision> required;
            std::span<ReplicationDecision> state;
            std::span<ReplicationDecision> cosmetic;

            /** @brief Split at class boundaries once. Without an explicit policy consume the legacy rank order verbatim. */
            DispatchQueues(std::span<ReplicationDecision> output, std::span<const ReplicationCandidate> records, bool weighted)
                : required(output) {
                if (!weighted)
                    return;
                const auto traffic = [&](const ReplicationDecision &decision) {
                    return records[decision.sourceIndex].traffic;
                };
                const auto first = std::ranges::lower_bound(output, ReplicationTraffic::State, {}, traffic);
                const auto second = std::ranges::lower_bound(output, ReplicationTraffic::Cosmetic, {}, traffic);
                required = {output.begin(), first};
                state = {first, second};
                cosmetic = {second, output.end()};
            }

            /** @brief The oldest overdue record takes precedence over the byte balance. */
            ReplicationDecision &Next(std::span<const ReplicationCandidate> records, std::uint32_t deadline, std::int64_t deficit) {
                if (!required.empty())
                    return Pop(required);
                if (state.empty())
                    return Pop(cosmetic);
                if (cosmetic.empty())
                    return Pop(state);
                if (state.front().age == deadline || cosmetic.front().age == deadline) {
                    const auto a = records[state.front().sourceIndex].eligibleSince;
                    const auto b = records[cosmetic.front().sourceIndex].eligibleSince;
                    if (a != b)
                        return Pop(a < b ? state : cosmetic);
                }
                return Pop(deficit > 0 ? cosmetic : state);
            }

            /** @brief Advance one nonempty queue without invalidating the borrowed decision. */
            static ReplicationDecision &Pop(std::span<ReplicationDecision> &queue) {
                auto &front = queue.front();
                queue = queue.subspan(1);
                return front;
            }
        };

        /** @brief Only selected replaceable bytes affect debt. The two class deficits are equal and opposite. */
        std::int64_t Charge(std::int64_t deficit, const ReplicationCandidate &item, const ReplicationClassWeights weights,
                            std::uint64_t allowance) noexcept {
            // Selected bytes <= allowance <= 10^9, and weights are 16-bit. Even two full charges fit in int64_t.
            const auto bytes = static_cast<std::int64_t>(item.bytes);
            const auto cap = static_cast<std::int64_t>(allowance);
            if (item.traffic == ReplicationTraffic::State)
                return std::min(deficit + bytes * weights.cosmetic, cap * weights.cosmetic);
            if (item.traffic == ReplicationTraffic::Cosmetic)
                return std::max(deficit - bytes * weights.state, -cap * weights.state);
            return deficit;
        }

        /** @brief Restore the merged dispatch order in place. Each swap places at least one decision in its final slot. */
        void RestoreOrder(std::span<ReplicationDecision> output) noexcept {
            for (std::size_t i = 0; i < output.size(); ++i)
                while (output[i].dispatchOrder != i)
                    std::swap(output[i], output[output[i].dispatchOrder]);
        }

        /** @brief A required record cannot be coalesced away. Escalate from repair to closure only after a continuous miss. */
        ReplicationRecovery Recovery(const ReplicationCandidate &item, const ReplicationSelection status, const std::uint64_t age,
                                     const NetworkProjectProfileV1 &profile) noexcept {
            if (status == ReplicationSelection::Selected)
                return ReplicationRecovery::None;
            const auto deadline = profile.maxEligibleStarvationTicks.value;
            if (item.traffic <= ReplicationTraffic::Spawn && age >= deadline && age - deadline >= profile.saturationGraceTicks.value)
                return ReplicationRecovery::Disconnect;
            if (status == ReplicationSelection::Oversized || age >= deadline)
                return ReplicationRecovery::Resync;
            return item.traffic <= ReplicationTraffic::Spawn ? ReplicationRecovery::None : ReplicationRecovery::Coalesce;
        }

        /** @brief Compare by subtraction so invalid or extreme costs can never wrap a ledger. */
        NetworkBudgetOutcome Limit(const ReplicationCandidate &item, const ReplicationAllowance &limits,
                                   const ReplicationSchedule &used) noexcept {
            using enum NetworkBudgetOutcome;
            if (used.selected >= limits.messages)
                return Messages;
            if (item.bytes > limits.bytes - used.bytes)
                return Bytes;
            if (item.fields > limits.fields - used.fields)
                return Fields;
            if (item.workMicros > limits.workMicros - used.workMicros)
                return Work;
            return Selected;
        }

        /** @brief One effective policy for preflight and per-tick token accounting. */
        ReplicationAllowance ClampAllowance(const NetworkProjectProfileV1 &profile, ReplicationAllowance allowance) noexcept {
            allowance.messages = std::min(
                {allowance.messages, profile.maxMessagesPerConnectionPerTick.value, profile.maxRelevantObjectsPerConnection.value});
            allowance.bytes = std::min(allowance.bytes, profile.burstBytesPerConnection.value);
            allowance.fields = std::min(allowance.fields, profile.maxSerializedFieldsPerConnectionPerTick.value);
            allowance.workMicros = std::min(allowance.workMicros, profile.maxGlobalSchedulingWorkPerTick.value);
            return allowance;
        }

        /** @brief Determine a single decision for both the ledger and the optional diagnostic projection. */
        NetworkBudgetOutcome Decide(const ReplicationCandidate &item, const ReplicationAllowance &limits, const ReplicationSchedule &used,
                                    std::uint64_t reservedBytes, std::uint64_t workMicros) noexcept {
            using enum NetworkBudgetOutcome;
            if (Limit(item, limits, {}) != Selected)
                return Oversized;
            const auto tokens = used.tokensRemaining;
            if (reservedBytes && item.bytes > tokens - std::min(tokens, reservedBytes))
                return Reserved;
            if (const auto outcome = Limit(item, limits, used); outcome != Selected)
                return outcome;
            if (item.workMicros > workMicros - used.workMicros)
                return Work;
            return item.bytes > tokens ? Tokens : Selected;
        }

        /** @brief Charge a selected row or protect the oldest serviceable obligation until a later grant. */
        void Account(const ReplicationCandidate &item, ReplicationDecision &decision, ReplicationSchedule &used,
                     std::uint64_t &reservedBytes, std::uint32_t deadline) noexcept {
            if (decision.reason == NetworkBudgetOutcome::Oversized) {
                decision.status = ReplicationSelection::Oversized;
                ++used.oversized;
                return;
            }
            if (decision.reason == NetworkBudgetOutcome::Selected) {
                decision.status = ReplicationSelection::Selected;
                ++used.selected;
                used.bytes += item.bytes;
                used.fields += item.fields;
                used.workMicros += item.workMicros;
                used.tokensRemaining -= item.bytes;
                return;
            }
            ++used.deferred;
            // A work grant can alternate with token availability. Only the excess may fund cheaper rows.
            if (!reservedBytes && (item.traffic <= ReplicationTraffic::Spawn || decision.age == deadline))
                reservedBytes = item.bytes;
        }

        /** @brief Publish at most one matching row without changing the scheduling decision. */
        void ObserveDecision(const NetworkObjectProbe *probe, const ReplicationDecision &decision, const ReplicationCandidate &item) {
            if (probe && probe->session == decision.cut.session && probe->recipient == decision.cut.recipient &&
                probe->object == item.object)
                (void)probe->debugger.Observe(probe->source, ScheduleRecord(decision, item));
        }

        /** @brief Validate the full input before suppressing quiet rows the scheduler would otherwise never see. */
        Result<void> ValidateWindowRows(InterestQuery cut, const NetworkProjectProfileV1 &profile, ReplicationAllowance allowance,
                                        std::span<const ReplicationCandidate> eligible,
                                        std::span<const ReplicationUpdateActivity> activity) {
            if (!activity.empty() && (activity.size() != eligible.size() || !Valid(cut, eligible)))
                return Result<void>::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
            const auto limits = ClampAllowance(profile, allowance);
            for (std::size_t i{}; i < eligible.size(); ++i) {
                const auto &row = eligible[i];
                if (row.traffic != ReplicationTraffic::State)
                    return Result<void>::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
                if (Limit(row, limits, {}) != NetworkBudgetOutcome::Selected)
                    return Result<void>::Failure(MakeError(NetworkErrors::TransportBudgetCapacityExceeded));
                if (!activity.empty()) {
                    const auto &watch = activity[i];
                    if (watch.object != row.object || !watch.role.IsValid() || watch.committedTick != cut.tick ||
                        !watch.publicationRevision)
                        return Result<void>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
                    if (!watch.refreshInterval.IsValid() || watch.refreshInterval > profile.maxEligibleStarvationTicks)
                        return Result<void>::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
                }
            }
            return Result<void>::Success();
        }
    }  // namespace

    /** @copydoc ReplicationScheduler::Create */
    Result<ReplicationScheduler> ReplicationScheduler::Create(const NetworkProjectSettings &settings, const InterestQuery first,
                                                              ReplicationAllowance allowance,
                                                              std::optional<ReplicationClassWeights> weights) {
        if (!first.session.IsValid() || !first.authority.IsValid() || !first.recipient.IsValid() || !first.generation ||
            !allowance.messages || !allowance.bytes || !allowance.fields || !allowance.workMicros ||
            (weights && (!weights->state || !weights->cosmetic)))
            return Result<ReplicationScheduler>::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        const auto &profile = settings.Profile();
        allowance = ClampAllowance(profile, allowance);
        ReplicationScheduler ledger(profile, first, allowance);
        ledger.settings_ = settings.Fingerprint();
        ledger.weights_ = weights;
        return Result<ReplicationScheduler>::Success(std::move(ledger));
    }

    /** @copydoc ReplicationScheduler::ReplicationScheduler */
    ReplicationScheduler::ReplicationScheduler(const NetworkProjectProfileV1 &profile, InterestQuery first,
                                               ReplicationAllowance allowance) noexcept
        : profile_(profile), cut_(first), allowance_(allowance), tokens_(profile.burstBytesPerConnection.value) {}

    /** @copydoc ReplicationScheduler::ReplicationScheduler */
    ReplicationScheduler::ReplicationScheduler(ReplicationScheduler &&other) noexcept
        : settings_(other.settings_), profile_(other.profile_), cut_(std::exchange(other.cut_, {})), allowance_(other.allowance_),
          weights_(other.weights_), cosmeticDeficit_(other.cosmeticDeficit_), tokens_(other.tokens_), remainder_(other.remainder_),
          started_(other.started_), retired_(other.retired_) {}

    /** @copydoc ReplicationScheduler::Accrue */
    void ReplicationScheduler::Accrue(const std::uint64_t elapsed) noexcept {
        const auto rate = profile_.targetBytesPerConnection.value;
        const auto hz = profile_.networkTickRate.value;
        const auto burst = profile_.burstBytesPerConnection.value;
        // Project bounds guarantee burst * hz <= 10^12. Saturate before multiplying by an arbitrary tick gap.
        const auto missing = (burst - tokens_) * hz;
        if (elapsed > missing / rate || elapsed * rate + remainder_ >= missing) {
            tokens_ = burst;
            remainder_ = 0;
            return;
        }
        const auto credit = elapsed * rate + remainder_;
        tokens_ += credit / hz;
        remainder_ = credit % hz;
    }

    /** @copydoc ReplicationScheduler::Schedule */
    Result<ReplicationSchedule> ReplicationScheduler::Schedule(const InterestQuery cut, const std::span<const ReplicationCandidate> records,
                                                               std::span<ReplicationDecision> output, const NetworkObjectProbe *probe) {
        return Select(cut, records, output, probe, allowance_.workMicros);
    }

    /** @copydoc ReplicationScheduler::ScheduleReserved */
    Result<ReplicationSchedule> ReplicationScheduler::ScheduleReserved(InterestQuery cut, const ReplicationWorkShare &share,
                                                                       std::span<const ReplicationCandidate> records,
                                                                       std::span<ReplicationDecision> output,
                                                                       const NetworkObjectProbe *probe) {
        if (share.Cut() != cut || share.Settings() != settings_)
            return Result<ReplicationSchedule>::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        return Select(cut, records, output, probe, share.Limits().schedulingMicros);
    }

    /** @copydoc ReplicationScheduler::AcceptsCut */
    bool ReplicationScheduler::AcceptsCut(InterestQuery cut) const noexcept {
        if (retired_ || !cut.generation || cut.tick < cut_.tick)
            return false;
        auto expected = cut_;
        expected.tick = cut.tick;
        return cut == expected && (!started_ || cut.tick != cut_.tick);
    }

    /** @brief Reserve from the persistent peer ledger and this tick's non-transferable world work ceiling. */
    Result<ReplicationSchedule> ReplicationScheduler::Select(InterestQuery cut, std::span<const ReplicationCandidate> records,
                                                             std::span<ReplicationDecision> output, const NetworkObjectProbe *probe,
                                                             std::uint64_t workMicros) {
        using Outcome = Result<ReplicationSchedule>;
        if (!AcceptsCut(cut))
            return Outcome::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
        if (records.size() > profile_.maxRelevantObjectsPerConnection.value || output.size() < records.size())
            return Outcome::Failure(MakeError(NetworkErrors::TransportBudgetCapacityExceeded));
        if (!Valid(cut, records))
            return Outcome::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        output = output.first(records.size());
        const auto deadline = profile_.maxEligibleStarvationTicks.value;
        PrepareDispatch(cut, records, output, deadline, weights_.has_value());

        Accrue(cut.tick - cut_.tick);
        started_ = true;
        cut_ = cut;
        ReplicationSchedule used{};
        used.tokensRemaining = tokens_;
        std::uint64_t reservedBytes{};
        DispatchQueues queues(output, records, weights_.has_value());
        const bool competing = !queues.state.empty() && !queues.cosmetic.empty();
        if (!competing)
            cosmeticDeficit_ = 0;
        for (std::uint32_t i = 0; i < output.size(); ++i) {
            auto &decision = queues.Next(records, deadline, cosmeticDeficit_);
            decision.dispatchOrder = i;
            const auto &item = records[decision.sourceIndex];
            decision.reason = Decide(item, allowance_, used, reservedBytes, workMicros);
            Account(item, decision, used, reservedBytes, deadline);
            if (competing && decision.status == ReplicationSelection::Selected)
                cosmeticDeficit_ = Charge(cosmeticDeficit_, item, *weights_, allowance_.bytes);
            ObserveDecision(probe, decision, item);
            decision.recovery = Recovery(item, decision.status, cut.tick - item.eligibleSince, profile_);
            used.recovery = std::max(used.recovery, decision.recovery);
            if (decision.status != ReplicationSelection::Selected && decision.age == deadline)
                ++used.missedDeadlines;
        }
        if (competing)
            RestoreOrder(output);
        used.cosmeticDeficit = cosmeticDeficit_;
        retired_ = used.recovery == ReplicationRecovery::Disconnect;
        tokens_ = used.tokensRemaining;
        return Outcome::Success(used);
    }

    /** @copydoc ReplicationUpdateWindow::Confirm */
    bool ReplicationUpdateWindow::Confirm(std::uint64_t tick, NetworkObjectId object) noexcept {
        if (report_.cut.tick != tick)
            return false;
        const auto row = std::ranges::lower_bound(pending_, object, {}, &Pending::object);
        if (row == pending_.end() || row->object != object || !row->selected)
            return false;
        row->selected = false;
        row->since = 0;
        row->lastHandoff = tick;
        return true;
    }

    /** @copydoc ReplicationUpdateWindow::Revoke */
    void ReplicationUpdateWindow::Revoke(NetworkObjectId object) noexcept {
        const auto row = std::ranges::lower_bound(pending_, object, {}, &Pending::object);
        if (row != pending_.end() && row->object == object)
            pending_.erase(row);
    }

    /** @copydoc ReplicationUpdateWindow::Pending::ObserveHandoff */
    void ReplicationUpdateWindow::Pending::ObserveHandoff(ReplicationUpdateReport &report, std::uint32_t deadline,
                                                          std::uint64_t &oldestSince) const noexcept {
        // A selection on the deadline can still succeed. The next cut closes its confirmation window.
        if (!selected || report.cut.tick - since <= deadline)
            return;
        ++report.overdueHandoffs;
        if (!oldestSince || since < oldestSince) {
            oldestSince = since;
            report.oldestUnconfirmed = object;
        }
    }

    /** @copydoc ReplicationUpdateWindow::Pending::Advance */
    bool ReplicationUpdateWindow::Pending::Advance(const ReplicationUpdateActivity &activity, ReplicationUpdateReport &report) noexcept {
        selected = false;
        const auto tick = report.cut.tick;
        if (role.IsValid() && (role != activity.role || revision > activity.publicationRevision))
            return false;
        const bool watched = role.IsValid();
        const bool changed = revision != activity.publicationRevision;
        if (watched && interval != activity.refreshInterval)
            ++report.intervalChanges;
        role = activity.role;
        revision = activity.publicationRevision;
        interval = activity.refreshInterval;
        // Keep every unsent reservation eligible. Local handoff permits only a bounded quiet period.
        if (watched && !since && lastHandoff) {
            if (changed)
                ++report.woken;
            else if (tick - lastHandoff >= interval.value)
                ++report.refreshes;
            else {
                ++report.quiet;
                return true;
            }
        }
        if (!since)
            since = tick;
        return true;
    }

    /** @copydoc ReplicationUpdateWindow::Select */
    Result<std::vector<std::size_t>> ReplicationUpdateWindow::Select(const NetworkProjectSettings &settings, InterestQuery cut,
                                                                     ReplicationAllowance allowance,
                                                                     std::span<const ReplicationCandidate> eligible,
                                                                     const ReplicationUpdateProbe &probe,
                                                                     std::span<const ReplicationUpdateActivity> activity) {
        using Selection = Result<std::vector<std::size_t>>;
        if (!cut.tick || eligible.size() > settings.Profile().maxRelevantObjectsPerConnection.value)
            return Selection::Failure(MakeError(NetworkErrors::TransportBudgetInvalid));
        if (scheduler_) {
            auto expected = report_.cut;
            expected.tick = cut.tick;
            if (settings_ != settings.Fingerprint() || expected != cut || allowance != allowance_ || cut.tick < report_.cut.tick)
                return Selection::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
            if (cut.tick == report_.cut.tick)
                return Selection::Success({});
        }
        if (auto validated = ValidateWindowRows(cut, settings.Profile(), allowance, eligible, activity); validated.HasError())
            return Selection::Failure(std::move(validated).ErrorValue());
        try {
            ReplicationUpdateReport report{cut, {}};
            // Stage watches separately until the whole cut succeeds. Ordinary updates reuse the existing storage.
            std::vector<Pending> next;
            if (activity.empty())
                pending_.reserve(eligible.size());
            else
                next.reserve(eligible.size());
            std::vector<ReplicationCandidate> rows;
            std::vector<std::size_t> selected;
            std::uint64_t oldestSince{};
            auto prior = pending_.begin();
            for (std::size_t i{}; i < eligible.size(); ++i) {
                const auto &row = eligible[i];
                while (prior != pending_.end() && prior->object < row.object)
                    ++prior;
                auto pending = prior != pending_.end() && prior->object == row.object ? *prior : Pending{row.object};
                pending.ObserveHandoff(report, settings.Profile().maxEligibleStarvationTicks.value, oldestSince);
                if (!activity.empty()) {
                    if (!pending.Advance(activity[i], report))
                        return Selection::Failure(MakeError(NetworkErrors::ReplicationWorldStale));
                    next.push_back(pending);
                    if (!pending.since)
                        continue;
                }
                if (rows.empty()) {
                    rows.reserve(eligible.size());
                    selected.reserve(eligible.size());
                }
                rows.emplace_back(row).eligibleSince = pending.since ? pending.since : cut.tick;
                selected.push_back(i);  // Resolve compacted decisions back to the original caller's ordered inventory.
            }
            std::vector<ReplicationDecision> decisions(rows.size());
            std::unique_ptr<ReplicationScheduler> replacement;
            if (!scheduler_) {
                auto prepared = ReplicationScheduler::Create(settings, cut, allowance);
                if (prepared.HasError())
                    return Selection::Failure(prepared.ErrorValue());
                replacement = std::make_unique<ReplicationScheduler>(std::move(prepared).Value());
            }
            auto &ledger = replacement ? *replacement : *scheduler_;
            const auto plan = ledger.Schedule(cut, rows, decisions);
            if (plan.HasError())
                return Selection::Failure(plan.ErrorValue());
            if (replacement)
                scheduler_ = std::move(replacement);
            report.schedule = plan.Value();
            report_ = report;
            settings_ = settings.Fingerprint();
            allowance_ = allowance;
            if (activity.empty()) {
                pending_.clear();
                for (const auto &row : rows)
                    pending_.push_back({row.object, row.eligibleSince});
            } else
                pending_ = std::move(next);
            // All rows are State records, so the first deferral in dispatch order is the oldest unserved object.
            const ReplicationDecision *oldest{};
            for (const auto &decision : decisions) {
                pending_[selected[decision.sourceIndex]].selected = decision.status == ReplicationSelection::Selected;
                if (!oldest && decision.status == ReplicationSelection::Deferred)
                    oldest = &decision;
            }
            if (oldest && probe.debugger)
                (void)probe.debugger->Observe(probe.source, ScheduleRecord(*oldest, rows[oldest->sourceIndex]));
            // Keep canonical source order for the full-state decoder; the rank only determines membership.
            std::erase_if(selected, [this](std::size_t index) {
                return !pending_[index].selected;
            });
            return Selection::Success(std::move(selected));
        } catch (const std::bad_alloc &) {
            return Selection::Failure(MakeError(NetworkErrors::TransportBudgetCapacityExceeded));
        }
    }
}  // namespace Horo::Network
